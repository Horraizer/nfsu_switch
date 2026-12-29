"""Generate local optional BMW exterior prototypes; never write into retail data.

Usage: python -B tools/mw_m3_body.py <MW root> <fresh output folder>
Requires the mw_m3_pack dependencies and SciPy. Use with the V3 pack.
Bits 1/2/4/8 select front/rear/hood/wing. Install just one M3GTR.body.bin
beside M3GTR.bin; deleting the former restores the original body.
"""
import argparse
from collections import defaultdict
import hashlib
from pathlib import Path
import struct

import numpy as np
from scipy.sparse import coo_matrix
from scipy.sparse.csgraph import connected_components
from scipy.spatial import cKDTree

from mw_m3_pack import CAR, models, require


INPUTS = {
    CAR: 'fcc924a1c2ab3f7ebc3a7046f2a8e9f6cecb08004f78552eeb3c57ac50a27694',
    'BMWM3': '82140ddfea4dab7cf306fa8fa50bb92a8336463fd555b19527a3db9a8453c4c2',
    'SPOILER': '2f2e27f5cfd8eb4b9de7d157281cb444b26fee4151b3f3636c2ea350a91e72e3',
}
PAINT = (0, 0xd6d6080a, 0x14180)
GRAPHITE = (8, 0xd6d6080a, 0x14180)
SILVER = (7, 0xd6d6080a, 0x14180)
MATTE = (8, 0x010cb64a, 0x14080)


def mesh(root, car, part):
    data = (root / 'CARS' / car / 'GEOMETRY.BIN').read_bytes()
    require(hashlib.sha256(data).hexdigest() == INPUTS[car], 'unknown geometry: ' + car)
    for name, vv, ii, groups in models(data, car):
        if name == car + '_' + part + '_A':
            return (np.frombuffer(vv, '<f4').reshape(-1, 9).copy(),
                    np.frombuffer(ii, '<u2').reshape(-1, 3).copy(), groups)
    raise ValueError('part missing: ' + part)


def edges(faces):
    result = defaultdict(list)
    for i, (x, y, z) in enumerate(faces):
        for edge in [(x, y), (y, z), (z, x)]:
            result[tuple(sorted(edge))].append(i)
    return result


def components(count, pairs):
    idx = np.array(pairs).T
    matrix = coo_matrix((np.ones(len(pairs)), idx), shape=(count, count))
    return connected_components(matrix, directed=False)[1]


def hood_regions(v, t, a, b, tolerance):
    # Weld positional duplicates for topology only. A shared edge is a
    # barrier. Flood from inside the scoop up to a common, closed seam.
    xyz = np.concatenate((v[:, :3], a[:, :3]))
    node = components(len(xyz), sorted(cKDTree(xyz).query_pairs(tolerance)))
    car, donor = node[t], node[len(v) + b]
    c, d = edges(car), edges(donor)
    common = c.keys() & d.keys()

    def region(table, vertices, faces):
        adj = [(j, k) for edge, items in table.items() if edge not in common
               for j in items for k in items]
        labels = components(len(faces), adj)
        central = vertices[faces, :3].mean(axis=1)
        seed = np.argmin(np.linalg.norm(central - [1.62, .02, .76], axis=1))
        return np.flatnonzero(labels == labels[seed])

    def seam(faces):
        return {k for k, items in edges(faces).items() if len(items) == 1}

    old = region(c, v, t)
    new = region(d, a, b)
    return old, new, seam(car[old]), seam(donor[new]), node


def hood_cut(v, t, a, b):
    old, new, border, donor_border, node = hood_regions(v, t, a, b, .00001)
    require(len(old) == 219 and len(new) == 273 and len(border) == 35 and
            border == donor_border, 'hood boundary mismatch')
    # Pin the donor rim to the exact GTR floats rather than tolerance welds.
    for p in set(x for e in border for x in e):
        a[node[len(v):] == p, :3] = v[np.flatnonzero(node[:len(v)] == p)[0], :3]
    return old, new


def color(v, value):
    v[:, 6:7].view('<u4')[:] = 0xff000000 | (value * 0x10101)


def quad(parts, corners, material):
    p = np.asarray(corners, dtype=float)
    a = np.cross(p[1] - p[0], p[2] - p[0])
    b = np.cross(p[2] - p[0], p[3] - p[0])
    require(np.dot(a, b) > 1.e-15, 'folded detail')
    normals = np.array([a+b, a, a+b, b])
    verts = np.zeros((4, 9), dtype='<f4')
    verts[:, :3] = p
    verts[:, 3:6] = normals / np.linalg.norm(normals, axis=1, keepdims=True)
    color(verts, 230)
    parts.append((verts, np.array([[0, 1, 2], [0, 2, 3]]), material))


