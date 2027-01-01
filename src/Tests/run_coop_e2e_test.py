#!/usr/bin/env python3
"""Live two-instance headless Valve GNS loopback checks for JKCP v2 campaigns.

Compiles a lightweight headless driver against the built sith_engine object files
from openjkdf2-coop-build (testing the exact production engine without modifying
retail .gob/.goo assets or production source), then spawns two separate Linux
processes (Host + Client 2) communicating over real Valve GNS UDP loopback
(127.0.0.1) across stock JKDF2 and stock MotS SP campaign levels:

  JKDF2:
    1. 01narshadda.jkl  - GNS 2-player join, JKCP difficulty sync before load,
                          AI alive & synced (SITH_TF_INVULN on client),
                          friendly fire off, enemy-kill scoreboard, checkpoint/respawn.
    2. 07yun.jkl        - Single-walkplayer boss map: both players spawn cleanly,
                          Yun takes reduced damage at unchanged maximum health,
                          targets and damages Client 2,
                          killing Yun with Host dead triggers level end cleanly.
    3. 08escape88.jkl   - Respawn near living teammate instead of entrance softlock.

  MotS:
    4. s1l1_rebelbase.jkl - Kyle hero, friendly Rebels do not attack Client 2,
                            shared objectives/keys sync, AI wake-up & scoreboard.
    5. Resume a freshly saved Rebel Base host, then join and check shared inventory.
    6. s2l1_palace.jkl    - Mara (marawalkplayer), Campaign Default Mara + custom skin,
                            SP weapons/ammo/Force preserved across Co-op spawn.
    7. s5l4_lowersith.jkl - Dark Kyle finale loads & soaks cleanly in 2-player Co-op.
"""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
import re
import shlex
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time


REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_BUILD_DIR = Path(os.environ.get("OPENJKDF2_COOP_BUILD", REPO_ROOT.parent / "openjkdf2-coop-build"))
DEFAULT_JK1_ROOT = Path("/opt/starweird-retail-readiness/debian32/games/official-jk101-classic32")
DEFAULT_MOTS_ROOT = Path("/opt/starweird-retail-readiness/debian32/games/mots-cd-stock-v2")


