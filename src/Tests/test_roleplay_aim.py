#!/usr/bin/env python3
"""Exercise the actual player-roleplay predicates and the actor's joint aim handler."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

here = Path(__file__).resolve().parent
p = argparse.ArgumentParser()
p.add_argument('--source', type=Path, default=here.parents[1])
p.add_argument('--actor-source', type=Path)
p.add_argument('--cc', default='cc')
a = p.parse_args()
source = a.source / 'src'
inputs = [(source/'Gameplay/jkRoleplay.c', ['jkRoleplay_ShouldLockTorsoPitch','jkRoleplay_IsSeatedSwivelAllowed']),
          (a.actor_source or source/'World/sithActor.c', ['sithActor_SetHeadPYR'])]
with tempfile.TemporaryDirectory(prefix='roleplay-aim-') as tmp:
    top = Path(tmp)
    handlers = []
    for filename, names in inputs:
        raw = filename.read_text('utf-8-sig')
        for name in names:
            pattern = rf'^(?:int|void) {name}\([^\n]*\)\n\{{[\s\S]*?^\}}'
            match = re.search(pattern, raw, re.M)
            if match is None:
                raise RuntimeError(f'Cannot find {name} in {filename}')
            handlers.append(match.group())
    (top/'roleplay_aim.inc').write_text('\n\n'.join(handlers), encoding='utf-8')
    (top/'globals.h').write_text('extern struct HostServices* rdroid_g_pHS;\nextern int rdroid_frameTrue;\n')
    exe = str(top/'roleplay_aim_test')
    subprocess.run([a.cc,'-std=gnu11','-O1','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer',
                    '-DPLATFORM_WSRELAY','-DQOL_IMPROVEMENTS','-DNO_JK_MMAP','-DLINUX','-DSTDSOUND_OPENAL',
                    '-I'+str(source),'-I'+tmp,str(here/'test_roleplay_aim.c'),'-lm','-o',exe],check=True)
    raise SystemExit(subprocess.run([exe]).returncode)
