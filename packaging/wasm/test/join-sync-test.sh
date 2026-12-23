#!/bin/sh
# Builds and runs join-sync-test.c: a host's game sends a level to a joiner's,
# with this tree's own code for it cut out of src/.
#
#   sh packaging/wasm/test/join-sync-test.sh
set -eu

top=$(cd "$(dirname "$0")/../../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

touch "$out/globals.h"

python3 - "$top/src" "$out" <<'PY'
import pathlib
import re
import sys

src = pathlib.Path(sys.argv[1])
out = pathlib.Path(sys.argv[2])


def read_src(rel):
    return (src / rel).read_text(encoding="utf-8")


def cut(text, header):
    """One function: from the line that starts with header, up to its closing brace."""
    found = [m for m in re.finditer("^" + re.escape(header) + r"[^;{]*\{", text, re.MULTILINE)]
    if len(found) != 1:
        raise RuntimeError(f"{len(found)} functions start with {header}")
    return text[found[0].start() : text.index("\n}", found[0].end()) + 2]


multi = read_src("Dss/sithMulti.c")
dss = read_src("Dss/sithDSS.c")
dssthing = read_src("Dss/sithDSSThing.c")
thing = read_src("World/sithThing.c")
sector = read_src("World/sithSector.c")

notes = multi.index("#define JOINER_NOTES")
end = cut(multi, "static void sithMulti_JoinerCatchUp(")
# How the host starts to send the level, at the end of its answer to a join request.
request = cut(multi, "int sithMulti_ProcessJoinRequest(")
first = request.index("            sithNet_bNeedsFullThingSyncForLeaveJoin = 1;")
start = "static void start_sending(int v1)\n{\n" + request[first : request.index("        }\n", first)] + "}"
parts = [
    # The longer list of what's gone, which campaign co-op brings.
    *re.findall(r"^#define SITHMULTI_MAX_REMOVED_STATIC .*$|^static int sithMulti_aRemovedStaticThingsExt\[.*$", multi, re.MULTILINE),
    cut(sector, "SithSector* sithSector_GetPtrFromIdx("),
    cut(thing, "SithThing* sithThing_GetGuidThing("),
    cut(thing, "int sithThing_CanSync("),
    cut(dssthing, "static int sithDSSThing_DuelOwner("),
    cut(dssthing, "static int sithDSSThing_RemovedGuidOp("),
    cut(dssthing, "static void sithDSSThing_ExtractSentAngles("),
    cut(dssthing, "void sithDSSThing_Pos("),
    cut(dssthing, "int sithDSSThing_ProcessPos("),
    cut(dssthing, "void sithDSSThing_UpdateState("),
    cut(dssthing, "int sithDSSThing_ProcessStateUpdate("),
    cut(dssthing, "void sithDSSThing_FullDescription("),
    cut(dssthing, "int sithDSSThing_ProcessFullDescription("),
    cut(dssthing, "void sithDSSThing_DestroyThing("),
    cut(dssthing, "int sithDSSThing_ProcessDestroyThing("),
    cut(dss, "void sithDSS_SectorStatus("),
    cut(dss, "int sithDSS_ProcessSectorStatus("),
    cut(dss, "void sithDSS_SectorFlags("),
    cut(dss, "int sithDSS_ProcessSectorFlags("),
    cut(dss, "void sithDSS_SurfaceStatus("),
    cut(dss, "int sithDSS_ProcessSurfaceStatus("),
    cut(multi, "void sithMulti_RemoveStaticThing("),
    # The notes, their variables and the second look, as they stand.
    multi[notes : multi.index(end) + len(end)],
    start,
    cut(multi, "void sithMulti_Update("),
    cut(multi, "void sithMulti_FeedKeyframe("),
]
# In a campaign: who stands on a lift, or is held to it.
coop = src / "Gameplay/jkCoop.c"
if coop.exists() and "\nvoid jkCoop_SendAttachedTo(" in coop.read_text(encoding="utf-8"):
    parts += [
        cut(thing, "void sithThing_AttachThingToThingFace("),
        cut(thing, "void sithThing_AttachThingToThing("),
        cut(thing, "int sithThing_DetachThing("),
        cut(thing, "void sithThing_DetachAttachedThings("),
        cut(dssthing, "void sithDSSThing_Attachment("),
        cut(dssthing, "int sithDSSThing_ProcessAttachment("),
        cut(coop.read_text(encoding="utf-8"), "void jkCoop_SendAttachedTo("),
    ]
(out / "join-sync-code.inc").write_text("\n\n".join(parts) + "\n", encoding="utf-8")
PY

flags="-std=gnu11 -Wall -Werror -Wno-unused-variable -Wno-unused-function -Wno-unused-value -Wno-parentheses
    -Wno-strict-aliasing -Wno-array-bounds -fno-strict-aliasing -DPLATFORM_WSRELAY -DQOL_IMPROVEMENTS -DNO_JK_MMAP -DLINUX
    -DSTDSOUND_OPENAL -I$top/src -I$out"

# With campaign co-op in the tree, both ends of a campaign are tried as well.
if grep -q '^int sithMulti_IsCoop(' "$top/src/Dss/sithMulti.c"; then
    flags="$flags -DWITH_CAMPAIGN"
fi
if grep -q '^void jkCoop_SendAttachedTo(' "$top/src/Gameplay/jkCoop.c" 2>/dev/null; then
    flags="$flags -DWITH_RIDERS"
fi
math="$top/src/Primitives/rdMatrix.c $top/src/Primitives/rdVector.c $top/src/Primitives/rdMath.c $top/src/General/stdMath.c"

echo "== host (cc)"
cc -O2 $flags "$top/packaging/wasm/test/join-sync-test.c" $math -lm -o "$out/join-sync-test"
"$out/join-sync-test"

echo "== host ASan+UBSan"
cc -O1 -g -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=all -fno-omit-frame-pointer \
   $flags "$top/packaging/wasm/test/join-sync-test.c" $math -lm -o "$out/join-sync-test-asan"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 "$out/join-sync-test-asan"
