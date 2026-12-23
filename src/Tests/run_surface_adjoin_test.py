#!/usr/bin/env python3
"""Ask the production GetSurfaceAdjoin about a portal, a solid wall and an adjoin that leads nowhere."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from run_cog_locality_test import extract_block, find_compiler

SOURCE = Path(__file__).resolve().parents[1] / 'Cog' / 'sithCogFunctionSurface.c'

FIXTURE = r"""
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct SithSurface SithSurface;
typedef struct SithSurfaceAdjoin
{
    struct SithSurfaceAdjoin *mirror;
    SithSurface *surface;
} SithSurfaceAdjoin;
struct SithSurface
{
    int32_t index;
    SithSurfaceAdjoin *pAdjoin;
};
typedef struct { int unused; } sithCog;

static SithSurface *asked;
static int32_t answer;
static int answers;

static SithSurface *sithCogExec_PopSurface(sithCog *pCog)
{
    (void)pCog;
    return asked;
}

static void sithCogExec_PushInt(sithCog *pCog, int32_t value)
{
    (void)pCog;
    answer = value;
    ++answers;
}
"""

CASES = r"""
static void check(const char *name, SithSurface *surface, int32_t expected)
{
    sithCog cog = {0};
    asked = surface;
    answers = 0;
    sithCogFunctionSurface_GetSurfaceAdjoin(&cog);
    if (answers != 1 || answer != expected)
        fprintf(stderr, "%s: expected one answer, %d; got %d, the last one %d\n", name, expected, answers, answer);
    assert(answers == 1 && answer == expected);
}

int main(void)
{
    // Two rooms with a doorway between them, and one of their walls.
    SithSurfaceAdjoin here, there;
    SithSurface door = {4, &here}, otherSide = {19, &there}, wall = {5, NULL};
    here = (SithSurfaceAdjoin){&there, &door};
    there = (SithSurfaceAdjoin){&here, &otherSide};
    check("doorway", &door, 19);
    check("doorway, from the other side", &otherSide, 4);
    check("solid wall", &wall, -1);
    check("no surface", NULL, -1);

    // The level lists the mirror adjoin, but no surface uses it.
    there.surface = NULL;
    check("adjoin that leads nowhere", &door, -1);
    puts("PASS GetSurfaceAdjoin");
    return 0;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cc', default=os.environ.get('CC'))
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    body = extract_block(SOURCE.read_text(encoding='utf-8'),
                         r'^void sithCogFunctionSurface_GetSurfaceAdjoin\(', 'GetSurfaceAdjoin')
    with tempfile.TemporaryDirectory(prefix='surface-adjoin-') as work:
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
