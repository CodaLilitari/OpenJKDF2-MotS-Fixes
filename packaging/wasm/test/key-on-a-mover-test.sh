#!/bin/sh
# Builds and runs key-on-a-mover-test.c on this tree's own code: a level's script plays a key
# on something that otherwise goes from stop to stop, in the host's game and in another's.
# What can't be compiled on its own is cut out of the sources.
#
#   sh packaging/wasm/test/key-on-a-mover-test.sh
set -eu

top=$(cd "$(dirname "$0")/../../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
echo 'extern struct HostServices* pSithHS;' > "$out/globals.h"

# Prints src/$1 from the line that starts with $2 (not a declaration) to the "}" that ends it.
cut_out() {
    awk -v a="$2" '!p && index($0, a) == 1 && !/;[ \t]*$/ { p = 1 } p { print } p && /^}/ { done = 1; exit } END { exit !done }' "$top/src/$1" ||
        { echo "key-on-a-mover-test.sh: no \"$2\" in src/$1" >&2; exit 1; }
}
{
    cut_out Dss/sithDSSThing.c 'void sithDSSThing_PlayKey('
    cut_out Dss/sithDSSThing.c 'int sithDSSThing_ProcessPlayKey('
    cut_out Dss/sithDSSThing.c 'void sithDSSThing_StopKey('
    cut_out Dss/sithDSSThing.c 'int sithDSSThing_ProcessStopKey('
    cut_out Dss/sithDSS.c 'void sithDSS_PuppetStatus('
    cut_out Dss/sithDSS.c 'int sithDSS_ProcessPuppetStatus('
    cut_out Gameplay/jkCoop.c 'void jkCoop_SendRunningKeysTo('
    cut_out Cog/sithCogFunctionThing.c 'void sithCogFunctionThing_PlayKey('
    cut_out Engine/sithPuppet.c 'void sithPuppet_UpdatePuppet('
} > "$out/keys.inc"

build() {
    "$@" -std=gnu11 -Wall -Werror -Wno-unused -Wno-parentheses -Wno-strict-aliasing -Wno-array-bounds -fno-strict-aliasing \
        -DPLATFORM_WSRELAY -DQOL_IMPROVEMENTS -DNO_JK_MMAP -DLINUX -DSTDSOUND_OPENAL -I"$top/src" -I"$out" \
        "$top/packaging/wasm/test/key-on-a-mover-test.c" "$top/src/World/sithTrackThing.c" \
        "$top/src/Primitives/rdMatrix.c" "$top/src/Primitives/rdVector.c" "$top/src/Primitives/rdMath.c" "$top/src/General/stdMath.c" -lm -o "$out/test"
    ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 "$out/test"
}
build "${CC:-cc}" -O2
build "${CC:-cc}" -O1 -g -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=all -fno-omit-frame-pointer
