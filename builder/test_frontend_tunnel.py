"""Unit checks and optional verification on a converted console root."""

import hashlib
from pathlib import Path
import struct
import sys
import unittest

if __package__:
    from . import banks, frontend_tunnel
else:
    import banks
    import frontend_tunnel


class FrontendTunnelTests(unittest.TestCase):
    def test_rejects_invalid_root(self):
        for sample in (b"", bytes(8), struct.pack("<II", 0x80134000, 1),
                       struct.pack("<II", 0x80134000, 0xffffffff)):
            with self.subTest(sample=sample):
                with self.assertRaises(ValueError):
                    frontend_tunnel.convert(sample)

    def test_rejects_unrecognized_geometry(self):
        with self.assertRaisesRegex(ValueError, "Unsupported frontend tunnel geometry"):
            frontend_tunnel.convert(struct.pack("<II", 0x80134000, 32) + bytes(32))


def verify(root):
    front = (root / "FrontEnd/FrontB.lzc").read_bytes()
    image = banks._image(front)
    converted = frontend_tunnel.convert(front)
    if not converted or converted != (root / "FrontEnd/Tunnel.bin").read_bytes():
        raise ValueError("Tunnel does not reproduce from this edition")
    if frontend_tunnel.convert(image) != converted:
        raise ValueError("Decoded and stored inputs disagree")
    bad = image[:8] + bytes([image[8] ^ 1]) + image[9:]
    try:
        frontend_tunnel.convert(bad)
    except ValueError as error:
        if "Unsupported frontend tunnel geometry" not in str(error):
            raise
    else:
        raise ValueError("Mutated tunnel accepted")
    print("PASS", len(converted), hashlib.sha256(converted).hexdigest())


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--verify":
        verify(Path(sys.argv[2]))
    else:
        unittest.main()
