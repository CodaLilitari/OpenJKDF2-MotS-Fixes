"""Check with the engine's own code that each stored mip of a picture covers the same part of a surface."""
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
FUNCTIONS = (
    ('Platform/GL/std3D.c', 'std3D_GetValidDimension'),
    ('Engine/rdMaterial.c', 'rdMaterial_HoldsCopies'),
    ('Engine/rdMaterial.c', 'rdMaterial_FindTiledMips'),
    ('Engine/rdMaterial.c', 'rdMaterial_FitWholePicture'),
    ('Raster/rdCache.c', 'rdCache_GetTextureSpan'),
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cc', default=os.environ.get('CC', 'cc'))
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    production = [extract_block((SRC / path).read_text(encoding='utf-8'), r'^(?:static )?(?:int|void|rdVector2\*) ' + name + r'\(', name)
                  for path, name in FUNCTIONS]
    flags = ['-std=c11', '-Wall', '-Wextra', '-Werror', '-O1', '-g']
    if args.sanitize:
        flags.extend(['-fsanitize=address,undefined', '-fno-sanitize-recover=all'])
    with tempfile.TemporaryDirectory(prefix='openjkdf2-mip-span-') as directory:
        work = Path(directory)
        (work / 'mip_span_production.inc').write_text('\n'.join(production), encoding='utf-8')
        shutil.copyfile(SRC / 'Tests/mip_span_test.c', work / 'test.c')
        binary = work / ('test.exe' if os.name == 'nt' else 'test')
        subprocess.run([args.cc, *flags, 'test.c', '-o', str(binary)], cwd=work, check=True, timeout=60)
        subprocess.run([str(binary)], cwd=work, check=True, timeout=60)


if __name__ == '__main__':
    main()
