#!/bin/sh
# Round-trip the Watch snapshot and catch-up through the engine's DSS and puppet code.
set -eu
top=$(cd "$(dirname "$0")/../../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
printf '%s\n' 'extern struct HostServices* rdroid_g_pHS;' 'extern int rdroid_frameTrue;' > "$out/globals.h"
extract() {
    file=$1
    shift
    for fn do
        awk -v name="$fn(" '
            /^[a-zA-Z]/ && index($0,name) && !/;[[:space:]]*$/ {copy=1}
            copy {print}
            copy && /^}/ {found=1; exit}
            END {if (!found) exit 1}
        ' "$top/src/$file" >> "$out/handlers.inc"
    done
}
relay=Platform/Networking/WSRelay/stdComm_WSRelay.c
sed -n '/^#define WSRELAY_VIEW_LOOKS_MAX/,/^static int wsrelay_viewLooksAt/p;
    /^typedef struct wsrelayViewPose {/,/^static wsrelayViewPose wsrelay_viewPoses/p' \
    "$top/src/$relay" > "$out/handlers.inc"
extract Gameplay/jkRoleplay.c jkRoleplay_ShouldLockTorsoPitch jkRoleplay_IsSeatedSwivelAllowed
extract World/sithActor.c sithActor_SetHeadPYR
extract Engine/sithPuppet.c sithPuppet_PlayKey sithPuppet_StopKey
extract Dss/sithDSSThing.c sithDSSThing_PlayKey sithDSSThing_StopKey sithDSSThing_ProcessPlayKey sithDSSThing_ProcessStopKey
extract Dss/sithMulti.c sithMulti_FeedPlayerPose
extract "$relay" wsrelay_PlayerSlot wsrelay_ViewerUpdatePose wsrelay_ViewerNextLooks
cc -std=gnu11 -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections -fno-strict-aliasing \
    -DPLATFORM_WSRELAY -DQOL_IMPROVEMENTS -DNO_JK_MMAP -DLINUX -DSTDSOUND_OPENAL \
    -I"$top/src" -I"$out" "$top/packaging/wasm/test/roleplay-watch-test.c" \
    "$top/src/Engine/rdPuppet.c" "$top/src/Gameplay/jkRoleplayPure.c" -lm -o "$out/test"
"$out/test"
