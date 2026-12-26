#!/usr/bin/env python3
"""Test real Online SP Co-op core functions without game assets.

Extracts the production implementations from src/Gameplay/jkCoop.c,
src/Main/jkEpisode.c and the DSS multiplayer and packet handlers into a
temporary directory and runs them under ASan+LSan+UBSan via coop_core_test.c.
"""

from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from run_cog_locality_test import extract_block, find_compiler, unique_match


REPO_ROOT = Path(__file__).resolve().parents[2]
SOURCE_PATHS = (
    "src/types_enums.h",
    "src/types.h",
    "src/Main/jkEpisode.c",
    "src/Main/jkMain.c",
    "src/Dss/jkDSS.c",
    "src/Gameplay/jkCoop.h",
    "src/Gameplay/jkCoop.c",
    "src/Dss/sithMulti.c",
    "src/Dss/sithDSSThing.c",
    "src/Dss/sithDSS.c",
    "src/Cog/sithCog.c",
    "src/Cog/sithCogFunction.c",
    "src/Cog/sithCogFunctionThing.c",
    "src/World/sithThing.c",
    "src/Win95/stdComm.c",
)

JKCOOP_FUNCTIONS = (
    ("jkCoop_EnsureInit", r"^static void jkCoop_EnsureInit\("),
    ("jkCoop_UseSessionDifficulty", r"^void jkCoop_UseSessionDifficulty\("),
    ("jkCoop_RestoreOwnSettings", r"^static void jkCoop_RestoreOwnSettings\("),
    ("jkCoop_GetProfileDifficulty", r"^int jkCoop_GetProfileDifficulty\("),
    ("jkCoop_SetProfileDifficulty", r"^void jkCoop_SetProfileDifficulty\("),
    ("jkCoop_ReadLe16", r"^static uint16_t jkCoop_ReadLe16\("),
    ("jkCoop_ReadLe32", r"^static uint32_t jkCoop_ReadLe32\("),
    ("jkCoop_WriteLe16", r"^static void jkCoop_WriteLe16\("),
    ("jkCoop_WriteLe32", r"^static void jkCoop_WriteLe32\("),
    ("jkCoop_HexVal", r"^static int jkCoop_HexVal\("),
    ("jkCoop_InitDefaultConfig", r"^void jkCoop_InitDefaultConfig\("),
    ("jkCoop_ResetLevelState", r"^void jkCoop_ResetLevelState\("),
    ("jkCoop_ResetSession", r"^void jkCoop_ResetSession\("),
    ("jkCoop_GetSessionConfig", r"^void jkCoop_GetSessionConfig\("),
    ("jkCoop_SetSessionConfig", r"^void jkCoop_SetSessionConfig\("),
    ("jkCoop_ApplySessionConfig", r"^void jkCoop_ApplySessionConfig\("),
    ("jkCoop_GetRules", r"^uint32_t jkCoop_GetRules\("),
    ("jkCoop_SetRules", r"^void jkCoop_SetRules\("),
    ("jkCoop_HasRule", r"^int jkCoop_HasRule\("),
    ("jkCoop_GetDifficulty", r"^int jkCoop_GetDifficulty\("),
    ("jkCoop_SetDifficulty", r"^void jkCoop_SetDifficulty\("),
    ("jkCoop_EncodeMeta", r"^size_t jkCoop_EncodeMeta\("),
    ("jkCoop_DecodeMeta", r"^int jkCoop_DecodeMeta\("),
    ("jkCoop_FindAndDecodeMeta", r"^int jkCoop_FindAndDecodeMeta\("),
    ("jkCoop_EncodeMetaHex", r"^size_t jkCoop_EncodeMetaHex\("),
    ("jkCoop_DecodeMetaFromTailHex", r"^int jkCoop_DecodeMetaFromTailHex\("),
    ("jkCoop_IsActive", r"^int jkCoop_IsActive\("),
    ("jkCoop_IsFriendlyFireAllowed", r"^int jkCoop_IsFriendlyFireAllowed\("),
    ("jkCoop_IsClassicWipeEnabled", r"^int jkCoop_IsClassicWipeEnabled\("),
    ("jkCoop_IsEnemyScalingEnabled", r"^int jkCoop_IsEnemyScalingEnabled\("),
    ("jkCoop_IsCustomSkinsAllowed", r"^int jkCoop_IsCustomSkinsAllowed\("),
    ("jkCoop_IsCutsceneSyncEnabled", r"^int jkCoop_IsCutsceneSyncEnabled\("),
    ("jkCoop_IsHostCheatsAllowed", r"^int jkCoop_IsHostCheatsAllowed\("),
    ("jkCoop_IsForceAlignmentLocked", r"^int jkCoop_IsForceAlignmentLocked\("),
    ("jkCoop_GetActivePlayerCount", r"^int jkCoop_GetActivePlayerCount\("),
    ("jkCoop_IsSharedQuestBin", r"^int jkCoop_IsSharedQuestBin\("),
    ("jkCoop_ApplySharedBinLocally", r"^static void jkCoop_ApplySharedBinLocally\("),
    ("jkCoop_SendSessionConfig", r"^void jkCoop_SendSessionConfig\("),
    ("jkCoop_SyncAllSharedStateTo", r"^void jkCoop_SyncAllSharedStateTo\("),
    ("jkCoop_SaveState", r"^void jkCoop_SaveState\("),
    ("jkCoop_IsBossActor", r"^int jkCoop_IsBossActor\("),
    ("jkCoop_ComputeEnemyHealthScale", r"^flex_t jkCoop_ComputeEnemyHealthScale\("),
    ("jkCoop_ComputeActorKillScoreDelta", r"^int jkCoop_ComputeActorKillScoreDelta\("),
    ("jkCoop_ResolvePlayerKiller", r"^static SithThing\* jkCoop_ResolvePlayerKiller\("),
    ("jkCoop_IsThingAlivePlayer", r"^static int jkCoop_IsThingAlivePlayer\("),
    ("jkCoop_GetAnyLivingPlayerThing", r"^SithThing\* jkCoop_GetAnyLivingPlayerThing\("),
    ("jkCoop_HasAnyLivingPlayer", r"^int jkCoop_HasAnyLivingPlayer\("),
    ("jkCoop_GetPartyAliveHealthFallback", r"^flex_t jkCoop_GetPartyAliveHealthFallback\("),
    ("jkCoop_IsSinkhole", r"^static int jkCoop_IsSinkhole\("),
    ("jkCoop_IsDeadlyRoom", r"^static int jkCoop_IsDeadlyRoom\("),
    ("jkCoop_AddDeadlyRoom", r"^static void jkCoop_AddDeadlyRoom\("),
    ("jkCoop_KeepOldCheckpoint", r"^static void jkCoop_KeepOldCheckpoint\("),
    ("jkCoop_GetUsableCheckpoint", r"^static const jkCoopCheckpoint\* jkCoop_GetUsableCheckpoint\("),
    ("jkCoop_NoteLocalDeath", r"^void jkCoop_NoteLocalDeath\("),
    ("jkCoop_JudgeComeback", r"^static void jkCoop_JudgeComeback\("),
    ("jkCoop_IsGroundedSafeThing", r"^static int jkCoop_IsGroundedSafeThing\("),
    ("jkCoop_FindOffsetAroundSpot", r"^static int jkCoop_FindOffsetAroundSpot\("),
    ("jkCoop_RecordCheckpoint", r"^void jkCoop_RecordCheckpoint\("),
    ("jkCoop_HasLastingFooting", r"^static int jkCoop_HasLastingFooting\("),
    ("jkCoop_RecordCheckpointFromThing", r"^void jkCoop_RecordCheckpointFromThing\("),
    ("jkCoop_TickCheckpoint", r"^static void jkCoop_TickCheckpoint\("),
    ("jkCoop_GetScriptMover", r"^static SithThing\* jkCoop_GetScriptMover\("),
    ("jkCoop_IsSomebodyOnLift", r"^static int jkCoop_IsSomebodyOnLift\("),
    ("jkCoop_MoveToFrame", r"^static void jkCoop_MoveToFrame\("),
    ("jkCoop_TickOneManLift", r"^static void jkCoop_TickOneManLift\("),
    ("jkCoop_ApplyBaselineGrant", r"^static void jkCoop_ApplyBaselineGrant\("),
    ("jkCoop_SnapshotCarryoverLoadout", r"^void jkCoop_SnapshotCarryoverLoadout\("),
    ("jkCoop_RestoreCarryoverLoadout", r"^void jkCoop_RestoreCarryoverLoadout\("),
    ("jkCoop_IsBaselineRelevantBin", r"^static int jkCoop_IsBaselineRelevantBin\("),
    ("jkCoop_SyncSharedInv", r"^void jkCoop_SyncSharedInv\("),
    ("jkCoop_SyncGoalBase", r"^void jkCoop_SyncGoalBase\("),
    ("jkCoop_ProcessSharedInv", r"^static int jkCoop_ProcessSharedInv\("),
    ("jkCoop_GetLatestCheckpoint", r"^int jkCoop_GetLatestCheckpoint\("),
    ("jkCoop_SearchRespawnSpot", r"^static int jkCoop_SearchRespawnSpot\("),
    ("jkCoop_FindSafeRespawnSpot", r"^int jkCoop_FindSafeRespawnSpot\("),
    ("jkCoop_OnActorKilled", r"^void jkCoop_OnActorKilled\("),
    ("jkCoop_GetPendingEndLevelPath", r"^int jkCoop_GetPendingEndLevelPath\("),
    ("jkCoop_SetPendingEndLevelPath", r"^void jkCoop_SetPendingEndLevelPath\("),
    ("jkCoop_ShouldAcceptEndLevel", r"^int jkCoop_ShouldAcceptEndLevel\("),
    ("jkCoop_StoryVoteResolve", r"^int jkCoop_StoryVoteResolve\("),
    ("jkCoop_RecountVotes", r"^static void jkCoop_RecountVotes\("),
    ("jkCoop_SendVotePacket", r"^static void jkCoop_SendVotePacket\("),
    ("jkCoop_StoryVoteBegin", r"^void jkCoop_StoryVoteBegin\("),
    ("jkCoop_StoryVoteCast", r"^void jkCoop_StoryVoteCast\("),
    ("jkCoop_ComputeConnectedMask", r"^static uint32_t jkCoop_ComputeConnectedMask\("),
    ("jkCoop_SendReadyPacket", r"^static void jkCoop_SendReadyPacket\("),
    ("jkCoop_PumpNetwork", r"^void jkCoop_PumpNetwork\("),
    ("jkCoop_IntermissionBegin", r"^void jkCoop_IntermissionBegin\("),
    ("jkCoop_IntermissionEnd", r"^void jkCoop_IntermissionEnd\("),
    ("jkCoop_AreAllPlayersReady", r"^int jkCoop_AreAllPlayersReady\("),
    ("jkCoop_SetLocalReady", r"^void jkCoop_SetLocalReady\("),
    ("jkCoop_HostReleaseBarrier", r"^void jkCoop_HostReleaseBarrier\("),
    ("jkCoop_IsBarrierReleased", r"^int jkCoop_IsBarrierReleased\("),
    ("jkCoop_RunIntermissionReady", r"^int jkCoop_RunIntermissionReady\("),
    ("jkCoop_StoryVoteSubmitLocal", r"^void jkCoop_StoryVoteSubmitLocal\("),
    ("jkCoop_RunStoryVote", r"^int jkCoop_RunStoryVote\("),
    ("jkCoop_NotifyPlayerCountChanged", r"^void jkCoop_NotifyPlayerCountChanged\("),
    ("jkCoop_ProcessReady", r"^static int jkCoop_ProcessReady\("),
    ("jkCoop_ProcessVote", r"^static int jkCoop_ProcessVote\("),
    ("jkCoop_ProcessConfig", r"^static int jkCoop_ProcessConfig\("),
    ("jkCoop_ProcessGoal", r"^static int jkCoop_ProcessGoal\("),
    ("jkCoop_ProcessCheckpoint", r"^static int jkCoop_ProcessCheckpoint\("),
    ("jkCoop_ThingSeen", r"^void jkCoop_ThingSeen\("),
    ("jkCoop_ProcessSeen", r"^static int jkCoop_ProcessSeen\("),
    ("jkCoop_SenderAllowed", r"^static int jkCoop_SenderAllowed\("),
    ("jkCoop_ProcessMessage", r"^int jkCoop_ProcessMessage\("),
    ("jkCoop_GetVoteState", r"^void jkCoop_GetVoteState\("),
    ("jkCoop_BroadcastCameraFocus", r"^void jkCoop_BroadcastCameraFocus\("),
    ("jkCoop_BroadcastCurrentCamera", r"^void jkCoop_BroadcastCurrentCamera\("),
    ("jkCoop_ApplyActorLockFlagsLocally", r"^static void jkCoop_ApplyActorLockFlagsLocally\("),
    ("jkCoop_BroadcastActorLockFlags", r"^void jkCoop_BroadcastActorLockFlags\("),
    ("jkCoop_BroadcastMotsCutscene", r"^void jkCoop_BroadcastMotsCutscene\("),
    ("jkCoop_TickScene", r"^static void jkCoop_TickScene\("),
)


