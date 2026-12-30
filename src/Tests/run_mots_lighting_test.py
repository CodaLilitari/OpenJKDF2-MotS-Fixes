#!/usr/bin/env python3
"""Asset-free execution of production MotS lighting paths and old-behavior controls.

Runs complete alpha-pass, world RGB primitive/clippers and scoped ARCH draw
functions. Solid-color normalization/encoding are unmodified contiguous blocks
from rdCache_SendFaceListToHardware, with a synthetic cache/colormap wrapper.
The opaque-pass setup block is executed before those cache blocks. A separate
fixture compiles the complete vertex-light calculator without JKM_LIGHTING.
Also executes the placed-thing loader, template copy/reset and argument tokenizer
with original text fixtures, in builds with and without JKM_LIGHTING.
Both world passes take their color mode from the extracted stored-color
predicate, so a JK-mode level with four-channel surface rows is covered beside
MotS; a further fixture runs the level scan and complete sithRender_Open/Close.
This is CPU data-path validation, not a renderer screenshot or retail parity test.
"""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from run_cog_locality_test import extract_block, find_compiler

ROOT = Path(__file__).resolve().parents[2]
PATHS = ('src/Engine/sithRender.c', 'src/Raster/rdCache.c',
         'src/Primitives/rdPrimit3.c', 'src/Engine/rdClip.c',
         'src/types.h', 'src/types_enums.h', 'src/Engine/rdLight.c',
         'src/Primitives/rdModel3.c', 'src/World/sithThing.c',
         'src/General/stdConffile.c', 'src/Engine/sithRenderArchLighting.h',
         'src/World/sithSurface.h', 'src/Engine/sithRender.h', 'src/engine_config.h')


def between(text, start, end):
    if text.count(start) != 1 or text.count(end) != 1:
        raise RuntimeError('Production block boundaries changed: ' + start)
    return text.split(start, 1)[1].split(end, 1)[0]


