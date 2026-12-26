#!/usr/bin/env python3
"""Exercise the production co-op join gate, score screens and story menus with a scripted host.

Run with python3 src/Tests/run_coop_menu_test.py --cc gcc (or clang).
No assets or network required. GUI drawing, input and transport are stubbed.
"""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from run_cog_locality_test import extract_block, find_compiler, unique_match

SRC = Path(__file__).resolve().parents[1]
TYPES = """
typedef float flex_t;
typedef struct { float x, y, z; } rdVector3;
typedef struct SithThing SithThing;
typedef struct SithSector SithSector;
typedef struct SithSurface SithSurface;
typedef struct SithMessage SithMessage;
"""

STUBS = r"""
#include <assert.h>
#include <stdio.h>
#include <uchar.h>
#include "Platform/Networking/jkCoopJoin.h"

typedef struct { int lastClicked; } jkGuiMenu;
typedef struct { void *palette; } Bitmap;
static Bitmap bitmap, *jkGui_stdBitmaps[] = { &bitmap };
static jkGuiMenu jkGuiCoop_menuVote, jkGuiDecision_menu;
enum { JKGUI_BM_BK_DECISION = 0, JK_GAMEMODE_MAIN = 3 };
static int jkGuiCoop_bInitted = 1, sithNet_isMulti, sithMulti_quitGameState;
static int sithNet_isServer, Main_bHeadless, jkGuiRend_menuNestDepth;
static int jkGuiRend_bStateChangePending, jkSmack_stopTick, jkSmack_nextGuiState;
static uint32_t jkGuiCoop_msLastVoteRefresh;
static jkCoopVoteState s_vote;
static int clicked, hostResult, disconnect, submitted, starts, path, shutdowns, unloads;
static int jkGuiRend_DisplayAndReturnClicked(jkGuiMenu *menu);
static void jkGuiCoop_Startup(void) { assert(0); }
static void jkGuiCoop_RefreshVoteUi(int redraw) {}
static void stdBitmap_EnsureData(Bitmap *b) {}
static void stdBitmap_UnloadData(Bitmap *b) { ++unloads; }
static void jkGui_SetModeMenu(void *palette) {}
static void jkGui_SetModeGame(void) {}
static uint32_t stdPlatform_GetTimeMsec(void) { return 0; }
static void jkCoop_SleepMs(uint32_t ms) { assert(0); }
static void jkCoop_SendVotePacket(int to, uint8_t op, int player, int choice) { assert(0); }
static int campaign;
static int sithMulti_IsCoop(void) { return sithNet_isMulti && campaign; }
int jkCoop_IsActive(void) { return sithMulti_IsCoop(); }
static int intermission, cleanup;
void jkCoop_IntermissionBegin(int step, int stage)
{
    assert(!intermission);
    assert((step == JK_COOP_STEP_MISSION_END && stage == JK_COOP_STAGE_VOTE)
           || (step == JK_COOP_STEP_RESULTS && stage == JK_COOP_STAGE_TALLY));
    intermission = 1;
}
void jkCoop_IntermissionEnd(void) { assert(intermission); ++cleanup; intermission = 0; }
void jkCoop_StoryVoteClose(void) { assert(0); }
void jkCoop_StoryVoteBegin(void) { ++starts; s_vote = (jkCoopVoteState){ .active = 1 }; }
void jkCoop_StoryVoteSubmitLocal(int choice) { submitted = choice; }
void jkCoop_PumpNetwork(void)
{
    if (disconnect == 1) sithNet_isMulti = 0;
    if (disconnect == 2) sithMulti_quitGameState = 2;
    s_vote.resolved = 1;
    s_vote.winner = hostResult;
}
static void sithMulti_Shutdown(void) { ++shutdowns; }
static void jkCoopLoadout_GiveSidesPower(void) { assert(s_vote.resolved || !s_vote.active); }
enum { JK_EPISODE_SINGLEPLAYER = 1, JK_EPISODE_DEATHMATCH = 2, JKM_EPISODE_SABER = 16,
       SITHBIN_NEW_STARS = 16, SITHBIN_SPEND_STARS = 17 };
static struct { int type; } jkEpisode_mLoad;
static int Main_bMotsCompat, jkSmack_gameMode, jkMain_dword_552B98;
static int advances, tallies, forceMenus, starCount, readyChecks, saved;
static void stdControl_SetActivation(int on) { assert(!on); }
void jkCoop_SetLocalReady(int ready, int stage) { assert(!ready && stage == JK_COOP_STAGE_FORCE); }
void jkCoopLoadout_Keep(void) { ++saved; }
int jkCoop_RunIntermissionReady(int afterVideo) { assert(!afterVideo); ++readyChecks; return hostResult; }
static int jkGuiSingleTally_Show(void) { ++tallies; return clicked; }
static double sithPlayer_GetInvItemAmount(int bin) { return starCount; }
static void jkPlayer_idkEndLevel(void) { assert(Main_bMotsCompat); }
static int jkMain_StartNextLevelInEpisode(int first, int branch)
{
    path = branch;
    ++advances;
    return 1;
}
static int jkGuiForce_Show(int a, double b, int c, int d, int *branch, int e)
{ assert(starCount); ++forceMenus; return 1; }
"""

