#!/bin/sh
# Builds and runs campaign-enemies-test.c on this tree's own code: what a campaign's guest is
# told of the enemies that the host's scripts make and send about. The code is cut out of the
# sources.
#
#   sh packaging/wasm/test/campaign-enemies-test.sh
set -eu

top=$(cd "$(dirname "$0")/../../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
echo 'extern struct HostServices* pSithHS;' > "$out/globals.h"

# Prints src/$1 from the line that starts with $2 (not a declaration) to the "}" that ends it.
cut_out() {
    awk -v a="$2" '!p && index($0, a) == 1 && !/;[ \t]*$/ { p = 1 } p { print } p && /^}/ { done = 1; exit } END { exit !done }' "$top/src/$1" ||
        { echo "campaign-enemies-test.sh: no \"$2\" in src/$1" >&2; exit 1; }
}
{
    cut_out World/sithThing.c 'SithThing* sithThing_GetGuidThing('
    cut_out World/sithThing.c 'int sithThing_CanSync('
    cut_out World/sithThing.c 'void sithThing_SyncThing('
    cut_out World/sithThing.c 'void sithThing_SyncThings('
    cut_out Dss/sithDSSThing.c 'static int sithDSSThing_RemovedGuidOp('
    cut_out Dss/sithDSSThing.c 'void sithDSSThing_CreateThing('
    cut_out Dss/sithDSSThing.c 'int sithDSSThing_ProcessCreateThing('
    cut_out Cog/sithCogFunctionThing.c 'static int sithCogFunctionThing_ShouldSkipCoopClientCreate('
    cut_out Cog/sithCogFunctionThing.c 'void sithCogFunctionThing_CreateThing('
    cut_out Cog/sithCogFunctionThing.c 'void sithCogFunctionThing_DestroyThing('
    cut_out AI/sithAI.c 'void sithAI_Process('
} > "$out/enemies.inc"

build() {
    "$@" -std=gnu11 -Wall -Werror -Wno-unused -Wno-parentheses -Wno-strict-aliasing -Wno-array-bounds -fno-strict-aliasing \
        -DPLATFORM_WSRELAY -DQOL_IMPROVEMENTS -DNO_JK_MMAP -DLINUX -DSTDSOUND_OPENAL -I"$top/src" -I"$out" \
        "$top/packaging/wasm/test/campaign-enemies-test.c" \
        "$top/src/Primitives/rdMatrix.c" "$top/src/Primitives/rdVector.c" "$top/src/Primitives/rdMath.c" "$top/src/General/stdMath.c" -lm -o "$out/test"
    ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 "$out/test"
}
build "${CC:-cc}" -O2
build "${CC:-cc}" -O1 -g -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=all -fno-omit-frame-pointer