E2E_DRIVER_C = r'''
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "jk.h"
#include "types.h"
#include "types_enums.h"
#include "globals.h"
#include "stdPlatform.h"
#include "Main/Main.h"
#include "Main/jkMain.h"
#include "Main/jkSmack.h"
#include "Main/jkGame.h"
#include "Main/jkHudInv.h"
#include "Main/jkAI.h"
#include "Main/sithMain.h"
#include "Gameplay/jkCoop.h"
#include "Gameplay/jkCoopLook.h"
#include "Gameplay/sithPlayer.h"
#include "Gameplay/sithInventory.h"
#include "Gameplay/sithTime.h"
#include "World/jkPlayer.h"
#include "World/sithWorld.h"
#include "World/sithThing.h"
#include "World/sithTrackThing.h"
#include "World/sithActor.h"
#include "World/sithSector.h"
#include "AI/sithAI.h"
#include "AI/sithAICmd.h"
#include "Cog/sithCog.h"
#include "Dss/sithMulti.h"
#include "Dss/sithGamesave.h"
#include "Dss/jkDSS.h"
#include "Win95/stdComm.h"
#include "Gui/jkGUINetHost.h"
#include "Gui/jkGUIMultiplayer.h"
#include "General/stdString.h"
#include "Primitives/rdVector.h"
#include "Primitives/rdMatrix.h"

#ifdef PLATFORM_PHYSFS
#include <physfs.h>
#endif

extern int jkGuiNetHost_portNum;
extern char16_t jkGuiMultiplayer_ipText[256];

static flex_t get_bin_amt(SithThing* pPlayer, int binIdx)
{
    SithInventoryItem* pItem = pPlayer ? sithInventory_GetBin(pPlayer, binIdx) : NULL;
    return pItem ? pItem->amount : (flex_t)0.0;
}

// Stubs for symbols normally defined in src/main.c.
void do_hooks(void) {}
void print_backtrace(void) {}
void crash_handler_basic(int sig) { fprintf(stderr, "E2E CRASH sig=%d\n", sig); _exit(128 + sig); }
void crash_handler_full(int sig) { crash_handler_basic(sig); }
void int_handler(int sig) { (void)sig; _exit(130); }

static void emit_json(const char* kind, const char* body)
{
    printf("\nE2E_JSON {\"kind\":\"%s\",%s}\n", kind, body);
    fflush(stdout);
}

static void pump_ticks(int count, int sleep_ms)
{
    for (int i = 0; i < count; ++i)
    {
        sithUpdate();
        if (sleep_ms > 0)
            usleep((useconds_t)sleep_ms * 1000u);
    }
}

static int count_connected_players(void)
{
    int n = 0;
    for (int i = 0; i < jkPlayer_maxPlayers && i < 32; ++i)
    {
        if ((jkPlayer_playerInfos[i].flags & 1) && jkPlayer_playerInfos[i].pLocalPlayer)
            ++n;
    }
    return n;
}

static SithThing* find_remote_player(void)
{
    for (int i = 0; i < jkPlayer_maxPlayers && i < 32; ++i)
    {
        SithThing* p = jkPlayer_playerInfos[i].pLocalPlayer;
        if ((jkPlayer_playerInfos[i].flags & 1) && p && p != sithPlayer_g_pLocalPlayerThing)
            return p;
    }
    return NULL;
}

static int find_player_slot(SithThing* pThing)
{
    for (int i = 0; i < jkPlayer_maxPlayers && i < 32; ++i)
    {
        if (jkPlayer_playerInfos[i].pLocalPlayer == pThing)
            return i;
    }
    return -1;
}

static int count_living_actors(int* pOutInvulnCount)
{
    int living = 0;
    int invuln = 0;
    SithWorld* w = sithWorld_g_pCurrentWorld;
    if (!w) return 0;
    for (int i = 0; i <= w->numThings; ++i)
    {
        SithThing* t = &w->aThings[i];
        if (t->type == SITH_THING_ACTOR && !(t->flags & (SITH_TF_DEAD | SITH_TF_DESTROYED | SITH_TF_DISABLED)) && t->actorParams.health > 0.0f)
        {
            ++living;
            if (t->flags & SITH_TF_INVULN)
                ++invuln;
        }
    }
    if (pOutInvulnCount) *pOutInvulnCount = invuln;
    return living;
}

static SithThing* find_actor_matching(int wantBoss, int wantFriendly)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    if (!w) return NULL;
    for (int i = 0; i <= w->numThings; ++i)
    {
        SithThing* t = &w->aThings[i];
        if (t->type != SITH_THING_ACTOR) continue;
        if (t->flags & (SITH_TF_DEAD | SITH_TF_DESTROYED | SITH_TF_DISABLED)) continue;
        if (t->actorParams.health <= 0.0f) continue;
        int isBoss = jkCoop_IsBossActor(t);
        int delta = jkCoop_ComputeActorKillScoreDelta(t);
        int isFriendly = (delta < 0);
        if (wantBoss >= 0 && isBoss != wantBoss) continue;
        if (wantFriendly >= 0 && isFriendly != wantFriendly) continue;
        return t;
    }
    return NULL;
}

static float vec_dist(const rdVector3* a, const rdVector3* b)
{
    float dx = (float)(a->x - b->x);
    float dy = (float)(a->y - b->y);
    float dz = (float)(a->z - b->z);
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

static int init_engine_headless(int isMots, const char16_t* playerName)
{
    char cmdline[256];
    snprintf(cmdline, sizeof(cmdline), "-headless -verboseNetworking%s", isMots ? " -motsCompat" : "");

    OpenJKDF2_Globals_Reset();
    Main_bHeadless = 1;
    Main_bVerboseNetworking = 1;
    if (isMots)
        Main_bMotsCompat = 1;

    if (!Main_Startup(cmdline))
    {
        fprintf(stderr, "Main_Startup failed\n");
        return 0;
    }

    sithOpenStatic("static.jkl");
    jkHudInv_InitItems();
    stdString_SafeWStrCopy(jkPlayer_playerShortName, playerName, 32);
    jkPlayer_CreateConf(jkPlayer_playerShortName);

    stdString_SafeWStrCopy(jkGuiMultiplayer_mpcInfo.name, playerName, 32);
    stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.model, isMots ? "ky.3do" : "ky.3do", 32);
    stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.soundClass, "ky.snd", 32);
    stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.sideMat, "sabergreen1.mat", 32);
    stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.tipMat, "sabergreen0.mat", 32);
    jkGuiMultiplayer_mpcInfo.jediRank = 0;

    // Disable cutscenes & modal waits in headless E2E.
    jkPlayer_setDisableCutscenes = 1;
    return 1;
}

static void shutdown_engine_headless(void)
{
    sithMulti_Shutdown();
    stdComm_CloseConnection();
    Main_Shutdown();
}

static int run_host(const char* scenario, int port, int isMots, const char* episode, const char* map, int diff, uint32_t rules, const char* doneFile)
{
    if (!init_engine_headless(isMots, u"VesperaHost"))
        return 2;

    jkGuiNetHost_portNum = port;
    stdComm_OpenConnection((void*)0);

    jkCoopSessionConfig cfg;
    jkCoop_InitDefaultConfig(&cfg);
    cfg.difficulty = (uint8_t)diff;
    cfg.rules = rules;
    if (isMots)
        cfg.metaFlags |= JK_COOP_METAFLAG_MOTS;
    int resume = strcmp(scenario, "mots_resume") == 0 && !getenv("OPENJKDF2_TEST_CREATE_SAVE");
    if (resume) cfg.metaFlags |= JK_COOP_METAFLAG_FROMSAVE;
    else if (strcmp(scenario, "mots_resume") == 0)
        cfg.rules ^= JK_COOP_RULE_SYNC_CUTSCENES; // Fixture differs from the new lobby.
    jkCoop_SetSessionConfig(&cfg);
    jkCoop_ApplySessionConfig(&cfg);
    sithMulti_SetCoopMode(1);

    uint32_t multiFlags = MULTIMODEFLAG_COOP | MULTIMODEFLAG_4;
    if (rules & JK_COOP_RULE_FRIENDLY_FIRE)
        multiFlags &= ~MULTIMODEFLAG_2;

    int res = sithMulti_CreatePlayer(
        u"VesperaCoopE2E",
        u"",
        episode,
        map,
        4,
        0,
        multiFlags,
        33,
        4);
    if (res != 0)
    {
        fprintf(stderr, "Host sithMulti_CreatePlayer failed: 0x%x\n", res);
        shutdown_engine_headless();
        return 3;
    }

    if (resume) jkSmack_currentGuiState = JK_GAMEMODE_GAMEPLAY;
    int scheduled = resume ? jkMain_LoadCoopSave((char*)episode, (char*)map, "resume.jks")
                           : jkMain_loadFile2((char*)episode, (char*)map);
    if (!scheduled)
    {
        fprintf(stderr, "Host jkMain_loadFile2 failed: %s / %s\n", episode, map);
        shutdown_engine_headless();
        return 4;
    }
    jkMain_GameplayShow(0, 0);

    if (!sithWorld_g_pCurrentWorld || !sithPlayer_g_pLocalPlayerThing)
    {
        fprintf(stderr, "Host world or local player missing after GameplayShow\n");
        shutdown_engine_headless();
        return 5;
    }

    if (strcmp(scenario, "mots_resume") == 0)
    {
        if (!resume)
        {
            jkCoop_SyncSharedInv(43, 1.0f, 0, 1, -1);
            sithPlayer_g_pLocalPlayerThing->actorParams.health = 53.0f;
            int saved = sithGamesave_Save("resume.jks", 1, 0, NULL);
            if (saved) sithGamesave_Process();
            shutdown_engine_headless();
            return saved ? 0 : 6;
        }
        jkCoopSessionConfig active;
        jkCoop_GetSessionConfig(&active);
        char report[192];
        snprintf(report, sizeof(report),
                 "\"health\":%.1f,\"key\":%.1f,\"rules\":%u,\"meta\":%u",
                 (double)sithPlayer_g_pLocalPlayerThing->actorParams.health,
                 (double)sithPlayer_g_pLocalPlayer->aItems[43].amount,
                 (unsigned)jkCoop_GetRules(), (unsigned)!!(active.metaFlags & JK_COOP_METAFLAG_FROMSAVE));
        emit_json("restored", report);
        if (active.rules != rules)
        {
            fprintf(stderr, "Restore changed lobby rules\n");
            shutdown_engine_headless();
            return 7;
        }
    }

    // Added: V2 keeps the boss's scripted health when another player joins.
    SithThing* soloYun = !strcmp(scenario, "jk1_07yun") ? find_actor_matching(1, 0) : NULL;
    flex_t soloMaxHp = soloYun ? soloYun->actorParams.maxHealth : 0.0f;
    int invuln0 = 0;
    int actors0 = count_living_actors(&invuln0);
    char buf[1024];
    snprintf(buf, sizeof(buf),
        "\"role\":\"host\",\"scenario\":\"%s\",\"map\":\"%s\",\"diff\":%d,\"coop\":%d,\"numThings\":%d,\"livingActors\":%d,\"maxPlayers\":%d,"
        "\"protocol\":%u,\"rules\":%u,\"metaFlags\":%u",
        scenario, sithWorld_g_pCurrentWorld->map_jkl_fname, jkPlayer_setDiff,
        sithMulti_IsCoop(), sithWorld_g_pCurrentWorld->numThingsLoaded, actors0, jkPlayer_maxPlayers,
        (unsigned)cfg.protocolVersion, (unsigned)cfg.rules, (unsigned)cfg.metaFlags);
    emit_json("host_ready", buf);
    const char* readyFile = getenv("OPENJKDF2_TEST_HOST_READY");
    if (readyFile) {
        FILE* ready = fopen(readyFile, "wb");
        if (!ready) return 7;
        fclose(ready);
    }

    // Wait up to 20s for Client 2 to connect and spawn.
    SithThing* pPeer = NULL;
    for (int tick = 0; tick < 1000; ++tick)
    {
        pump_ticks(1, 20);
        if (count_connected_players() >= 2)
        {
            pPeer = find_remote_player();
            if (pPeer && pPeer->sector)
                break;
        }
    }
    if (!pPeer || !pPeer->sector)
    {
        fprintf(stderr, "Host timed out waiting for Client 2 (connected=%d)\n", count_connected_players());
        shutdown_engine_headless();
        return 6;
    }

    // Let sync stabilize for ~1s.
    pump_ticks(50, 20);
    int connectedPeak = count_connected_players();
    int peerSlot = find_player_slot(pPeer);
    int hostSlot = find_player_slot(sithPlayer_g_pLocalPlayerThing);
    jkCoopLook story;
    jkCoopLook_GetStory(jkMain_aLevelJklFname, &story);

    if (strcmp(scenario, "jk1_01narshadda") == 0)
    {
        int invuln = 0;
        int living = count_living_actors(&invuln);

        // 1. Friendly fire check (rules has FF OFF): Host damages Peer -> Peer HP unchanged!
        flex_t hpBefore = pPeer->actorParams.health;
        sithThing_DamageThing(pPeer, sithPlayer_g_pLocalPlayerThing, 25.0f, SITH_DAMAGE_ENERGY);
        flex_t hpAfterFF = pPeer->actorParams.health;

        // 2. Hostile kill scoreboard check: Host kills a hostile actor -> +1 score & synced.
        SithThing* pEnemy = find_actor_matching(0, 0);
        int scoreBefore = (hostSlot >= 0) ? jkPlayer_playerInfos[hostSlot].score : -999;
        int killsBefore = (hostSlot >= 0) ? jkPlayer_playerInfos[hostSlot].numKills : -999;
        if (pEnemy)
        {
            sithActor_KillActor(pEnemy, sithPlayer_g_pLocalPlayerThing, SITH_DAMAGE_ENERGY);
        }
        pump_ticks(30, 20);
        int scoreAfter = (hostSlot >= 0) ? jkPlayer_playerInfos[hostSlot].score : -999;
        int killsAfter = (hostSlot >= 0) ? jkPlayer_playerInfos[hostSlot].numKills : -999;

        // 3. Checkpoint & teammate-safe respawn selection check.
        jkCoop_RecordCheckpointFromThing(sithPlayer_g_pLocalPlayerThing);
        jkCoopCheckpoint cp;
        int hasCp = jkCoop_GetLatestCheckpoint(&cp);
        SithSector* pRespSec = NULL;
        rdVector3 respPos, respPyr;
        int foundResp = jkCoop_FindSafeRespawnSpot(pPeer, &pRespSec, &respPos, &respPyr);
        float respDistToHost = foundResp ? vec_dist(&respPos, &sithPlayer_g_pLocalPlayerThing->position) : -1.0f;

        // Reproduce the JK1 cargo shaft softlock on the stock map. Move
        // lift 21 to its high frame while the client receives the score.
        SithWorld* cargoWorld = sithWorld_g_pCurrentWorld;
        SithThing* lift = cargoWorld->numThingsLoaded > 21 ? &cargoWorld->aThings[21] : NULL;
        int hasLift = lift && lift->moveType == SITH_MT_PATH && lift->trackParams.loadedFrames == 3;
        if (hasLift)
            sithTrackThing_SkipToFrame(lift, 2, 2.0f);
        pump_ticks(60, 20);
        int liftRaised = hasLift && fabs(lift->position.z - 5.150043) < 0.01;
        int cargoRespawnSector = -1;
        if (liftRaised && cargoWorld->numSectors > 377)
        {
            SithThing* host = sithPlayer_g_pLocalPlayerThing;
            sithThing_DetachThing(host);
            host->position = (rdVector3){7.6724f, 9.0200f, 5.4201f};
            host->physicsParams.vel = (rdVector3){0};
            sithThing_SetSector(host, &cargoWorld->aSectors[377], 0);
            if (jkCoop_FindSafeRespawnSpot(pPeer, &pRespSec, &respPos, &respPyr) && pRespSec)
                cargoRespawnSector = pRespSec->id;
        }

        // JK1 final door. A teammate respawning ahead of a player facing
        // the closed door could enter the shuttle bay and end the mission.
        int doorRespawnSector = -1;
        if (cargoWorld->numSectors > 407)
        {
            SithThing* host = sithPlayer_g_pLocalPlayerThing;
            host->position = (rdVector3){-4.0480f, 13.7779f, 4.3201f};
            sithThing_SetSector(host, &cargoWorld->aSectors[407], 0);
            if (jkCoop_FindSafeRespawnSpot(pPeer, &pRespSec, &respPos, &respPyr) && pRespSec)
                doorRespawnSector = pRespSec->id;
        }

        snprintf(buf, sizeof(buf),
            "\"role\":\"host\",\"scenario\":\"%s\",\"connected\":%d,\"livingActors\":%d,"
            "\"ffBlocked\":%d,\"hpBefore\":%.2f,\"hpAfterFF\":%.2f,"
            "\"enemyFound\":%d,\"scoreBefore\":%d,\"scoreAfter\":%d,\"killsBefore\":%d,\"killsAfter\":%d,"
            "\"hasCheckpoint\":%d,\"foundRespawn\":%d,\"respDistToHost\":%.3f,\"liftRaised\":%d,\"cargoRespawnSector\":%d,\"doorRespawnSector\":%d",
            scenario, count_connected_players(), living,
            (hpAfterFF == hpBefore) ? 1 : 0, (double)hpBefore, (double)hpAfterFF,
            pEnemy ? 1 : 0, scoreBefore, scoreAfter, killsBefore, killsAfter,
            hasCp, foundResp, (double)respDistToHost, liftRaised, cargoRespawnSector, doorRespawnSector);
        emit_json("host_done", buf);
    }
    else if (strcmp(scenario, "jk1_07yun") == 0)
    {
        SithThing* pYun = find_actor_matching(1, 0);
        if (!pYun)
            pYun = find_actor_matching(-1, 0); // fallback to first hostile actor in 07yun
        int yunIsBoss = pYun ? jkCoop_IsBossActor(pYun) : 0;
        flex_t yunMaxHp = pYun ? pYun->actorParams.maxHealth : 0.0f;

        // Position Peer near Yun and verify Yun targets/damages Peer via AI + jkAI_SpecialAttack.
        int yunTargetedPeer = 0;
        int yunDamagedPeer = 0;
        flex_t peerHpStart = pPeer->actorParams.health;
        if (pYun && pYun->actor && pYun->sector)
        {
            // Added: Compare identical hits in one tick so Yun's own damage modifier
            // applies to both. Only the second has two-player toughness.
            uint32_t savedRules = jkCoop_GetRules();
            flex_t beforeHit = pYun->actorParams.health;
            jkCoop_SetRules(savedRules & ~JK_COOP_RULE_ENEMY_SCALING);
            sithThing_DamageThing(pYun, pPeer, 14.0f, SITH_DAMAGE_ENERGY);
            jkCoop_SetRules(savedRules);
            flex_t baseDamage = beforeHit - pYun->actorParams.health;
            beforeHit = pYun->actorParams.health;
            sithThing_DamageThing(pYun, pPeer, 14.0f, SITH_DAMAGE_ENERGY);
            flex_t damageTaken = beforeHit - pYun->actorParams.health;

            rdVector3 nearYun = pYun->position;
            nearYun.x += 0.25f;
            rdVector_Copy3(&pPeer->position, &nearYun);
            sithThing_SetSector(pPeer, pYun->sector, 0);

            // The guest must be the only living player when Yun attacks and dies.
            sithPlayer_g_pLocalPlayerThing->actorParams.health = 0.0f;
            sithPlayer_g_pLocalPlayerThing->flags |= SITH_TF_DEAD;

            // Check AI nearest-player selection skips dead host and picks living Peer.
            SithThing* nearest = sithAICmd_NearestPlayer(pYun->actor);
            if (nearest == pPeer)
                yunTargetedPeer = 1;

            // Check AI aggro switch & damage targeting Peer.
            sithAICmd_OnDamagedByPlayer(pYun->actor, pPeer);
            if (pYun->actor->pMoveThing == pPeer)
                yunTargetedPeer = 1;

            // Wait past kyle.cog's authentic 1.50s respawn invulnerability timer (SetActorFlags 0x8)
            // before triggering Yun's real jkAI_SpecialAttack -> DSS_DAMAGE hit on Client 2.
            pump_ticks(100, 20);

            // Check real jkAI_SpecialAttack routing on Host -> sends DSS_DAMAGETHING to Client 2!
            SithAIInstinct specInstinct;
            memset(&specInstinct, 0, sizeof(specInstinct));
            specInstinct.fltArg[7] = 15.0f;
            specInstinct.intArg[8] = 500;
            SithAIInstinctState specState;
            memset(&specState, 0, sizeof(specState));
            specState.param0 = 1.0f;
            jkAI_SpecialAttack(pYun->actor, &specInstinct, &specState, SITHAI_MODE_SEARCHING, pPeer);
            if (specState.param0 == 0.0f)
                yunDamagedPeer = 1;
            pump_ticks(25, 20);

            int peerAlone = hostSlot >= 0 && !jkCoop_IsPlayerAlive(hostSlot) && jkCoop_IsPlayerAlive(peerSlot)
                && jkCoop_GetAnyLivingPlayerThing() == pPeer;

            // Now Peer kills Yun while Host is dead -> 07_yun.cog should trigger jkEndLevel(1)!
            sithMain_bEndLevel = 0;
            sithActor_KillActor(pYun, pPeer, SITH_DAMAGE_SABER);
            // 07_yun.cog sleeps ~3-4s before calling jkEndLevel(1); pump enough ticks!
            int endTriggered = 0;
            for (int t = 0; t < 350; ++t)
            {
                pump_ticks(1, 20);
                if (sithMain_bEndLevel || jkSmack_nextGuiState == JK_GAMEMODE_ENDLEVEL || sithMulti_quitGameState != 0)
                {
                    endTriggered = 1;
                    break;
                }
            }
            pump_ticks(20, 20);

            int curConn = count_connected_players();
            int reportedConn = (connectedPeak > curConn) ? connectedPeak : curConn;
            snprintf(buf, sizeof(buf),
                "\"role\":\"host\",\"scenario\":\"%s\",\"connected\":%d,\"yunFound\":1,"
                "\"yunIsBoss\":%d,\"yunMaxHp\":%.2f,\"soloMaxHp\":%.2f,\"baseDamage\":%.3f,\"damageTaken\":%.3f,"
                "\"yunTargetedPeer\":%d,\"yunDamagedPeer\":%d,\"peerHpStart\":%.2f,"
                "\"peerAlone\":%d,\"endTriggered\":%d,\"endPath\":%d",
                scenario, reportedConn, yunIsBoss,
                (double)yunMaxHp, (double)soloMaxHp, (double)baseDamage, (double)damageTaken,
                yunTargetedPeer, yunDamagedPeer, (double)peerHpStart,
                peerAlone, endTriggered, jkCoop_GetPendingEndLevelPath());
            emit_json("host_done", buf);
        }
        else
        {
            snprintf(buf, sizeof(buf), "\"role\":\"host\",\"scenario\":\"%s\",\"connected\":%d,\"yunFound\":0",
                scenario, count_connected_players());
            emit_json("host_done", buf);
        }
    }
    else if (strcmp(scenario, "jk1_08escape88") == 0)
    {
        rdVector3 start0Pos = sithPlayer_g_pLocalPlayerThing->position;
        // Move Host to a distant valid sector center in 08escape88 (simulating party progress past entrance).
        SithWorld* w = sithWorld_g_pCurrentWorld;
        SithSector* farSec = NULL;
        rdVector3 farPos = start0Pos;
        float bestDist = 0.0f;
        for (int i = 0; i < w->numSectors; ++i)
        {
            SithSector* s = &w->aSectors[i];
            if (s->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_NOGRAVITY | SITH_SECTOR_USETHRUST))
                continue;
            float d = vec_dist(&s->center, &start0Pos);
            if (d > bestDist && d > 2.0f && d < 50.0f)
            {
                bestDist = d;
                farSec = s;
                farPos = s->center;
            }
        }
        if (farSec)
        {
            rdVector_Copy3(&sithPlayer_g_pLocalPlayerThing->position, &farPos);
            sithThing_SetSector(sithPlayer_g_pLocalPlayerThing, farSec, 0);
            jkCoop_RecordCheckpointFromThing(sithPlayer_g_pLocalPlayerThing);
        }
        pump_ticks(20, 20);

        SithSector* pRespSec = NULL;
        rdVector3 respPos = {0}, respPyr = {0};
        int foundResp = jkCoop_FindSafeRespawnSpot(pPeer, &pRespSec, &respPos, &respPyr);
        float distToHost = foundResp ? vec_dist(&respPos, &sithPlayer_g_pLocalPlayerThing->position) : 9999.0f;
        float distToStart = foundResp ? vec_dist(&respPos, &start0Pos) : 0.0f;

        pump_ticks(30, 20);
        snprintf(buf, sizeof(buf),
            "\"role\":\"host\",\"scenario\":\"%s\",\"connected\":%d,\"movedDist\":%.3f,"
            "\"foundRespawn\":%d,\"respDistToHost\":%.3f,\"respDistToStart\":%.3f",
            scenario, count_connected_players(), (double)bestDist,
            foundResp, (double)distToHost, (double)distToStart);
        emit_json("host_done", buf);
    }
    else if (strcmp(scenario, "mots_s1l1_rebelbase") == 0)
    {
        SithThing* pRebel = find_actor_matching(-1, 1);
        SithThing* pHostile = find_actor_matching(0, 0);
        int rebelAttackedPeer = 0;
        if (pRebel && pRebel->actor && pRebel->sector)
        {
            rdVector3 nearRebel = pRebel->position;
            nearRebel.x += 0.25f;
            rdVector_Copy3(&pPeer->position, &nearRebel);
            sithThing_SetSector(pPeer, pRebel->sector, 0);
            flex_t peerHpBefore = pPeer->actorParams.health;
            pump_ticks(40, 20);
            if (pRebel->actor->pMoveThing == pPeer || pPeer->actorParams.health < peerHpBefore)
                rebelAttackedPeer = 1;
        }

        // Shared quest key & shared objective goal sync over GNS loopback.
        jkCoop_SyncSharedInv(43, 1.0f, 0, 1, -1);
        jkCoop_SyncGoalFlags(0, 2, 0, -1);

        // Stock Rebel Base stormtrooper on the landing pad. Wake it through
        // player damage outside the host view, before the scoring fixture
        // kills the first hostile. Inspect the fire mapping before any AI tick.
        int damageWakeArmed = 0;
        SithThing* trooper = sithThing_GetGuidThing(25);
        if (trooper && trooper->type == SITH_THING_ACTOR && trooper->controlType == SITH_CT_AI
            && trooper->sector && trooper->actor && trooper->puppet && trooper->pPuppetClass
            && (trooper->actorParams.flags & SITH_AF_DELAYFIRE)
            && (trooper->actor->flags & SITHAI_MODE_SLEEPING))
        {
            rdVector3 saved = pPeer->position;
            SithSector* savedSector = pPeer->sector;
            pPeer->position = trooper->position;
            pPeer->position.x += 0.70f;
            sithThing_SetSector(pPeer, trooper->sector, 0);
            sithThing_DamageThing(trooper, pPeer, 1.0f, SITH_DAMAGE_ENERGY);
            damageWakeArmed = trooper->actor->pDistractor == pPeer
                && (trooper->actor->flags & SITHAI_MODE_ATTACKING)
                && trooper->puppet->field_0 == 1
                && trooper->pPuppetClass->modes[trooper->puppet->majorMode].keyframe[SITH_ANIM_FIRE].keyframe != NULL;
            pPeer->position = saved;
            sithThing_SetSector(pPeer, savedSector, 0);
        }

        // Scoreboard: hostile kill (+1) and friendly kill (-1).
        int scoreStart = (hostSlot >= 0) ? jkPlayer_playerInfos[hostSlot].score : 0;
        int hostileDelta = pHostile ? jkCoop_ComputeActorKillScoreDelta(pHostile) : 0;
        int friendlyDelta = pRebel ? jkCoop_ComputeActorKillScoreDelta(pRebel) : 0;
        if (pHostile)
            sithActor_KillActor(pHostile, sithPlayer_g_pLocalPlayerThing, SITH_DAMAGE_ENERGY);
        pump_ticks(20, 20);
        int scoreAfterHostile = (hostSlot >= 0) ? jkPlayer_playerInfos[hostSlot].score : 0;

        pump_ticks(60, 20);
        snprintf(buf, sizeof(buf),
            "\"role\":\"host\",\"scenario\":\"%s\",\"connected\":%d,\"heroModel\":\"%s\","
            "\"rebelFound\":%d,\"rebelAttackedPeer\":%d,\"hostileFound\":%d,"
            "\"damageWakeArmed\":%d,"
            "\"hostileDelta\":%d,\"friendlyDelta\":%d,\"scoreStart\":%d,\"scoreAfterHostile\":%d",
            scenario, count_connected_players(),
            story.aModel,
            pRebel ? 1 : 0, rebelAttackedPeer, pHostile ? 1 : 0,
            damageWakeArmed, hostileDelta, friendlyDelta, scoreStart, scoreAfterHostile);
        emit_json("host_done", buf);
    }
    else if (strcmp(scenario, "mots_s2l1_palace") == 0)
    {
        // Altered: Exercise both the story look and a selectable MotS override.
        jkCoopLook useStory = {0}, kyle = {.aModel = "kk.3do", .aSoundClass = "ky.snd"};
        jkCoopLook defaultLook, customLook;
        jkCoopLook_GetFor(jkMain_aLevelJklFname, &defaultLook);
        jkCoopLook_SetOwn(&kyle);
        jkCoopLook_GetFor(jkMain_aLevelJklFname, &customLook);
        jkCoopLook_SetOwn(&useStory);

        // Check SP weapons/ammo/Force bins preserved (e.g. player has SP loadout, not wiped).
        flex_t saberBin = get_bin_amt(sithPlayer_g_pLocalPlayerThing, SITHBIN_MOTS_LIGHTSABER);
        flex_t energyBin = get_bin_amt(sithPlayer_g_pLocalPlayerThing, SITHBIN_ENERGY);
        flex_t manaBin = get_bin_amt(sithPlayer_g_pLocalPlayerThing, SITHBIN_FORCEMANA);
        int forceUnlocked = !jkCoop_IsForceAlignmentLocked();

        pump_ticks(60, 20);
        snprintf(buf, sizeof(buf),
            "\"role\":\"host\",\"scenario\":\"%s\",\"connected\":%d,"
            "\"heroModel\":\"%s\",\"defaultEff\":\"%s\",\"customEff\":\"%s\","
            "\"saberBin\":%.2f,\"energyBin\":%.2f,\"manaBin\":%.2f,\"forceUnlocked\":%d",
            scenario, count_connected_players(),
            story.aModel, defaultLook.aModel, customLook.aModel,
            (double)saberBin, (double)energyBin, (double)manaBin, forceUnlocked);
        emit_json("host_done", buf);
    }
    else if (resume || strcmp(scenario, "mots_s5l4_lowersith") == 0)
    {
        int invuln = 0;
        int living = count_living_actors(&invuln);
        pump_ticks(80, 20);
        int stillConnected = count_connected_players();
        snprintf(buf, sizeof(buf),
            "\"role\":\"host\",\"scenario\":\"%s\",\"connected\":%d,\"livingActors\":%d,\"heroModel\":\"%s\"",
            scenario, stillConnected, living,
            story.aModel);
        emit_json("host_done", buf);
    }

    if (doneFile && doneFile[0])
    {
        FILE* fp = fopen(doneFile, "w");
        if (fp)
        {
            fputs("done\n", fp);
            fclose(fp);
        }
    }
    // Keep host session alive while Client 2 drains final packets & samples state.
    pump_ticks(150, 20);
    shutdown_engine_headless();
    return 0;
}

static int run_client(const char* scenario, int port, int isMots, int expectedDiff, const char* doneFile)
{
    if (!init_engine_headless(isMots, u"VesperaPeer"))
        return 2;

    // Deliberately start with a different difficulty from Host so we prove JKCP syncs before .jkl load!
    jkPlayer_setDiff = (expectedDiff == 0) ? 2 : 0;

    stdComm_OpenConnection((void*)0);
    char addrBuf[64];
    snprintf(addrBuf, sizeof(addrBuf), "127.0.0.1:%d", port);
    stdString_CharToWchar(jkGuiMultiplayer_ipText, addrBuf, 255);
    jkGuiMultiplayer_ipText[255] = 0;

    int discovered = 0;
    for (int i = 0; i < 150; ++i)
    {
        stdComm_EnumSessions(1, u"");
        if (dplay_dword_55D618 > 0 && jkGuiMultiplayer_aEntries[0].mapJklFname[0] != 0)
        {
            discovered = 1;
            break;
        }
        usleep(100000);
    }
    stdComm_EnumSessions2();

    if (!discovered)
    {
        fprintf(stderr, "Client failed to discover GNS Co-op host at %s\n", addrBuf);
        shutdown_engine_headless();
        return 3;
    }

    jkMultiEntry entry = jkGuiMultiplayer_aEntries[0];
    int entryIsCoop = !!(entry.multiModeFlags & MULTIMODEFLAG_COOP);

    // Let the production join path activate co-op and select difficulty.
    // Pre-setting the flags here would hide a broken transport.
    int openRes = stdComm_Open(0, u"");
    if (openRes != 0)
    {
        fprintf(stderr, "Client stdComm_Open failed: 0x%x\n", openRes);
        shutdown_engine_headless();
        return 4;
    }

    entry = jkGuiMultiplayer_aEntries[0];
    if (!(sithMulti_multiModeFlags & MULTIMODEFLAG_COOP) ||
        !(sithNet_MultiModeFlags & MULTIMODEFLAG_COOP))
    {
        fprintf(stderr, "Co-op missing from live welcome before load\n");
        shutdown_engine_headless();
        return 4;
    }
    int diffSyncedBeforeLoad = jkPlayer_setDiff;
    int coopCfgDiffBeforeLoad = jkCoop_GetDifficulty();
    // Added: Inspect the transport welcome before the mission can sync again.
    jkCoopSessionConfig welcome;
    if (!stdComm_GNS_GetLastCoopMeta(&welcome))
    {
        fprintf(stderr, "Missing JKCP metadata from the GNS welcome\n");
        shutdown_engine_headless();
        return 4;
    }

    sithMulti_InitTick(entry.tickRateMs ? entry.tickRateMs : 33);
    if (!jkMain_loadFile2(entry.episodeGobName, entry.mapJklFname))
    {
        fprintf(stderr, "Client jkMain_loadFile2 failed: %s / %s\n", entry.episodeGobName, entry.mapJklFname);
        shutdown_engine_headless();
        return 5;
    }
    jkMain_GameplayShow(0, 0);

    if (!sithWorld_g_pCurrentWorld || !sithPlayer_g_pLocalPlayerThing)
    {
        fprintf(stderr, "Client world or local player missing after GameplayShow\n");
        shutdown_engine_headless();
        return 6;
    }

    // Pump ticks until Host signals host_done (plus grace ticks to drain in-flight packets).
    int maxTicks = 1200;
    int graceRemaining = -1;
    int maxConnected = 0;
    flex_t minHealthSeen = sithPlayer_g_pLocalPlayerThing->actorParams.health;
    for (int t = 0; t < maxTicks; ++t)
    {
        pump_ticks(1, 20);
        int curConn = count_connected_players();
        if (curConn > maxConnected)
            maxConnected = curConn;
        if (sithPlayer_g_pLocalPlayerThing->actorParams.health < minHealthSeen)
            minHealthSeen = sithPlayer_g_pLocalPlayerThing->actorParams.health;
        if (graceRemaining < 0)
        {
            if (doneFile && doneFile[0] && access(doneFile, F_OK) == 0)
                graceRemaining = 35;
            else if ((!doneFile || !doneFile[0]) && t >= 180)
                break;
        }
        else if (--graceRemaining <= 0)
        {
            break;
        }
        if (strcmp(scenario, "jk1_07yun") == 0 && graceRemaining >= 0 && (sithMain_bEndLevel || jkSmack_nextGuiState == JK_GAMEMODE_ENDLEVEL || sithMulti_quitGameState != 0))
            break;
    }

    int invulnActors = 0;
    int livingActors = count_living_actors(&invulnActors);
    int connected = count_connected_players();
    if (maxConnected > connected)
        connected = maxConnected;
    flex_t sharedKey43 = get_bin_amt(sithPlayer_g_pLocalPlayerThing, 43);
    int goal0Flags = (int)get_bin_amt(sithPlayer_g_pLocalPlayerThing, SITHBIN_GOAL00);
    int hostScoreSeen = jkPlayer_playerInfos[0].score;
    int peerScoreSeen = (playerThingIdx >= 0 && playerThingIdx < 32) ? jkPlayer_playerInfos[playerThingIdx].score : 0;
    jkCoopLook story;
    jkCoopLook_GetStory(jkMain_aLevelJklFname, &story);

    char buf[1024];
    snprintf(buf, sizeof(buf),
        "\"role\":\"client\",\"scenario\":\"%s\",\"entryIsCoop\":%d,"
        "\"protocol\":%u,\"rules\":%u,\"metaFlags\":%u,\"reserved\":%u,\"welcomeDiff\":%u,"
        "\"diffBeforeLoad\":%d,\"coopCfgDiff\":%d,\"diffAfterLoad\":%d,"
        "\"numThings\":%d,\"connected\":%d,\"livingActors\":%d,\"invulnActors\":%d,"
        "\"minHealthSeen\":%.2f,"
        "\"sharedKey43\":%.2f,\"goal0Flags\":%d,\"hostScoreSeen\":%d,\"peerScoreSeen\":%d,"
        "\"endLevelSeen\":%d,\"heroModel\":\"%s\"",
        scenario, entryIsCoop,
        (unsigned)welcome.protocolVersion, (unsigned)welcome.rules, (unsigned)welcome.metaFlags,
        (unsigned)welcome.reserved, (unsigned)welcome.difficulty,
        diffSyncedBeforeLoad, coopCfgDiffBeforeLoad, jkPlayer_setDiff,
        sithWorld_g_pCurrentWorld->numThingsLoaded, connected, livingActors, invulnActors,
        (double)minHealthSeen,
        (double)sharedKey43, goal0Flags, hostScoreSeen, peerScoreSeen,
        (sithMain_bEndLevel || jkSmack_nextGuiState == JK_GAMEMODE_ENDLEVEL || sithMulti_quitGameState != 0) ? 1 : 0,
        story.aModel);
    emit_json("client_done", buf);

    shutdown_engine_headless();
    return 0;
}

int main(int argc, char** argv)
{
    const char* role = NULL;
    const char* scenario = NULL;
    const char* episode = "JK1";
    const char* map = "01narshadda.jkl";
    int port = 27120;
    int isMots = 0;
    int diff = 2;
    uint32_t rules = JK_COOP_RULES_DEFAULT;
    const char* doneFile = NULL;

    for (int i = 1; i < argc; ++i)
    {
        if (!strcmp(argv[i], "--role") && i + 1 < argc) role = argv[++i];
        else if (!strcmp(argv[i], "--scenario") && i + 1 < argc) scenario = argv[++i];
        else if (!strcmp(argv[i], "--episode") && i + 1 < argc) episode = argv[++i];
        else if (!strcmp(argv[i], "--map") && i + 1 < argc) map = argv[++i];
        else if (!strcmp(argv[i], "--port") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--mots") && i + 1 < argc) isMots = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--diff") && i + 1 < argc) diff = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--rules") && i + 1 < argc) rules = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--done-file") && i + 1 < argc) doneFile = argv[++i];
    }

    if (!role || !scenario)
    {
        fprintf(stderr, "Usage: %s --role host|client --scenario NAME ...\n", argv[0]);
        return 1;
    }

    signal(SIGSEGV, crash_handler_basic);
    signal(SIGABRT, crash_handler_basic);
#ifdef PLATFORM_PHYSFS
    PHYSFS_init(argv[0]);
    PHYSFS_permitSymbolicLinks(0);
#endif

    int rc = 1;
    if (!strcmp(role, "host"))
        rc = run_host(scenario, port, isMots, episode, map, diff, rules, doneFile);
    else if (!strcmp(role, "client"))
        rc = run_client(scenario, port, isMots, diff, doneFile);

#ifdef PLATFORM_PHYSFS
    PHYSFS_deinit();
#endif
    return rc;
}
'''