CASES = r"""
static int jkGuiRend_DisplayAndReturnClicked(jkGuiMenu *menu)
{
    if (menu == &jkGuiDecision_menu) return clicked;
    assert(menu == &jkGuiCoop_menuVote && s_vote.active);
    if (clicked) return clicked;
    jkGuiCoop_VoteIdle(menu);
    return menu->lastClicked;
}

static void setup(int click, int result, int drop)
{
    sithNet_isMulti = campaign = 1;
    clicked = click;
    hostResult = result;
    disconnect = drop;
    advances = tallies = forceMenus = starCount = readyChecks = cleanup = saved = 0;
    path = -1;
    starts = shutdowns = submitted = unloads = 0;
    sithMulti_quitGameState = jkSmack_stopTick = jkSmack_nextGuiState = 0;
}

static void checkScores(void)
{
    for (int mots = 0; mots <= 1; ++mots)
    {
        Main_bMotsCompat = mots;
        jkSmack_gameMode = 2;
        for (int host = 0; host <= 1; ++host)
        {
            sithNet_isServer = host;
            for (int saber = 0; saber <= mots; ++saber)
            {
                setup(-1, 0, 0);
                campaign = 0;
                jkEpisode_mLoad.type = saber ? JKM_EPISODE_SABER : JK_EPISODE_DEATHMATCH;
                starCount = 1;
                jkMain_EndLevelScreenShow(0, 0);
                assert(!tallies && !forceMenus && !readyChecks && !shutdowns);
                assert(advances == 1 && path == 1 && !jkSmack_stopTick);
            }
        }
        jkEpisode_mLoad.type = JK_EPISODE_SINGLEPLAYER;
        setup(1, 0, 0);
        sithNet_isMulti = 0;
        starCount = 1;
        jkMain_EndLevelScreenShow(0, 0);
        assert(tallies == 1 && forceMenus == 1 && advances == 1 && !readyChecks);
        setup(-1, 0, 0);
        sithNet_isMulti = 0;
        jkMain_EndLevelScreenShow(0, 0);
        assert(tallies == 1 && !advances && jkSmack_stopTick);

        // Even under a multiplayer episode, only a completed ready check advances co-op.
        jkEpisode_mLoad.type = JK_EPISODE_DEATHMATCH;
        for (int ready = 0; ready <= 1; ++ready)
        {
            setup(1, ready, 0);
            starCount = 1;
            jkMain_EndLevelScreenShow(0, 0);
            assert(tallies == 1 && forceMenus == 1 && cleanup == 1 && saved == 1);
            assert(readyChecks == 1 && advances == ready && shutdowns == !ready);
        }
    }
    puts("PASS JK and MotS match advance, single-player scores and co-op intermission");
}

int main(void)
{
    jkCoopSessionConfig cfg = { .protocolVersion = JK_COOP_PROTOCOL_VERSION };
    assert(!jkCoop_CanJoin(NULL, 0));
    for (int mots = 0; mots <= 1; ++mots)
    {
        cfg.metaFlags = JK_COOP_METAFLAG_FROMSAVE | (mots ? JK_COOP_METAFLAG_MOTS : 0);
        for (int difficulty = 0; difficulty <= 3; ++difficulty)
        {
            cfg.difficulty = difficulty;
            assert(jkCoop_CanJoin(&cfg, mots) == (difficulty <= 2));
            assert(!jkCoop_CanJoin(&cfg, !mots));
        }
    }
    cfg.difficulty = 1;
    cfg.reserved = 1;
    assert(!jkCoop_CanJoin(&cfg, 1));
    cfg.reserved = 0;
    cfg.protocolVersion = 1;
    assert(!jkCoop_CanJoin(&cfg, 1));
    cfg.protocolVersion = 0;
    assert(!jkCoop_CanJoin(&cfg, 1));
    cfg.protocolVersion = JK_COOP_PROTOCOL_VERSION + 1;
    assert(!jkCoop_CanJoin(&cfg, 1));
    puts("PASS join gate for both campaigns, difficulty, version and missing metadata");

    for (int light = 0; light <= 1; ++light)
    {
        int result = light ? JK_COOP_VOTE_LIGHT : JK_COOP_VOTE_DARK;
        /* Vote against the result to prove the host outcome controls progression. */
        setup(light ? JKGUICOOP_BTN_VOTE_B : JKGUICOOP_BTN_VOTE_A, result, 0);
        jkMain_ChoiceShow(0, 0);
        assert(submitted == (light ? JK_COOP_VOTE_DARK : JK_COOP_VOTE_LIGHT));
        assert(!intermission && path == light && !shutdowns && starts == 1 && unloads == 1 && !s_vote.active);
        setup(0, result, 0);
        assert(jkGuiDecision_Show() == light && !submitted && starts == 1);
        setup(light ? JKGUIDECISION_A : JKGUIDECISION_B, result, 0);
        sithNet_isMulti = 0;
        assert(jkGuiDecision_Show() == light && !starts && unloads == 1);
    }
    puts("PASS Light and Dark campaign paths and legacy boolean decisions");
    for (int drop = 1; drop <= 2; ++drop)
    {
        setup(drop == 1 ? 0 : JKGUICOOP_BTN_VOTE_A, JK_COOP_VOTE_DARK, drop);
        jkMain_ChoiceShow(0, 0);
        assert(!intermission && path == -1 && shutdowns == 1 && jkSmack_nextGuiState == JK_GAMEMODE_MAIN);
        assert(jkSmack_stopTick && unloads == 1 && starts == 1 && !s_vote.active);
        setup(0, JK_COOP_VOTE_LIGHT, drop);
        assert(jkGuiDecision_Show() == 0);
    }
    puts("PASS disconnect while idle and after submission cancels without choosing a path");
    checkScores();
    return 0;
}
"""


