#!/bin/sh
# Builds and runs campaign-late-join-test.c on this tree's own code: a campaign's
# guest starts a level that the host has already been through. Its own scripts must
# not put back what the host opened, used, moved or switched off. The functions are
# cut out of the sources, which can't be compiled on their own.
#
#   sh packaging/wasm/test/campaign-late-join-test.sh
set -eu

top=$(cd "$(dirname "$0")/../../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
touch "$out/globals.h"

# Prints src/$1 from the line that starts with $2 (not a declaration) to the "}" that ends it.
cut_out() {
    awk -v a="$2" '!p && index($0, a) == 1 && !/;[ \t]*$/ { p = 1 } p { print } p && /^}/ { done = 1; exit } END { exit !done }' "$top/src/$1" ||
        { echo "campaign-late-join-test.sh: no \"$2\" in src/$1" >&2; exit 1; }
}
{
    cut_out World/sithSurface.c 'void sithSurface_HideSectorAdjoin('
    cut_out World/sithSurface.c 'void sithSurface_ShowSectorAdjoin('
    cut_out World/sithSurface.c 'int sithSurface_StopAnim('
    cut_out World/sithSurface.c 'rdSurface* sithSurface_GetByIdx('
    cut_out World/sithSurface.c 'rdSurface* sithSurface_GetRdSurface('
    cut_out World/sithSurface.c 'rdSurface* sithSurface_SurfaceAnim('
    cut_out World/sithSurface.c 'rdSurface* sithSurface_Alloc('
    cut_out World/sithSurface.c 'rdSurface* sithSurface_SurfaceLightAnim('
    cut_out World/sithSurface.c 'rdSurface* sithSurface_SetSectorLight('
    cut_out World/sithSurface.c 'rdSurface* sithSurface_SetThingLight('
    cut_out World/sithSurface.c 'void sithSurface_Tick('
    cut_out World/sithSurface.c 'void sithSurface_SyncSurfaces('
    cut_out World/sithSurface.c 'void sithSurface_SyncSurface('
    cut_out World/sithSurface.c 'void sithSurface_SyncFullTo('
    cut_out World/sithSurface.c 'void sithSurface_SyncFull('
    cut_out World/sithSector.c 'void sithSector_ShowSectorAdjoins('
    cut_out World/sithSector.c 'void sithSector_HideSectorAdjoins('
    cut_out World/sithSector.c 'void sithSector_SyncSectors('
    cut_out World/sithSector.c 'void sithSector_SyncSector('
    cut_out World/sithThing.c 'int sithThing_CanSync('
    cut_out World/sithThing.c 'SithThing* sithThing_GetGuidThing('
    for message in SurfaceStatus SectorStatus SectorFlags; do
        cut_out Dss/sithDSS.c "void sithDSS_$message("
        cut_out Dss/sithDSS.c "int sithDSS_Process$message("
    done
    cut_out Dss/sithDSS.c 'void sithDSS_AnimStatus('
    cut_out Dss/sithDSS.c 'int sithDSS_ProcessAnimStatus('
    cut_out Cog/sithCogFunction.c 'void sithCogFunction_SurfaceAnim('
    cut_out Cog/sithCogFunction.c 'void sithCogFunction_StopSurfaceAnim('
    cut_out Cog/sithCogFunction.c 'void sithCogFunction_StopAnim('
    cut_out Cog/sithCogFunctionSurface.c 'void sithCogFunctionSurface_SlideWall('
    cut_out Cog/sithCogFunctionSurface.c 'void sithCogFunctionSurface_SetSurfaceLight('
    cut_out Cog/sithCogFunctionSector.c 'void sithCogFunctionSector_SetSectorLight('
    cut_out Cog/sithCogFunctionThing.c 'void sithCogFunctionThing_ThingLightAnim('
    # All that is kept while the scripts start a level, from its first structure on.
    awk '/^typedef struct jkCoopKeptSurface/ { p = 1 } p { print } /^void jkCoop_SettleLevel\(/ { last = 1 } last && /^}/ { exit }' "$top/src/Gameplay/jkCoop.c"
    cut_out Main/sithMain.c 'void sithOpenPostProcess('
} > "$out/late-join.inc"
grep -q jkCoop_SettleLevel "$out/late-join.inc"

build() {
    "$@" -std=gnu11 -Wall -Werror -Wno-unused -Wno-parentheses -Wno-strict-aliasing -fno-strict-aliasing \
        -DPLATFORM_WSRELAY -DQOL_IMPROVEMENTS -DNO_JK_MMAP -DLINUX -DSTDSOUND_OPENAL -I"$top/src" -I"$out" \
        "$top/packaging/wasm/test/campaign-late-join-test.c" -lm -o "$out/test"
    ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 "$out/test"
}
build "${CC:-cc}" -O2
build "${CC:-cc}" -O1 -g -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=all -fno-omit-frame-pointer