def parse_ninja_link_spec(build_dir: Path):
    """Extract sith_engine object files, compile flags, and link libraries from build.ninja."""
    ninja_text = (build_dir / "build.ninja").read_text(encoding="utf-8", errors="replace")
    m = re.search(
        r"^build openjkdf2: CXX_EXECUTABLE_LINKER__openjkdf2_\w+ ([^\n]+)\n"
        r"((?:  [^\n]+\n)+)",
        ninja_text,
        re.M,
    )
    if not m:
        raise RuntimeError(f"Could not find openjkdf2 link rule in {build_dir / 'build.ninja'}")

    inputs_part = m.group(1).split("|", 1)[0].strip()
    all_objs = shlex.split(inputs_part)
    engine_objs = [o for o in all_objs if not o.endswith("src/main.c.o")]

    props = {}
    for line in m.group(2).splitlines():
        line = line.strip()
        if " = " in line:
            k, v = line.split(" = ", 1)
            props[k] = v

    # Grab C compile flags/defines/includes used for src/main.c so ABI matches 100%.
    cm = re.search(
        r"^build CMakeFiles/openjkdf2\.dir/src/main\.c\.o: C_COMPILER__openjkdf2_\w+ [^\n]+\n"
        r"((?:  [^\n]+\n)+)",
        ninja_text,
        re.M,
    )
    if not cm:
        raise RuntimeError("Could not find main.c.o compile rule in build.ninja")
    cprops = {}
    for line in cm.group(1).splitlines():
        line = line.strip()
        if " = " in line:
            k, v = line.split(" = ", 1)
            cprops[k] = v

    return engine_objs, props, cprops