def prepare(work):
    inputs = {name: (ROOT / name).read_bytes() for name in PATHS}
    src = {name: data.decode('utf-8').replace('\r\n', '\n') for name, data in inputs.items()}
    def write(name, text):
        (work / name).write_text(text + '\n', encoding='utf-8', newline='\n')
    render = src[PATHS[0]]
    opaque = extract_block(render, r'^void sithRender_RenderSectors\(', 'opaque world pass')
    setup_matches = list(re.finditer(
        r'^    if \(LIKELY\(rdroid_curAcceleration\)\)\n[\s\S]*?^    rdSetSortingMethod\(0\);',
        opaque, re.M))
    if len(setup_matches) != 1:
        raise RuntimeError('Opaque setup block changed')
    opaque_setup = setup_matches[0].group()
    write('actual_opaque_setup.inc', opaque_setup)
    stored_mode = 'rdSetVertexColorMode(sithRender_WorldDrawsStoredRGB());'
    if opaque_setup.count(stored_mode) != 1 or opaque_setup.count('rdSetVertexColorMode(0);') != 1:
        raise RuntimeError('Opaque mode controls changed')
    write('old_opaque_accelerated.inc', opaque_setup.replace(
        stored_mode, 'if (sithRender_WorldDrawsStoredRGB()) rdSetVertexColorMode(1);'))
    write('old_opaque_software.inc', opaque_setup.replace('rdSetVertexColorMode(0);', '(void)0;'))
    alpha = extract_block(render, r'^void sithRender_RenderAlphaAdjoins\(', 'alpha pass')
    write('actual_alpha.inc', alpha)
    write('actual_arch.inc', src[PATHS[10]])
    # Independent controls preserve the production body and remove only each
    # repaired decision. They must be rejected by behavioral expectations.
    if alpha.count(stored_mode) != 1:
        raise RuntimeError('Alpha mode control changed')
    write('old_alpha.inc', alpha.replace(stored_mode, 'rdSetVertexColorMode(0);'))
    # Both world passes share one stored-color decision. Its control is the
    # earlier decision: MotS render flag 0x80 alone, without a JK level's rows.
    stored = extract_block(render, r'^static int sithRender_WorldDrawsStoredRGB\(', 'stored-color predicate')
    write('actual_stored_rgb.inc', stored)
    write('actual_face_rgb.inc', extract_block(render,
          r'^static int sithRender_FaceStoresRGB\(', 'four-channel face rule'))
    write('actual_world_dynamic.inc', extract_block(render,
          r'^static void sithRender_BindWorldDynamicLight\(', 'world dynamic RGB bindings'))
    level_term = ' || sithRender_bLevelSurfaceRGB'
    if stored.count(level_term) != 1:
        raise RuntimeError('Stored-color control changed')
    write('old_stored_rgb.inc', stored.replace(level_term, ''))
    scan = extract_block(render, r'^static int sithRender_LevelStoresSurfaceRGB\(', 'level surface-color scan')
    write('actual_level_scan.inc', scan)
    mots_guard = 'Main_bMotsCompat || '
    if scan.count(mots_guard) != 1:
        raise RuntimeError('Level scan MotS control changed')
    write('old_level_scan.inc', scan.replace(mots_guard, ''))
    render_open = extract_block(render, r'^int sithRender_Open\(', 'render open')
    level_set = 'sithRender_bLevelSurfaceRGB = sithRender_LevelStoresSurfaceRGB(sithWorld_g_pCurrentWorld);'
    if render_open.count(level_set) != 1:
        raise RuntimeError('Render open level control changed')
    write('actual_render_open.inc', render_open)
    write('old_render_open.inc', render_open.replace(level_set, '(void)0;'))
    render_close = extract_block(render, r'^void sithRender_Close\(', 'render close')
    level_clear = 'sithRender_bLevelSurfaceRGB = 0;'
    if render_close.count(level_clear) != 1:
        raise RuntimeError('Render close level control changed')
    write('actual_render_close.inc', render_close)
    write('old_render_close.inc', render_close.replace(level_clear, '(void)0;'))
    surface_constants = []
    for path, name in ((PATHS[11], 'SITH_SURFACE_1000000'), (PATHS[12], 'SITHREND_NUM_LIGHTS')):
        matches = re.findall(r'^\s*(?:#define\s+)?' + name + r'\s*=?\s*\(?(0x[0-9a-fA-F]+|[0-9]+)\)?',
                             src[path], re.M)
        if len(matches) != 1:
            raise RuntimeError('Constant changed: ' + name)
        surface_constants.append('enum { ' + name + ' = ' + matches[0] + ' };')
    write('actual_surface_constants.inc', '\n'.join(surface_constants))
    primitive = extract_block(src[PATHS[2]], r'^void rdPrimit3_ClipFaceRGBLevel\b', 'world RGB primitive')
    write('actual_primitive.inc', primitive)
    write('actual_model_primitive.inc', '\n'.join(extract_block(src[PATHS[2]],
          r'^void\s+' + name + r'\b', name) for name in ('rdPrimit3_NoClipFaceRGB', 'rdPrimit3_ClipFaceRGB')))
    light = extract_block(src[PATHS[6]], r'^flex_t rdLight_CalcVertexIntensities\(', 'model vertex lighting')
    write('actual_light.inc', light)
    old_light = light.replace('aVertexColors ? *aVertexColors++ : 0.0', 'aVertexColors ? *aVertexColors : 0.0')
    if old_light == light:
        raise RuntimeError('Vertex base control changed')
    write('old_light.inc', old_light)
    # Only the first copy of the scalar iterator belongs to the non-JKM branch.
    iterator = '        if (idkIter) ++idkIter;'
    if light.count(iterator) != 2:
        raise RuntimeError('Scalar iterator control changed')
    write('old_scalar_iterator.inc', light.replace(iterator, '        (void)idkIter;', 1))
    null_base = '*outLights = idkIter ? *idkIter : 0.0;'
    if light.count(null_base) != 2:
        raise RuntimeError('Scalar null-base control changed')
    write('old_scalar_null_base.inc', light.replace(null_base,
        '*outLights = idkIter ? *idkIter : 0.25;', 1))
    model_call = re.search(r'    pMesh->extraLight = rdLight_CalcVertexIntensities\([\s\S]*?\);', src[PATHS[7]])
    if model_call is None:
        raise RuntimeError('Model lighting call changed')
    write('actual_model_light_call.inc', model_call.group())
    old_call = model_call.group().replace('rdGetVertexColorMode() == 1 ? NULL : pCurMesh->vertices_i', 'pCurMesh->vertices_i')
    if old_call == model_call.group():
        raise RuntimeError('RGB double-base control changed')
    write('old_model_light_call.inc', old_call)
    clips = src[PATHS[3]]
    write('actual_clip.inc', '\n'.join(extract_block(clips, r'^int ' + name + r'\(', name)
          for name in ('rdClip_Face3GSRGB', 'rdClip_Face3GTRGB')))
    # Use the production stack work-buffer declarations rather than a private
    # larger buffer that could hide an overrun.
    write('actual_clip_buffers.inc', between(clips, '#else // RDCLIP_WORK_BUFFERS_IN_STACK_MEM\n',
                                            '// TODO: Non-GT versions...?').rsplit('#endif', 1)[0])
    cache = extract_block(src[PATHS[1]], r'^int rdCache_SendFaceListToHardware\(', 'hardware cache')
    write('actual_light_channel.inc', extract_block(src[PATHS[1]], r'^static inline flex_t rdCache_LightChannel\(',
                                                 'light clamp'))
    normalize = between(cache, '\nsolid_tri:\n', '\nLABEL_232:\n')
    encode = between(cache, '            if ( lighting_capability == 0) // Added: v137 nullptr check\n',
                     '\nskip_colormap_deref:\n')
    encode = '            if ( lighting_capability == 0)\n' + encode
    write('actual_solid_normalize.inc', normalize)
    write('actual_solid_encode.inc', encode)
    things = src[PATHS[8]]
    loader = extract_block(things, r'^int sithThing_ReadStaticThingsListText\(', 'placed thing loader')
    write('actual_thing_loader.inc', loader)
    # Move the actual inheritance call back after the positional assignment.
    # This restores the baseline ordering without replacing the loader logic.
    inheritance = '                sithThing_SetThingBasedOn(v21, v22);\n'
    positional = '                    v21->archlightIdx = v23;\n                }\n#endif\n'
    if loader.count(inheritance) != 1 or loader.count(positional) != 1:
        raise RuntimeError('Placed ARCH ordering control changed')
    old_loader = loader.replace(inheritance, '').replace(positional, positional + inheritance)
    write('old_thing_loader.inc', old_loader)
    write('actual_thing_helpers.inc', '\n'.join(extract_block(things,
          r'^(?:int|void|SithThing\*) ' + name + r'\(', name) for name in
          ('sithThing_Reset', 'sithThing_SetThingBasedOn', 'sithThing_InitializeWorldThings',
           'sithThing_SetPositionAndOrient')))
    write('actual_thing_flags.inc', '        case THINGPARAM_THINGFLAGS:\n' + between(things,
          '        case THINGPARAM_THINGFLAGS:\n', '        case THINGPARAM_TIMER:\n'))
    write('actual_thing_args.inc', '\n'.join(extract_block(src[PATHS[9]],
          r'^int ' + name + r'\(', name) for name in
          ('stdConffile_ReadArgsFromStr', 'stdConffile_ReadArgs')))
    old_scale = re.sub(r'\*iter(Red|Green|Blue)Intense = v73;', r'*iter\1Intense = v73 * 63.0;', normalize)
    if old_scale == normalize:
        raise RuntimeError('Solid scale control changed')
    write('old_solid_normalize.inc', old_scale)
    old_channels = encode.replace('colors[baseLight].g', 'colors[baseLight].r').replace('colors[baseLight].b', 'colors[baseLight].r')
    if old_channels == encode:
        raise RuntimeError('Palette channel control changed')
    write('old_solid_encode.inc', old_channels)
    types = src[PATHS[4]]
    write('actual_light_type.inc', extract_block(types, r'^typedef struct rdLight\s*\{',
                                               'scalar light type') + ' rdLight;')
    write('actual_thing_types.inc', '\n'.join(extract_block(types,
          r'^typedef struct ' + name + r'\s*\{', name) + ' ' + name + ';'
          for name in ('StdConffileArg', 'StdConffileEntry')))
    names = ('rdClipFrustum', 'rdColor24', 'rdColormap', 'rdProcEntry', 'rdMeshinfo', 'rdFace',
             'sithSurfaceInfo', 'sithArchLightMesh', 'sithArchLight', 'rdLight')
    write('actual_types.inc', '\n'.join(extract_block(types, r'^typedef struct ' + name + r'\s*\{', name)
                                         + ' ' + name + ';' for name in names))
    enums = src[PATHS[5]]
    constants = []
    for name in ('RD_GEOMETRY_SOLID', 'RD_GEOMETRY_FULL', 'RD_LIGHTMODE_FULLYLIT', 'RD_LIGHTMODE_NOTLIT',
                 'RD_LIGHTMODE_DIFFUSE', 'RD_LIGHTMODE_GOURAUD', 'RD_TEXTUREMODE_PERSPECTIVE',
                 'RD_ZBUFFER_READ_NOWRITE',
                 'RD_ZBUFFER_READ_WRITE', 'RD_ZBUFFER_NOREAD_WRITE',
                 'SPHERE_FULLY_INSIDE', 'SPHERE_FULLY_OUTSIDE', 'SPHERE_CLIPPING_EDGE',
                 'CLIPSTAT_LEFT', 'CLIPSTAT_RIGHT', 'CLIPSTAT_NONE_VISIBLE', 'RD_THING_MODEL3',
                 'RD_THING_PARTICLE', 'SITH_MT_PATH'):
        matches = re.findall(r'^\s*' + name + r'\s*=\s*(0x[0-9a-fA-F]+|[0-9]+)', enums, re.M)
        if len(matches) != 1:
            raise RuntimeError('Constant changed: ' + name)
        constants.append('enum { ' + name + ' = ' + matches[0] + ' };')
    # The desktop builds' room for a face's corners. The other value belongs to the consoles and the old program's memory.
    room = re.findall(r'^#define RDCLIP_WORK_VERTICES \((\d+)\)', src[PATHS[13]], re.M)
    if len(room) != 2:
        raise RuntimeError('Clip buffer size changed')
    constants.append('enum { RDCLIP_WORK_VERTICES = ' + room[0] + ' };')
    write('actual_constants.inc', '\n'.join(constants))
    shutil.copyfile(Path(__file__).with_name('mots_lighting_test.c'), work / 'mots_lighting_test.c')
    shutil.copyfile(Path(__file__).with_name('mots_scalar_lighting_test.c'), work / 'mots_scalar_lighting_test.c')
    shutil.copyfile(Path(__file__).with_name('mots_thing_loader_test.c'), work / 'mots_thing_loader_test.c')
    shutil.copyfile(Path(__file__).with_name('jk_level_surface_rgb_test.c'), work / 'jk_level_surface_rgb_test.c')
    return inputs


