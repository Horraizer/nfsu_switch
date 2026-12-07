"""Original compound NIS root grounding on authored scene records.

Executes authenticated 579A3D..579AE4 on authored records, and the
post-animation 579C64..579DC4 follower on explicitly supplied root poses.
Original camera predicates, matrix products, cache initialization, height
history and stores execute. Only the external surface-query height is
hooked. This is offline instruction execution, not a live retail scene,
original animation/terrain-query implementation or game capture.
"""
import argparse
import hashlib
import json
import struct
import sys
from pathlib import Path
from unicorn.x86_const import UC_X86_REG_EIP
from world_body_trace import Image, jdlz, chunks
from physics256_native import Machine, ACTOR, DRIVER, PHYSICS, BODY, CONFIG, RIDE, STACK, STOP

sys.dont_write_bytecode=True

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--root',type=Path,required=True)
    ap.add_argument('--out',type=Path,required=True)
    a=ap.parse_args()
    out=a.out.resolve()
    relative=out.relative_to(Path.cwd())
    assert relative.as_posix().isascii() and relative.parts[0].startswith('build')
    out.mkdir(parents=True,exist_ok=False)
    raw=(a.root/'speed.exe').read_bytes()
    digest=hashlib.sha256(raw).hexdigest()
    assert digest=='c0fad450912952f53809a54690d235aa8b4e25b9f46650693c7cbee1b4c074b7'
    image=Image(raw)
    rows=[]
    for track,scene in ((1306,2333),(1005,2301)):
        stored=(a.root/('Tracks/TRACKB%d.LZC'%track)).read_bytes()
        data=jdlz(stored)
        actors=[]
        for kind,first,end in chunks(data):
            if kind!=0x3b300:continue
            for p in range((first+23)&~15,end-159,160):
                actor_type,identity=struct.unpack_from('<II',data,p)
                group=struct.unpack_from('<I',data,p+12)[0]
                if group!=scene or actor_type not in (0x4186bfa8,0x59eeb6b1):continue
                compound,skeleton=struct.unpack_from('<II',data,p+140)
                assert compound and skeleton
                actors.append((actor_type,identity,struct.unpack_from('<16f',data,p+16)))
        assert {r[0] for r in actors}=={0x4186bfa8,0x59eeb6b1}
        for actor_type in (0x59eeb6b1,0x4186bfa8):
            _,identity,local=next(r for r in actors if r[0]==actor_type)
            for ground in (-4.,3.,8.):
                m=Machine(image)
                m.allowed=[(0x579a3d,0x579ae4),(0x40b930,0x40ba80),
                           (0x40bbc0,0x40bc0a),(0x4406d0,0x440800),
                           (0x564b10,0x564bd0),(0x5ac69c,0x5acced)]
                m.put(0x6d4acc,0x5ac6a2)
                heading=9137
                anchor=[12.5,-4.25,3.]
                for k,v in enumerate(anchor):m.put(RIDE+4*k,v,'f')
                m.run(0x40b930,esi=heading,edx=0x779860)
                m.run(0x40bbc0,eax=0x7798a0,edx=RIDE)
                for k,v in enumerate(local):m.put(STACK+0x20+4*k,v,'f')
                scalar=RIDE+0x100
                trampoline=STOP+0x400
                m.uc.mem_write(trampoline,b'\xd9\x05'+struct.pack('<I',scalar)+b'\xc2\x14\x00')
                m.allowed.append((trampoline,trampoline+9))
                taps=[]
                def query(x):
                    pointer=x.get(x.reg('esp')+8)
                    taps.append([x.get(pointer+4*k,'f') for k in range(3)])
                    x.put(scalar,ground,'f')
                    x.uc.reg_write(UC_X86_REG_EIP,trampoline)
                m.hook(0x440a40,'explicit_surface_height',callback=query)
                m.run(0x579a3d,end=0x579ae4,esi=ACTOR,edi=0)
                matrix=[m.get(STACK+0x20+4*k,'f') for k in range(16)]
                assert len(taps)==1 and matrix[12:14]==taps[0][:2]
                assert matrix[14]==ground and m.get(ACTOR+0x6c,'f')==ground
                assert m.get(ACTOR+0x72,'B')==1
                rows.append(dict(track=track,scene=scene,type='%08X'%actor_type,
                    identity='%08X'%identity,track_sha256=hashlib.sha256(stored).hexdigest(),
                    local=list(local),heading=heading,anchor=anchor,
                    query=taps[0],supplied_height=ground,world=matrix,hooks=m.events))
    followers=[]
    for vtable,pov,rear in ((0x6c7c08,0,0.),(0x6c7fc8,0,0.),
                            (0x6c7fc8,2,0.),(0x6c7fc8,2,1.)):
        m=Machine(image)
        m.allowed=[(0x579c64,0x579dc4),(0x40b930,0x40ba80),
                   (0x40bbc0,0x40bc0a),(0x4406d0,0x440800),
                   (0x564b10,0x564bd0),(0x401cd0,0x401d60),
                   (0x5abdaf,0x5abe40),(0x5ac69c,0x5acced),
                   (0x577fd0,0x577fd3),(0x489600,0x489641)]
        m.put(0x6d4acc,0x5ac6a2);m.put(0x6d4ac4,0x5abdb5)
        m.put(ACTOR+0x10,DRIVER);m.put(ACTOR+0x14,PHYSICS)
        m.put(PHYSICS+0x1c,BODY);m.put(PHYSICS+0x34,1)
        m.put(ACTOR+0x71,1,'B');m.put(ACTOR+0x72,1,'B')
        m.put(ACTOR+0x6c,3.,'f')
        identity=[1.,0,0,0,0,1.,0,0,0,0,1.,0,0,0,0,1.]
        base=identity.copy();base[12:15]=[12.5,-4.25,3.]
        for k,v in enumerate(base):m.put(ACTOR+0x20+4*k,v,'f')
        for k,v in enumerate(identity):m.put(0x779860+4*k,v,'f')
        m.put(0x7361c4,1);m.put(0x7361bc,CONFIG);m.put(CONFIG+0x27c,RIDE)
        m.put(RIDE,vtable);m.put(RIDE+0x20,CONFIG);m.put(RIDE+0x30,pov)
        m.put(RIDE+0x38,rear,'f')
        scalar=RIDE+0x100;trampoline=STOP+0x400
        m.uc.mem_write(trampoline,b'\xd9\x05'+struct.pack('<I',scalar)+b'\xc2\x14\x00')
        m.allowed.append((trampoline,trampoline+9))
        taps=[]
        def query(x):
            pointer=x.get(x.reg('esp')+8)
            taps.append([x.get(pointer+4*k,'f') for k in range(3)])
            x.uc.reg_write(UC_X86_REG_EIP,trampoline)
        m.hook(0x440a40,'explicit_surface_height',callback=query)
        expected=3.
        for step,ground in enumerate((5.,7.,4.)):
            root=identity.copy();root[12:15]=[step*.5,.125,.98]
            for k,v in enumerate(root):m.put(BODY+0x40+4*k,v,'f')
            m.put(scalar,ground,'f')
            m.run(0x579c64,end=0x579dc4,esi=ACTOR,edi=0)
            world=[m.get(DRIVER+0x50+4*k,'f') for k in range(16)]
            expected=(expected+ground)*.5
            shifted=vtable==0x6c7fc8 and pov==2 and rear==0
            assert world[12]==base[12] and world[13]==base[13]+(.75 if shifted else 0)
            assert world[14]==expected and m.get(ACTOR+0x6c,'f')==expected
            assert len(taps)==step+1
            followers.append(dict(vtable='%08X'%vtable,pov=pov,rear=rear,step=step,
                root=root,query=taps[-1],supplied_height=ground,world=world,hooks=m.events.copy()))
    (out/'oracle.json').write_text(json.dumps(dict(executable_sha256=digest,
        boundary=__doc__,cases=rows,followers=followers),indent=2)+'\n',encoding='ascii')
    print('PASS original compound NIS root grounding: %d authored actor cases; surface height only'%len(rows))
    print('PASS original animated starter root: %d camera/half-height updates; supplied poses/surface only'%len(followers))

if __name__=='__main__':main()
