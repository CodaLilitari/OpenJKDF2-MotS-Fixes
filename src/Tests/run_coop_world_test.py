#!/usr/bin/env python3
"""Test that a campaign's guest has the level as its host has it, without game assets.

The engine's own functions are cut out of the sources, since those files can't be
compiled on their own, and run for the host and for a guest in one process. Each
suite is a C file beside this script. Run them all, or name the ones to run.
"""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from run_cog_locality_test import find_compiler


REPO_ROOT = Path(__file__).resolve().parents[2]
MATH = ("src/Primitives/rdMatrix.c", "src/Primitives/rdVector.c", "src/Primitives/rdMath.c", "src/General/stdMath.c")

# The C file, what's compiled beside it, and what it includes: a function's file and the
# start of its first line, or a range of lines from one start to the end of another's block.
SUITES = {
    "coop_actor_test": (MATH, None, []),
    "coop_late_join_test": ((), "late-join.inc", [
        *(("World/sithSurface.c", start) for start in (
            "void sithSurface_HideSectorAdjoin(", "void sithSurface_ShowSectorAdjoin(", "int sithSurface_StopAnim(",
            "rdSurface* sithSurface_GetByIdx(", "rdSurface* sithSurface_GetRdSurface(", "rdSurface* sithSurface_SurfaceAnim(",
            "rdSurface* sithSurface_Alloc(", "rdSurface* sithSurface_SurfaceLightAnim(", "rdSurface* sithSurface_SetSectorLight(",
            "rdSurface* sithSurface_SetThingLight(", "void sithSurface_Tick(", "void sithSurface_SyncSurfaces(",
            "void sithSurface_SyncSurface(", "void sithSurface_SyncFull(")),
        ("World/sithSurface.c", "#define SITHSURFACE_COOP_KIND", "int sithSurface_CoopTake("),
        *(("World/sithSector.c", start) for start in (
            "void sithSector_ShowSectorAdjoins(", "void sithSector_HideSectorAdjoins(", "void sithSector_SyncSectors(",
            "void sithSector_SyncSector(")),
        ("World/sithThing.c", "int sithThing_CanSync("),
        ("World/sithThing.c", "SithThing* sithThing_GetGuidThing("),
        *(("Dss/sithDSS.c", start) for message in ("SurfaceStatus", "SectorStatus", "SectorFlags", "AnimStatus") for start in (
            f"void sithDSS_{message}(", f"int sithDSS_Process{message}(")),
        ("Cog/sithCogFunction.c", "void sithCogFunction_SurfaceAnim("),
        ("Cog/sithCogFunction.c", "void sithCogFunction_StopSurfaceAnim("),
        ("Cog/sithCogFunction.c", "void sithCogFunction_StopAnim("),
        ("Cog/sithCogFunctionSurface.c", "void sithCogFunctionSurface_SlideWall("),
        ("Cog/sithCogFunctionSurface.c", "void sithCogFunctionSurface_SetSurfaceLight("),
        ("Cog/sithCogFunctionSector.c", "void sithCogFunctionSector_SetSectorLight("),
        ("Cog/sithCogFunctionThing.c", "void sithCogFunctionThing_ThingLightAnim("),
        # All that is kept while the scripts start a level, from its first structure on.
        ("Gameplay/jkCoop.c", "typedef struct jkCoopKeptSurface", "void jkCoop_SettleRestoredLevel("),
        ("Gameplay/jkCoopStart.c", "#define JK_COOP_KEPT_GROW", "void jkCoopStart_ScriptsRan("),
        ("Gameplay/jkCoopStart.c", "void jkCoopStart_End("),
        ("Gameplay/jkCoop.c", "void jkCoop_SendAnimSync("),
        ("Gameplay/jkCoop.c", "int jkCoop_IsActive("),
        ("Main/sithMain.c", "void sithOpenPostProcess("),
    ]),
    "coop_movers_test": (("src/World/sithTrackThing.c", *MATH), "movers.inc", [
        ("stdPlatform.c", "void stdPlatform_Memset32("),
        ("Dss/sithDSSThing.c", "static void sithDSSThing_RemoveTwins("),
        ("Dss/sithDSSThing.c", "static void sithDSSThing_BringAttached("),
        ("World/sithThing.c", "SithThing* sithThing_GetGuidThing("),
        *(("Dss/sithDSSThing.c", start) for start in (
            "static void sithDSSThing_ExtractSentAngles(", "void sithDSSThing_FullDescription(",
            "int sithDSSThing_ProcessFullDescription(", "void sithDSSThing_PathMove(", "int sithDSSThing_ProcessPathMove(")),
        ("Dss/sithDSSThing.c", "int sithDSSThing_ProcessPivot("),
        ("Gameplay/jkCoopStart.c", "int jkCoopStart_GoesOnFromStart("),
        ("Cog/sithCogFunctionThing.c", "static void sithCogFunctionThing_PathMove("),
        *(("Cog/sithCogFunctionThing.c", f"void sithCogFunctionThing_{verb}(") for verb in (
            "MoveToFrame", "SkipToFrame", "RotatePivot", "StopThing")),
    ]),
    "coop_key_on_mover_test": (("src/World/sithTrackThing.c", *MATH), "keys.inc", [
        *(("Dss/sithDSSThing.c", start) for message in ("PlayKey", "StopKey") for start in (
            f"void sithDSSThing_{message}(", f"int sithDSSThing_Process{message}(")),
        ("Dss/sithDSS.c", "void sithDSS_PuppetStatus("),
        ("Dss/sithDSS.c", "int sithDSS_ProcessPuppetStatus("),
        ("Cog/sithCogFunctionThing.c", "void sithCogFunctionThing_PlayKey("),
        ("Engine/sithPuppet.c", "static flex_t sithPuppet_FramesPerUnit("),
        ("Engine/sithPuppet.c", "void sithPuppet_UpdatePuppet("),
    ]),
    # What changes in any game's level while somebody is being sent it.
    "coop_welcome_test": ((), "welcome.inc", [
        ("Dss/sithMulti.c", "static void sithMulti_RememberParty("),
        ("Dss/sithMulti.c", "static int sithMulti_WasInParty("),
        ("Dss/sithMulti.c", "static void sithMulti_ActivateJoined("),
        ("Dss/sithMulti.c", "int sithMulti_ProcessWelcome("),
        ("General/stdString.c", "int stdString_CharToWchar("),
        ("Dss/sithMulti.c", "int sithMulti_ProcessSyncPlayers("),
        ("Dss/sithMulti.c", "static void sithMulti_CompleteJoin("),
    ]),
    "join_sync_test": (MATH, "join-sync.inc", [
        ("stdPlatform.c", "void stdPlatform_Memset32("),
        ("Dss/sithDSSThing.c", "static void sithDSSThing_ExtractSentAngles("),
        ("Dss/sithDSSThing.c", "static void sithDSSThing_PutOn("),
        ("Dss/sithDSSThing.c", "static void sithDSSThing_RemoveTwins("),
        ("Dss/sithDSSThing.c", "int sithDSSThing_WritePos("),
        ("Dss/sithDSSThing.c", "static void sithDSSThing_LayDown("),
        ("Dss/sithDSSThing.c", "static void sithDSSThing_BringAttached("),
        ("World/sithSector.c", "SithSector* sithSector_GetPtrFromIdx("),
        ("World/sithThing.c", "SithThing* sithThing_GetGuidThing("),
        ("World/sithThing.c", "int sithThing_CanSync("),
        *(("World/sithThing.c", start) for start in (
            "void sithThing_AttachThingToThingFace(", "void sithThing_AttachThingToThing(", "int sithThing_DetachThing(",
            "void sithThing_DetachAttachedThings(")),
        *(("Dss/sithDSSThing.c", start) for start in (
            "void sithDSSThing_Attachment(", "int sithDSSThing_ProcessAttachment(",
            "static int sithDSSThing_RemovedGuidOp(",
            "void sithDSSThing_Pos(", "int sithDSSThing_ProcessPos(", "void sithDSSThing_UpdateState(", "int sithDSSThing_ProcessStateUpdate(",
            "void sithDSSThing_FullDescription(", "int sithDSSThing_ProcessFullDescription(",
            "void sithDSSThing_DestroyThing(", "int sithDSSThing_ProcessDestroyThing(")),
        ("Gameplay/jkCoopFoes.c", "int jkCoopFoes_IsLeftToFall("),
        *(("Dss/sithDSS.c", start) for message in ("SurfaceStatus", "SectorStatus", "SectorFlags") for start in (
            f"void sithDSS_{message}(", f"int sithDSS_Process{message}(")),
        ("Dss/sithMulti.c", "void sithMulti_RemoveStaticThing("),
        # The notes, their variables and the second look, as they stand.
        ("Dss/sithMulti.c", "#define JOINER_NOTES", "static void sithMulti_JoinerCatchUp("),
        ("Dss/sithMulti.c", "int sithMulti_IsComingIn("),
        ("Win95/stdComm.c", "int stdComm_SendToPlayer("),
        ("Dss/sithMulti.c", "int sithMulti_ProcessJoinRequest("),
        ("Dss/sithMulti.c", "static void sithMulti_CompleteJoin("),
        ("Dss/sithMulti.c", "static int sithMulti_IsLaid("),
        ("Dss/sithMulti.c", "static void sithMulti_CoopSyncAttachments("),
        ("Dss/sithMulti.c", "void sithMulti_SendJoinLater("),
        ("Dss/sithMulti.c", "void sithMulti_Update("),
        ("Dss/sithMulti.c", "static void sithMulti_SendLevel("),
    ]),
    "coop_enemies_test": (MATH, "enemies.inc", [
        ("Gameplay/jkCoopFoes.c", "#define JK_COOP_FOES_POS_MS", "void jkCoopFoes_TellPos("),
        *(("World/sithThing.c", start) for start in (
            "SithThing* sithThing_GetGuidThing(", "int sithThing_CanSync(", "void sithThing_SyncThing(", "void sithThing_SyncThings(")),
        ("Dss/sithDSSThing.c", "static int sithDSSThing_RemovedGuidOp("),
        ("Dss/sithDSSThing.c", "void sithDSSThing_CreateThing("),
        ("Dss/sithDSSThing.c", "int sithDSSThing_ProcessCreateThing("),
        ("Cog/sithCogFunctionThing.c", "static int sithCogFunctionThing_ShouldSkipCoopClientActorCreate("),
        ("Cog/sithCogFunctionThing.c", "void sithCogFunctionThing_CreateThing("),
        ("Cog/sithCogFunctionThing.c", "void sithCogFunctionThing_DestroyThing("),
        ("AI/sithAI.c", "void sithAI_Process("),
    ]),
    "coop_bodies_test": (MATH, "bodies.inc", [
        ("Dss/sithDSSThing.c", "static void sithDSSThing_ExtractSentAngles("),
        ("Dss/sithDSSThing.c", "int sithDSSThing_WritePos("),
        ("Dss/sithDSSThing.c", "static void sithDSSThing_LayDown("),
        ("Dss/sithDSSThing.c", "static void sithDSSThing_BringAttached("),
        ("World/sithThing.c", "SithThing* sithThing_GetGuidThing("),
        *(("Dss/sithDSSThing.c", start) for start in (
            "void sithDSSThing_MoveToPos(", "void sithDSSThing_Pos(", "int sithDSSThing_ProcessPos(")),
        ("Gameplay/jkCoopFoes.c", "int jkCoopFoes_IsLeftToFall("),
        ("Gameplay/jkCoopFoes.c", "#define JK_COOP_FOES_FALL_MS", "void jkCoopFoes_Reset("),
        ("Gameplay/jkCoopFoes.c", "static uint32_t jkCoopFoes_Now("),
        ("Gameplay/jkCoopFoes.c", "static int jkCoopFoes_HasLanded("),
        ("Gameplay/jkCoopFoes.c", "void jkCoopFoes_LookAtWhatFalls("),
    ]),
}