def build_driver(build_dir: Path, work_dir: Path, name: str = "coop_e2e_driver",
                 source: str = E2E_DRIVER_C, link_flags: tuple[str, ...] = ()) -> Path:
    """Link a C driver, this test's own or another one's, against the engine's objects."""
    build_dir, work_dir = build_dir.resolve(), work_dir.resolve()
    engine_objs, link_props, c_props = parse_ninja_link_spec(build_dir)
    src_file = work_dir / f"{name}.c"
    obj_file = work_dir / f"{name}.o"
    bin_file = work_dir / name
    src_file.write_text(source, encoding="utf-8")

    cc = shutil.which("clang") or shutil.which("gcc") or "cc"
    cxx = shutil.which("clang++") or shutil.which("g++") or "c++"

    compile_cmd = [
        cc,
        *shlex.split(c_props.get("DEFINES", "")),
        *shlex.split(c_props.get("INCLUDES", "")),
        *shlex.split(c_props.get("FLAGS", "")),
        "-c",
        str(src_file),
        "-o",
        str(obj_file),
    ]
    res = subprocess.run(compile_cmd, cwd=build_dir, capture_output=True, text=True, timeout=60)
    if res.returncode != 0:
        raise RuntimeError(f"Failed to compile {name}.c:\n{res.stdout}\n{res.stderr}")

    link_cmd = [
        cxx,
        *shlex.split(link_props.get("FLAGS", "")),
        *shlex.split(link_props.get("LINK_PATH", "")),
        str(obj_file),
        *engine_objs,
        *shlex.split(link_props.get("LINK_LIBRARIES", "")),
        *link_flags,
        "-o",
        str(bin_file),
    ]
    res = subprocess.run(link_cmd, cwd=build_dir, capture_output=True, text=True, timeout=120)
    if res.returncode != 0:
        raise RuntimeError(f"Failed to link {name}:\n{res.stdout}\n{res.stderr}")
    return bin_file


