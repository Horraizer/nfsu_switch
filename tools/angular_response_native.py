"""Reproduce the supplied 120-step airborne body in tests/stability_tests.cpp."""
import hashlib
from pathlib import Path
import sys

from unicorn.x86_const import UC_X86_REG_FPCW
from contact256_native import use_packed_math, vector
from physics256_native import Machine, bits
from world_body_trace import Image


def replay(root):
    exe = (root / 'speed.exe').read_bytes()
    record = (root / 'Global/GLOBALB.BUN').read_bytes()[1736752:1736752+3216]
    if hashlib.sha256(exe).hexdigest() != 'c0fad450912952f53809a54690d235aa8b4e25b9f46650693c7cbee1b4c074b7':
        raise ValueError('expected PC 1.4 executable')
    if hashlib.sha256(record).hexdigest() != '212f69ad8e739250f95e04c54fb6613a39a7c76014cb402df966f64b5d9fff9b':
        raise ValueError('expected stock 240SX')
    m = Machine(Image(exe))
    m.allowed = [
        (0x584740,0x584920),(0x584B10,0x584B72),(0x584CD0,0x584DF3),
        (0x565060,0x565300),(0x401CD0,0x401DF5),(0x46AA40,0x46AC08),
        (0x585360,0x585B37),(0x40BD40,0x40BE3C),(0x567370,0x5673DC),
        (0x583EA0,0x583F18),(0x674898,0x67490D),(0x4387E0,0x4387F6),
        (0x4791F0,0x479290),(0x583F20,0x583FE7),(0x584E00,0x584E70),
        (0x476E97,0x476EC9),(0x462F90,0x46325B),
        (0x5ABDAF,0x5ABF00),(0x5AC69C,0x5AC8D8),
        (0x5EBCE3,0x5EBDB7),(0x5ECE7A,0x5ECFAE)]
    body, props, system, vt, setup, physics, actor, cache, output = (
        0x1100000 + 0x1000*k for k in range(9))
    m.uc.mem_write(props, record[0x220:])
    m.uc.mem_write(setup, record[0x110:])
    use_packed_math(m)
    m.run(0x584800, eax=props, ecx=body)
    m.put(physics+0x54, setup)
    m.put(physics+0x20, body)
    m.put(physics+0x50, cache)
    m.put(physics+0x5C, actor)
    m.run(0x476E97, end=0x476EC9, ebp=physics, edx=cache)
    assert m.get(cache) == setup+0x260 and m.get(cache+4) == body
    m.put(system, vt)
    m.put(vt+4, 0x46ABD0)
    m.put(system+0xC, body+4)
    m.put(body+4, system+0xC)

    # The same single pre-aero snapshot as the original #251 scalar replay.
    # No trajectory samples or port forces are injected after this point.
    c, s = .99994534254074097, .01045604795217514
    for off in (0x30, 0xD0):
        for i, axis in enumerate(((c,0,-s), (0,1,0), (s,0,c))):
            vector(m, body+off+i*16, axis)
    vector(m, body+0x20, (0,0,20.499908447265625))
    vector(m, body+0x70, (14.639200210571289,0,9.760000228881836))
    vector(m, body+0x80, (.5941241383552551,-4.49254846572876,14.248064994812012))
    vector(m, body+0xA0, (11.999343872070312,0,8))
    vector(m, body+0xC0, (.9999999403953552,-2,3.000000238418579))
    vector(m, body+0x110, (0,0,-11.956000328063965))
    vector(m, body+0x120, (0,0,0))
    for off in (0x130,0x134,0x138,0x140):
        m.put(body+off, 1)
    m.put(body+0x90, 0)
    m.put(body+0x1E0, 17., 'f')
    m.put(body+0x1E4, 0)
    for i, value in enumerate((1.,1.,0.,0.)):
        m.put(cache+8+4*i, value, 'f')
    m.put(cache+0x30, 1, 'B')

    def prepare():
        m.run(0x462F90, (output,), eax=cache)
        m.run(0x4791F0, edx=physics)
        assert not m.events and m.uc.reg_read(UC_X86_REG_FPCW) == 0x007F

    def values(offset):
        return '{{' + ','.join(x.hex()+'F' for x in vector(m, body+offset)) + '}}'

    prepare()
    for tick in range(1,121):
        m.put(body+0x138, int(tick == 1))
        m.run(0x46AA40, (system,bits(1/120)))
        prepare()
        m.run(0x40BD40, edx=body+0x30, esi=body+0x30)
        if tick in (1,2,30,60,90,120):
            yield '{%d,%s,%s},' % (tick, values(0xC0), values(0x80))


if __name__ == '__main__':
    print('\n'.join(replay(Path(sys.argv[1]))))
