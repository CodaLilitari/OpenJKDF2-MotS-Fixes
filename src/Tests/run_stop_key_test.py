#!/usr/bin/env python3
"""Exercise remote STOPKEY selection with synthetic tracks and the production receiver."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from run_cog_locality_test import extract_block, find_compiler

SOURCE = Path(__file__).resolve().parents[1] / 'Dss' / 'sithDSSThing.c'

FIXTURE = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#define RDPUPPET_MAX_TRACKS 4
typedef struct { int status, field_130; const char *keyframe; } rdPuppetTrack;
typedef struct { rdPuppetTrack aTracks[RDPUPPET_MAX_TRACKS]; } rdPuppet;
typedef struct { struct { rdPuppet *puppet; } renderData; } SithThing;
typedef struct { int ids[2]; float fade; } SithMessage;
#define NETMSG_IN_START(msg) int cursor = 0
#define NETMSG_POPS32() (pMsg->ids[cursor++])
#define NETMSG_POPF32() (pMsg->fade)

static rdPuppet puppet;
static SithThing actor = {{&puppet}};
static SithThing *sithThing_GetGuidThing(int guid) { return guid == 42 ? &actor : NULL; }
static int stopped;
static float duration;
static int sithPuppet_StopKey(rdPuppet *target, int track, float fade)
{
    assert(target == &puppet && stopped == -1);
    stopped = track;
    duration = fade;
    return 1;
}
"""

CASES = r"""
static void check(const char *name, rdPuppetTrack first, rdPuppetTrack last, float fade, int expected)
{
    SithMessage msg = {{42, 100}, fade};
    puppet.aTracks[0] = first;
    puppet.aTracks[RDPUPPET_MAX_TRACKS - 1] = last;
    stopped = -1;
    duration = -1.0f;
    assert(sithDSSThing_ProcessStopKey(&msg) == 1);
    if (stopped != expected)
        fprintf(stderr, "%s: expected slot %d, got %d\n", name, expected, stopped);
    assert(stopped == expected && (expected < 0 || duration == fade));
}

int main(void)
{
    // A sender can reclaim its fading slot while the receiver has a free
    // slot elsewhere. The two local tracks now share the same wire ID.
    rdPuppetTrack retired = {0, 100, NULL};
    rdPuppetTrack fading = {3 | 8, 100, "old"};
    rdPuppetTrack live = {3, 100, "new"};
    rdPuppetTrack starting = {3 | 4, 100, "starting"};
    rdPuppetTrack other = {3, 101, "unrelated"};
    int last = RDPUPPET_MAX_TRACKS - 1;
    check("retired before live", retired, live, 0.095f, last);
    check("fading before live", fading, live, 0.0f, last);
    check("fading before fade-in", fading, starting, 0.095f, last);
    check("live before fading", live, fading, 0.0f, 0);
    check("only fading", fading, other, 0.0f, 0);
    check("only retired", retired, other, 0.0f, -1);
    check("other ID", other, live, 0.095f, last);
    check("unknown ID", other, other, 0.0f, -1);
    check("first live match", live, starting, 0.0f, 0);
    puts("PASS remote STOPKEY selection");
    return 0;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cc', default=os.environ.get('CC'))
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    body = extract_block(SOURCE.read_text(encoding='utf-8'),
                         r'^int sithDSSThing_ProcessStopKey\(', 'remote STOPKEY')
    with tempfile.TemporaryDirectory(prefix='stop-key-') as work:
        src = Path(work) / 'test.c'
        exe = Path(work) / ('test.exe' if os.name == 'nt' else 'test')
        src.write_text(FIXTURE + body + '\n' + CASES, encoding='utf-8')
        flags = ['-std=c11', '-Wall', '-Wextra', '-Werror']
        if args.sanitize:
            flags += ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']
        subprocess.run([find_compiler(args.cc), *flags, src, '-o', exe], cwd=work,
                       check=True, timeout=30)
        subprocess.run([exe], cwd=work, check=True, timeout=10)


if __name__ == '__main__':
    main()