def source():
    ui = (SRC / "Gui/jkGUICoop.c").read_text(encoding="utf-8")
    decision = (SRC / "Gui/jkGUIDecision.c").read_text(encoding="utf-8")
    core = (SRC / "Gameplay/jkCoop.c").read_text(encoding="utf-8")
    main = (SRC / "Main/jkMain.c").read_text(encoding="utf-8")
    parts = [STUBS]
    for key in ("JKGUICOOP_BTN_VOTE_A", "JKGUICOOP_BTN_VOTE_B"):
        parts.append(unique_match(rf"^#define {key}\s+.*$", ui, key).group())
    parts.append(extract_block(decision, r"^enum jkGuiDecisionButton_t\b", "buttons") + ";")
    parts.append(extract_block(core, r"^void jkCoop_GetVoteState\(", "vote state"))
    parts.append(unique_match(r"^#define JKGUICOOP_DOUBLE_CLICK_MS .*$", ui, "double click").group())
    parts.append(extract_block(ui, r"^static void jkGuiCoop_VoteIdle\([^;]*?\)\s*\{", "idle"))
    parts.append(extract_block(ui, r"^int jkGuiCoop_ShowStoryVote\(", "menu"))
    parts.append("static int (*s_fnUiStoryVote)(void) = jkGuiCoop_ShowStoryVote;")
    parts.append(extract_block(core, r"^int jkCoop_RunStoryVote\(", "hook"))
    parts.append(extract_block(decision, r"^int jkGuiDecision_Show\(", "boolean decision"))
    parts.append(extract_block(main, r"^void jkMain_ChoiceShow\(", "campaign branch"))
    parts.append(extract_block(main, r"^void jkMain_EndLevelScreenShow\(", "end of level"))
    return "\n\n".join(parts + [CASES])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC"))
    cc = find_compiler(parser.parse_args().cc)
    with tempfile.TemporaryDirectory(prefix="coop-menu-") as tmp:
        work = Path(tmp)
        exe = work / ("menu.exe" if os.name == "nt" else "menu")
        (work / "types.h").write_text(TYPES, encoding="utf-8")
        (work / "menu.c").write_text(source(), encoding="utf-8")
        subprocess.run([cc, "-std=c11", "-Wall", "-Werror", "-I.", "-I", str(SRC),
                        "menu.c", "-o", str(exe)], cwd=work, timeout=60, check=True)
        subprocess.run([str(exe)], cwd=work, timeout=5, check=True)