def stage_game_assets(src_root: Path, stage_dir: Path, is_mots: bool) -> None:
    """Copy only required retail .gob/.goo + JK_.CD once into stage_dir (never modifies src_root)."""
    (stage_dir / "resource").mkdir(parents=True, exist_ok=True)
    (stage_dir / "episode").mkdir(parents=True, exist_ok=True)

    for folder in ("resource", "episode"):
        src_folder = next((p for p in src_root.iterdir() if p.name.lower() == folder), None)
        if not src_folder:
            raise RuntimeError(f"Missing {folder}/ in {src_root}")
        for item in src_folder.iterdir():
            if not item.is_file():
                continue
            lname = item.name.lower()
            if lname.endswith((".gob", ".goo")) or lname == "jk_.cd":
                shutil.copyfile(item, stage_dir / folder / item.name)

    marker = stage_dir / "resource" / "jk_.cd"
    if not any(p.name.lower() == "jk_.cd" for p in (stage_dir / "resource").iterdir()):
        marker.write_bytes(struct.pack("<I", 0x3B426929 if is_mots else 0x699232C4))


def clone_staged_dir(stage_dir: Path, dst_dir: Path) -> None:
    """Hardlink read-only staged assets into an isolated per-process working dir."""
    dst_dir.mkdir(parents=True, exist_ok=True)
    for folder in ("resource", "episode"):
        (dst_dir / folder).mkdir(exist_ok=True)
        for item in (stage_dir / folder).iterdir():
            target = dst_dir / folder / item.name
            try:
                os.link(item, target)
            except OSError:
                shutil.copyfile(item, target)


