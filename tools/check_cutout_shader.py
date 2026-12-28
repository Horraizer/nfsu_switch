"""Check the static cutout shader against the already validated world shader."""
from pathlib import Path
import re
import struct
import sys


def header(path):
    data = Path(path).read_bytes()
    magic, size, control, code, table, count = struct.unpack_from("<6I", data)
    if (magic, size, count) != (0x48534B44, 24, 1) or control + code != len(data):
        raise ValueError("invalid DKSH layout")
    stage, entry = struct.unpack_from("<2I", data, table)
    words = struct.unpack_from("<20I", data, control + entry)
    if stage != 1 or words[0] & 31 != 2 or (words[0] >> 10) & 15 != 5:
        raise ValueError("expected a fragment shader")
    return words


world, leaf = map(header, sys.argv[1:3])
# Each input component has a two-bit interpolation mode. A narrower
# shader may omit a component but must keep every used mode unchanged.
for i in range(6, 14):
    for bit in range(0, 32, 2):
        mode = (leaf[i] >> bit) & 3
        if mode and mode != ((world[i] >> bit) & 3):
            raise ValueError("incompatible input interpolation")
if leaf[6] & 0x2A0A2A00 != 0x2A0A2A00 or leaf[18] != world[18] or leaf[18] != 15:
    raise ValueError("missing RGB, UV, headlight or output")
text = Path(sys.argv[3]).read_text(encoding="ascii")
for name, expected in (("SAMP", {"0", "2"}), ("SVIEW", {"0", "2"}), ("CONST", {"1", "3"})):
    actual = set(re.findall(r"^DCL " + name + r"\[(\d+)\]", text, re.M))
    if actual != expected:
        raise ValueError("unexpected " + name + " bindings")
print("Static cutout shader interface OK")
