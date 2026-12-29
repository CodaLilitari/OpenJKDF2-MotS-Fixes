#!/usr/bin/env python3
"""Test that a live swing is posed for every step, without game assets.

Requires a native GCC or Clang compiler. The production body of
jkSaber_UpdateCollision (src/Gameplay/jkSaber.c) is extracted into a temporary
directory and compiled with saber_pose_test.c. The negative controls each change one
decision of the production text and must fail the check that covers it. This is
not a rendering or multiplayer test.
"""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from run_cog_locality_test import extract_block, find_compiler

ROOT = Path(__file__).resolve().parents[2]
SABER = ROOT / 'src/Gameplay/jkSaber.c'
FUNCTION = r'^void jkSaber_UpdateCollision\('
LIVE = '(player->jkFlags & JKFLAG_SABERDAMAGE) && playerInfo->saberCollideInfo.field_1A4)'

# (name, production text, replacement, a check that must then fail)
CONTROLS = (
    ('once-per-drawn-frame', LIVE, LIVE[:-1] + ' && 0)', 'lag < 0.0005f'),
    ('pose-without-a-cut', LIVE, '(player->jkFlags & JKFLAG_SABERDAMAGE))', 'g_numPoses == 3'),
    ('rebuild-for-second-blade', '!bSecondary', '1', 'g_numPoses == i + 1'),
    ('skip-second-blade', 'if ( !(player->jkFlags & JKFLAG_SABERDAMAGE) )',
     'if ( bSecondary || !(player->jkFlags & JKFLAG_SABERDAMAGE) )', 'g_testedJoint == 6'),
)


def run(cc, sanitize):
    original = SABER.read_bytes()
    source = original.decode('utf-8').replace('\r\n', '\n')
    production = extract_block(source, FUNCTION, 'jkSaber_UpdateCollision')
    flags = ['-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-variable',
             '-Wno-sign-compare']
    env = os.environ.copy()
    if sanitize:
        flags += ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
        env['ASAN_OPTIONS'] = 'detect_leaks=1:halt_on_error=1'
        env['UBSAN_OPTIONS'] = 'halt_on_error=1:print_stacktrace=1'
    with tempfile.TemporaryDirectory(prefix='openjkdf2-saberpose-') as directory:
        work = Path(directory)
        shutil.copyfile(Path(__file__).with_name('saber_pose_test.c'), work / 'saber_pose_test.c')
        for control in (None,) + CONTROLS:
            name, text = 'current', production
            if control:
                name, old, new, _ = control
                if text.count(old) != 1:
                    raise RuntimeError(f'{name}: production text changed; review the negative control')
                text = text.replace(old, new)
            (work / 'actual_saber.inc').write_text(text + '\n', encoding='utf-8')
            binary = work / (name + ('.exe' if os.name == 'nt' else ''))
            compiled = subprocess.run([cc, 'saber_pose_test.c', *flags, '-o', str(binary), '-lm'],
                                      cwd=work, env=env, capture_output=True, text=True, timeout=180)
            if compiled.returncode:
                raise RuntimeError(name + ' compile:\n' + compiled.stdout + compiled.stderr)
            result = subprocess.run([str(binary)], cwd=work, env=env,
                                    capture_output=True, text=True, timeout=60)
            if control:
                if result.returncode != 1 or control[3] not in result.stderr:
                    raise RuntimeError(f'Negative control {name} did not fail its check:\n'
                                       + result.stdout + result.stderr)
                print(f'PASS rejected {name}')
            elif result.returncode:
                raise RuntimeError(name + ':\n' + result.stdout + result.stderr)
            else:
                print(result.stdout, end='')
    if SABER.read_bytes() != original:
        raise RuntimeError('Production source changed during test')
    print('SHA256', hashlib.sha256(original).hexdigest(), SABER.relative_to(ROOT).as_posix())
    print('PASS ASan+UBSan enabled' if sanitize else 'PASS unsanitized run')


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