def parse_e2e_events(stdout_text: str) -> dict[str, dict]:
    events = {}
    for line in stdout_text.splitlines():
        if line.startswith("E2E_JSON "):
            payload = json.loads(line[len("E2E_JSON "):])
            events[payload["kind"]] = payload
    return events


def stop_proc(proc: subprocess.Popen) -> None:
    if proc.poll() is not None:
        return
    try:
        os.killpg(proc.pid, signal.SIGTERM)
    except ProcessLookupError:
        return
    try:
        proc.wait(timeout=3)
    except subprocess.TimeoutExpired:
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        proc.wait(timeout=3)


SCENARIOS = [
    {
        "name": "jk1_01narshadda",
        "game": "jk1",
        "episode": "JK1",
        "map": "01narshadda.jkl",
        "port": 27120,
        "diff": 2,
    },
    {
        "name": "jk1_07yun",
        "game": "jk1",
        "episode": "JK1",
        "map": "07yun.jkl",
        "port": 27121,
        "diff": 1,
    },
    {
        "name": "jk1_08escape88",
        "game": "jk1",
        "episode": "JK1",
        "map": "08escape88.jkl",
        "port": 27122,
        "diff": 1,
    },
    {
        "name": "mots_s1l1_rebelbase",
        "game": "mots",
        "episode": "JKM",
        "map": "s1l1_rebelbase.jkl",
        "port": 27123,
        "diff": 2,
    },
    {
        "name": "mots_resume",
        "game": "mots",
        "episode": "JKM",
        "map": "s1l1_rebelbase.jkl",
        "port": 27126,
        "diff": 2,
    },
    {
        "name": "mots_s2l1_palace",
        "game": "mots",
        "episode": "JKM",
        "map": "s2l1_palace.jkl",
        "port": 27124,
        "diff": 1,
    },
    {
        "name": "mots_s5l4_lowersith",
        "game": "mots",
        "episode": "JKM",
        "map": "s5l4_lowersith.jkl",
        "port": 27125,
        "diff": 1,
    },
]


