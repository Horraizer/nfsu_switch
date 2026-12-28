"""Build a local, optional M3 GTR mesh and audio pack from the supplied MW PC data.

Run with Python 3.10+, Pillow, numpy and Unicorn. All game inputs are read
only. The PC decompressor for this specific executable runs in isolated x86
memory, with no system calls, file handles or access to the host process.
"""
from pathlib import Path
import argparse
import hashlib
import io
import struct

import numpy as np
from PIL import Image
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_PROT_READ, UC_PROT_EXEC, UC_PROT_WRITE
from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_ESP, UC_X86_REG_EIP

from world_body_trace import jdlz

CAR = 'BMWM3GTRE46'
EXE = 'b248271bf8eac8c9b283b8c95e3add672b713bf529b05f1780e58268493b9d06'


def require(test, reason):
    if not test:
        raise ValueError(reason)


def hkey(text):
    value = 0xffffffff
    for byte in text.encode('ascii'):
        value = (value * 33 + byte) & 0xffffffff
    return value


def align(offset, size):
    return offset + (-offset % size)


def u32(data, at):
    return struct.unpack_from('<I', data, at)[0]


def parts(data, start, end):
    while start < end:
        tag, size = struct.unpack_from('<II', data, start)
        start += 8
        require(size <= end - start, 'invalid chunk length')
        yield tag, start, size
        start += size


def leaves(data, start, end):
    for tag, pos, n in parts(data, start, end):
        if tag & 0x80000000:
            yield from leaves(data, pos, pos+n)
        elif tag:
            yield tag, pos, n


def decompress(exe, data):
    if data[:4] == b'JDLZ':
        return jdlz(data)
    require(data[:8] == b'HUFF\x01\x10\0\0', 'unsupported texture compression')
    size = u32(data, 8)
    require(0 < size < 6000000 and u32(data, 12)+16 == len(data), 'invalid HUFF size')
    # 650350 -> 64DCA0. Map only decoder text, constants, data and zeroed BSS.
    vm = Uc(UC_ARCH_X86, UC_MODE_32)
    src, dst, sp, ret = 0x2000000, 0x3000000, 0x11ff000, 0x4000000
    vm.mem_map(0x64d000, 0x4000, UC_PROT_READ | UC_PROT_EXEC)
    vm.mem_write(0x64d000, exe[0x24d000:0x251000])
    for addr, n in [(0x890000, 0x140000), (src, len(data)+64), (dst, size), (0x1000000, 0x200000)]:
        vm.mem_map(addr, align(n,4096), UC_PROT_READ | UC_PROT_WRITE)
    vm.mem_write(0x890000, exe[0x490000:5152768+147456])
    vm.mem_write(src, data)
    vm.mem_write(sp, struct.pack('<II', ret, dst))
    vm.reg_write(UC_X86_REG_ESP, sp)
    vm.reg_write(UC_X86_REG_EAX, src+16)
    vm.emu_start(0x64dca0, ret, timeout=6000000)
    require(vm.reg_read(UC_X86_REG_EIP) == ret, 'incomplete HUFF decode')
    return bytes(vm.mem_read(dst,size))


def texture(exe, data, name):
    key = hkey(CAR+'_'+name)
    start, size = next((p,n) for t,p,n in leaves(data,0,len(data)) if t == 0x33310003)
    at, n = next((p,n) for h,p,n,*_ in struct.iter_unpack('<6I',data[start:start+size]) if h == key)
    raw = decompress(exe, data[at:at+n])
    require(u32(raw,len(raw)-120) == key, 'texture ID mismatch')
    width, height = struct.unpack_from('<HH',raw,len(raw)-88)
    fmt = raw[-12:-8]
    require(0 < width <= 1024 and 0 < height <= 1024, 'texture dimensions')
    if fmt == b'\x15\0\0\0':
        require(len(raw) == width*height*4+156, 'texture size')
        return Image.frombytes('RGBA',(width,height),raw[:-156],'raw','BGRA')
    if fmt == b')\0\0\0':
        require(len(raw) == width*height+1180, 'palette size')
        colors = np.frombuffer(raw[-1180:-156],np.uint8).reshape(256,4)[:,[2,1,0,3]]
        return Image.fromarray(colors[np.frombuffer(raw[:width*height],np.uint8).reshape(height,width)])
    require(fmt in (b'DXT1',b'DXT3',b'DXT5'), 'unsupported block texture')
    codec = {b'DXT1':1,b'DXT3':2,b'DXT5':3}[fmt]
    return Image.frombytes('RGBA',(width,height),raw[:-156],'bcn',(codec,fmt.decode('ascii')))


