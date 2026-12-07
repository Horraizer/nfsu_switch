"""Generate prop filter vectors by executing original PC595B70 without hooks."""
from pathlib import Path
import argparse
import hashlib
import json
import struct
import sys

sys.dont_write_bytecode=True
from world_body_trace import Image
from physics256_native import Machine

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--retail',type=Path,required=True)
parser.add_argument('--output',type=Path,required=True)
parser.add_argument('--fixture',type=Path,required=True)
args=parser.parse_args()
raw=(args.retail/'speed.exe').read_bytes()
digest=hashlib.sha256(raw).hexdigest()
assert digest=='c0fad450912952f53809a54690d235aa8b4e25b9f46650693c7cbee1b4c074b7'
image=Image(raw);machine=Machine(image)
machine.allowed=[(0x595b70,0x595bf0),(0x567c70,0x567ca0)]
placement=0x1100000


def hash_name(name):
    value=0xffffffff
    for byte in name.encode('ascii'):value=(value*33+byte)&0xffffffff
    return value


def bits(value):return struct.unpack('<I',struct.pack('<f',value))[0]


def real(value):return struct.unpack('<f',struct.pack('<I',value))[0]


models={name:hash_name(name) for name in ('XO_PYLONA_1B_00','XO_CONSTRUCSIGNA_1B_00','OTHER')}
assert struct.unpack('<f',image.read(0x6ccbb0,4))[0]==660
assert struct.unpack('<f',image.read(0x6ccb4c,4))[0]==20
points=[(bits(x),bits(y)) for x,y in ((660,0),(640,0),(680,0),(660,-20),(660,20),(640,-20),(680,20))]
points += [(bits(640)-1,bits(0)),(bits(680)+1,bits(0)),(bits(660),bits(-20)+1),(bits(660),bits(20)+1),
           (bits(660),0x7fc00000),(0x7fc00000,bits(0)),(0x7f800000,bits(0)),(bits(660),0xff800000)]
points += [(bits(x),bits(y)) for x,y in ((664.42517,1.75403),(660.16473,1.52937),(654.77649,1.08958),(649.53192,.31179))]
rows=[]
for track in (1200,1201,1202):
    for direction in (0,1,2):
        for model in models.values():
            for xb,yb in points:
                machine.put(0x78a2f0,track);machine.put(0x78a2fc,direction)
                machine.put(placement+8,model);machine.put(placement+0x60,xb);machine.put(placement+0x64,yb)
                machine.run(0x595b70,edi=placement)
                value=machine.reg('eax')&255;assert value in (0,1)
                rows.append([track,direction,model,xb,yb,value])
assert not machine.events
fixture='// Original PC1.4 USA595B70, FPCW007F; no semantic hooks.\n'
fixture+='static constexpr std::uint32_t prop_filter_native[][6]={\n'
fixture+=',\n'.join('    {'+','.join(str(v)+'U' for v in row)+'}' for row in rows)+'\n};\n'
assert fixture.isascii();args.fixture.write_text(fixture,'ascii')
args.output.write_text(json.dumps(dict(executable_sha256=digest,function='00595B70',hooks=[],models=models,
    rows=rows,scope='Original function execution with supplied track,direction,model and placement position; not a new live race.'),indent=2)+'\n','ascii')
assert hashlib.sha256((args.retail/'speed.exe').read_bytes()).hexdigest()==digest
print('PASS original PC595B70',len(rows),'cases, no hooks; exclusions',sum(r[-1] for r in rows))
