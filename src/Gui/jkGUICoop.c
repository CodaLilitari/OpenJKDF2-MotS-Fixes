// JKWeb campaign launcher and network-pumped intermission screens.
// Adapted from Vespera's co-op work in OpenJKDF2-MotS-Fixes.
#ifdef JKWEB_COOP
#include "jkGUICoop.h"
#include "General/stdBitmap.h"
#include "General/stdString.h"
#include "General/stdFont.h"
#include "Engine/rdMaterial.h"
#include "jk.h"
#include "Gui/jkGUI.h"
#include "Gui/jkGUIRend.h"
#include "Gui/jkGUIDialog.h"
#include "Gui/jkGUIForce.h"
#include "Main/jkStrings.h"
#include "Main/jkMain.h"
#include "Main/Main.h"
#include "Dss/sithMulti.h"
#include "Gameplay/jkCoop.h"
#include "Gameplay/sithPlayer.h"
#include "World/jkPlayer.h"
#include "Win95/stdComm.h"
#include "Platform/Networking/WSRelay/stdComm_WSRelay.h"
#include <emscripten.h>
#include <string.h>

#define JKGUICOOP_BTN_READY    (301)
#define JKGUICOOP_BTN_FORCE    (302)
#define JKGUICOOP_BTN_LAUNCH   (303)
#define JKGUICOOP_BTN_VOTE_A   (45)
#define JKGUICOOP_BTN_VOTE_B   (46)

static int jkGuiCoop_bInitted;
static int32_t jkGuiCoop_listArrows[2] = {JKGUI_BM_UP_15, JKGUI_BM_DOWN_15};
static Darray jkGuiCoop_dArrayReady;
static int jkGuiCoop_bLocalReady = 0;
static int jkGuiCoop_bReadyIsHost = 0;
static uint32_t jkGuiCoop_msLastReadyRefresh = 0;
static char16_t jkGuiCoop_wReadySubtitle[128];
static char16_t jkGuiCoop_wReadyStars[128];

static uint32_t jkGuiCoop_msLastVoteRefresh = 0;
static char16_t jkGuiCoop_wVoteTally[160];
static char16_t jkGuiCoop_wVoteStatus[160];

// Keep one path through the normal player setup and multiplayer menus.
// The landing page's shortcut is consumed once, even if the host cancels.
int jkGuiCoop_HostPending(void)
{
    return EM_ASM_INT({ return Module['jkCoopHost'] === true; });
}

void jkGuiCoop_ApplyCharacterToEngine(void)
{
    jkCoop_SetUseCampaignDefaultSkin(1);
    memset(&jkGuiMultiplayer_mpcInfo, 0, sizeof(jkGuiMultiplayer_mpcInfo));
    stdString_SafeWStrCopy(jkGuiMultiplayer_mpcInfo.name, jkPlayer_playerShortName, 32);
    // The world has not loaded yet. Use the opening hero for player creation.
    // Once in-game, jkDSS resolves the actual hero from the level template.
    stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.model, "ky.3do", 32);
    stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.soundClass, "ky.snd", 32);
    stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.sideMat, "sabergreen1.mat", 32);
    stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.tipMat, "sabergreen0.mat", 32);
    jkGuiMultiplayer_mpcInfo.jediRank = jkPlayer_GetJediRank();
    jkGuiMultiplayer_mpcInfo.personality = 1;
}