FLAGS = ["-std=gnu11", "-Wall", "-Werror", "-Wno-unused", "-Wno-parentheses", "-Wno-strict-aliasing", "-Wno-array-bounds",
         "-fno-strict-aliasing", "-DQOL_IMPROVEMENTS", "-DNO_JK_MMAP", "-DLINUX", "-DSTDSOUND_OPENAL"]
SANITIZE = ["-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize=alignment", "-fno-sanitize-recover=all",
            "-fno-omit-frame-pointer"]


def cut_out(source: str, start: str, last: str | None = None) -> str:
    """The lines from the one that starts with start to the "}" that ends it, or that ends the block that starts with last."""
    lines = (REPO_ROOT / "src" / source).read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n").split("\n")

    def begins(line: str, text: str) -> bool:
        return line.startswith(text) and not re.search(r";[ \t]*$", line)

    # A structure on one line ends there.
    first = next((i for i, line in enumerate(lines) if (line.startswith(start) if last else begins(line, start))), None)
    if first is None:
        raise RuntimeError(f'no "{start}" in src/{source}')
    begin = first if last is None else next((i for i in range(first, len(lines)) if begins(lines[i], last)), None)
    if begin is None:
        raise RuntimeError(f'no "{last}" after "{start}" in src/{source}')
    end = next((i for i in range(begin, len(lines)) if lines[i].startswith("}")), None)
    if end is None:
        raise RuntimeError(f'"{last or start}" has no end in src/{source}')
    return "\n".join(lines[first:end + 1])


