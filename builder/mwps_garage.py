"""Build the optional garage from MW PS2 USA and an authenticated UG carrier.

Uses the same tools directory on sys.path as the main M3 builder. Model names
have canonical slot suffixes. Geometry comes from the highest available PS2
LOD, including the native hood and wing mounting plates.
"""

import hashlib

import numpy as np

import mw_m3_body as body
import mw_m3_garage as garage
from mw_m3_pack import CAR, require


_GEOMETRY = {
    CAR: (626816, '1b115480efb94ca790642192dc3f49cc1f505d0d327411c561e6b0d8f180ef71'),
    'BMWM3': (1504064, 'bd466f757fa1fd42ee34db8bc0adbc7cd58b3a5cfa360b2c48ebafa0f4de9e3f'),
    'SPOILER': (2366528, 'ec8946a9d1f3a216ef8b0129573df823b80f15178fe74829ff26990e913247a9'),
}

# The 60 retired slots are still part of the on-disk index. This edition
# includes 28 and 28_CF and has no 32 or 32_CF. Active UG slots stay 61..80.
_STYLES = (1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 16, 17, 18, 26, 27,
           28, 29, 30, 31, 34, 36, 38, 40, 41, 42, 43, 44)


def _models(root, car):
    size, digest = _GEOMETRY[car]
    path = root / 'CARS' / car / 'GEOMETRY.BIN'
    with path.open('rb') as stream:
        data = stream.read(size + 1)
    require(len(data) == size and hashlib.sha256(data).hexdigest() == digest,
            'unknown PS2 geometry: ' + car)
    if __package__:
        from . import mwps_geometry
    else:
        import mwps_geometry
    return mwps_geometry.models(data, car)


def _part(root, car, part):
    for name, vv, ii, groups in _models(root, car):
        if name == car + '_' + part + '_A':
            v = np.frombuffer(vv, '<f4').reshape(-1, 9).copy()
            t = np.frombuffer(ii, '<u2').reshape(-1, 3)
            group = np.repeat(np.arange(len(groups)), [g[4] // 3 for g in groups])
            require(len(group) == len(t) and len(t) and t.max() < len(v),
                    'invalid PS2 mesh: ' + name)
            return v, t, groups, group
    raise ValueError('missing PS2 garage part: ' + part)


def _hood(v, t, a, b):
    # PS2 coordinates are quantized to 0.2 mm. Weld up to one step and
    # restrict the GTR flood to the paint. Otherwise it crosses the cowl.
    old, new, rim, donor, node = body.hood_regions(v, t, a, b, .00021)
    require((len(old), len(new), len(rim), len(donor), len(rim & donor)) ==
            (106, 242, 20, 28, 18), 'PS2 hood boundary mismatch')
    car_nodes, donor_nodes = node[:len(v)], node[len(v):]
    for k in sorted({p for edge in rim for p in edge}):
        a[donor_nodes == k, :3] = v[np.flatnonzero(car_nodes == k)[0], :3]

    # The donor divides each of the two rear edges into two. Fit each
    # middle point onto its corresponding GTR edge. Preserve the two
    # original three-edge scoop openings either side of this seam.
    remaining = donor - rim
    for i, j in sorted(rim - donor):
        def neighbors(n):
            return {p for edge in remaining if n in edge for p in edge if p != n}

        middle = neighbors(i) & neighbors(j)
        require(len(middle) == 1, 'PS2 hood split point missing')
        k = middle.pop()
        start, end = (v[np.flatnonzero(car_nodes == n)[0], :3] for n in (i, j))
        point = a[np.flatnonzero(donor_nodes == k)[0], :3]
        fraction = (point[1] - start[1]) / (end[1] - start[1])
        target = start + fraction * (end - start)
        require(.45 < fraction < .55 and np.linalg.norm(point - target) < .005,
                'PS2 hood cowl mismatch')
        a[donor_nodes == k, :3] = target
        for n in (i, j):
            remaining.remove(tuple(sorted((n, k))))
    holes = [k for edge in remaining for k in edge]
    require(len(remaining) == 6 and len(set(holes)) == 6 and
            all(holes.count(k) == 2 for k in holes), 'PS2 hood opening mismatch')
    return old, new


def _bodies(root):
    v, t, groups, group = _part(root, CAR, 'KIT00_BODY')
    a, b, hood_groups, hood_group = _part(root, 'BMWM3', 'STYLE04_HOOD')
    require(len(groups) == 11 and groups[4][1] == body.PAINT[1] and
            len(hood_groups) == 4 and hood_groups[2][1] == body.MATTE[1] and
            hood_groups[3][1] == body.PAINT[1], 'PS2 garage material mismatch')
    paint = np.flatnonzero(group == 4)
    old, new = _hood(v, t[paint], a, b)
    body.color(a, 246)
    donor = [(a, b[new[hood_group[new] == k]], material)
             for k, material in ((2, body.MATTE), (3, body.PAINT))]
    require([len(f) for _, f, _ in donor] == [18, 224], 'PS2 hood draw mismatch')

    # The original vent cards and the complete wing are separate islands.
    # The PS2 plates end above the trunk so no trunk faces are removed.
    x, y, z = v[t, :3].mean(axis=1).T
    vents = (group == 10) & (x > 1.55) & (x < 2.07) & (z > .59) & (abs(y) < .7)
    wing = (v[t, 0].max(axis=1) < -1.7) & (v[t, 2].max(axis=1) > .91)
    require(len(t) == 3640 and vents.sum() == 26 and wing.sum() == 156,
            'PS2 factory details mismatch')
    return body.shells(v, t, groups, paint[old], vents, wing, donor, [])


def library(mw, ug):
    """Return a complete indexed garage, leaving both source trees untouched."""
    bodies = _bodies(mw)
    wings = {name: (vv, ii, groups) for name, vv, ii, groups in _models(mw, 'SPOILER')}
    expected = {f'SPOILER_STYLE{n:02d}{suffix}_A' for n in _STYLES for suffix in ('', '_CF')}
    require(wings.keys() == expected, 'PS2 spoiler catalog mismatch')
    return garage.pack_library(bodies, garage.wing_styles(wings, _STYLES), ug)
