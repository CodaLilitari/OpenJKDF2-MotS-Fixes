#!/usr/bin/env python3
"""Exercise actual static and level projectile lookup functions without game assets."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from run_cog_locality_test import extract_block, find_compiler

ROOT = Path(__file__).resolve().parents[2]


def run(cc, ubsan):
    net = (ROOT / 'src/Dss/sithDSSThing.c').read_text(encoding='utf8')
    world = (ROOT / 'src/World/sithTemplate.c').read_text(encoding='utf8')
    lookup = extract_block(world, r'^SithThing\* sithTemplate_GetTemplateByIndex\(', 'world template lookup')
    projectile = extract_block(net, r'^static SithThing\* sithDSSThing_GetFireTemplate\(', 'projectile lookup')
    for name in ('sithDSSThing_ProcessFire', 'sithDSSThing_ProcessMOTSNew2'):
        handler = extract_block(net, '^int ' + name + r'\(', name)
        if handler.count('sithDSSThing_GetFireTemplate(') != 1:
            raise RuntimeError(name + ' must resolve its projectile through the checked lookup')
    header = (ROOT / 'src/World/sithWeapon.h').read_text(encoding='utf8')
    flag, = [line for line in header.splitlines() if line.startswith('#define SITH_FIRE_SYNC_STATIC_TEMPLATE ')]
    flags = ['-std=c11', '-Wall', '-Wextra', '-Werror']
    if ubsan:
        flags += ['-fsanitize=undefined', '-fno-sanitize-recover=all']
    with tempfile.TemporaryDirectory(prefix='openjkdf2-fire-template-') as directory:
        work = Path(directory)
        (work / 'fire_template_functions.inc').write_text(flag + '\n' + lookup + '\n' + projectile + '\n', encoding='utf8')
        test = Path(__file__).with_name('fire_template_test.c')
        binary = work / 'fire_template_test'
        subprocess.run([cc, *flags, '-I', str(work), str(test), '-o', str(binary)], check=True, timeout=60)
        subprocess.run([str(binary)], check=True, timeout=15)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cc', default=os.environ.get('CC'))
    parser.add_argument('--ubsan', action='store_true')
    args = parser.parse_args()
    run(find_compiler(args.cc), args.ubsan)