def execute(command, cwd, env):
    result = subprocess.run(command, cwd=cwd, env=env, capture_output=True, text=True, timeout=120)
    return result


def run(cc, sanitize):
    with tempfile.TemporaryDirectory(prefix='openmots-lighting-') as tmp:
        work = Path(tmp)
        inputs = prepare(work)
        env = os.environ.copy()
        flags = ['-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                 '-Wno-unused-variable', '-Wno-unused-but-set-variable', '-Wno-unused-label',
                 '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-sign-compare']
        if sanitize:
            flags += ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
            env.setdefault('ASAN_OPTIONS', 'detect_leaks=1:halt_on_error=1')
            env['UBSAN_OPTIONS'] = 'halt_on_error=1:print_stacktrace=1'
        print(subprocess.check_output([cc, '--version'], text=True).splitlines()[0])
        for name, defines, scenario in (
            ('current', [], None), ('old-alpha', ['-DOLD_ALPHA'], 'alpha'),
            ('missing-opaque-accelerated-reset', ['-DOLD_OPAQUE_ACCELERATED'], 'opaque'),
            ('missing-opaque-software-reset', ['-DOLD_OPAQUE_SOFTWARE'], 'opaque'),
            ('old-scale', ['-DOLD_SCALE'], 'solid'), ('old-channels', ['-DOLD_CHANNELS'], 'solid'),
            ('old-vertex-base', ['-DOLD_VERTEX_BASE'], 'model'),
            ('old-double-base', ['-DOLD_DOUBLE_BASE'], 'model'),
            ('old-stored-rgb-opaque', ['-DOLD_STORED_RGB'], 'opaque'),
            ('old-stored-rgb-alpha', ['-DOLD_STORED_RGB'], 'alpha')):
            binary = work / (name + ('.exe' if os.name == 'nt' else ''))
            built = execute([cc, *flags, *defines, 'mots_lighting_test.c', '-lm', '-o', str(binary)], work, env)
            if built.returncode:
                raise RuntimeError('Compile ' + name + ':\n' + built.stdout + built.stderr)
            result = execute([str(binary)] + ([scenario] if scenario else []), work, env)
            if scenario:
                if result.returncode != 1 or 'FAIL ' + scenario not in result.stderr:
                    raise RuntimeError('Behavior control was not rejected: ' + name + '\n' + result.stdout + result.stderr)
                print('PASS rejected ' + name + ' by independent expected output')
            elif result.returncode:
                raise RuntimeError('Production path failure:\n' + result.stdout + result.stderr)
            else:
                print(result.stdout, end='')
        for name, defines, control in (
            ('scalar-light-no-jkm', [], False),
            ('stuck-scalar-iterator', ['-DOLD_SCALAR_ITERATOR'], True),
            ('nonzero-scalar-null-base', ['-DOLD_SCALAR_NULL_BASE'], True)):
            binary = work / (name + ('.exe' if os.name == 'nt' else ''))
            built = execute([cc, *flags, *defines, 'mots_scalar_lighting_test.c', '-lm', '-o', str(binary)], work, env)
            if built.returncode:
                raise RuntimeError('Compile ' + name + ':\n' + built.stdout + built.stderr)
            result = execute([str(binary)], work, env)
            if control:
                if result.returncode != 1 or 'FAIL scalar-light' not in result.stderr:
                    raise RuntimeError('Scalar control was not rejected: ' + name + '\n' + result.stdout + result.stderr)
                print('PASS rejected ' + name + ' by independent scalar-light output')
            elif result.returncode:
                raise RuntimeError('Production scalar-light failure:\n' + result.stdout + result.stderr)
            else:
                print(result.stdout, end='')
        for name, defines, control in (
            ('thing-loader-mots', ['-DJKM_LIGHTING'], False),
            ('thing-loader-jk', [], False),
            ('old-thing-loader', ['-DJKM_LIGHTING', '-DOLD_THING_LOADER'], True)):
            binary = work / (name + ('.exe' if os.name == 'nt' else ''))
            built = execute([cc, *flags, *defines, 'mots_thing_loader_test.c', '-o', str(binary)], work, env)
            if built.returncode:
                raise RuntimeError('Compile ' + name + ':\n' + built.stdout + built.stderr)
            result = execute([str(binary)], work, env)
            if control:
                if result.returncode != 1 or 'FAIL thing-loader' not in result.stderr:
                    raise RuntimeError('Old loader ordering was not rejected:\n' + result.stdout + result.stderr)
                print('PASS rejected old-thing-loader by independent placed ARCH expectation')
            elif result.returncode:
                raise RuntimeError('Production loader failure:\n' + result.stdout + result.stderr)
            else:
                print(result.stdout, end='')
        for name, defines, control in (
            ('jk-level-surface-rgb', [], False),
            ('old-level-scan', ['-DOLD_LEVEL_SCAN'], True),
            ('old-render-open', ['-DOLD_RENDER_OPEN'], True),
            ('old-render-close', ['-DOLD_RENDER_CLOSE'], True)):
            binary = work / (name + ('.exe' if os.name == 'nt' else ''))
            built = execute([cc, *flags, *defines, 'jk_level_surface_rgb_test.c', '-o', str(binary)], work, env)
            if built.returncode:
                raise RuntimeError('Compile ' + name + ':\n' + built.stdout + built.stderr)
            result = execute([str(binary)], work, env)
            if control:
                if result.returncode != 1 or 'FAIL surface-rgb' not in result.stderr:
                    raise RuntimeError('JK-level surface-color control was not rejected: ' + name + '\n'
                                       + result.stdout + result.stderr)
                print('PASS rejected ' + name + ' by independent JK-level surface-color expectation')
            elif result.returncode:
                raise RuntimeError('Production JK-level surface-color failure:\n' + result.stdout + result.stderr)
            else:
                print(result.stdout, end='')
        for name, data in inputs.items():
            if (ROOT / name).read_bytes() != data:
                raise RuntimeError('Production input changed during test: ' + name)
            print('SHA256', hashlib.sha256(data).hexdigest(), name)
        print('PASS ASan+UBSan enabled' if sanitize else 'PASS unsanitized run (sanitizers not requested)')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cc', default=os.environ.get('CC'))
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    try:
        run(find_compiler(args.cc), args.sanitize)
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        print('FAIL:', error, file=sys.stderr)
        sys.exit(1)
