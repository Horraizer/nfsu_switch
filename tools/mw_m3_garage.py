"""Build the optional M3GTR.garage.bin on the owner machine.

python -B tools/mw_m3_garage.py <MW directory> <UG directory> <new file>
The index is pinned in m3_gtr.cpp. Never reorder existing selection IDs.
"""
import argparse
import hashlib
from pathlib import Path
import struct

import numpy as np

from mw_m3_body import INPUTS, SILVER, GRAPHITE, MATTE, build, color, encode
from mw_m3_pack import align, leaves, models, parts, require, u32

STYLES = (1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 16, 17, 18, 26, 27,
          29, 30, 31, 32, 34, 36, 38, 40, 41, 42, 43, 44)
SUPRA = '788d314f0e8f69df58cfe668416eaa0b01fe5266f7c809e21330edaf6110351c'
# Exact geometry images emitted by the supported Underground converters.
# Keep the carrier's own vertex attributes, topology and face winding.
SUPRA_IMAGES = (
    SUPRA,
    'f32cd8692b04948a69ddda46c5065202e692abf0e55195084313372754070254',  # PS2
    'e2dc95fa75843f236655b9d4b1815f4274285f5b60ae91e21d0af2ff6e4e60b1',  # GameCube
    'd4a37f7407e0200c2c3f2ba64ad17bec1380fadcdbf4b84b9940705969031d57',  # Xbox
)
CARBON = (14, SILVER[1], SILVER[2])


def mw_wings(root):
    data = (root / 'CARS/SPOILER/GEOMETRY.BIN').read_bytes()
    require(hashlib.sha256(data).hexdigest() == INPUTS['SPOILER'], 'unknown spoiler bank')
    wings = {name: (vv, ii, groups) for name, vv, ii, groups in models(data, 'SPOILER')}
    yield from wing_styles(wings, STYLES)


def wing_styles(wings, styles):
    for number in styles:
        for suffix in ('', '_CF'):
            vv, ii, groups = wings.pop(f'SPOILER_STYLE{number:02d}{suffix}_A')
            v = np.frombuffer(vv, '<f4').reshape(-1, 9).copy()
            f = np.frombuffer(ii, '<u2').reshape(-1, 3)
            # Rear-mounted style 43 has two very long struts that wrap down
            # the donor tail. Bring only the feet forward onto the trunk.
            if number == 43:
                feet = v[:, 2] < -.1
                v[feet, 0] = v[feet, 0] * .55 + .015
                v[feet, 2] *= .33
                v[:, 2] += .056
            v[:, 0] -= 1.875
            v[:, 2] += .878
            color(v, 246)
            primary = GRAPHITE if number == 7 else SILVER
            secondary = SILVER if number == 7 and not suffix else GRAPHITE
            mats = {0xd6d6080a: primary, 0xb57ab98e: CARBON, 0x2e65e067: secondary,
                    0x54949afd: secondary, 0x010cb64a: MATTE}
            batches = [(v, f[j//3:(j+n)//3], mats[key]) for _, key, _, j, n in groups]
            yield encode([], batches)
    require(not wings, 'incomplete MW catalog')


def ug_wings(root):
    # UG slot 11 is part of each car's geometry. Use the coupe carrier's
    # LOD A assets. The factory Supra wing is not an aftermarket part.
    with (root / 'Cars/SUPRA/GEOMETRY.BIN').open('rb') as stream:
        data = stream.read(6 * 1024 * 1024)
    require(hashlib.sha256(data).hexdigest() in SUPRA_IMAGES, 'unknown UG carrier')
    wings = {}
    for tag, start, size in parts(data, 8, 8+u32(data, 4)):
        if tag != 0x80134010:
            continue
        m = {t: (p, p+n) for t, p, n in leaves(data, start, start+size)}

        def section(key, alignment):
            a, b = m[key]
            return data[align(a, alignment):b]

        name = section(0x134011, 16)[148:].split(b'\0')[0].decode('ascii')
        if not name.startswith('SUPRA_STYLE') or not name.endswith('_SPOILER_A'):
            continue
        meta = section(0x134900, 16)
        nf, nv = u32(meta, 36), u32(meta, 52)
        v = np.frombuffer(section(0x134b01, 128), '<f4').reshape(-1, 9).copy()
        f = np.frombuffer(section(0x134b03, 16), '<u2', count=nf*3).reshape(-1, 3)
        require(len(v) == nv and f.max() < nv, 'bad UG spoiler')
        # The carrier uses car coordinates. Fit the whole mesh to the lid
        # with one affine transform. Tapering just the feet folds the long
        # side panels of styles 11, 15 and 17 back through themselves.
        height = v[:, 2] - v[:, 2].min()
        feet = v[height <= .025, :2]
        x0, x1 = feet[:, 0].min(), feet[:, 0].max()
        v[:, 0] += -1.84 - (x0+x1)*.5
        scale = min(1., .575 / float(np.abs(feet[:, 1]).max()))
        if scale < 1.:
            v[:, 1] *= scale
            # Inverse transpose keeps highlights aligned with the new faces.
            normals = v[:, 3:6].astype(np.float64)
            normals[:, 1] /= scale
            lengths = np.sqrt((normals**2).sum(axis=1))
            require(np.all(lengths > 0.), 'invalid UG wing normal')
            v[:, 3:6] = normals / lengths[:, None]
        v[:, 2] = height + .855
        color(v, 246)
        wings[name] = encode([], [(v, f, SILVER)])
    for i in range(1, 21):
        yield wings.pop(f'SUPRA_STYLE{i:02d}_SPOILER_A')
    require(not wings, 'incomplete UG catalog')


def library(mw, ug):
    # 1..7 are stock-wing shells, 8..15 are bare lids. Store each of the
    # 80 optional wings once, independent of bumper and hood selection.
    return pack_library(build(mw, separate_wing=True), mw_wings(mw), ug)


def pack_library(bodies, wings, ug):
    chunks = [b for _, b in bodies]
    chunks.extend(wings)
    chunks.extend(ug_wings(ug))
    require(len(chunks) == 95, 'missing parts')
    table = b''.join(struct.pack('<I', len(b)) + hashlib.sha256(b).digest() for b in chunks)
    print('index', hashlib.sha256(table).hexdigest().upper())
    return table + b''.join(chunks)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('mw', 'ug', 'output'):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    for root in (args.mw, args.ug):
        require(not args.output.resolve().is_relative_to(root.resolve()), 'read-only data')
    blob = library(args.mw, args.ug)
    with args.output.open('xb') as stream:
        stream.write(blob)
    print(len(blob), hashlib.sha256(blob).hexdigest().upper())