def bottom_texture(globals_bun):
    # GLOBALB stores CARBOTTOM indexed, with separate palette and texel
    # offsets relative to the aligned texture data. Only the top mip is used.
    chunks = list(leaves(globals_bun, 0, len(globals_bun)))
    header = next((p,n) for t,p,n in chunks if t == 0x33310004)
    data = next((p,n) for t,p,n in chunks if t == 0x33320002)
    first, size = header
    require(size % 124 == 0, 'unexpected global texture table')
    p = next(i for i in range(first,first+size,124) if u32(globals_bun,i+36)==hkey('CARBOTTOM'))
    offset, palette, length, count, _, w, h = struct.unpack_from('<5IHH',globals_bun,p+48)
    base = align(data[0],128)
    require((w,h,count)==(256,128,1024) and length>=w*h and
            base+max(offset+length,palette+count)<=sum(data), 'bad CARBOTTOM layout')
    colors = np.frombuffer(globals_bun,np.uint8,count,base+palette).reshape(256,4)[:,[2,1,0,3]]
    indices = np.frombuffer(globals_bun,np.uint8,w*h,base+offset).reshape(h,w)
    return Image.fromarray(colors[indices])


def materials(exe, folder):
    pack = (folder/'TEXTURES.BIN').read_bytes()
    vinyl = (folder/'VINYLS.BIN').read_bytes()
    art = texture(exe, vinyl, 'PSRTEST')
    mask = texture(exe, vinyl, 'PSRTEST_MASK').getchannel('R')
    # The vinyl alpha is not coverage. A separate mask covers the silver paint.
    body = Image.composite(art,Image.new('RGBA',art.size,(186,192,198,255)),mask)
    body.putalpha(255)
    def color(r,g,b,a=255):
        return Image.new('RGBA',(4,4),(r,g,b,a))
    result = [body, texture(exe,pack,'MISC'),texture(exe,pack,'INTERIOR'),
              texture(exe,pack,'TIRE'),texture(exe,pack,'BADGING'),
              texture(exe,pack,'KIT00_HEADLIGHT_ON'),texture(exe,pack,'KIT00_BRAKELIGHT_OFF'),
              color(170,177,187),color(24,27,30),color(44,68,86,118),
              color(142,167,193,45),color(86,89,94)]
    return result


def kind(name, tex, key):
    if name.endswith('_GLASS_A'):
        return 10
    if 'HEADLIGHT_A' in name:
        return 5
    if 'BRAKELIGHT_A' in name:
        return 6
    if key in (0x471a1dca,0x3ed70c43):
        return 9
    if key == 0x22719fa9:
        return 7
    if tex==hkey('CARBOTTOM'):
        return 13  # 12 is reserved for the local registration plate
    return {0xde3ad3c6:0,0xe7b0e36c:1,0x2590276c:2,0xe7b4b9f4:3,0x23ef5d6c:4,
            0x7811c149:11,0x4c95c6f8:12,0xcc772afb:8,0x721aff7c:7}.get(tex,8)


def models(data, car=CAR):
    for tag, start, size in parts(data,8,8+u32(data,4)):
        if tag != 0x80134010:
            continue
        m = {t:(p,p+n) for t,p,n in leaves(data,start,start+size)}
        def section(tag, alignment=1):
            a,b = m[tag]
            return data[align(a,alignment):b]
        name = section(0x134011,16)[160:].split(b'\0',1)[0].decode('ascii')
        if not name.endswith('_A') or any(x in name for x in ('DAMAGE','DECAL','DRIVER')):
            continue
        require(name.startswith(car+'_'), 'unexpected car')
        desc = section(0x134900,16)
        require(len(desc)==48, 'unexpected PC mesh version')
        mats = section(0x134b02,16)
        vertices = section(0x134b01,128)
        indices = section(0x134b03,16)
        tex, keys = section(0x134012),section(0x134013)
        count = u32(desc,16)
        require(count*104 == len(mats), 'material stride')
        groups = []
        nv, ni = 0, 0
        for j in range(count):
            mat = mats[104*j:104*j+104]
            texture_id = u32(tex,mat[24]*8)
            material_id = u32(keys,mat[29]*8)
            n, faces, first = struct.unpack_from('<III',mat,60)
            require(first == ni and u32(mat,92) == 3*faces, 'index range')
            nv += n
            ni += 3*faces
            groups.append((kind(name,texture_id,material_id),material_id,u32(mat,56),first,3*faces))
        require(nv*36==len(vertices) and ni==u32(desc,44) and align(ni*2,4)==len(indices), 'mesh size')
        require(max(v for v, in struct.iter_unpack('<H',indices[:ni*2])) < nv,'vertex index')
        yield name,vertices,indices[:ni*2],groups