def extract_typedef_block(text: str, marker: str, description: str) -> str:
    body = extract_block(text, marker, description)
    start = text.index(body)
    end = text.index(";", start + len(body)) + 1
    return text[start:end]


def extract_production(directory: Path) -> dict[str, bytes]:
    source_bytes = {name: (REPO_ROOT / name).read_bytes() for name in SOURCE_PATHS}
    src = {name: data.decode("utf-8").replace("\r\n", "\n") for name, data in source_bytes.items()}

    # 1. Production enums from src/types_enums.h
    enums_src = src["src/types_enums.h"]
    enum_parts = []
    for name in ("MULTIMODEFLAG_4", "MULTIMODEFLAG_COOP", "DSS_ENDLEVEL"):
        m = unique_match(
            rf"^[ \t]*{name}[ \t]*=[ \t]*(0x[0-9a-fA-F]+|[0-9]+)",
            enums_src,
            name,
        )
        enum_parts.append("enum { " + m.group().strip() + " };")
    enum_parts += [
        extract_typedef_block(enums_src, r"^enum DSS_COOP_ID\b", "DSS_COOP_ID"),
        extract_typedef_block(enums_src, r"^(?:typedef )?enum jkCoopRuleFlags\b", "jkCoopRuleFlags"),
    ]
    (directory / "production_enums.h").write_text("\n\n".join(enum_parts) + "\n", encoding="utf-8")

    # 2. Wire constants and structs from src/Gameplay/jkCoop.h
    hdr_src = src["src/Gameplay/jkCoop.h"]
    defines = re.findall(r"^#define JK_COOP_[A-Z0-9_]+.*$", hdr_src, re.M)
    if len(defines) < 8:
        raise RuntimeError(f"Expected JK_COOP_* defines in jkCoop.h; found {len(defines)}")
    hdr_parts = list(defines)
    for marker, desc in (
        (r"^typedef struct jkCoopSessionConfig\b", "jkCoopSessionConfig"),
        (r"^typedef struct jkCoopCheckpoint\b", "jkCoopCheckpoint"),
        (r"^typedef enum jkCoopCutsceneOp\b", "jkCoopCutsceneOp"),
        (r"^typedef enum jkCoopIntermissionStage\b", "jkCoopIntermissionStage"),
        (r"^typedef enum jkCoopStoryVoteChoice\b", "jkCoopStoryVoteChoice"),
        (r"^typedef struct jkCoopVoteState\b", "jkCoopVoteState"),
        (r"^typedef struct jkCoopReadyState\b", "jkCoopReadyState"),
    ):
        hdr_parts.append(extract_typedef_block(hdr_src, marker, desc))
    (directory / "jkCoop_defs.h").write_text("\n\n".join(hdr_parts) + "\n", encoding="utf-8")

    # 3. Unified sithMulti Co-op helpers from src/Dss/sithMulti.c
    multi_src = src["src/Dss/sithMulti.c"]
    multi_parts = [
        extract_block(multi_src, r"^int sithMulti_IsCoop\(", "sithMulti_IsCoop"),
        extract_block(multi_src, r"^void sithMulti_SetCoopMode\(", "sithMulti_SetCoopMode"),
        extract_block(multi_src, r"^void sithMulti_ClearCoopFlags\(", "sithMulti_ClearCoopFlags"),
    ]
    (directory / "actual_sithmulti_coop.inc").write_text("\n\n".join(multi_parts) + "\n", encoding="utf-8")

    # 4. Core jkCoop.c implementations
    coop_src = src["src/Gameplay/jkCoop.c"]
    coop_decls = [
        "void jkCoop_InitDefaultConfig(jkCoopSessionConfig* pOut);",
        "void jkCoop_ResetLevelState(void);",
        "void jkCoop_RecordCheckpoint(SithSector* pSector, const rdVector3* pPos, const rdVector3* pPyr);",
        "void jkCoop_RecordCheckpointFromThing(SithThing* pThing);",
        "SithThing* jkCoop_GetAnyLivingPlayerThing(void);",
        "int jkCoop_StoryVoteResolve(int lightVotes, int darkVotes, int hostVote);",
    ]
    coop_parts = re.findall(r"^#define JK_COOP_(?:INV_FLAG|CHECKPOINT|DEADLY|LIFT)_.*$", coop_src, re.M)
    lock_mask = unique_match(r"^#define JK_COOP_ACTOR_LOCK_MASK \\\n.*$", coop_src, "JK_COOP_ACTOR_LOCK_MASK")
    trial = unique_match(r"^static struct\n\{[^}]*\} s_checkpointTrial;", coop_src, "s_checkpointTrial")
    scene = unique_match(r"^static struct\n\{[^}]*\} s_scene;", coop_src, "s_scene")
    lift = unique_match(r"^static struct\n\{[^}]*\} s_oneManLift;", coop_src, "s_oneManLift")
    comeback = unique_match(r"^static struct\n\{[^}]*\} s_comeback;\n(?:static .*;\n){4}", coop_src, "s_comeback")
    coop_parts += [lock_mask.group(), trial.group(), comeback.group(), scene.group(), lift.group()] + coop_decls
    coop_parts += re.findall(r"^static int s_own[A-Za-z]+ = \d;$", coop_src, re.M)
    for desc, pattern in JKCOOP_FUNCTIONS:
        coop_parts.append(extract_block(coop_src, pattern, desc))
    (directory / "actual_jkcoop_core.inc").write_text("\n\n".join(coop_parts) + "\n", encoding="utf-8")

    # 5. sithDSSThing_MoveToPos (#334 fix) from src/Dss/sithDSSThing.c
    dssthing_src = src["src/Dss/sithDSSThing.c"]
    movetopos = extract_block(dssthing_src, r"^void sithDSSThing_MoveToPos\(", "sithDSSThing_MoveToPos")
    (directory / "actual_movetopos.inc").write_text(movetopos + "\n", encoding="utf-8")

    # 6. sithDSS_ProcessAIStatus (leak/bounds fix) from src/Dss/sithDSS.c
    dss_src = src["src/Dss/sithDSS.c"]
    aistatus = extract_block(dss_src, r"^int sithDSS_ProcessAIStatus\(", "sithDSS_ProcessAIStatus")
    (directory / "actual_aistatus.inc").write_text(aistatus + "\n", encoding="utf-8")

    # 7. What a joiner's level COGs may make as a level starts, beside the host's own rule for what it sends.
    enum_consts = [unique_match(rf"^[ \t]*{name}[ \t]*=[ \t]*(0x[0-9a-fA-F]+|[0-9]+)", enums_src, name) for name in (
        "SITH_COG_LOCAL", "SITH_MESSAGE_STARTUP", "SITH_THING_DEBRIS", "SITH_THING_ITEM",
        "SITH_THING_EXPLOSION", "SITH_THING_COG", "SITH_THING_GHOST", "SITH_THING_PARTICLE")]
    startup = ["enum { " + m.group().strip() + " };" for m in enum_consts] + [
        extract_block(src["src/World/sithThing.c"], r"^int sithThing_CanSync\(", "sithThing_CanSync"),
        extract_block(src["src/Cog/sithCogFunctionThing.c"], r"^static int sithCogFunctionThing_ShouldSkipCoopClientCreate\(",
                      "sithCogFunctionThing_ShouldSkipCoopClientCreate"),
    ]
    (directory / "actual_startup_things.inc").write_text("\n\n".join(startup) + "\n", encoding="utf-8")

    # What a guest's own game does of a level's loadout, how that leaves the party's keys alone, and the Force well.
    timer = [unique_match(r"^[ \t]*SITH_MESSAGE_TIMER[ \t]*=[ \t]*[0-9]+", enums_src, "SITH_MESSAGE_TIMER")]
    loadout = ["enum { " + m.group().strip() + " };" for m in timer] + [
        extract_block(src["src/Cog/sithCog.c"], r"^int sithCog_IsCoopLoadoutTimer\(", "sithCog_IsCoopLoadoutTimer"),
        extract_block(src["src/Cog/sithCogFunctionThing.c"], r"^void sithCogFunctionThing_SetInventory\(", "sithCogFunctionThing_SetInventory"),
        extract_block(src["src/Cog/sithCog.c"], r"^int sithCog_IsCoopForceWell\(", "sithCog_IsCoopForceWell"),
        extract_block(src["src/Cog/sithCogFunction.c"], r"^void sithCogFunction_IsMulti\(", "sithCogFunction_IsMulti"),
    ]
    (directory / "actual_loadout_timers.inc").write_text("\n\n".join(loadout) + "\n", encoding="utf-8")

    # A finished campaign's credits, which close its game.
    main_src = src["src/Main/jkMain.c"]
    credits_parts = [
        extract_block(multi_src, r"^void sithMulti_Shutdown\(", "sithMulti_Shutdown"),
        unique_match(r"^static uint32_t jkMain_msecCredits;$", main_src, "jkMain_msecCredits").group(),
        extract_block(main_src, r"^void jkMain_CreditsShow\(", "jkMain_CreditsShow"),
        extract_block(main_src, r"^void jkMain_CreditsTick\(", "jkMain_CreditsTick"),
        extract_block(main_src, r"^void jkMain_CreditsLeave\(", "jkMain_CreditsLeave"),
    ]
    (directory / "actual_credits.inc").write_text("\n\n".join(credits_parts) + "\n", encoding="utf-8")

    # 8. Emptying the queue as a level ends, under another name than the harness's double.
    receive = extract_block(src["src/Win95/stdComm.c"], r"^int stdComm_DoReceive\(", "stdComm_DoReceive")
    (directory / "actual_doreceive.inc").write_text(receive.replace("stdComm_DoReceive", "actual_DoReceive") + "\n", encoding="utf-8")

    # 9. Campaign cursor lookup and the actual end-level send/receive paths.
    types_src = src["src/types.h"]
    episode_src = src["src/Main/jkEpisode.c"]
    jkdss_src = src["src/Dss/jkDSS.c"]
    campaign = [
        extract_typedef_block(types_src, r"^typedef struct jkEpisodeEntry\s*(?=\{)", "jkEpisodeEntry"),
        extract_typedef_block(types_src, r"^typedef struct jkEpisodeLoad\s*(?=\{)", "jkEpisodeLoad"),
        "static jkEpisodeLoad jkEpisode_mLoad;",
        extract_block(episode_src, r"^jkEpisodeEntry\* jkEpisode_GetCurrentEpisodeEntry\(", "jkEpisode_GetCurrentEpisodeEntry"),
        extract_block(episode_src, r"^jkEpisodeEntry\* jkEpisode_GetNextEntryInDecisionPath\(", "jkEpisode_GetNextEntryInDecisionPath"),
        extract_block(episode_src, r"^int jkEpisode_EndLevel\(", "jkEpisode_EndLevel"),
        extract_block(multi_src, r"^void sithMulti_QuitGame\(", "sithMulti_QuitGame"),
        extract_block(jkdss_src, r"^static const jkEpisodeEntry\* jkDSS_CoopCurrentEntry\(", "jkDSS_CoopCurrentEntry"),
        extract_block(jkdss_src, r"^void jkDSS_SendEndLevelEx\(", "jkDSS_SendEndLevelEx"),
        extract_block(jkdss_src, r"^static int jkDSS_ApplyCoopEndLevel\(", "jkDSS_ApplyCoopEndLevel"),
        extract_block(jkdss_src, r"^int jkDSS_ProcessEndLevel\(", "jkDSS_ProcessEndLevel"),
        extract_block(jkdss_src, r"^int jkDSS_idk4\(", "jkDSS_idk4"),
    ]
    (directory / "actual_campaign.inc").write_text("\n\n".join(campaign) + "\n", encoding="utf-8")

    shutil.copyfile(Path(__file__).with_name("coop_core_test.c"), directory / "coop_core_test.c")
    return source_bytes