def verify_scenario(name: str, host_ev: dict, client_ev: dict) -> list[str]:
    errors = []

    def check(cond: bool, msg: str):
        if not cond:
            errors.append(msg)

    hd = host_ev.get("host_done", {})
    hr = host_ev.get("host_ready", {})
    cd = client_ev.get("client_done", {})

    check(bool(hr), "missing host_ready event")
    check(bool(hd), "missing host_done event")
    check(bool(cd), "missing client_done event")
    if errors:
        return errors

    check(cd.get("entryIsCoop") == 1, f"Client entry missing MULTIMODEFLAG_COOP: {cd}")
    check(hr.get("protocol") == cd.get("protocol") == 2 and cd.get("reserved") == 0,
          f"Expected a JKCP v2 welcome: {cd}")
    check(hr.get("rules") == cd.get("rules") and hr.get("metaFlags") == cd.get("metaFlags"),
          f"Welcome does not match host rules or campaign flags: host={hr} client={cd}")
    check(hd.get("connected", 0) >= 2, f"Host expected >=2 connected players: {hd}")
    check(cd.get("connected", 0) >= 2, f"Client expected >=2 connected players: {cd}")
    check(
        hr.get("diff") == cd.get("welcomeDiff") == cd.get("diffBeforeLoad") == cd.get("coopCfgDiff") == cd.get("diffAfterLoad"),
        f"Difficulty mismatch across JKCP sync: host={hr.get('diff')} client_before={cd.get('diffBeforeLoad')} client_after={cd.get('diffAfterLoad')}",
    )

    check(hr.get("coop") == 1, f"Host campaign did not start in Co-op: {hr}")
    check(hr.get("numThings", 0) > 0 and hr["numThings"] == cd.get("numThings"),
          f"Object counts differ: host={hr.get('numThings')} client={cd.get('numThings')}")

    if name == "jk1_01narshadda":
        check(hd.get("livingActors", 0) > 0, f"Host has no living AI actors: {hd}")
        check(cd.get("livingActors", 0) > 0, f"Client has no living AI actors: {cd}")
        check(cd.get("invulnActors", 0) == cd.get("livingActors", -1),
              f"Client actors missing SITH_TF_INVULN: invuln={cd.get('invulnActors')} living={cd.get('livingActors')}")
        check(hd.get("ffBlocked") == 1, f"Friendly fire was not blocked: {hd}")
        check(hd.get("enemyFound") == 1 and hd.get("scoreAfter", 0) == hd.get("scoreBefore", 0) + 1,
              f"Hostile kill scoreboard did not increment +1: {hd}")
        check(cd.get("hostScoreSeen", 0) >= 1, f"Client did not receive synced Co-op score: {cd}")
        check(hd.get("hasCheckpoint") == 1 and hd.get("foundRespawn") == 1 and hd.get("respDistToHost", 99.0) < 5.0,
              f"Checkpoint/teammate respawn check failed: {hd}")
        check(hd.get("doorRespawnSector") == 407,
              f"Expected a respawn on the corridor side of the closed shuttle door: {hd}")
        check(hd.get("liftRaised") == 1 and hd.get("cargoRespawnSector") == 377,
              f"Expected a safe respawn on the ledge beside the raised cargo lift: {hd}")

    elif name == "jk1_07yun":
        check(hd.get("yunFound") == 1, f"Yun boss actor not found: {hd}")
        check(hd.get("yunIsBoss") == 1, f"Yun not classified as boss actor: {hd}")
        check(hd.get("yunMaxHp") == hd.get("soloMaxHp") and hd.get("soloMaxHp", 0) > 0,
              f"Joining changed Yun's scripted maximum health: {hd}")
        check(hd.get("damageTaken", 0) > 0 and abs(hd["damageTaken"] * 1.75 - hd.get("baseDamage", 0)) < 0.01,
              f"Expected 1.75x boss toughness with two players: {hd}")
        check(hd.get("yunTargetedPeer") == 1, f"Yun did not target Client 2: {hd}")
        check(hd.get("yunDamagedPeer") == 1 and cd.get("minHealthSeen", 100.0) < 100.0,
              f"Yun jkAI_SpecialAttack did not damage Client 2 over UDP: host={hd} client={cd}")
        check(hd.get("peerAlone") == 1, f"Guest was not the only living player when Yun died: {hd}")
        check(hd.get("endTriggered") == 1 and hd.get("endPath") == 1,
              f"Killing Yun while Host dead did not trigger jkEndLevel(1): {hd}")
        check(cd.get("endLevelSeen") == 1, f"Guest missed the end of the Yun fight: {cd}")

    elif name == "jk1_08escape88":
        check(hd.get("foundRespawn") == 1, f"No safe respawn spot found in 08escape88: {hd}")
        check(hd.get("respDistToHost", 999.0) < hd.get("respDistToStart", 0.0),
              f"Respawn spot closer to entrance than living teammate: {hd}")

    elif name == "mots_s1l1_rebelbase":
        check(hd.get("heroModel") == cd.get("heroModel") == "kk.3do", f"Expected Kyle at Rebel Base: {hd} {cd}")
        check(hd.get("rebelFound") == 1, f"No friendly Rebel found in s1l1_rebelbase: {hd}")
        check(hd.get("damageWakeArmed") == 1, f"Stormtrooper lacks a firing animation after peer damage: {hd}")
        check(hd.get("rebelAttackedPeer") == 0, f"Friendly Rebel attacked Client 2: {hd}")
        check(cd.get("sharedKey43", 0.0) >= 1.0, f"Shared quest key bin 43 did not sync to Client 2: {cd}")
        check((cd.get("goal0Flags", 0) & 2) != 0, f"Shared goal flag did not sync to Client 2: {cd}")
        check(hd.get("hostileDelta") == 1 and hd.get("friendlyDelta") == -1,
              f"MotS Co-op kill score deltas wrong: {hd}")
        check(hd.get("scoreAfterHostile", 0) == hd.get("scoreStart", 0) + 1,
              f"MotS hostile kill score did not increment: {hd}")

    elif name == "mots_resume":
        state = host_ev.get("restored", {})
        check(state.get("health") == 53 and state.get("key") == 1, f"Lost saved host state: {state}")
        check(state.get("meta") == 1 and state.get("rules") == hr.get("rules"),
              f"Restore lost save metadata or changed lobby rules: {state}")
        check(cd.get("sharedKey43", 0) >= 1, f"Client missed restored quest key: {cd}")

    elif name == "mots_s2l1_palace":
        check(hd.get("heroModel") == cd.get("heroModel") == hd.get("defaultEff") == "mj.3do",
              f"Expected Mara by default at the palace: {hd} {cd}")
        check(hd.get("customEff") == "kk.3do", f"Custom Kyle skin override failed: {hd}")
        check(hd.get("saberBin") == 1 and hd.get("energyBin", 0) > 0 and hd.get("manaBin", 0) > 0,
              f"Lost Mara's starting saber, energy or Force mana: {hd}")
        check(hd.get("forceUnlocked") == 1, f"Force power alignment lock must be off in Co-op: {hd}")

    elif name == "mots_s5l4_lowersith":
        check(hd.get("livingActors", 0) > 0, f"No living actors in s5l4_lowersith: {hd}")
        check(cd.get("livingActors", 0) > 0, f"Client saw no living actors in s5l4_lowersith: {cd}")

    return errors