def attachment_points(data):
    # The GTR carries side pipes. Keep the MW transforms even when the
    # Underground chassis underneath has a single, rear-facing pipe.
    names = (0x9db90133,0xd09091c6,0x31a66786,0xbf700a79,0xbcf8a18b,0xbd7cf15e)
    found = {}
    for tag,start,size in parts(data,8,8+u32(data,4)):
        if tag != 0x80134010:
            continue
        m = {t:(p,p+n) for t,p,n in leaves(data,start,start+size)}
        a,b = m[0x134011]
        name = data[align(a,16)+160:b].split(b'\0',1)[0].decode('ascii')
        if name not in (CAR+'_BASE_A', CAR+'_KIT00_BODY_A'):
            continue
        a,b = m[0x13401a]
        for offset in range(align(a,16),b,80):
            found[u32(data,offset)] = data[offset+16:offset+80]
    for name in names:
        yield struct.pack('<I',name) + found[name]


def build(root):
    exe = (root/'speed.exe').read_bytes()
    require(hashlib.sha256(exe).hexdigest()==EXE, 'expected the verified PC HD executable')
    presets = (root/'GLOBAL/GLOBALB.BUN').read_bytes()
    start = presets.index(b'M3GTRCAREERSTART\0')
    require(presets[start-32:start-20]==CAR.encode()+b'\0' and
            u32(presets,start+364)==hkey('PSRTEST'), 'different career preset')
    folder = root/'CARS'/CAR
    textures = materials(exe,folder)
    textures.extend([bottom_texture(presets),
                     texture(exe,(folder/'TEXTURES.BIN').read_bytes(),'KIT00_BRAKELIGHT_ON')])
    geometry = (folder/'GEOMETRY.BIN').read_bytes()
    # BASE_A repeats the same 358 triangles as the six individual panes.
    meshes = [m for m in models(geometry) if m[0]!=CAR+'_BASE_A']
    require(len(meshes)==17, 'incomplete fixed body')
    out = io.BytesIO()
    out.write(struct.pack('<8sII',b'M3GTR03\0',len(textures),len(meshes)))
    for image in textures:
        out.write(struct.pack('<II',*image.size))
        out.write(image.tobytes())
    for name,vertices,indices,groups in meshes:
        out.write(struct.pack('<64sIII',name.encode(),len(vertices)//36,len(indices)//6,len(groups)))
        out.write(vertices)
        out.write(indices)
        for group in groups:
            out.write(struct.pack('<5I',*group))
    for anchor in attachment_points(geometry):
        out.write(anchor)
    return out.getvalue()


def build_audio(root):
    out = io.BytesIO()
    # MW VLT pvehicle/bmwm3gtre46 selects engineaudio/tvr_cerb.
    # Preserve the four instrument sources and shift bank byte for byte.
    for name in ('CAR_66_ENG_MB_EE.abk','GIN_TVR_Cerbera.gin',
                 'GIN_TVR_Cerbera_DCL.gin','CAR_WHINE_00.abk','SWTN_CAR_66_MB.abk'):
        out.write((root/'SOUND'/'ENGINE'/name).read_bytes())
    return out.getvalue()


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('root',type=Path)
    cli.add_argument('output',type=Path)
    cli.add_argument('--audio',action='store_true',
                     help='write only the optional M3GTR.audio.bin instead of the model')
    args = cli.parse_args()
    dest = args.output.resolve()
    require(not dest.is_relative_to(args.root.resolve()),'keep the installation read only')
    if args.audio:
        payload = build_audio(args.root)
        expected = 'e5f297a36bb368ddac11fb2a3f3933459e595c64f09aec0dae5e6c659cde861c'
    else:
        payload = build(args.root)
        expected = 'e593c05422112341213a4ec95d11453270261516c53a1bdae38400b5a813b79c'
    require(hashlib.sha256(payload).hexdigest() == expected,
            'unexpected M3 assets or decoder version; no pack written')
    with dest.open('xb') as output:
        output.write(payload)
    print('M3GTR',len(payload),hashlib.sha256(payload).hexdigest())
