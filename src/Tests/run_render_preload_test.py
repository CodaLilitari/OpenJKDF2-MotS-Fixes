"""Exercise the engine's material preloader and triangle sort with synthetic GL slots."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from run_cog_locality_test import extract_block

SRC = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cc', default=os.environ.get('CC', 'cc'))
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    functions = [('Engine/rdMaterial.c', 'rdMaterial_AddToTextureCache'),
                 ('Primitives/rdModel3.c', 'rdModel3_PreloadMaterials'),
                 ('Raster/rdCache.c', 'rdCache_TriCmp'),
                 ('Raster/rdCache.c', 'rdCache_SortNormalTris')]
    production = []
    for path, name in functions:
        production.append(extract_block((SRC / path).read_text(), r'^(?:static(?: inline)? )?(?:int|void) ' + name + r'\(', name))
    flags = ['-std=c11', '-Wall', '-Wextra', '-Werror', '-O1', '-g']
    if args.sanitize:
        flags.extend(['-fsanitize=address,undefined', '-fno-sanitize-recover=all'])
    with tempfile.TemporaryDirectory(prefix='openjkdf2-render-preload-') as directory:
        work = Path(directory)
        (work / 'renderer_production.inc').write_text('\n'.join(production))
        shutil.copyfile(SRC / 'Tests/render_preload_test.c', work / 'test.c')
        binary = work / ('test.exe' if os.name == 'nt' else 'test')
        subprocess.run([args.cc, *flags, 'test.c', '-o', str(binary)], cwd=work, check=True, timeout=60)
        subprocess.run([str(binary)], cwd=work, check=True, timeout=30)
    print('PASS material preload and 8192-triangle sort')


if __name__ == '__main__':
    main()