enum {
    HOST_TITLE, HOST_CAMPAIGN, HOST_NAME_LABEL, HOST_NAME, HOST_PASSWORD_LABEL, HOST_PASSWORD,
    HOST_DIFFICULTY, HOST_EASY, HOST_MEDIUM, HOST_HARD, HOST_FRIENDLY_FIRE, HOST_SCALING,
    HOST_CANCEL, HOST_OK
};
static int jkGuiCoop_Difficulty(jkGuiElement*, jkGuiMenu*, int32_t, int32_t, int);
static jkGuiElement jkGuiCoop_aHostElements[] = {
    {ELEMENT_TEXT, 0, 6, "GUIEXT_COOP_HOST", 3, {20, 20, 600, 40}, 1},
    {ELEMENT_TEXT, 0, 2, NULL, 3, {20, 72, 600, 32}, 1},
    {ELEMENT_TEXT, 0, 0, "GUIEXT_COOP_GAME_NAME", 2, {110, 128, 130, 24}, 1},
    {ELEMENT_TEXTBOX, 0, 0, NULL, 31, {246, 128, 272, 24}, 1},
    {ELEMENT_TEXT, 0, 0, "GUINET_PASSWORD", 2, {110, 166, 130, 24}, 1},
    {ELEMENT_TEXTBOX, 0, 0, NULL, 16, {246, 166, 272, 24}, 1},
    {ELEMENT_TEXT, 0, 2, "GUI_DIFFICULTY", 3, {20, 218, 600, 32}, 1},
    {ELEMENT_CHECKBOX, 0, 0, "GUI_EASY", 0, {114, 258, 120, 26}, 1, 0, NULL, NULL, jkGuiCoop_Difficulty},
    {ELEMENT_CHECKBOX, 0, 0, "GUI_MED", 0, {258, 258, 130, 26}, 1, 0, NULL, NULL, jkGuiCoop_Difficulty},
    {ELEMENT_CHECKBOX, 0, 0, "GUI_HARD", 0, {414, 258, 120, 26}, 1, 0, NULL, NULL, jkGuiCoop_Difficulty},
    {ELEMENT_CHECKBOX, 0, 0, "GUIEXT_COOP_RULE_FF", 0, {114, 316, 396, 24}, 1},
    {ELEMENT_CHECKBOX, 0, 0, "GUIEXT_COOP_RULE_SCALING", 0, {114, 350, 396, 24}, 1},
    {ELEMENT_TEXTBUTTON, -1, 2, "GUI_CANCEL", 3, {20, 430, 160, 40}, 1},
    {ELEMENT_TEXTBUTTON, 1, 2, "GUI_OK", 3, {440, 430, 180, 40}, 1},
    {ELEMENT_END}
};
static jkGuiMenu jkGuiCoop_menuHost = {
    // -1: no line for hints. As 0, it was the title, which the hints blanked.
    jkGuiCoop_aHostElements, -1, 0xFFFF, 0xFFFF, 0xF, NULL, NULL, jkGui_stdBitmaps, jkGui_stdFonts,
    0, NULL, "thermloop01.wav", "thrmlpu2.wav", NULL, NULL, NULL, 0, NULL, NULL
};

static int jkGuiCoop_Difficulty(jkGuiElement* clicked, jkGuiMenu* menu, int32_t x, int32_t y, int redraw)
{
    for (int i = HOST_EASY; i <= HOST_HARD; ++i)
    {
        jkGuiElement* button = &jkGuiCoop_aHostElements[i];
        button->selectedTextEntry = (clicked == button);
        if (menu)
            jkGuiRend_UpdateAndDrawClickable(button, menu, 1);
    }
    if (menu)
        jkGuiRend_Paint(menu);
    return 0;
}