def run(cc: str, sanitize: bool) -> None:
    env = os.environ.copy()
    flags = ["-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", "-Wno-unused-variable", "-Wno-sign-compare"]
    if sanitize:
        flags += ["-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-fno-omit-frame-pointer"]
        env["ASAN_OPTIONS"] = "detect_leaks=1:halt_on_error=1"
        env["UBSAN_OPTIONS"] = "halt_on_error=1:print_stacktrace=1"

    with tempfile.TemporaryDirectory(prefix="openjkdf2-coop-core-") as tmp:
        work = Path(tmp)
        source_bytes = extract_production(work)
        binary = work / ("coop_core_test" + (".exe" if os.name == "nt" else ""))
        compiled = subprocess.run(
            [cc, *flags, "coop_core_test.c", "-lm", "-o", str(binary)],
            cwd=work, env=env, capture_output=True, text=True, timeout=120,
        )
        if compiled.returncode != 0:
            raise RuntimeError(f"Compile failed:\n{compiled.stdout}\n{compiled.stderr}")
        if compiled.stderr:
            print(compiled.stderr, file=sys.stderr, end="")

        result = subprocess.run(
            [str(binary)], cwd=work, env=env, capture_output=True, text=True, timeout=30,
        )
        if result.returncode != 0:
            raise RuntimeError(f"coop_core_test failed (exit {result.returncode}):\n{result.stdout}\n{result.stderr}")
        print(result.stdout, end="")
        if result.stderr:
            print(result.stderr, file=sys.stderr, end="")

        for name, original in source_bytes.items():
            if (REPO_ROOT / name).read_bytes() != original:
                raise RuntimeError(f"Production source changed during test: {name}")
        digest = hashlib.sha256(b"".join(source_bytes.values())).hexdigest()
        print(f"PASS production inputs unchanged (combined SHA-256 {digest})")
        print("PASS ASan+LSan+UBSan enabled" if sanitize else "PASS unsanitized run")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    try:
        run(find_compiler(args.cc), args.sanitize)
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
