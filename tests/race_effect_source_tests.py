"""Tie executable race equations to all production uploads and shader states."""
import argparse
import re
from struct import pack, unpack
from pathlib import Path


def block(source, token):
    start = source.index(token)
    brace = source.index('{', start)
    depth = 1
    end = brace + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


def check_spray(seed, resolve):
    # Bilinear sampling spans four half-resolution texels. Recreate the
    # shader's mask and nearest-depth choice around a foreground silhouette.
    assert 'if(textureLod(edgeMask,uv,0.).r>0.0)' in resolve
    assert 'texelFetch(fullDepth,loc*2+1,0).r' in resolve
    assert 'wet=texelFetch(wetImage,best,0);' in resolve
    assert 'float d=texelFetch(depth,p+ivec2(1,1),0).r;' in seed
    assert 'ivec2 last=textureSize(depth,0)-1;' in seed
    assert 'vec4 z=vec4(d,' in seed
    offsets = [(1, 1)] + [(int(x), int(y)) for x, y in re.findall(
        r'texelFetch\(depth,min\(p\+ivec2\((\d+),(\d+)\),last\),0\).r', seed)]
    assert 'float lo=min(min(z.x,z.y),min(z.z,z.w));' in seed
    assert 'float hi=max(max(z.x,z.y),max(z.z,z.w));' in seed
    assert 'edge=float(max(jump,hi-lo)>max(1.e-6,(1.-hi)*.035));' in seed
    guard = 'if(hi-lo>max(1.e-6,(1.-hi)*.035))'
    guarded = guard + 'wet=texelFetch(wetImage,best,0);' in ''.join(resolve.split())
    for width, height in ((1280, 720), (1920, 1080)):
        for axis in (0, 1):
            for edge in (0, 2, 3, 4, (width, height)[axis]-2):
                slope = 0.

                def depth(x, y):
                    p = (x, y)[axis]
                    return .2 + slope * (p//2) if p < edge else .8

                def sample(i, j):
                    x = 2 * max(0, min(i, width//2-1))
                    y = 2 * max(0, min(j, height//2-1))
                    z = [depth(min(x+dx, width-1), min(y+dy, height-1))
                         for dx, dy in offsets]
                    jump = max(abs(z[0]-depth(x+dx, y+dy)) for dx, dy in ((0, 0), (0, 1), (1, 0)))
                    return z[0], max(jump, max(z)-min(z)) > max(1.e-6, (1.-max(z))*.035)

                for pixel in (edge-1, edge):
                    if pixel < 0:
                        continue
                    x, y = (pixel, height-1) if axis == 0 else (width-1, pixel)
                    taps = [sample((x-1)//2+i, (y-1)//2+j) for i in range(2) for j in range(2)]
                    marked = any(mask for _, mask in taps)
                    assert marked == bool(edge), (width, axis, edge, pixel)
                    best = min((d for d, _ in taps), key=lambda d: abs(d-depth(x, y)))
                    assert (best >= .5) == (depth(x, y) >= .5)
                if edge != 4:
                    continue
                # At pixel 2 the filtered mask sees the depth step at 4.
                # Only half-size taps 0 and 1 contribute to the actual color.
                for slope, expected in ((0., .75), (.01, .75), (.04, 1.)):
                    taps = []
                    for i in range(2):
                        for j in range(2):
                            d, marked = sample(i, j)
                            w = (.75 if i else .25) * (.75 if j else .25)
                            taps.append((d, marked, w, (i, j)[axis]))
                    assert any(t[1] for t in taps)
                    lo, hi = min(t[0] for t in taps), max(t[0] for t in taps)
                    value = sum(t[2]*t[3] for t in taps)
                    if not guarded or hi-lo > max(1.e-6, (1.-hi)*.035):
                        best = min(taps, key=lambda t: (abs(t[0]-depth(2, 2)), -t[2]))
                        value = best[3]
                    assert value == expected, (width, axis, slope, value, expected)
    assert guarded and 'vec4 wet=textureLod(wetImage,uv,0.);' in resolve
    assert 'float lo=1.,hi=0.;' in resolve
    loop = block(resolve, 'for(int y=0;y<2;y++)')
    assert 'float tap=texelFetch(fullDepth,loc*2+1,0).r;' in loop
    assert 'lo=min(lo,tap);hi=max(hi,tap);' in loop
    assert 'float err=abs(z-tap);' in loop
    assert set(offsets) == {(1, 1), (3, 1), (1, 3), (3, 3)}


def check_sky(sky):
    # Model the actual rounded binary32 factor, multiply and add. Check
    # every byte combination against the integer formula, including alpha.
    def f32(x):
        return unpack('f', pack('f', x))[0]

    main = block(sky, 'void main(')
    assert 'layout (early_fragment_tests) in;' in sky
    assert 'floor(texture(baseTexture, uv) * 255.0 + 0.5)' in main
    assert 'clamp(floor(inColor * 255.0 + 0.5), 0.0, 255.0)' in main
    assert main.index('if (texel.a < float(frame.options.w)) discard;') < main.index(
        'min(vec4(255.0), floor(texel * vertex * (2.0 / 255.0) + 0.5))')
    scale = f32(2.0 / 255.0)
    for texel in range(256):
        for vertex in range(256):
            product = texel * vertex
            rounded = int(f32(f32(product * scale) + 0.5))
            assert min(255, rounded) == min(255, (2 * product + 127) // 255)


def check_selection(header):
    refresh = block(block(header, 'struct DekoTrackSelection'), 'bool refresh(')
    assert refresh.index('bool changed=draws.size()!=count || cutoff!=alpha_cutoff;') < refresh.index(
        'cutoff=alpha_cutoff;') < refresh.index('return changed;')


def check(shaders, renderer):
    branches = []
    for index, shader in enumerate(shaders):
        world_branch = block(shader, 'if (material.fallback.w == 6.0)')
        world = world_branch if index == 0 else block(shader, 'void shadeWorldDiffuse(')
        assert world.count('ordinary_world_channel(sampled.') == 3
        for lane, stored in [('r','b'),('g','g'),('b','r')]:
            assert f'ordinary_world_channel(sampled.{lane}, inColor.{stored})' in world
        texel_alpha = 'texel.a' if index == 0 else 'texel_alpha'
        assert f'float(race_effect_alpha({texel_alpha}, material.alpha.x)) / 255.0' in world
        assert 'return;' in world_branch
        assert 'return texel * vertex * 2.0;' in block(shader, 'float ordinary_world_channel(')
        assert shader.index(world_branch) < shader.index('vec3 normal = cross')
        if index == 0:
            assert shader.index('if (texel.a < frame.options.w)') < shader.index(world_branch)
        else:
            assert 'shadeWorldDiffuse(sampled,texel.a);' in world_branch
            specialized = block(shader, 'void raceWorldMain(')
            assert 'shadeWorldDiffuse(sampled,uint(sampled.a*255.0+0.5));' in specialized
            assert 'shadeWorldReflect();' in specialized
        branch = block(shader, 'if (race_fast)')
        branches.append(branch)
        assert branch.count('race_effect_channel(') == 3
        assert 'race_effect_alpha(texel.a, material.alpha.x)' in branch
        assert 'material.environment_color.rgb : inColor.rgb * 255.0' in branch
        assert 'frame.options.y != 0u || material.environment_range.w > 0.5' in branch
        assert 'bool race_fast = material.fallback.w == 4.0 || material.fallback.w == 5.0;' in shader
        early = block(shader, 'if (race_fast && (material.fallback.w == 4.0 || (frame.options.z & 1u) == 0u))')
        assert 'uint shade = 256u;' in early and 'return;' in early
        assert early.count('race_effect_channel(') == 3
        assert early[early.index('        bool modulate ='):] == branch[branch.index('        bool modulate ='):]
        assert shader.count('dFdx(inWorld)') == 1 and shader.count('dFdy(inWorld)') == 1
        for operation in ('vec3 normal = cross(dFdx(inWorld), dFdy(inWorld));',
                          'bool has_normal = dot(normal, normal) > 0.0;',
                          'normal = normalize(normal);',
                          'if (dot(normal, to_eye) < 0.0)', 'normal = -normal;'):
            assert operation in shader
        shade = block(shader, 'if ((frame.options.z & 1u)')
        assert '(material.fallback.w < 1.5 || material.fallback.w == 5.0) && material.environment_range.w < 0.5)' in shade
        assert 'float k = 0.35 + 0.65 * max(0.0, dot(normal, frame.light.xyz));' in shade
        assert 'shade = uint(floor(clamp(k, 0.0, 1.0) * 256.0 + 0.5));' in shade
        assert shader.index(early) < shader.index('vec3 normal = cross') < shader.index(shade) < shader.index(branch) < shader.index('float vdotn = 0.01;')
        assert shader.index('if (frame.options.x != 0u)') < shader.index('uvec4 texel =') < shader.index(branch)
        assert shader.index('material.environment_min.w>0.5') < shader.index(branch)
        if index == 0:
            assert shader.index('if (texel.a < frame.options.w)') < shader.index(branch)
            assert shader.index('if (material.alpha.w == 4.0)') < shader.index(branch)
    assert branches[0] == branches[1]
    upload = block(renderer, 'bool write_uniforms(')
    assert 'source.frontend_light_enabled ? draw.material :' in upload
    assert 'race_effect_gpu_material(draw,draw.material)' in upload
    assert 'else if(!source.frontend_light_enabled)' in upload
    assert 'race_effect_gpu_material(view.definition,view.material)' in upload
    assert 'const auto index = i - first_dynamic;' in upload
    assert 'data + (2+2*index)*256' in upload
    static = block(renderer, 'bool prepare_static_commands(')
    assert 'source.frontend_light_enabled ? draw.material :' in static
    assert 'race_effect_gpu_material(draw,draw.material)' in static
    assert 'commands->frame' not in static
    visible = block(renderer, 'bool prepare_visible_commands(')
    assert 'race_effect_no_output' not in visible
    assert 'auto& selection = static_selection[slot];' in visible
    assert 'selection.refresh(count,commands->frame.options[3],movable_slots,movable_uploaded,' in visible
    assert visible.index('selection.refresh(') < visible.index('commands->static_track_instance(instance)') < visible.index('if(!changed)return true;') < visible.index('recorder.clear();')
    assert visible.index('auto& selection = static_selection[slot];') < visible.index(
        'const bool changed=selection.refresh(count,commands->frame.options[3],') < visible.index(
        'if(!changed)return true;') < visible.index('recorder.clear();')
    assert 'static_uniforms.getGpuAddr() + (static_instances+index)*256' in visible
    assert 'race_world_available && commands->frame.options[3] == 0' in visible
    # World, receiver, foliage and generic stages may share a mesh and
    # pipeline. Validate the actual selected program at both boundaries.
    assert 'if(!world_available || !world_draw(d))return nullptr;' in visible
    assert 'if(leaf(d))return &foliage;' in visible
    assert 'if(race_stages_ready && d.material.uv_animation[3]==0)' in visible
    assert 'return d.material.fallback[3]==6 ? &race_diffuse : &race_receiver;' in visible
    assert visible.index('if(leaf(d))') < visible.index('return d.material.fallback[3]') < visible.index('return &race_world;')
    assert visible.index('auto* stage=world_stage(*definition);') < visible.index(
        'if(previous_world!=stage)previous=nullptr;') < visible.index(
        'previous_world=stage;') < visible.index('previous, stage);')
    assert renderer.index('auto* lamp=glow_stage(view);') < renderer.index(
        'previous_glow==lamp?previous_light:nullptr,lamp);') < renderer.index(
        'previous_glow=lamp;') < renderer.index('previous_light=&view.definition;')
    loop = renderer[renderer.index('const auto first_dynamic = package ?', renderer.index('bool record_frame(')):]
    loop = loop[:loop.index('cmd.barrier(DkBarrier_Fragments, 0);')]
    skip = 'if(!commands->frontend_light_enabled && race_effect_no_output(view))continue;'
    assert loop.index('const auto index = i - first_dynamic;') < loop.index(skip) < loop.index('emit_draw(cmd, view.definition') < loop.index('previous_dynamic = &view.definition;')
    assert 'previous_dynamic = &view.definition;' not in loop[:loop.index(skip)]
    assert loop.index('previous_stage==stage?previous_dynamic:nullptr,stage,') < loop.index(
        'previous_stage=stage;') < loop.index('previous_dynamic = &view.definition;')
    # An incremental cube update must not erase the other five faces.
    begin = renderer.index('const bool clear_atlas=')
    assert '!commands->race_environment || !cube_initialized[camera] ||' in renderer[begin:]
    assert 'commands->cube_face_mask==63U;' in renderer[begin:renderer.index('if(clear_atlas)', begin)]
    assert renderer.index('if(clear_atlas)', begin) < renderer.index(
        'if(!(commands->cube_face_mask & (1U<<face)))continue;', begin) < renderer.index(
        'if(!clear_atlas){cmd.clearColor(', begin)
    assert 'race_stages_ready ? &race_hud : &textured_opaque' in renderer
    assert 'additive?&frontend_fragment:hud' in renderer
    assert 'raceHudMain();' in block(shaders[1], 'if ((frame.options.z & 1024u)')
    # The copy is indexed by framebuffer pixel, including split viewport offsets.
    history = renderer[renderer.index('const auto layout=compressed_target("light streak history"'):]
    assert 'scene_target.width,scene_target.height' in history[:history.index(';')]
    # Keep reflected command counts/slots unchanged; specialize material only.
    assert 'reflected+(2+2*i)*256, &material, sizeof material' in upload
    assert 'race_effect_no_output' not in upload
    assert upload.index('if(streaks_enabled && !light_history.select(i,view.material.alpha[3],view.material.alpha[0]))continue;') < upload.index('data + (1+2*index)*256, &view.placement')
    assert 'if(streaks_enabled && view.material.alpha[3]==5.0F)continue;' in loop


p = argparse.ArgumentParser()
p.add_argument('--root', required=True, type=Path)
root = p.parse_args().root
shaders = [(root / 'shaders' / name).read_text() for name in ('textured.frag.glsl', 'textured_opaque.frag.glsl')]
renderer = (root / 'switch/deko_renderer.cpp').read_text()
seed = (root / 'shaders/water_seed.frag.glsl').read_text()
resolve = (root / 'shaders/water_resolve.frag.glsl').read_text()
check_spray(seed, resolve)
try:
    check_spray(seed, resolve.replace('if(hi-lo>max(1.e-6,(1.-hi)*.035))', ''))
except AssertionError:
    print('PASS negative control: spray forced nearest on a flat surface')
else:
    raise AssertionError('missing spray footprint check accepted')
for offset in ('1,3', '3,1', '3,3'):
    try:
        check_spray(seed.replace('ivec2(' + offset + ')', 'ivec2(1,1)'), resolve)
    except AssertionError:
        print('PASS negative control: missing spray neighbor ' + offset)
    else:
        raise AssertionError('missing spray neighbor accepted: ' + offset)
check_sky((root / 'shaders/sky.frag.glsl').read_text())
copy = (root / 'switch/postprocess_shaders/streak_copy.frag.glsl').read_text()
assert 'texelFetch(historyTexture,ivec2(gl_FragCoord.xy),0).rgb' in copy
header = (root / 'include/nfsu/deko_draw_order.h').read_text(encoding='ascii')
check_selection(header)
for old in (' || cutoff!=alpha_cutoff', 'cutoff=alpha_cutoff;'):
    try:
        check_selection(header.replace(old, ''))
    except (AssertionError, ValueError):
        print('PASS negative control: removed ' + old)
    else:
        raise AssertionError('static cutoff cache regression accepted: ' + old)
check(shaders, renderer)
for name, old, new, shader_mutation in [
    ('world original factor lost', 'return texel * vertex * 2.0;', 'return texel * vertex;', True),
    ('world authored color lost', 'ordinary_world_channel(sampled.r, inColor.b)', 'ordinary_world_channel(sampled.r, 1.0)', True),
    ('world native D3DCOLOR swizzle lost', 'ordinary_world_channel(sampled.r, inColor.b)', 'ordinary_world_channel(sampled.r, inColor.r)', True),
    ('alpha rounding bypass', 'race_effect_alpha(texel.a, material.alpha.x)', 'texel.a', True),
    ('vertex-color override', 'frame.options.y != 0u || material.environment_range.w > 0.5', 'true', True),
    ('flat lighting removed', 'normal = normalize(normal);', 'normal = vec3(0);', True),
    ('flat path bypass', 'race_fast && (material.fallback.w == 4.0 || (frame.options.z & 1u) == 0u)', 'race_fast', True),
    ('static frame dependence', 'const auto material=source.frontend_light_enabled ? draw.material :', 'const auto material=commands->frame.options[2] ? draw.material :', False),
    ('dynamic upload bypass', 'race_effect_gpu_material(view.definition,view.material)', 'view.material', False),
    ('stale skipped state', 'if(!commands->frontend_light_enabled && race_effect_no_output(view))continue;', 'previous_dynamic = &view.definition; if(!commands->frontend_light_enabled && race_effect_no_output(view))continue;', False),
    ('song card disables invisible race draw elision', 'if(!commands->frontend_light_enabled && race_effect_no_output(view))continue;', 'if(!frontend && !commands->frontend_light_enabled && race_effect_no_output(view))continue;', False),
    ('frozen light upload', 'if(streaks_enabled && !light_history.select(i,view.material.alpha[3],view.material.alpha[0]))continue;', '', False),
    ('uniform compaction', 'const auto index = i - first_dynamic;', 'const auto index = 0;', False),
    ('static cutoff cache removed', 'selection.refresh(count,commands->frame.options[3],', 'selection.refresh(count,0,', False),
    ('movable transform omitted', 'commands->static_track_instance(instance)', 'commands->static_track_instance(0)', False),
    ('stale command list', 'if(!changed)return true;', 'return true;', False),
    ('shared static cache across slots', 'static_selection[slot]', 'static_selection[0]', False),
    ('static cutoff not forwarded', 'selection.refresh(count,commands->frame.options[3],', 'selection.refresh(count,0,', False),
    ('stale command list on changes', 'if(!changed)return true;', 'if(changed)return true;', False),
    ('world shader ignores cutoff', 'race_world_available && commands->frame.options[3] == 0', 'race_world_available', False),
    ('world shader transition keeps stale binding', 'previous_world!=stage', 'false', False),
    ('foliage shader transition keeps stale binding', 'previous_world=stage;', '', False),
    ('foliage binds world shader', 'if(leaf(d))return &foliage;', '', False),
    ('animated UV bypass', 'race_stages_ready && d.material.uv_animation[3]==0', 'race_stages_ready', False),
    ('water receiver loses reflection', '&race_diffuse : &race_receiver', '&race_diffuse : &race_diffuse', False),
    ('stale light program', 'previous_glow==lamp?previous_light:nullptr', 'previous_light', False),
    ('missed light stage update', 'previous_glow=lamp;', '', False),
    ('erase retained cube faces', 'commands->cube_face_mask==63U', 'true', False),
    ('partial cube clear skipped', 'if(!clear_atlas)', 'if(false)', False),
    ('HUD replaces shared overlays', 'additive?&frontend_fragment:hud', 'hud', False),
    ('resized light history', 'scene_target.width,scene_target.height', 'view.width,view.height', False),
    ('missed main stage update', 'previous_stage=stage;', '', False),
    ('stale main program', 'previous_stage==stage?previous_dynamic:nullptr', 'previous_dynamic', False),
]:
    try:
        check([s.replace(old, new, 1) for s in shaders] if shader_mutation else shaders,
              renderer if shader_mutation else renderer.replace(old, new))
    except (AssertionError, ValueError):
        print('PASS negative control: ' + name)
    else:
        raise AssertionError('negative control accepted: ' + name)
print('PASS production race shader, static reuse, dynamic/reflection uploads and stable emission; not hardware execution')