int jkGuiCoop_ShowHostScreen(void)
{
    EM_ASM({ Module['jkCoopHost'] = false; });
    if (!stdComm_WSRelay_CampaignReady())
        return -1;

    char episode[32], map[32];
    static char16_t name[32], password[32];
    stdString_SafeStrCopy(episode, Main_bMotsCompat ? "JKM" : "JK1", sizeof(episode));
    stdString_SafeStrCopy(map, Main_bMotsCompat ? "s1l1_rebelbase.jkl" : "01narshadda.jkl", sizeof(map));
    jkGuiElement* e = jkGuiCoop_aHostElements;
    e[HOST_CAMPAIGN].wstr = Main_bMotsCompat ? u"Mysteries of the Sith / 2 players" : u"Jedi Knight / 2 players";
    e[HOST_NAME].wstr = name;
    e[HOST_PASSWORD].wstr = password;
    jk_snwprintf(name, 32, u"%ls's Co-op", jkPlayer_playerShortName);
    password[0] = 0;
    jkCoopSessionConfig cfg;
    jkCoop_InitDefaultConfig(&cfg);
    jkGuiCoop_Difficulty(&e[HOST_EASY + cfg.difficulty], NULL, 0, 0, 0);
    e[HOST_FRIENDLY_FIRE].selectedTextEntry = 0;
    e[HOST_SCALING].selectedTextEntry = 1;
    jkGuiRend_MenuSetReturnKeyShortcutElement(&jkGuiCoop_menuHost, &e[HOST_OK]);
    jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiCoop_menuHost, &e[HOST_CANCEL]);
    if (jkGuiRend_DisplayAndReturnClicked(&jkGuiCoop_menuHost) != 1)
        return -1;
    if (!name[0])
        stdString_SafeWStrCopy(name, u"Co-op", 32);
    for (char16_t* p = name; *p; ++p)
        if (*p == ':') *p = '-';

    cfg.difficulty = e[HOST_EASY].selectedTextEntry ? 0 : e[HOST_HARD].selectedTextEntry ? 2 : 1;
    cfg.rules = JK_COOP_RULE_SYNC_CUTSCENES;
    if (e[HOST_FRIENDLY_FIRE].selectedTextEntry) cfg.rules |= JK_COOP_RULE_FRIENDLY_FIRE;
    if (e[HOST_SCALING].selectedTextEntry) cfg.rules |= JK_COOP_RULE_ENEMY_SCALING;

    // Provider zero is JK Zone. Publish the session rules before opening the room.
    stdComm_CloseConnection();
    HRESULT hr = stdComm_OpenConnection(NULL);
    if (!hr)
    {
        sithNet_scorelimit = 0;
        sithNet_multiplayer_timelimit = 0;
        jkCoop_ApplySessionConfig(&cfg);
        sithMulti_SetCoopMode(1);
        jkGuiCoop_ApplyCharacterToEngine();
        hr = sithMulti_CreatePlayer(name, password, episode, map, 2, password[0] ? SESSIONFLAG_PASSWORD : 0,
                                    MULTIMODEFLAG_COOP | MULTIMODEFLAG_4, 16, 0);
        if (!hr)
        {
            if (jkMain_loadFile2(episode, map))
                return 1;
            sithMulti_Shutdown();
        }
    }
    sithMulti_ClearCoopFlags();
    jkCoop_ResetSession();
    stdComm_CloseConnection();
    jkGuiDialog_ErrorDialog(jkStrings_GetUniStringWithFallback("GUINET_HOSTERROR"),
                            jkStrings_GetUniStringWithFallback("GUINET_NOCONNECT"));
    return -1;
}

enum jkGuiCoopReadyElmt_t
{
    COOPREADY_HINT = 0,
    COOPREADY_TITLE,
    COOPREADY_SUBTITLE,
    COOPREADY_LIST,
    COOPREADY_STARS,
    COOPREADY_FORCE_BTN,
    COOPREADY_QUIT_BTN,
    COOPREADY_READY_BTN,
    COOPREADY_LAUNCH_BTN,
    COOPREADY_END,
};

static void jkGuiCoop_ReadyIdle(jkGuiMenu* pMenu);

