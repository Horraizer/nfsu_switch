"""Execute the original map direction helper and real type17 rear-view getter.

Synthetic camera records, original instructions and scalar dispatch; no game,
graphics, network or executable process is launched. Retail remains read-only.
"""
import argparse
import json
from pathlib import Path
import struct

from hud254_trace import PE, EXE_SHA, sha
from hud254_native import Machine


def direction(image, xy, rear, view):
    from unicorn.x86_const import UC_X86_REG_ECX, UC_X86_REG_EDI
    m = Machine(image)
    obj, state, mover, transform, out = (0x1001000, 0x1002000, 0x1003000,
                                         0x1004000, 0x1005000)
    m.write(0x6D4AC4, 0x5ABDB5)
    m.write(0x6D4ACC, 0x5AC6A2)
    m.write(obj+0xA0, state)
    m.write(state+0x18, view)
    # The actual selected view's camera list; poison the other list.
    for index in (0, 1):
        at = 0x740460+index*96+0x44
        m.write(at, at)
    m.write(0x740460+view*96+0x44, mover+4)
    m.write(mover, 0x6C7E58)
    m.write(mover+0xC, 17)
    m.write(mover+0x1C, transform)
    vector = [-xy[0], -xy[1], -.125] if rear else [*xy, -.125]
    m.uc.mem_write(transform+0x50, struct.pack('<3f', *vector))
    # Nonzero prior filter prevents the constructor's one-time initialization.
    m.uc.mem_write(obj, struct.pack('<2f', .3, .4))
    m.run(0x483370, (int(rear),), {UC_X86_REG_ECX: mover})
    m.run(0x5910F0, (obj,), {UC_X86_REG_EDI: out})
    return list(struct.unpack('<3f', m.uc.mem_read(out, 12)))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--root', required=True, type=Path)
    p.add_argument('--out', type=Path)
    args = p.parse_args()
    source = args.root/'speed.exe'
    before = source.read_bytes()
    if sha(before) != EXE_SHA:
        raise ValueError('wrong original PC 1.4 USA speed.exe')
    image = PE(before)
    # Assert the real getter and setter, rather than stubbing their answers.
    assert struct.unpack('<I', image.read(0x6C7E58+0x30, 4))[0] == 0x483390
    assert image.read(0x483370, 10).hex() == '8a442404884145c20400'
    assert image.read(0x483390, 13).hex() == '8a4145f6d81bc02500800000c3'
    rows = []
    for view in (0, 1):
        for xy in ((1., 0.), (0., 1.), (-1., 0.), (0., -1.), (.6, .8), (-.8, .6)):
            front, rear = (direction(image, xy, back, view) for back in (False, True))
            assert front == rear, (view, xy, front, rear)
            assert max(abs(front[k]-xy[k]) for k in (0, 1)) < .000005
            rows.append(dict(view=view, body_xy=xy, front=front, rear=rear))
    assert source.read_bytes() == before, 'retail input changed'
    report = dict(exe_sha256=sha(before), helper='005910F0',
                  setter='00483370', getter='00483390', vtable='006C7E58',
                  result='PASS', rows=rows,
                  boundary='Synthetic views/positions; real native helper, getter, setter and scalar math. No gameplay/GPU claim.')
    if args.out:
        if args.out.exists():
            raise ValueError('fresh report required')
        args.out.write_text(json.dumps(report, indent=2)+'\n', encoding='ascii')
    print('PASS: original rear direction equals forward direction, both view lists, %d pairs' % len(rows))


if __name__ == '__main__':
    main()
