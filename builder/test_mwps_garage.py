"""Unit checks and optional --verify pc|ps2 MW_ROOT pc|ps4|gc|xb UG_ROOT."""

import hashlib
from pathlib import Path
import struct
import sys
import tempfile
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
try:
    if __package__:
        from . import mwps_garage as ps2
    else:
        import mwps_garage as ps2
    import mw_m3_garage as pc
finally:
    sys.path.pop(0)


# Full library, including retired entries. Xbox and PC use identical
# aftermarket wing meshes despite the different carrier bank identities.
_EXPECTED = {
    ('pc', 'pc'): (7934630, 'cbd172fcdc6f2443f953d16a53112fc60963aa4cdad141636c140b5ecd63e7a7'),
    ('pc', 'ps4'): (7924910, '1c4f8f784d7e864f3e867986a4d7a8ba68309f5c0e745abd699874292c753f1a'),
    ('pc', 'gc'): (7923362, '1753e845e5842a1cf69b950b9f4cd2b4b2376ba02bd3c44c29a14d964392f9a7'),
    ('ps2', 'pc'): (4000196, 'db007cb85fe02059d5d9b24422ac59675a95b87d115c194f13579302b36fda3a'),
    ('ps2', 'ps4'): (3990476, '98900b0939fce5e48c2ccf9faf612e3d31115a7ad6f7b5f5ff9374d96112ab06'),
    ('ps2', 'gc'): (3988928, '18d49edc426a07d4b635913c419f8faa650de75f55b5a6df8d09a4e11b1d199b'),
}


class InputTests(unittest.TestCase):
    def test_carrier_identity(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            path = root / 'Cars/SUPRA/GEOMETRY.BIN'
            path.parent.mkdir(parents=True)
            path.write_bytes(bytes(5859008))
            with self.assertRaisesRegex(ValueError, 'unknown UG carrier'):
                list(pc.ug_wings(root))

    def test_donor_identity(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for car, (size, _) in ps2._GEOMETRY.items():
                path = root / 'CARS' / car / 'GEOMETRY.BIN'
                path.parent.mkdir(parents=True)
                for length in (size - 1, size, size + 1):
                    path.write_bytes(bytes(length))
                    with self.subTest(car=car, length=length):
                        with self.assertRaisesRegex(ValueError, 'unknown PS2 geometry'):
                            ps2._models(root, car)

    def test_styles(self):
        self.assertEqual(set(ps2._STYLES) - set(pc.STYLES), {28})
        self.assertEqual(set(pc.STYLES) - set(ps2._STYLES), {32})
        self.assertEqual(len(set(ps2._STYLES)), 30)
        self.assertEqual(tuple(sorted(ps2._STYLES)), ps2._STYLES)


def check(ok, reason):
    if not ok:
        raise AssertionError(reason)


def validate(blob, edition):
    offset = 95 * 36
    faces = []
    for slot, (size, digest) in enumerate(struct.iter_unpack('<I32s', blob[:offset]), 1):
        part = blob[offset:offset + size]
        check(len(part) == size and hashlib.sha256(part).digest() == digest, 'fragment integrity')
        name, nv, nf, ng = struct.unpack_from('<64s3I', part)
        check(name.rstrip(b'\0') == b'BMWM3GTRE46_KIT00_BODY_A', 'mesh slot')
        check(nv and nf and ng and 76 + nv * 36 + nf * 6 + ng * 20 == size, 'mesh extent')
        v = np.frombuffer(part, '<f4', nv * 9, 76).reshape(-1, 9)
        check(np.isfinite(v[:, [0, 1, 2, 3, 4, 5, 7, 8]]).all(), 'nonfinite geometry')
        t = np.frombuffer(part, '<u2', nf * 3, 76 + nv * 36).reshape(-1, 3)
        check(t.max() < nv, 'face index')
        if slot <= 15:
            p, q, r = v[t, :3].transpose(1, 0, 2)
            check(np.all(np.linalg.norm(np.cross(q - p, r - p), axis=1) > 0), 'collapsed body')
        cursor = 0
        for kind, _, _, first, count in struct.iter_unpack('<5I', part[-ng * 20:]):
            check(kind <= 14 and first == cursor and count and count % 3 == 0, 'draw ranges')
            cursor += count
        check(cursor == 3 * nf, 'mesh draws')
        faces.append(nf)
        offset += size
    check(offset == len(blob), 'trailing data')
    check(sum(faces[75:]) == 6010, '20 UG wings')
    if edition == 'ps2':
        check(sum(faces[15:75]) == 17794, '60 native PS2 wings')
        for bits, nf in enumerate(faces[:15], 1):
            expected = 3640 + 216 * bool(bits & 1) + 144 * bool(bits & 2)
            expected += 110 * bool(bits & 4) - 156 * bool(bits & 8)
            check(nf == expected, 'PS2 shell face count')


def verify(edition, mw, carrier, ug):
    make = {'pc': pc.library, 'ps2': ps2.library}[edition]
    data = make(Path(mw), Path(ug))
    validate(data, edition)
    actual = len(data), hashlib.sha256(data).hexdigest()
    check(actual == _EXPECTED[edition, 'pc' if carrier == 'xb' else carrier], 'garage changed')
    print('PASS', edition, carrier, *actual)


if __name__ == '__main__':
    if len(sys.argv) == 6 and sys.argv[1] == '--verify':
        verify(*sys.argv[2:])
    else:
        unittest.main()