static jkGuiElement jkGuiCoop_aReadyElements[COOPREADY_END + 1] = {
    { ELEMENT_TEXT,       0,                    0, NULL,                     3, {   0, 410, 640,  18 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    6, "GUIEXT_COOP_READY_TITLE",3, {  20,  18, 600,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    2, jkGuiCoop_wReadySubtitle, 3, {  20,  66, 600,  26 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_LISTBOX,    0,                    0, NULL,                     0, {  80, 102, 480, 220 }, 1, 0, NULL, NULL, NULL, jkGuiCoop_listArrows, {0}, 0 },
    { ELEMENT_TEXT,       0,                    1, jkGuiCoop_wReadyStars,    3, {  40, 334, 560,  24 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, JKGUICOOP_BTN_FORCE,  2, "GUIEXT_COOP_FORCE_BTN",  3, { 210, 368, 220,  36 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, -1,                   2, "GUI_QUIT",               3, {  20, 430, 160,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, JKGUICOOP_BTN_READY,  2, "GUIEXT_COOP_READY_BTN",  3, { 220, 430, 200,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, JKGUICOOP_BTN_LAUNCH, 2, "GUIEXT_COOP_LAUNCH_BTN", 3, { 440, 430, 180,  40 }, 0, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_END,        0,                    0, NULL,                     0, {   0,   0,   0,   0 }, 0, 0, NULL, NULL, NULL, NULL, {0}, 0 },
};

static jkGuiMenu jkGuiCoop_menuReady = {
    jkGuiCoop_aReadyElements, 0, 0xFFFF, 0xFFFF, 0xF, NULL, NULL, jkGui_stdBitmaps, jkGui_stdFonts,
    0, jkGuiCoop_ReadyIdle, "thermloop01.wav", "thrmlpu2.wav", NULL, NULL, NULL, 0, NULL, NULL
};

static const char* jkGuiCoop_StageLabel(uint8_t stage, int bReady)
{
    if (bReady)
        return "READY";
    switch (stage)
    {
        case JK_COOP_STAGE_TALLY:    return "Viewing Tally";
        case JK_COOP_STAGE_FORCE:    return "Spending Force Stars";
        case JK_COOP_STAGE_VOTE:     return "Voting";
        case JK_COOP_STAGE_CUTSCENE: return "Cutscene";
        default:                     return "Waiting";
    }
}

static void jkGuiCoop_RefreshReadyUi(int bRedraw)
{
    jkCoopReadyState st;
    jkCoop_GetReadyState(&st);

    int total = 0;
    int readyCount = 0;
    jkGuiRend_DarrayFreeEntry(&jkGuiCoop_dArrayReady);

    for (uint32_t i = 0; i < jkPlayer_maxPlayers && i < 32; i++)
    {
        if (!(st.connectedMask & (1u << i)))
            continue;
        total++;
        int bReady = !!(st.readyMask & (1u << i));
        if (bReady)
            readyCount++;
        char nameBuf[64];
        stdString_WcharToChar(nameBuf, jkPlayer_playerInfos[i].player_name, sizeof(nameBuf) - 1);
        nameBuf[sizeof(nameBuf) - 1] = 0;
        if (!nameBuf[0])
            snprintf(nameBuf, sizeof(nameBuf), "Player %u", (unsigned)(i + 1));

        char rowBuf[128];
        snprintf(rowBuf, sizeof(rowBuf), "%s  -  [%s]", nameBuf, jkGuiCoop_StageLabel(st.playerStages[i], bReady));
        char16_t wRow[128];
        stdString_CharToWchar(wRow, rowBuf, 127);
        wRow[127] = 0;
        jkGuiRend_DarrayReallocStr(&jkGuiCoop_dArrayReady, wRow, 0);
    }

    if (total == 0)
        jkGuiRend_DarrayReallocStr(&jkGuiCoop_dArrayReady, u"Waiting for party...", 0);

    jkGuiRend_DarrayReallocStr(&jkGuiCoop_dArrayReady, NULL, 0);
    jkGuiRend_SetClickableString(&jkGuiCoop_aReadyElements[COOPREADY_LIST], &jkGuiCoop_dArrayReady);

    char subBuf[128];
    snprintf(subBuf, sizeof(subBuf), "Party Ready: %d / %d", readyCount, total);
    stdString_CharToWchar(jkGuiCoop_wReadySubtitle, subBuf, 127);
    jkGuiCoop_wReadySubtitle[127] = 0;

    int stars = (int)sithPlayer_GetInvItemAmount(SITHBIN_NEW_STARS) +
                (int)sithPlayer_GetInvItemAmount(SITHBIN_SPEND_STARS);
    if (stars > 0)
    {
        char starBuf[128];
        snprintf(starBuf, sizeof(starBuf), "Unspent Force Stars: %d (Light & Dark powers unlocked freely)", stars);
        stdString_CharToWchar(jkGuiCoop_wReadyStars, starBuf, 127);
        jkGuiCoop_wReadyStars[127] = 0;
    }
    else
    {
        stdString_SafeWStrCopy(jkGuiCoop_wReadyStars, u"All Force Stars allocated", 128);
    }

    jkGuiCoop_aReadyElements[COOPREADY_READY_BTN].wstr =
        jkStrings_GetUniStringWithFallback(jkGuiCoop_bLocalReady ? "GUIEXT_COOP_UNREADY_BTN" : "GUIEXT_COOP_READY_BTN");
    jkGuiCoop_aReadyElements[COOPREADY_LAUNCH_BTN].bIsVisible = jkGuiCoop_bReadyIsHost;

    if (bRedraw)
    {
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aReadyElements[COOPREADY_SUBTITLE], &jkGuiCoop_menuReady, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aReadyElements[COOPREADY_LIST], &jkGuiCoop_menuReady, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aReadyElements[COOPREADY_STARS], &jkGuiCoop_menuReady, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aReadyElements[COOPREADY_READY_BTN], &jkGuiCoop_menuReady, 1);
    }
}

static void jkGuiCoop_ReadyIdle(jkGuiMenu* pMenu)
{
    jkCoop_PumpNetwork();

    if (!sithNet_isMulti || sithMulti_quitGameState == 2)
    {
        pMenu->lastClicked = -1;
        return;
    }

    if (jkGuiCoop_bReadyIsHost && jkCoop_AreAllPlayersReady() && !jkCoop_IsBarrierReleased())
    {
        jkCoop_HostReleaseBarrier();
    }

    if (jkCoop_IsBarrierReleased())
    {
        pMenu->lastClicked = 1;
        return;
    }

    uint32_t now = stdPlatform_GetTimeMsec();
    if (now - jkGuiCoop_msLastReadyRefresh >= 200)
    {
        jkGuiCoop_msLastReadyRefresh = now;
        jkGuiCoop_RefreshReadyUi(1);
    }
}

int jkGuiCoop_ShowIntermissionReady(int bIsHost)
{
    if (!jkGuiCoop_bInitted)
        jkGuiCoop_Startup();

    jkGuiCoop_bReadyIsHost = bIsHost;
    jkGuiCoop_bLocalReady = 0;
    jkGuiCoop_msLastReadyRefresh = 0;

    stdBitmap_EnsureData(jkGui_stdBitmaps[JKGUI_BM_BK_TALLY]);
    jkGui_SetModeMenu(jkGui_stdBitmaps[JKGUI_BM_BK_TALLY]->palette);

    jkGuiRend_DarrayNewStr(&jkGuiCoop_dArrayReady, 32, 1);
    jkCoop_SetLocalReady(0, JK_COOP_STAGE_READY);
    jkGuiCoop_RefreshReadyUi(0);

    int ret = 1;
    for (;;)
    {
        jkGuiRend_MenuSetReturnKeyShortcutElement(&jkGuiCoop_menuReady, &jkGuiCoop_aReadyElements[COOPREADY_READY_BTN]);
        jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiCoop_menuReady, &jkGuiCoop_aReadyElements[COOPREADY_QUIT_BTN]);
        int clicked = jkGuiRend_DisplayAndReturnClicked(&jkGuiCoop_menuReady);

        if (!sithNet_isMulti || sithMulti_quitGameState == 2)
        {
            ret = -1;
            break;
        }
        if (clicked == 1 || jkCoop_IsBarrierReleased())
        {
            ret = 1;
            break;
        }
        if (clicked == -1)
        {
            if (jkGuiDialog_YesNoDialog(jkStrings_GetUniStringWithFallback("GUI_ABORT_GAME"),
                                        jkStrings_GetUniStringWithFallback("GUI_CONFIRM_ABORT")))
            {
                ret = -1;
                break;
            }
            continue;
        }
        if (clicked == JKGUICOOP_BTN_READY)
        {
            jkGuiCoop_bLocalReady = !jkGuiCoop_bLocalReady;
            jkCoop_SetLocalReady(jkGuiCoop_bLocalReady, JK_COOP_STAGE_READY);
            if (bIsHost && jkCoop_AreAllPlayersReady())
            {
                jkCoop_HostReleaseBarrier();
                ret = 1;
                break;
            }
            jkGuiCoop_RefreshReadyUi(0);
            continue;
        }
        if (clicked == JKGUICOOP_BTN_FORCE)
        {
            jkGuiCoop_bLocalReady = 0;
            jkCoop_SetLocalReady(0, JK_COOP_STAGE_FORCE);
            jkGuiForce_Show(1, 0, 0, NULL, NULL, 0);
            stdBitmap_EnsureData(jkGui_stdBitmaps[JKGUI_BM_BK_TALLY]);
            jkGui_SetModeMenu(jkGui_stdBitmaps[JKGUI_BM_BK_TALLY]->palette);
            jkCoop_SetLocalReady(0, JK_COOP_STAGE_READY);
            jkGuiCoop_RefreshReadyUi(0);
            continue;
        }
        if (clicked == JKGUICOOP_BTN_LAUNCH && bIsHost)
        {
            jkCoop_SetLocalReady(1, JK_COOP_STAGE_READY);
            jkCoop_HostReleaseBarrier();
            ret = 1;
            break;
        }
    }

    jkGuiRend_DarrayFree(&jkGuiCoop_dArrayReady);
    jkGui_SetModeGame();
    return ret;
}

// ---------------------------------------------------------------------------
// Screen 6: JK1 Level 14 Story-Only Party Vote

enum jkGuiCoopVoteElmt_t
{
    COOPVOTE_TITLE = 0,
    COOPVOTE_PROMPT,
    COOPVOTE_SUBTITLE,
    COOPVOTE_TALLY,
    COOPVOTE_STATUS,
    COOPVOTE_DARK_BTN,
    COOPVOTE_LIGHT_BTN,
    COOPVOTE_END,
};

static void jkGuiCoop_VoteIdle(jkGuiMenu* pMenu);

static jkGuiElement jkGuiCoop_aVoteElements[COOPVOTE_END + 1] = {
    { ELEMENT_TEXT,       0,                  6, "GUIEXT_COOP_VOTE_TITLE",    3, {  20,  24, 600,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                  2, NULL,                        3, {  40,  76, 560,  32 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                  0, "GUIEXT_COOP_VOTE_SUBTITLE", 3, {  40, 114, 560,  24 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                  2, jkGuiCoop_wVoteTally,        3, {  40, 156, 560,  32 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                  1, jkGuiCoop_wVoteStatus,       3, {  40, 196, 560,  26 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, JKGUICOOP_BTN_VOTE_B,2, NULL,                       3, { 40, 275, 260,  44 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, JKGUICOOP_BTN_VOTE_A,2, NULL,                       3, { 340, 275, 260,  44 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_END,        0,                  0, NULL,                        0, {   0,   0,   0,   0 }, 0, 0, NULL, NULL, NULL, NULL, {0}, 0 },
};

static jkGuiMenu jkGuiCoop_menuVote = {
    jkGuiCoop_aVoteElements, -1, 0x0E1, 0x0FF, 0x0F, NULL, NULL, jkGui_stdBitmaps, jkGui_stdFonts,
    0, jkGuiCoop_VoteIdle, "thermloop01.wav", "thrmlpu2.wav", NULL, NULL, NULL, 0, NULL, NULL
};

static void jkGuiCoop_RefreshVoteUi(int bRedraw)
{
    jkCoopVoteState vs;
    jkCoop_GetVoteState(&vs);

    char tallyBuf[160];
    snprintf(tallyBuf, sizeof(tallyBuf), "Light %d     Dark %d     Votes %d/%d",
             vs.lightVotes, vs.darkVotes, vs.lightVotes + vs.darkVotes, vs.totalVoters);
    stdString_CharToWchar(jkGuiCoop_wVoteTally, tallyBuf, 159);
    jkGuiCoop_wVoteTally[159] = 0;

    if (vs.localVote == JK_COOP_VOTE_LIGHT)
        stdString_SafeWStrCopy(jkGuiCoop_wVoteStatus, u"Your vote: Light Side (waiting for party...)", 160);
    else if (vs.localVote == JK_COOP_VOTE_DARK)
        stdString_SafeWStrCopy(jkGuiCoop_wVoteStatus, u"Your vote: Dark Side (waiting for party...)", 160);
    else
        stdString_SafeWStrCopy(jkGuiCoop_wVoteStatus, u"Cast your vote (host breaks ties)", 160);

    if (bRedraw)
    {
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aVoteElements[COOPVOTE_TALLY], &jkGuiCoop_menuVote, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aVoteElements[COOPVOTE_STATUS], &jkGuiCoop_menuVote, 1);
    }
}

static void jkGuiCoop_VoteIdle(jkGuiMenu* pMenu)
{
    jkCoop_PumpNetwork();

    jkCoopVoteState vs;
    jkCoop_GetVoteState(&vs);
    if (!sithNet_isMulti || sithMulti_quitGameState == 2)
    {
        pMenu->lastClicked = -1;
        return;
    }
    if (vs.resolved)
    {
        pMenu->lastClicked = (vs.winner == JK_COOP_VOTE_DARK) ? JKGUICOOP_BTN_VOTE_B : JKGUICOOP_BTN_VOTE_A;
        return;
    }

    uint32_t now = stdPlatform_GetTimeMsec();
    if (now - jkGuiCoop_msLastVoteRefresh >= 200)
    {
        jkGuiCoop_msLastVoteRefresh = now;
        jkGuiCoop_RefreshVoteUi(1);
    }
}

int jkGuiCoop_ShowStoryVote(void)
{
    if (!jkGuiCoop_bInitted)
        jkGuiCoop_Startup();

    jkGuiCoop_msLastVoteRefresh = 0;
    stdBitmap_EnsureData(jkGui_stdBitmaps[JKGUI_BM_BK_DECISION]);
    jkGui_SetModeMenu(jkGui_stdBitmaps[JKGUI_BM_BK_DECISION]->palette);

    // jkCoop_RunStoryVote owns initialization. Keep the three possible
    // results distinct all the way to jkMain_ChoiceShow.
    jkGuiCoop_RefreshVoteUi(0);

    int winner = JK_COOP_VOTE_NONE;
    for (;;)
    {
        int clicked = jkGuiRend_DisplayAndReturnClicked(&jkGuiCoop_menuVote);
        jkCoopVoteState vs;
        jkCoop_GetVoteState(&vs);

        if (!sithNet_isMulti || sithMulti_quitGameState == 2)
            break;
        if (vs.resolved)
        {
            winner = vs.winner;
            break;
        }
        if (clicked == JKGUICOOP_BTN_VOTE_A)
        {
            jkCoop_StoryVoteSubmitLocal(JK_COOP_VOTE_LIGHT);
        }
        else if (clicked == JKGUICOOP_BTN_VOTE_B)
        {
            jkCoop_StoryVoteSubmitLocal(JK_COOP_VOTE_DARK);
        }

        jkCoop_PumpNetwork();
        jkCoop_GetVoteState(&vs);
        if (!sithNet_isMulti || sithMulti_quitGameState == 2)
            break;
        if (vs.resolved)
        {
            winner = vs.winner;
            break;
        }
        jkGuiCoop_RefreshVoteUi(0);
    }

    jkGui_SetModeGame();
    stdBitmap_UnloadData(jkGui_stdBitmaps[JKGUI_BM_BK_DECISION]);
    return winner;
}

void jkGuiCoop_Startup(void)
{
    jkGui_InitMenu(&jkGuiCoop_menuHost, jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]);
    jkGui_InitMenu(&jkGuiCoop_menuReady, jkGui_stdBitmaps[JKGUI_BM_BK_TALLY]);
    jkGui_InitMenu(&jkGuiCoop_menuVote, jkGui_stdBitmaps[JKGUI_BM_BK_DECISION]);
    jkGuiCoop_aReadyElements[COOPREADY_SUBTITLE].wstr = jkGuiCoop_wReadySubtitle;
    jkGuiCoop_aReadyElements[COOPREADY_STARS].wstr = jkGuiCoop_wReadyStars;
    // Retail JK does not define the single-player decision menu's keys
    // in every release. Never render an unresolved narrow key as UTF-16.
    const char16_t* prompt = jkStrings_GetUniString("GUI_LIGHT_OR_DARK");
    const char16_t* light = jkStrings_GetUniString("GUI_LIGHTSIDE");
    const char16_t* dark = jkStrings_GetUniString("GUI_DARKSIDE");
    jkGuiCoop_aVoteElements[COOPVOTE_PROMPT].wstr = prompt ? prompt : u"Choose a path";
    jkGuiCoop_aVoteElements[COOPVOTE_LIGHT_BTN].wstr = light ? light : u"Light Side";
    jkGuiCoop_aVoteElements[COOPVOTE_DARK_BTN].wstr = dark ? dark : u"Dark Side";
    jkGuiCoop_aVoteElements[COOPVOTE_TALLY].wstr = jkGuiCoop_wVoteTally;
    jkGuiCoop_aVoteElements[COOPVOTE_STATUS].wstr = jkGuiCoop_wVoteStatus;
    jkCoop_SetIntermissionUiHooks(jkGuiCoop_ShowIntermissionReady, jkGuiCoop_ShowStoryVote);
    jkGuiCoop_bInitted = 1;
}

void jkGuiCoop_Shutdown(void)
{
    jkCoop_SetIntermissionUiHooks(NULL, NULL);
    jkGuiCoop_bInitted = 0;
}
#endif
