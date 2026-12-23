#!/bin/sh
# Builds and runs campaign-movers-test.c on this tree's own code: lifts, doors, water and
# whatever else goes from stop to stop, in the game of a campaign's host and in a guest's.
# What can't be compiled on its own is cut out of the sources.
#
#   sh packaging/wasm/test/campaign-movers-test.sh
set -eu

top=$(cd "$(dirname "$0")/../../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
echo 'extern struct HostServices* pSithHS;' > "$out/globals.h"

# Prints src/$1 from the line that starts with $2 (not a declaration) to the "}" that ends it.
cut_out() {
    awk -v a="$2" '!p && index($0, a) == 1 && !/;[ \t]*$/ { p = 1 } p { print } p && /^}/ { done = 1; exit } END { exit !done }' "$top/src/$1" ||
        { echo "campaign-movers-test.sh: no \"$2\" in src/$1" >&2; exit 1; }
}
{
    cut_out World/sithThing.c 'SithThing* sithThing_GetGuidThing('
    cut_out World/sithThing.c 'int sithThing_CanSync('
    cut_out World/sithThing.c 'int sithThing_DetachThing('
    cut_out World/sithThing.c 'void sithThing_DetachAttachedThings('
    cut_out World/sithThing.c 'void sithThing_AttachThingToThingFace('
    cut_out World/sithThing.c 'void sithThing_AttachThingToThing('
    cut_out Dss/sithDSSThing.c 'static void sithDSSThing_ExtractSentAngles('
    cut_out Dss/sithDSSThing.c 'void sithDSSThing_MoveToPos('
    cut_out Dss/sithDSSThing.c 'void sithDSSThing_Pos('
    cut_out Dss/sithDSSThing.c 'int sithDSSThing_ProcessPos('
    cut_out Dss/sithDSSThing.c 'void sithDSSThing_Attachment('
    cut_out Dss/sithDSSThing.c 'int sithDSSThing_ProcessAttachment('
    cut_out Dss/sithDSSThing.c 'void sithDSSThing_FullDescription('
    cut_out Dss/sithDSSThing.c 'int sithDSSThing_ProcessFullDescription('
    cut_out Dss/sithDSSThing.c 'void sithDSSThing_PathMove('
    cut_out Dss/sithDSSThing.c 'int sithDSSThing_ProcessPathMove('
    cut_out Gameplay/jkCoop.c 'int jkCoop_GoesOnFromStart('
    cut_out Gameplay/jkCoop.c 'void jkCoop_SendAttachedTo('
    cut_out Cog/sithCogFunctionThing.c 'static void sithCogFunctionThing_PathMove('
    for verb in MoveToFrame SkipToFrame RotatePivot StopThing; do cut_out Cog/sithCogFunctionThing.c "void sithCogFunctionThing_$verb("; done
} > "$out/movers.inc"

build() {
    "$@" -std=gnu11 -Wall -Werror -Wno-unused -Wno-parentheses -Wno-strict-aliasing -Wno-array-bounds -fno-strict-aliasing \
        -DPLATFORM_WSRELAY -DQOL_IMPROVEMENTS -DNO_JK_MMAP -DLINUX -DSTDSOUND_OPENAL -I"$top/src" -I"$out" \
        "$top/packaging/wasm/test/campaign-movers-test.c" "$top/src/World/sithTrackThing.c" \
        "$top/src/Primitives/rdMatrix.c" "$top/src/Primitives/rdVector.c" "$top/src/Primitives/rdMath.c" "$top/src/General/stdMath.c" -lm -o "$out/test"
    ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 "$out/test"
}
build "${CC:-cc}" -O2
build "${CC:-cc}" -O1 -g -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=all -fno-omit-frame-pointer