def run_scenario(driver: Path, build_dir: Path, stage_dir: Path, work_dir: Path, spec: dict) -> tuple[bool, dict]:
    name = spec["name"]
    is_mots = 1 if spec["game"] == "mots" else 0
    host_dir = work_dir / f"{name}_host"
    client_dir = work_dir / f"{name}_client"
    clone_staged_dir(stage_dir, host_dir)
    clone_staged_dir(stage_dir, client_dir)

    base_env = os.environ.copy()
    base_env["SDL_VIDEODRIVER"] = "dummy"
    base_env["SDL_AUDIODRIVER"] = "dummy"
    base_env["ALSOFT_DRIVERS"] = "null"
    gns_lib = str(build_dir / "GameNetworkingSockets" / "lib")
    base_env["LD_LIBRARY_PATH"] = f"{build_dir}:{gns_lib}" + (
        f":{base_env['LD_LIBRARY_PATH']}" if base_env.get("LD_LIBRARY_PATH") else ""
    )

    def make_env(proc_dir: Path):
        env = base_env.copy()
        for k, sub in (("XDG_DATA_HOME", "xdg/data"), ("XDG_CONFIG_HOME", "xdg/config"),
                       ("XDG_CACHE_HOME", "xdg/cache"), ("XDG_STATE_HOME", "xdg/state")):
            p = proc_dir / sub
            p.mkdir(parents=True, exist_ok=True)
            env[k] = str(p)
        return env

    done_file = work_dir / f"{name}_host_done.flag"
    if done_file.exists():
        done_file.unlink()

    host_cmd = [
        str(driver),
        "--role", "host",
        "--scenario", name,
        "--episode", spec["episode"],
        "--map", spec["map"],
        "--port", str(spec["port"]),
        "--mots", str(is_mots),
        "--diff", str(spec["diff"]),
        "--done-file", str(done_file),
    ]
    client_cmd = [
        str(driver),
        "--role", "client",
        "--scenario", name,
        "--port", str(spec["port"]),
        "--mots", str(is_mots),
        "--diff", str(spec["diff"]),
        "--done-file", str(done_file),
    ]

    host_env = make_env(host_dir)
    host_env.pop("OPENJKDF2_TEST_CREATE_SAVE", None)
    if name == "mots_resume":
        # Write a disposable save, exit, then start a fresh host before joining.
        try:
            saved = subprocess.run(host_cmd, cwd=host_dir,
                                   env=dict(host_env, OPENJKDF2_TEST_CREATE_SAVE="1"),
                                   capture_output=True, text=True, timeout=40)
        except subprocess.TimeoutExpired:
            return False, {"scenario": name, "error": "timeout creating fixture save"}
        if saved.returncode or not list(host_dir.glob("player/*/resume.jks")):
            return False, {"scenario": name, "error": "fixture save failed", "stderr": saved.stderr[-400:]}
    ready_file = work_dir / f"{name}_host_ready.flag"
    host_env["OPENJKDF2_TEST_HOST_READY"] = str(ready_file)
    host_proc = subprocess.Popen(
        host_cmd, cwd=host_dir, env=host_env,
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, start_new_session=True,
    )
    client_proc = None
    try:
        # Drain both processes concurrently. Loader output can fill a pipe
        # before the other process finishes, especially on verbose builds.
        with ThreadPoolExecutor(max_workers=2) as readers:
            host_result = readers.submit(host_proc.communicate, timeout=120)
            until = time.monotonic() + 60
            while not ready_file.exists() and not host_result.done() and time.monotonic() < until:
                time.sleep(0.05)
            if not ready_file.exists():
                stop_proc(host_proc)
                host_out, host_err = host_result.result()
                return False, {"scenario": name, "error": "host did not load the level",
                               "host_out_tail": host_out[-1200:], "host_err_tail": host_err[-1200:]}
            client_proc = subprocess.Popen(
                client_cmd, cwd=client_dir, env=make_env(client_dir),
                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, start_new_session=True,
            )
            client_result = readers.submit(client_proc.communicate, timeout=60)
            host_out, host_err = host_result.result()
            client_out, client_err = client_result.result()
    except subprocess.TimeoutExpired:
        stop_proc(host_proc)
        if client_proc:
            stop_proc(client_proc)
        host_out, host_err = host_proc.communicate(timeout=5)
        client_out, client_err = client_proc.communicate(timeout=5) if client_proc else ("", "")
        return False, {
            "scenario": name,
            "error": "timeout waiting for host/client processes",
            "host_out_tail": host_out[-1200:],
            "host_err_tail": host_err[-1200:],
            "client_out_tail": client_out[-1200:],
            "client_err_tail": client_err[-1200:],
        }
    finally:
        stop_proc(host_proc)
        if client_proc:
            stop_proc(client_proc)

    host_ev = parse_e2e_events(host_out)
    client_ev = parse_e2e_events(client_out)
    errors = verify_scenario(name, host_ev, client_ev)
    if host_proc.returncode != 0:
        errors.append(f"host exited {host_proc.returncode}: {host_err.strip()[-400:]}")
    if client_proc.returncode != 0:
        errors.append(f"client exited {client_proc.returncode}: {client_err.strip()[-400:]}")

    receipt = {
        "scenario": name,
        "passed": len(errors) == 0,
        "errors": errors,
        "host": host_ev,
        "client": client_ev,
    }
    return len(errors) == 0, receipt


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, default=DEFAULT_BUILD_DIR)
    parser.add_argument("--jk1-root", type=Path, default=DEFAULT_JK1_ROOT)
    parser.add_argument("--mots-root", type=Path, default=DEFAULT_MOTS_ROOT)
    parser.add_argument("--scenario", default="all", help="scenario name or 'all'")
    args = parser.parse_args()

    selected = [s for s in SCENARIOS if args.scenario == "all" or s["name"] == args.scenario]
    if not selected:
        print(f"FAIL: unknown scenario {args.scenario}", file=sys.stderr)
        return 2

    with tempfile.TemporaryDirectory(prefix="openjkdf2-coop-e2e-") as tmp:
        work_dir = Path(tmp)
        print("Building headless Co-op E2E driver against sith_engine...", flush=True)
        driver = build_driver(args.build_dir, work_dir)

        staged = {}
        needed_games = {s["game"] for s in selected}
        if "jk1" in needed_games:
            staged["jk1"] = work_dir / "stage_jk1"
            stage_game_assets(args.jk1_root, staged["jk1"], is_mots=False)
        if "mots" in needed_games:
            staged["mots"] = work_dir / "stage_mots"
            stage_game_assets(args.mots_root, staged["mots"], is_mots=True)

        passed_all = True
        receipts = []
        for spec in selected:
            print(f"RUN  {spec['name']} ({spec['episode']}/{spec['map']})...", flush=True)
            ok, receipt = run_scenario(driver, args.build_dir, staged[spec["game"]], work_dir, spec)
            receipts.append(receipt)
            status = "PASS" if ok else "FAIL"
            print(f"{status} {spec['name']}", flush=True)
            if not ok:
                passed_all = False
                for err in receipt.get("errors", []):
                    print(f"  ERROR: {err}", file=sys.stderr, flush=True)
                if "error" in receipt:
                    print(f"  ERROR: {receipt['error']}", file=sys.stderr, flush=True)

        print(json.dumps({"passed": passed_all, "scenarios": receipts}, indent=2))
        return 0 if passed_all else 1


if __name__ == "__main__":
    sys.exit(main())
