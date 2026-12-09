#!/usr/bin/env python3
"""Test the dual-saber helper and the keyretarget.dat key swap without game assets.

Requires a native GCC or Clang compiler. The production bodies of the helper
(src/World/jkPlayer.c), the matrix code it uses (src/Primitives/rdMatrix.c) and
the key swap (src/Engine/sithKeyRetarget.c) are extracted into a temporary
directory and compiled with dual_saber_test.c. Four negative controls each
remove one decision from the production text and must fail the checks that
cover it. This is not a rendering or multiplayer test.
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
PLAYER = 'src/World/jkPlayer.c'
MATRIX = 'src/Primitives/rdMatrix.c'
SWAP = 'src/Engine/sithKeyRetarget.c'
PATHS = (PLAYER, MATRIX, SWAP)

HELPERS = (r'^int jkPlayer_HasSecondHilt\(', r'^static int jkPlayer_GetFistSpan\(',
           r'^flex_t jkPlayer_GetGripOffset\(', r'^int jkPlayer_HasReverseGrip\(',
           r'^rdMatrix34\* jkPlayer_GripMatrix\(', r'^rdMatrix34\* jkPlayer_JointMatrix\(')
MATRICES = (r'^void rdMatrix_BuildTranslate34\(', r'^void rdMatrix_Copy34\(',
            r'^void rdMatrix_Multiply34\(', r'^void rdMatrix_PostMultiply34\(',
            r'^void rdMatrix_PostTranslate34\(')

# (name, file, production text, replacement, a check that must then fail)
CONTROLS = (
    ('any-left-joint', PLAYER, 'return (l >= 5 && !__strcmpi(pName + (l - 5), "lhand"));',
     'return (l >= 5);', 'jkPlayer_HasSecondHilt(&g_player) == 0'),
    ('no-parent-pivot', PLAYER, '    rdMatrix_PostTranslate34(&local, &negPivot);\n', '',
     'NEAR(out.scale.y, 2.05 - 0.01)'),
    ('swap-keeps-file-name', SWAP, '            stdString_SafeStrCopy(pKeyframe->name, name, 32);\n', '',
     'strcmp(kf.name, "sbx_twin.key")'),
    ('swap-with-options', SWAP, 'if (bOwnSection && bPlain && pSwaps->numSwaps < RT_MAX_KEYS)',
     'if (bOwnSection && (bPlain || 1) && pSwaps->numSwaps < RT_MAX_KEYS)',
     'sithKeyRetarget_FindSwap("a.key") == NULL'),
)


def fragments(sources):
    player = '\n\n'.join(extract_block(sources[PLAYER], m, m) for m in HELPERS)
    matrix = '\n\n'.join(extract_block(sources[MATRIX], m, m) for m in MATRICES)
    swap = '\n'.join(line for line in sources[SWAP].split('\n') if not line.startswith('#include'))
    return {'actual_jkplayer.inc': player, 'actual_matrix.inc': matrix, 'actual_keyswap.inc': swap}


def run(cc, sanitize):
    inputs = {name: (ROOT / name).read_bytes() for name in PATHS}
    sources = {name: data.decode('utf-8').replace('\r\n', '\n') for name, data in inputs.items()}
    flags = ['-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
             '-D_DEFAULT_SOURCE', '-lm']
    env = os.environ.copy()
    if sanitize:
        flags += ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
        env['ASAN_OPTIONS'] = 'detect_leaks=1:halt_on_error=1'
        env['UBSAN_OPTIONS'] = 'halt_on_error=1:print_stacktrace=1'
    with tempfile.TemporaryDirectory(prefix='openjkdf2-dualsaber-') as directory:
        work = Path(directory)
        shutil.copyfile(Path(__file__).with_name('dual_saber_test.c'), work / 'dual_saber_test.c')
        cases = [('current', None)] + [(c[0], c) for c in CONTROLS]
        for name, control in cases:
            mutated = dict(sources)
            if control:
                _, path, old, new, _ = control
                if mutated[path].count(old) != 1:
                    raise RuntimeError(f'{name}: production text changed; review the negative control')
                mutated[path] = mutated[path].replace(old, new)
            for fname, text in fragments(mutated).items():
                (work / fname).write_text(text + '\n', encoding='utf-8')
            binary = work / (name + ('.exe' if os.name == 'nt' else ''))
            compiled = subprocess.run([cc, 'dual_saber_test.c', *flags, '-o', str(binary)],
                                      cwd=work, env=env, capture_output=True, text=True, timeout=180)
            if compiled.returncode:
                raise RuntimeError(name + ' compile:\n' + compiled.stdout + compiled.stderr)
            result = subprocess.run([str(binary)], cwd=work, env=env,
                                    capture_output=True, text=True, timeout=60)
            if control:
                if result.returncode != 1 or control[4] not in result.stderr:
                    raise RuntimeError(f'Negative control {name} did not fail its check:\n'
                                       + result.stdout + result.stderr)
                print(f'PASS rejected {name}')
            elif result.returncode:
                raise RuntimeError(name + ':\n' + result.stdout + result.stderr)
            else:
                print(result.stdout, end='')
    for name, original in inputs.items():
        if (ROOT / name).read_bytes() != original:
            raise RuntimeError('Production source changed during test: ' + name)
        print('SHA256', hashlib.sha256(original).hexdigest(), name)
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
