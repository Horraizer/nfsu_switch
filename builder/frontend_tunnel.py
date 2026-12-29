"""Convert only the embedded frontend tunnel, preserving FrontB offsets."""

import hashlib
import struct

if __package__:
    from . import banks
else:
    import banks


# Identify the exact source geometry bytes. Menu scripts and artwork are
# independently verified by the runtime when it selects the frontend bank.
_ROOTS = {
    "264b166e5d6d7324b11e30bf3a0d659636395003dcc48a18dcc3b68d7fcad225": "ps",
    "ffc0101babc491bddd853c6ea9127c46cba38f2774a56d01d12f582b09c6d0f3": "gc",
    "747b0660309d0ec81f38f87ed14e9ae0a558ae591e633b3a60f1b94a8abdae7f": "xb",
}


def convert(front: bytes) -> bytes:
    """Build FrontEnd/Tunnel.bin from stored or decoded FrontEnd/FrontB.lzc."""
    if not isinstance(front, bytes) or not 8 <= len(front) <= 8 << 20:
        raise ValueError("Invalid console FrontB extent")
    image = banks._image(front)
    if len(image) < 8:
        raise ValueError("Truncated FrontB geometry")
    tag, size = struct.unpack_from("<II", image)
    if tag != 0x80134000 or size + 8 > min(len(image), 512 << 10):
        raise ValueError("Invalid frontend tunnel root")
    root = image[:size + 8]
    edition = _ROOTS.get(hashlib.sha256(root).hexdigest())
    if edition == "ps":
        if __package__:
            from . import pworld
        else:
            import pworld
        return pworld.convert_root(root)
    if edition == "gc":
        if __package__:
            from . import gworld
        else:
            import gworld
        return gworld.convert_root(root)
    if edition == "xb":
        if __package__:
            from . import xmesh
        else:
            import xmesh
        return xmesh.convert_root(root)
    raise ValueError("Unsupported frontend tunnel geometry")
