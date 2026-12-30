"""Check with the engine's own code how DroidWorks' 8-bit screen takes pixels from a mission drawn by OpenGL."""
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
    ('General/stdColor.c', 'uint8_t stdColor_FindClosest'),
    ('Dw/dwRect.c', 'void dwRect_Clip'),
    ('Dw/dwImageDraw.c', 'void dwImageDraw_FillOpenPixels'),
    ('Dw/dwDisplay.cpp', 'void dwDisplay_FillOpenPixels'),
    ('Dw/dwDisplay.cpp', 'uint8_t dwDisplay_Under'),
    ('Dw/dwDisplay.cpp', 'void dwDisplay_FlattenView'),
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'c++'))
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    production = [extract_block((SRC / path).read_text(encoding='utf-8'), '^' + name + r'\(', name)
                  for path, name in FUNCTIONS]
    flags = ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-Wno-unused-variable',
             '-O1', '-g']
    if args.sanitize:
        flags.extend(['-fsanitize=address,undefined', '-fno-sanitize-recover=all'])
    with tempfile.TemporaryDirectory(prefix='openjkdf2-droidworks-view-') as directory:
        work = Path(directory)
        (work / 'droidworks_view_production.inc').write_text('\n'.join(production) + '\n', encoding='utf-8')
        shutil.copyfile(SRC / 'Tests/droidworks_view_test.cpp', work / 'test.cpp')
        binary = work / ('test.exe' if os.name == 'nt' else 'test')
        subprocess.run([args.cxx, *flags, 'test.cpp', '-o', str(binary)], cwd=work, check=True, timeout=120)
        subprocess.run([str(binary)], cwd=work, check=True, timeout=60)


if __name__ == '__main__':
    main()
