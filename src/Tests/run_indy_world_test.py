"""Build the engine's world from made-up Infernal Machine levels, with the engine's own code and types.

The reader, the builder and the functions that make and free a world are the real files. The globals come from
symbols.syms, as in the real build. What is left, such as the surfaces that hold a picture, has a stand-in in
indy_world_test.c. With --gob every level in an archive of your own is built as well.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True

ROOT = Path(__file__).resolve().parents[2]
SOURCES = (
    'Indy/indyLevel', 'Indy/indyWorld', 'World/sithWorld', 'World/sithSector', 'World/sithSurface',
    'World/sithMaterial', 'Engine/rdMaterial', 'Engine/rdColormap', 'Engine/sithRenderSky', 'Raster/rdFace',
    'Primitives/rdVector', 'Primitives/rdMatrix', 'Primitives/rdMath', 'General/stdMath', 'General/stdString',
)
HEADERS = ('engine_config.h', 'types.h', 'Engine/rdLight.h', 'Engine/rdCamera.h', 'Engine/sithCamera.h',
           'General/stdPalEffects.h', 'General/stdStrTable.h', 'Raster/rdCache.h')


def write_globals(work):
    """What globals.h.cog and globals.c.cog make of the same list."""
    declared, defined = [], []
    for line in (ROOT / 'symbols.syms').read_text(encoding='utf-8').splitlines():
        parts = line.split('//')[0].split('#')[0].split()
        if len(parts) < 3 or parts[2] == 'func':
            continue
        kind, _, value = ' '.join(parts[2:]).partition('=')
        kind, bracket, rest = kind.partition('[')
        name = f'{kind} {parts[0]}{bracket}{rest}'
        declared.append(f'extern {name};')
        defined.append(f'{name} = {value};' if value else f'{name};')
    includes = ''.join(f'#include "{name}"\n' for name in HEADERS)
    (work / 'globals.h').write_text('#ifndef TEST_GLOBALS_H\n#define TEST_GLOBALS_H\n' + includes
                                    + '#define NO_REINIT\n' + '\n'.join(declared) + '\n#endif\n', encoding='utf-8')
    (work / 'globals.c').write_text('#include "globals.h"\n#include "jk.h"\n' + '\n'.join(defined) + '\n',
                                    encoding='utf-8')


def write_options(work):
    """The part of the command line's code that doesn't need SDL."""
    text = (ROOT / 'src/Indy/indyDesktop.c').read_text(encoding='utf-8')
    start, end = 'enum { PATH_CAP', 'static uint32_t word('
    if text.count(start) != 1 or text.count(end) != 1:
        raise RuntimeError('The command line code moved')
    (work / 'indy_options.inc').write_text(text[text.index(start):text.index(end)], encoding='utf-8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cc', default=os.environ.get('CC', 'cc'))
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--gob', type=Path, action='append', default=[], help='also build the levels in this archive')
    args = parser.parse_args()
    # The engine's own warnings are the real build's business.
    flags = ['-std=gnu11', '-w', '-O1', '-g', '-ffunction-sections', '-fdata-sections', '-I.', f'-I{ROOT / "src"}',
             '-DLINUX', '-DPLATFORM_POSIX', '-DNO_JK_MMAP', '-DSDL2_RENDER', '-DQOL_IMPROVEMENTS', '-DSTDSOUND_NULL']
    if args.sanitize:
        flags += ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']
    with tempfile.TemporaryDirectory(prefix='openjkdf2-indy-world-') as directory:
        work = Path(directory)
        write_globals(work)
        write_options(work)
        shutil.copyfile(ROOT / 'src/Tests/indy_world_test.c', work / 'test.c')
        objects = []
        for source in ['globals.c', 'test.c', *(str(ROOT / 'src' / f'{name}.c') for name in SOURCES)]:
            objects.append(Path(source).stem + '.o')
            subprocess.run([args.cc, *flags, '-c', source, '-o', objects[-1]], cwd=work, check=True, timeout=120)
        subprocess.run([args.cc, *flags, *objects, '-Wl,--gc-sections', '-lm', '-o', 'test'],
                       cwd=work, check=True, timeout=120)
        subprocess.run([str(work / 'test'), *(str(path.resolve()) for path in args.gob)], cwd=work, check=True,
                       timeout=900)


if __name__ == '__main__':
    main()
