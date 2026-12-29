"""Check DroidWorks' mission start, goals, paint tool and beam commands with the engine's own code."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from run_cog_locality_test import extract_block, unique_match

SRC = Path(__file__).resolve().parents[1]
BLOCKS = (
    ('Dw/dwCamera.c', r'^void dwCamera_Reset\('),
    ('Engine/sithCamera.c', r'^void sithCamera_SetCameraFocus\('),
    ('Engine/sithCamera.c', r'^int sithCamera_SetCurrentCamera\('),
    ('Engine/sithCamera.c', r'^void sithCamera_ResetAllCameras\('),
    ('Dw/dwMission.h', r'^struct dwMissionObjective$'),
    ('Dw/dwMission.cpp', r'^extern "C" int dwMission_CheckObjectives\('),
    ('Dw/dwWorkshopDroidEditor.cpp', r'^int dwWorkshopDroidEditor::PaintPickedPart\('),
    ('Dw/dwCog.c', r'^static void dwCog_PushLaserId\('),
)
VERBS = ('addlaser', 'addbeam', 'getlaserid', 'removelaser')


def production():
    parts = []
    for path, marker in BLOCKS:
        block = extract_block((SRC / path).read_text(encoding='utf-8'), marker, marker)
        parts.append(block + (';' if block.startswith('struct') else ''))
    cog = (SRC / 'Dw/dwCog.c').read_text(encoding='utf-8')
    table = []
    for verb in VERBS:
        name = unique_match(r'sithCog_RegisterFunction\(sithCog_g_pSymbolTable, (\w+),\s*"' + verb + r'"\)',
                            cog, f'registration of {verb}')[1]
        parts.append(extract_block(cog, r'^void ' + name + r'\(', name))
        table.append(f'    {{"{verb}", {name}}},')
    parts.append('struct Verb { const char* pName; void (*pfRun)(sithCog*); };')
    parts.append('static const Verb aVerbs[] = {\n' + '\n'.join(table) + '\n};')
    # The follow camera is selected before its own definition in the engine's headers.
    return 'int sithCamera_SetCurrentCamera(SithCamera *pCamera);\n' + '\n'.join(parts) + '\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'c++'))
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    flags = ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-O1', '-g']
    if args.sanitize:
        flags.extend(['-fsanitize=address,undefined', '-fno-sanitize-recover=all'])
    with tempfile.TemporaryDirectory(prefix='openjkdf2-droidworks-missions-') as directory:
        work = Path(directory)
        (work / 'droidworks_missions_production.inc').write_text(production(), encoding='utf-8')
        shutil.copyfile(SRC / 'Tests/droidworks_missions_test.cpp', work / 'test.cpp')
        binary = work / ('test.exe' if os.name == 'nt' else 'test')
        subprocess.run([args.cxx, *flags, 'test.cpp', '-o', str(binary)], cwd=work, check=True, timeout=120)
        subprocess.run([str(binary)], cwd=work, check=True, timeout=60)


if __name__ == '__main__':
    main()