def blade(parts, outline, depth, material=GRAPHITE, edge=None):
    # Extrude a convex upper surface. The leading edge can have its own finish.
    top = np.asarray(outline, dtype=float)
    # Winding reversal must keep diagonal 0-2. On a twisted quad, switching
    # to diagonal 1-3 changes the surface and can push it through the bottom.
    flip = [0, 3, 2, 1]
    if np.cross(top[1] - top[0], top[2] - top[0])[2] < 0:
        top = top[flip]
    bottom = top - [0, 0, depth]
    quad(parts, top, material)
    quad(parts, bottom[flip], material)
    for i in range(4):
        quad(parts, [bottom[i-1], bottom[i], top[i], top[i-1]], edge or material)


def check_blades(parts):
    # Each six-quad shell must have a reflected counterpart. Compare both
    # triangles of both skins, including their diagonal, at float precision.
    require(len(parts) % 12 == 0, 'unpaired blade')
    for i in range(0, len(parts)//2, 6):
        for j in (0, len(parts)//2):
            top, bottom = parts[i+j][0][:, :3], parts[i+j+1][0][:, :3]
            delta = top - bottom[[0, 3, 2, 1]]
            require(np.all(delta[:, 2] > 0) and np.allclose(delta, delta[0], atol=1.e-7),
                    'inconsistent blade thickness')
        for k in (i, i+1):
            a, b = parts[k][0], parts[k + len(parts)//2][0]
            mirror = b[[0, 3, 2, 1], :6] * [1, -1, 1, 1, -1, 1]
            require(np.allclose(a[:, :6], mirror, atol=1.e-6), 'asymmetric blade')


def front_bumper(v, parts):
    start = len(parts)
    # Broaden the corners of the air dam and flatten the original center lip.
    x, y, z = v[:, :3].T
    weight = np.clip((x - 1.975) / .27, 0, 1) * np.clip((.32 - z) / .22, 0, 1)
    # Leave the undertray seam fixed. Moving its narrow strips sideways
    # past the next row inverts the outward normal.
    weight *= np.clip(z / .075, 0, 1)
    x += weight * np.interp(abs(y), [0, .36, .56, .83], [-.028, -.022, .067, .055])
    y += np.sign(y) * weight * np.clip(abs(y) - .43, 0, .4) * .051
    # Curved splitter and paired corner dive planes, clear of the wheel arches.
    outline = [(0, 2.50), (.26, 2.49), (.44, 2.47), (.62, 2.44),
               (.78, 2.38), (.88, 2.29), (.927, 2.15), (.93, 2.00)]
    for side in [-1, 1]:
        for (u, x0), (w, x1) in zip(outline, outline[1:]):
            blade(parts, [(1.975, u*side, .021), (x0, u*side, .021),
                          (x1, w*side, .021), (1.975, w*side, .021)], .028)
        for height, shift in [(.147, .0), (.233, -.023)]:
            blade(parts, [(2.129 + shift, .666*side, height),
                          (2.304 + shift, .713*side, height),
                          (2.044 + shift, .937*side, height+.093),
                          (2.018 + shift, .812*side, height+.093)], .014)
    check_blades(parts[start:])


def rear_bumper(v, parts):
    start = len(parts)
    x, y, z = v[:, :3].T
    ramp = np.clip((-x - 1.72) / .25, 0, 1) * np.clip((.36 - z) / .2, 0, 1)
    z -= ramp * np.interp(abs(y), [0, .42, .625, .75], [.002, .01, .08, .05])
    # Rear tray and six tapered vertical strakes. The side pipes stay clear.
    for side in [-1, 1]:
        for u, w, i, j, h, k in [(0, .41, -2.157, -2.134, .177, .165),
                                  (.41, .60, -2.134, -2.112, .165, .102),
                                  (.60, .689, -2.112, -1.976, .102, .083)]:
            blade(parts, [(-1.885, u*side, .085), (i, u*side, h),
                          (j, w*side, k), (-1.885, w*side, .085)], .033)
        for s, length, height in [(.115, 2.149, .166), (.33, 2.132, .157), (.515, 2.111, .116)]:
            lo, hi = (s-.012)*side, (s+.012)*side
            blade(parts, [(-length, lo, height), (-1.88, lo, .101),
                          (-1.88, hi, .101), (-length, hi, height)], .088)
    check_blades(parts[start:])


def refit_normals(original, verts, faces):
    # Preserve smoothing splits. Rotate the original normals by the change
    # in each vertex's area-weighted face normal, only on the reshaped lips.
    def face_normals(v):
        a, b, c = v[faces, :3].astype(float).transpose(1, 0, 2)
        return np.cross(b-a, c-a)

    def directions(normal):
        acc = np.zeros((len(original), 3))
        np.add.at(acc, faces.flatten(), np.repeat(normal, 3, axis=0))
        return acc / np.maximum(1.e-12, np.linalg.norm(acc, axis=1, keepdims=True))

    old, new = face_normals(original), face_normals(verts)
    require(np.all((old*new).sum(axis=1)[np.linalg.norm(old, axis=1) > 1.e-12] > 0),
            'bumper deformation flipped a face')
    before, after = directions(old), directions(new)
    axis = np.cross(before, after)
    dot = (before * after).sum(axis=1, keepdims=True)
    active = (np.linalg.norm(axis, axis=1) > .0001) & (dot[:, 0] > -.995)
    k = axis[active]
    n = original[active, 3:6].astype(float)
    perp = np.cross(k, n)
    verts[active, 3:6] = np.round(n + perp + np.cross(k, perp)/(1 + dot[active]), 6)


def build(root, *, separate_wing=False):
    v, t, groups = mesh(root, CAR, 'KIT00_BODY')
    a, b, hood_groups = mesh(root, 'BMWM3', 'STYLE04_HOOD')
    wing, w, wing_groups = mesh(root, 'SPOILER', 'STYLE07')
    old, new = hood_cut(v, t, a, b)
    # The vent cards and the two old mounting plates are independent of
    # the painted surface. Retaining them clips through the donor panels.
    group = np.repeat(np.arange(len(groups)), [g[4]//3 for g in groups])
    x, y, z = v[t, :3].mean(axis=1).T
    vents = (group == 15) & (x > 1.55) & (x < 2.07) & (z > .59) & (abs(y) < .7)
    original_wing = (v[t, 0].max(axis=1) < -1.7) & (v[t, 2].max(axis=1) > .91)
    original_wing |= (group == 0) & (x < -1.69) & (z > .84) & (abs(y) < .45)
    require(vents.sum() == 48 and original_wing.sum() == 228, 'factory details mismatch')
    # The factory BMWM3 trunk marker plus a slight inset into the lid.
    wing[:, 0] -= 1.875
    wing[:, 2] += .884
    color(wing, 246)
    color(a, 246)
    hood_material = np.repeat(np.arange(len(hood_groups)), [g[4]//3 for g in hood_groups])
    donor = [(a, b[new[hood_material[new] == k]], mat) for k, mat in [(2, MATTE), (3, PAINT)]]
    require(sum(len(f) for _, f, _ in donor) == len(new), 'bad hood groups')
    spoiler = [(wing, w[j//3:(j+n)//3], GRAPHITE if i == 0 else SILVER)
               for i, (_, _, _, j, n) in enumerate(wing_groups)]
    yield from shells(v, t, groups, old, vents, original_wing, donor,
                      [] if separate_wing else spoiler)


def shells(v, t, groups, old, vents, original_wing, donor, spoiler):
    """Apply the same garage controls to the selected edition's mesh."""
    for bits in range(1, 16):
        verts = v.copy()
        keep = np.ones(len(t), dtype=bool)
        extras = []
        if bits & 1:
            front_bumper(verts, extras)
        if bits & 2:
            rear_bumper(verts, extras)
        if bits & 3:
            refit_normals(v, verts, t)
        if bits & 4:
            keep[old] = False
            keep[vents] = False
            extras.extend(donor)
        if bits & 8:
            keep[original_wing] = False
            extras.extend(spoiler)
        blocks = []
        for k, m, flags, j, n in groups:
            r = slice(j//3, (j+n)//3)
            faces = t[r][keep[r]]
            if len(faces):
                blocks.append((verts, faces, (k, m, flags)))
        yield bits, encode(blocks, extras)


def encode(blocks, extras):
    # Batch the new solid pieces, keeping stock translucent draws in order.
    grouped = defaultdict(list)
    for vert, faces, mat in extras:
        grouped[mat].append((vert, faces))
    batches = [([(vs, fs)], mat) for vs, fs, mat in blocks]
    batches.extend((items, mat) for mat, items in grouped.items())
    vertices, triangles, records = [], [], []
    nv = nf = 0
    for items, mat in batches:
        start = nf
        for vs, fs in items:
            vi, ix = np.unique(fs.ravel(), return_inverse=True)
            vertices.append(vs[vi])
            triangles.append(ix + nv)
            nv += len(vi)
            nf += len(fs)
        records.append(struct.pack('<5I', *mat, start*3, (nf-start)*3))
    require(nv < 65536 and nf and max(max(x) for x in triangles) < nv, 'index overflow')
    header = struct.pack('<64sIII', b'BMWM3GTRE46_KIT00_BODY_A', nv, nf, len(records))
    return (header + np.concatenate(vertices).astype('<f4').tobytes() +
            np.concatenate(triangles).astype('<u2').tobytes() + b''.join(records))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    require(not args.output.resolve().is_relative_to(args.root.resolve()), 'read-only data')
    args.output.mkdir(parents=True, exist_ok=False)
    for mask, data in build(args.root):
        dest = args.output / f'{mask:02d}' / 'M3GTR.body.bin'
        dest.parent.mkdir()
        with dest.open('xb') as output:
            output.write(data)
        print(mask, len(data), hashlib.sha256(data).hexdigest().upper())