def run_suite(name: str, cc: str, sanitize: bool, suites: dict) -> None:
    sources, fragment, pieces = suites[name]
    with tempfile.TemporaryDirectory(prefix="openjkdf2-coop-world-") as tmp:
        work = Path(tmp)
        (work / "globals.h").write_text("extern struct HostServices* pSithHS;\nextern int sithNet_isServer;\n", encoding="utf-8")
        if fragment:
            (work / fragment).write_text("\n".join(cut_out(*piece) for piece in pieces) + "\n", encoding="utf-8")
        for flags in [["-O2"]] + ([SANITIZE] if sanitize else []):
            binary = work / ("test" + (".exe" if os.name == "nt" else ""))
            command = [cc, *FLAGS, *flags, f"-I{REPO_ROOT / 'src'}", f"-I{work}", str(REPO_ROOT / "src/Tests" / f"{name}.c"),
                       *(str(REPO_ROOT / s) for s in sources), "-lm", "-o", str(binary)]
            compiled = subprocess.run(command, capture_output=True, text=True, timeout=180)
            if compiled.returncode:
                raise RuntimeError(f"{name} doesn't compile:\n{compiled.stdout}{compiled.stderr}")
            env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1")
            result = subprocess.run([str(binary)], env=env, capture_output=True, text=True, timeout=180)
            print(result.stdout, end="")
            if result.returncode:
                raise RuntimeError(f"{name} exited {result.returncode}:\n{result.stderr}")
    print(f"PASS {name}" + (" with ASan, LSan and UBSan as well" if sanitize else ""))


def main(suites=None, description=None) -> int:
    suites = suites or SUITES
    parser = argparse.ArgumentParser(description=description or __doc__)
    parser.add_argument("suites", nargs="*", metavar="suite", help=", ".join(suites))
    parser.add_argument("--cc", default=os.environ.get("CC"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    try:
        compiler = find_compiler(args.cc)
        for name in args.suites or suites:
            if name not in suites:
                raise RuntimeError(f"no suite {name}: {', '.join(suites)}")
            run_suite(name, compiler, args.sanitize, suites)
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
