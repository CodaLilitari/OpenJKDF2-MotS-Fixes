#!/bin/sh
# Exercise the production shared starts and spawn picker without any game assets.
set -eu
top=$(cd "$(dirname "$0")/../../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
touch "$out/globals.h"
{
    sed -n '/^static void sithThing_AddSharedStarts(/,/^}/p' "$top/src/World/sithThing.c"
    sed -n '/^void sithPlayer_PlacePlayers(/,/^}/p' "$top/src/Gameplay/sithPlayer.c"
    sed -n '/^int sithMulti_GetSpawnIdx(/,/^}/p' "$top/src/Dss/sithMulti.c"
} > "$out/starts.inc"

"${CC:-cc}" -std=gnu11 -O2 -DPLATFORM_WSRELAY -DQOL_IMPROVEMENTS -DNO_JK_MMAP -DLINUX \
    -DSTDSOUND_OPENAL -I"$top/src" -I"$out" "$top/packaging/wasm/test/shared-starts-test.c" \
    -o "$out/shared-starts"
"$out/shared-starts"
