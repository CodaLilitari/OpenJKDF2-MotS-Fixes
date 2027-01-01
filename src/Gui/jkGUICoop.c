#include "jkGUICoop.h"
#include "Gameplay/jkCoopLook.h"

#include "General/Darray.h"
#include "General/stdBitmap.h"
#include "General/stdConffile.h"
#include "General/stdFileUtil.h"
#include "General/stdFnames.h"
#include "General/stdFont.h"
#include "General/stdString.h"
#include "Engine/rdMaterial.h"
#include "stdPlatform.h"
#include "jk.h"
#include "Gui/jkGUI.h"
#include "Gui/jkGUIRend.h"
#include "Gui/jkGUIDialog.h"
#include "Gui/jkGUIForce.h"
#include "Gui/jkGUISingleplayer.h"
#include "Gui/jkGUITitle.h"
#include "Main/jkEpisode.h"
#include "Main/jkMain.h"
#include "Main/jkRes.h"
#include "Main/jkStrings.h"
#include "Main/Main.h"
#include "Dss/sithGamesave.h"
#include "Dss/sithMulti.h"
#include "Platform/Networking/jkCoopJoin.h"
#include "Gameplay/sithPlayer.h"
#include "World/jkPlayer.h"
#include "Win95/stdComm.h"
#include "Platform/wuRegistry.h"

#ifdef PLATFORM_GNS
#include "Platform/Networking/GNS/stdComm_GNS.h"
#endif

#ifdef PLATFORM_JKZONE
#include "Platform/Networking/JKZone/stdComm_JKZone.h"
#include "Platform/Networking/JKZone/jkzone_gui.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern char16_t jkGuiMultiplayer_ipText[256];
extern int jkGuiNetHost_portNum;

#define JKGUICOOP_CONN_GNS     (0)
#define JKGUICOOP_CONN_JKZONE  (1)

#define JKGUICOOP_BTN_JOIN     (100)
#define JKGUICOOP_BTN_HOST     (101)
#define JKGUICOOP_BTN_CHAR     (102)
#define JKGUICOOP_BTN_LOADSAVE (201)
#define JKGUICOOP_BTN_SABER_L  (210)
#define JKGUICOOP_BTN_SABER_R  (211)
#define JKGUICOOP_BTN_READY    (301)
#define JKGUICOOP_BTN_FORCE    (302)
#define JKGUICOOP_BTN_LAUNCH   (303)
#define JKGUICOOP_BTN_VOTE_A   (45)
#define JKGUICOOP_BTN_VOTE_B   (46)

#define JKGUICOOP_DEFAULT_MAX_PLAYERS (4)
#define JKGUICOOP_MIN_PLAYERS         (2)
#define JKGUICOOP_MAX_PLAYERS         (16)
#define JKGUICOOP_DEFAULT_TICKRATE    (180)
#define JKGUICOOP_JKZONE_TICKRATE     (16)

static int jkGuiCoop_bInitted = 0;
static int32_t jkGuiCoop_listArrows[2] = {JKGUI_BM_UP_15, JKGUI_BM_DOWN_15};

// Persistent Co-op settings
static char16_t jkGuiCoop_wGameName[32];
static char16_t jkGuiCoop_wPassword[32];
static char16_t jkGuiCoop_wMaxPlayers[16];
static char16_t jkGuiCoop_wPortOrRelay[256];
static char16_t jkGuiCoop_wJoinAddr[256];
static char16_t jkGuiCoop_wJoinPassword[32];
static char16_t jkGuiCoop_wCharSummary[128];
static char16_t jkGuiCoop_wSaveStatus[128];
static int jkGuiCoop_maxPlayers = JKGUICOOP_DEFAULT_MAX_PLAYERS;
static int jkGuiCoop_difficulty = 1; // 0=Easy, 1=Medium, 2=Hard
static int jkGuiCoop_connection = JKGUICOOP_CONN_GNS;
static uint32_t jkGuiCoop_rules = JK_COOP_RULES_DEFAULT;
static int jkGuiCoop_portNum = 27020;

// Selected Co-op character skin & saber
static int jkGuiCoop_useCampaignDefault = 1;
static char jkGuiCoop_skinModel[32] = {0};
static char jkGuiCoop_skinSnd[32] = {0};
static char jkGuiCoop_saberSide[32];
static char jkGuiCoop_saberTip[32];

// Selected Co-op save when hosting from a save
static int jkGuiCoop_bHasLoadedSave = 0;
static char jkGuiCoop_saveFile[128] = {0};
static char jkGuiCoop_saveEpisode[32] = {0};
static char jkGuiCoop_saveJkl[128] = {0};
static char16_t jkGuiCoop_wSaveTitle[128] = {0};

// Host screen lists
static Darray jkGuiCoop_dArrayEpisodes;
static Darray jkGuiCoop_dArrayLevels;

// Join screen state
static Darray jkGuiCoop_dArrayRooms;
static int jkGuiCoop_aRoomEntryMap[32];
static int jkGuiCoop_numShownRooms = 0;
static uint32_t jkGuiCoop_msLastEnum = 0;
static GUID_idk jkGuiCoop_selectedGuid;
static char16_t jkGuiCoop_wDetail1[160];
static char16_t jkGuiCoop_wDetail2[160];
static char16_t jkGuiCoop_wDetail3[160];
static char16_t jkGuiCoop_wDetail4[160];
static char16_t jkGuiCoop_wJoinTypedAddr[256];
static uint32_t jkGuiCoop_msJoinAddrTyped = 0;

// Character screen state
typedef struct jkGuiCoop_ModelEntry
{
    char modelFpath[32];
    char sndFpath[32];
    char16_t displayName[64];
} jkGuiCoop_ModelEntry;

typedef struct jkGuiCoop_SaberEntry
{
    char sideMat[32];
    char tipMat[32];
    char16_t displayName[48];
} jkGuiCoop_SaberEntry;

static jkGuiCoop_ModelEntry* jkGuiCoop_aModels = NULL;
static int jkGuiCoop_numModels = 0;
static jkGuiCoop_SaberEntry* jkGuiCoop_aSabers = NULL;
static int jkGuiCoop_numSabers = 0;
static int jkGuiCoop_charSaberIdx = 0;
static Darray* jkGuiCoop_pActiveCharDarray = NULL;
static char16_t jkGuiCoop_wCharDetail[160];
static char16_t jkGuiCoop_wCharSaberName[64];

// Intermission ready & story vote state
static int jkGuiCoop_bLocalReady = 0;
static int jkGuiCoop_bReadyIsHost = 0;
static int jkGuiCoop_bAfterVideo = 0;
static uint32_t jkGuiCoop_msLastReadyRefresh = 0;
static uint32_t jkGuiCoop_readyShownMs = 0;
static uint32_t jkGuiCoop_holdEndMs = 0; // when the party stops waiting for this player, who asked it to

// How long the party waits for somebody who asks it to.
#define JKGUICOOP_HOLD_MS (120000)
// Ok on the results and Wait for Me stand in the same place: the second half of
// a double click isn't meant for that.
#define JKGUICOOP_DOUBLE_CLICK_MS (800)
static char16_t jkGuiCoop_wReadyCount[64];
static char16_t jkGuiCoop_wReadyNote[96];

#define JK_COOP_NAME_CHARS (32)
#define PARTY_ROWS (8)

typedef struct jkGuiCoopMember
{
    char16_t name[JK_COOP_NAME_CHARS];
    const char16_t* pStage;
    int bReady;
} jkGuiCoopMember;

static jkGuiCoopMember jkGuiCoop_aParty[JK_COOP_MAX_PLAYERS];
static int jkGuiCoop_numParty;

static uint32_t jkGuiCoop_msLastVoteRefresh = 0;
#define VOTE_TEXT_CHARS (96)
static char16_t jkGuiCoop_wVoteRule[VOTE_TEXT_CHARS];
static char16_t jkGuiCoop_wVotesDark[VOTE_TEXT_CHARS];
static char16_t jkGuiCoop_wVotesLight[VOTE_TEXT_CHARS];
static char16_t jkGuiCoop_wVoteTime[VOTE_TEXT_CHARS];
static char16_t jkGuiCoop_wVoteStatus[VOTE_TEXT_CHARS];
static char16_t jkGuiCoop_wVoteClose[VOTE_TEXT_CHARS];

// Save picker state
typedef struct jkGuiCoop_SaveEntry
{
    sithGamesave_Header header;
    char fpath[128];
    char16_t label[128];
} jkGuiCoop_SaveEntry;

static Darray jkGuiCoop_dArraySaves;
static int jkGuiCoop_numSaves = 0;
static char16_t jkGuiCoop_wSaveDetail[160];

// ---------------------------------------------------------------------------
// Utility helpers

static int jkGuiCoop_WstrToIntClamped(const char16_t* pWstr, int minVal, int maxVal)
{
    char16_t* pEnd = NULL;
    int val = pWstr ? (int)jk_wcstol((char16_t*)pWstr, &pEnd, 10) : minVal;
    if (val < minVal)
        return minVal;
    if (val > maxVal)
        return maxVal;
    return val;
}

static void jkGuiCoop_FreeLevelIds(Darray* pArr)
{
    if (!pArr)
        return;
    for (int i = 0; i < (int)pArr->total; i++)
    {
        jkGuiStringEntry* pEnt = jkGuiRend_GetStringEntry(pArr, i);
        if (pEnt && pEnt->id)
        {
            JK_FREE((void*)pEnt->id);
            pEnt->id = 0;
        }
    }
}

static void jkGuiCoop_FormatDifficultyName(int diff, char* pOut, size_t outCap)
{
    const char* pName = "Medium";
    if (diff == 0)
        pName = "Easy";
    else if (diff >= 2)
        pName = "Hard";
    stdString_SafeStrCopy(pOut, pName, (int)outCap);
}

static void jkGuiCoop_FormatRulesSummary(uint32_t rules, char* pOut, size_t outCap)
{
    char buf[160];
    snprintf(buf, sizeof(buf), "FF:%s  Scale:%s  Wipe:%s  Skins:%s  Cuts:%s",
             (rules & JK_COOP_RULE_FRIENDLY_FIRE) ? "On" : "Off",
             (rules & JK_COOP_RULE_ENEMY_SCALING) ? "On" : "Off",
             (rules & JK_COOP_RULE_CLASSIC_WIPE) ? "Classic" : "Casual",
             (rules & JK_COOP_RULE_ALLOW_CUSTOM_SKINS) ? "Custom" : "Hero",
             (rules & JK_COOP_RULE_SYNC_CUTSCENES) ? "Sync" : "Off");
    stdString_SafeStrCopy(pOut, buf, (int)outCap);
}

void jkGuiCoop_ApplyCharacterToEngine(void)
{
    jkCoopLook own = {0}, look;
    if (!jkGuiCoop_useCampaignDefault && jkGuiCoop_skinModel[0])
    {
        stdString_SafeStrCopy(own.aModel, jkGuiCoop_skinModel, sizeof(own.aModel));
        stdString_SafeStrCopy(own.aSoundClass, jkGuiCoop_skinSnd, sizeof(own.aSoundClass));
    }
    stdString_SafeStrCopy(own.aSideMat, jkGuiCoop_saberSide, sizeof(own.aSideMat));
    stdString_SafeStrCopy(own.aTipMat, jkGuiCoop_saberTip, sizeof(own.aTipMat));
    jkCoopLook_SetOwn(&own);
    jkCoopLook_GetFor(jkMain_aLevelJklFname, &look);

    // Populate jkGuiMultiplayer_mpcInfo so sithMulti player creation always has
    // valid model, soundclass, and lightsaber materials in Co-op.
    memset(&jkGuiMultiplayer_mpcInfo, 0, sizeof(jkGuiMultiplayer_mpcInfo));
    stdString_SafeWStrCopy(jkGuiMultiplayer_mpcInfo.name, jkPlayer_playerShortName, 32);
    stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.model, look.aModel, 32);
    stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.soundClass, look.aSoundClass, 32);
    stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.sideMat, look.aSideMat, 32);
    stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.tipMat, look.aTipMat, 32);
    jkGuiMultiplayer_mpcInfo.jediRank = jkPlayer_GetJediRank();
    jkGuiMultiplayer_mpcInfo.personality = 1;
}

static void jkGuiCoop_UpdateCharacterSummary(void)
{
    if (jkGuiCoop_useCampaignDefault || !jkGuiCoop_skinModel[0])
    {
        char16_t* pDef = jkStrings_GetUniStringWithFallback("GUIEXT_COOP_CAMPAIGN_DEFAULT");
        jk_snwprintf(jkGuiCoop_wCharSummary, 128, u"Character: %ls", pDef);
    }
    else
    {
        char shortKey[32];
        stdFnames_CopyShortName(shortKey, sizeof(shortKey), jkGuiCoop_skinModel);
        jkGuiTitle_sub_4189A0(shortKey);
        char16_t* pName = jkStrings_GetUniStringWithFallback(shortKey);
        char16_t wModel[32];
        stdString_CharToWchar(wModel, jkGuiCoop_skinModel, 31);
        wModel[31] = 0;
        jk_snwprintf(jkGuiCoop_wCharSummary, 128, u"Character: %ls (%ls)", pName, wModel);
    }
}

static void jkGuiCoop_LoadSettings(void)
{
    jkGuiCoop_maxPlayers = wuRegistry_GetInt("coopMaxPlayers", JKGUICOOP_DEFAULT_MAX_PLAYERS);
    if (jkGuiCoop_maxPlayers < JKGUICOOP_MIN_PLAYERS)
        jkGuiCoop_maxPlayers = JKGUICOOP_MIN_PLAYERS;
    if (jkGuiCoop_maxPlayers > JKGUICOOP_MAX_PLAYERS)
        jkGuiCoop_maxPlayers = JKGUICOOP_MAX_PLAYERS;

    jkGuiCoop_difficulty = wuRegistry_GetInt("coopDifficulty", jkPlayer_setDiff);
    if (jkGuiCoop_difficulty < 0)
        jkGuiCoop_difficulty = 0;
    if (jkGuiCoop_difficulty > 2)
        jkGuiCoop_difficulty = 2;

    jkGuiCoop_connection = wuRegistry_GetInt("coopConnection", JKGUICOOP_CONN_GNS);
#ifndef PLATFORM_JKZONE
    jkGuiCoop_connection = JKGUICOOP_CONN_GNS;
#else
    if (jkGuiCoop_connection != JKGUICOOP_CONN_GNS && jkGuiCoop_connection != JKGUICOOP_CONN_JKZONE)
        jkGuiCoop_connection = JKGUICOOP_CONN_GNS;
#endif

    jkGuiCoop_rules = (uint32_t)wuRegistry_GetInt("coopRules", (int)JK_COOP_RULES_DEFAULT);
    jkGuiCoop_portNum = wuRegistry_GetInt("coopPortNum", jkGuiNetHost_portNum ? jkGuiNetHost_portNum : 27020);
    if (jkGuiCoop_portNum < 1 || jkGuiCoop_portNum > 65535)
        jkGuiCoop_portNum = 27020;

    memset(jkGuiCoop_wGameName, 0, sizeof(jkGuiCoop_wGameName));
    wuRegistry_GetWString("coopGameName", jkGuiCoop_wGameName, 32, u"");

    jkGuiCoop_useCampaignDefault = wuRegistry_GetBool("coopUseCampaignDefault", 1);
    wuRegistry_GetStr("coopSkinModel", jkGuiCoop_skinModel, sizeof(jkGuiCoop_skinModel), "");
    wuRegistry_GetStr("coopSkinSnd", jkGuiCoop_skinSnd, sizeof(jkGuiCoop_skinSnd), "");
    wuRegistry_GetStr("coopSaberSide", jkGuiCoop_saberSide, sizeof(jkGuiCoop_saberSide), "");
    wuRegistry_GetStr("coopSaberTip", jkGuiCoop_saberTip, sizeof(jkGuiCoop_saberTip), "");
    // Earlier builds saved the green saber's side and tip the wrong way round.
    if (!__strcmpi(jkGuiCoop_saberSide, "sabergreen0.mat") && !__strcmpi(jkGuiCoop_saberTip, "sabergreen1.mat"))
    {
        stdString_SafeStrCopy(jkGuiCoop_saberSide, "sabergreen1.mat", sizeof(jkGuiCoop_saberSide));
        stdString_SafeStrCopy(jkGuiCoop_saberTip, "sabergreen0.mat", sizeof(jkGuiCoop_saberTip));
    }

    jkGuiCoop_ApplyCharacterToEngine();
    jkGuiCoop_UpdateCharacterSummary();
}

static void jkGuiCoop_SaveSettings(void)
{
    wuRegistry_SaveInt("coopMaxPlayers", jkGuiCoop_maxPlayers);
    wuRegistry_SaveInt("coopDifficulty", jkGuiCoop_difficulty);
    wuRegistry_SaveInt("coopConnection", jkGuiCoop_connection);
    wuRegistry_SaveInt("coopRules", (int)jkGuiCoop_rules);
    wuRegistry_SaveInt("coopPortNum", jkGuiCoop_portNum);
    wuRegistry_SetWString("coopGameName", jkGuiCoop_wGameName);

    wuRegistry_SaveBool("coopUseCampaignDefault", jkGuiCoop_useCampaignDefault);
    wuRegistry_SaveStr("coopSkinModel", jkGuiCoop_skinModel);
    wuRegistry_SaveStr("coopSkinSnd", jkGuiCoop_skinSnd);
    wuRegistry_SaveStr("coopSaberSide", jkGuiCoop_saberSide);
    wuRegistry_SaveStr("coopSaberTip", jkGuiCoop_saberTip);
}

// ---------------------------------------------------------------------------
// Screen 1: Co-op Entry Submenu

enum jkGuiCoopMainElmt_t
{
    COOPMAIN_HINT = 0,
    COOPMAIN_TITLE,
    COOPMAIN_HOST,
    COOPMAIN_JOIN,
    COOPMAIN_CHAR,
    COOPMAIN_CHAR_SUMMARY,
    COOPMAIN_CANCEL,
    COOPMAIN_END,
};

static jkGuiElement jkGuiCoop_aMainElements[COOPMAIN_END + 1] = {
    { ELEMENT_TEXT,       0,                  0, NULL,                   3, { 0, 410, 640, 20 },  1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                  6, "GUIEXT_COOP_TITLE",    3, { 20, 20, 600, 40 },  1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, JKGUICOOP_BTN_HOST, 2, "GUIEXT_COOP_HOST",     3, { 170, 120, 300, 40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, JKGUICOOP_BTN_JOIN, 2, "GUIEXT_COOP_JOIN",     3, { 170, 175, 300, 40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, JKGUICOOP_BTN_CHAR, 2, "GUIEXT_COOP_CHARACTER",3, { 170, 230, 300, 40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                  0, jkGuiCoop_wCharSummary, 3, { 40, 290, 560, 24 },  1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, -1,                 2, "GUI_CANCEL",           3, { 20, 430, 200, 40 },  1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_END,        0,                  0, NULL,                   0, { 0, 0, 0, 0 },        0, 0, NULL, NULL, NULL, NULL, {0}, 0 },
};

static jkGuiMenu jkGuiCoop_menuMain = {
    jkGuiCoop_aMainElements, 0, 0xFFFF, 0xFFFF, 0xF, NULL, NULL, jkGui_stdBitmaps, jkGui_stdFonts,
    0, NULL, "thermloop01.wav", "thrmlpu2.wav", NULL, NULL, NULL, 0, NULL, NULL
};

// ---------------------------------------------------------------------------
// Screen 2: Host Co-op

enum jkGuiCoopHostElmt_t
{
    COOPHOST_HINT = 0,
    COOPHOST_TITLE,
    COOPHOST_GAMENAME_LBL,
    COOPHOST_GAMENAME_BOX,
    COOPHOST_MAXPLAYERS_LBL,
    COOPHOST_MAXPLAYERS_BOX,
    COOPHOST_PASSWORD_LBL,
    COOPHOST_PASSWORD_BOX,
    COOPHOST_DIFF_LBL,
    COOPHOST_DIFF_EASY,
    COOPHOST_DIFF_MED,
    COOPHOST_DIFF_HARD,
    COOPHOST_CONN_LBL,
    COOPHOST_CONN_GNS,
    COOPHOST_CONN_JKZONE,
    COOPHOST_ADDR_LBL,
    COOPHOST_ADDR_BOX,
    COOPHOST_RULES_LBL,
    COOPHOST_RULE_FF,
    COOPHOST_RULE_SCALING,
    COOPHOST_RULE_WIPE,
    COOPHOST_RULE_SKINS,
    COOPHOST_RULE_CUTSCENES,
    COOPHOST_RULE_CHEATS,
    COOPHOST_EPISODE_LBL,
    COOPHOST_EPISODE_LIST,
    COOPHOST_LEVEL_LBL,
    COOPHOST_LEVEL_LIST,
    COOPHOST_SAVE_STATUS,
    COOPHOST_CANCEL_BTN,
    COOPHOST_LOADSAVE_BTN,
    COOPHOST_OK_BTN,
    COOPHOST_END,
};

static int jkGuiCoop_HostDifficultyClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw);
static int jkGuiCoop_HostConnectionClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw);
static int jkGuiCoop_HostEpisodeClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw);
static int jkGuiCoop_HostLevelClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw);

static jkGuiElement jkGuiCoop_aHostElements[COOPHOST_END + 1] = {
    { ELEMENT_TEXT,       0,                     0, NULL,                        3, {   0, 410, 640,  18 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                     6, "GUIEXT_COOP_HOST_TITLE",    3, {  20,  12, 600,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },

    // Left column (x=20..295)
    { ELEMENT_TEXT,       0,                     0, "GUIEXT_COOP_GAME_NAME",     2, {  20,  58, 105,  20 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBOX,    0,                     0, NULL,                       24, { 130,  58, 165,  20 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                     0, "GUIEXT_COOP_MAX_PLAYERS",   2, {  20,  82, 105,  20 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBOX,    0,                     0, NULL,                        2, { 130,  82,  50,  20 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                     0, "GUINET_PASSWORD",           2, {  20, 106, 105,  20 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBOX,    0,                     0, NULL,                       16, { 130, 106, 165,  20 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },

    { ELEMENT_TEXT,       0,                     0, "GUI_DIFFICULTY",            2, {  20, 132, 275,  18 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_CHECKBOX,   0,                     0, "GUI_EASY",                  0, {  20, 152,  85,  20 }, 1, 0, NULL, NULL, &jkGuiCoop_HostDifficultyClicked, NULL, {0}, 0 },
    { ELEMENT_CHECKBOX,   0,                     0, "GUI_MED",                   0, { 110, 152,  95,  20 }, 1, 0, NULL, NULL, &jkGuiCoop_HostDifficultyClicked, NULL, {0}, 0 },
    { ELEMENT_CHECKBOX,   0,                     0, "GUI_HARD",                  0, { 210, 152,  85,  20 }, 1, 0, NULL, NULL, &jkGuiCoop_HostDifficultyClicked, NULL, {0}, 0 },

    { ELEMENT_TEXT,       0,                     0, "GUIEXT_COOP_CONN_LABEL",    2, {  20, 178, 275,  18 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_CHECKBOX,   0,                     0, NULL,                        0, {  20, 198, 275,  20 }, 1, 0, NULL, NULL, &jkGuiCoop_HostConnectionClicked, NULL, {0}, 0 },
    { ELEMENT_CHECKBOX,   0,                     0, NULL,                        0, {  20, 218, 275,  20 }, 1, 0, NULL, NULL, &jkGuiCoop_HostConnectionClicked, NULL, {0}, 0 },

    { ELEMENT_TEXT,       0,                     0, "GUIEXT_SERVER_PORT",        2, {  20, 242, 105,  20 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBOX,    0,                     0, NULL,                      128, { 130, 242, 165,  20 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },

    { ELEMENT_TEXT,       0,                     0, "GUIEXT_COOP_RULES_LABEL",   2, {  20, 268, 275,  18 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_CHECKBOX,   0,                     0, "GUIEXT_COOP_RULE_FF",       0, {  20, 288, 275,  20 }, 1, 0, "GUIEXT_COOP_RULE_FF_HINT",        NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_CHECKBOX,   0,                     0, "GUIEXT_COOP_RULE_SCALING",  0, {  20, 308, 275,  20 }, 1, 0, "GUIEXT_COOP_RULE_SCALING_HINT",   NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_CHECKBOX,   0,                     0, "GUIEXT_COOP_RULE_WIPE",     0, {  20, 328, 275,  20 }, 1, 0, "GUIEXT_COOP_RULE_WIPE_HINT",      NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_CHECKBOX,   0,                     0, "GUIEXT_COOP_RULE_SKINS",    0, {  20, 348, 275,  20 }, 1, 0, "GUIEXT_COOP_RULE_SKINS_HINT",     NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_CHECKBOX,   0,                     0, "GUIEXT_COOP_RULE_CUTSCENES",0, {  20, 368, 275,  20 }, 1, 0, "GUIEXT_COOP_RULE_CUTSCENES_HINT", NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_CHECKBOX,   0,                     0, "GUIEXT_COOP_RULE_CHEATS",   0, {  20, 388, 275,  20 }, 1, 0, "GUIEXT_COOP_RULE_CHEATS_HINT",    NULL, NULL, NULL, {0}, 0 },

    // Right column (x=315..620)
    { ELEMENT_TEXT,       0,                     0, "GUI_CHOOSEEPISODE",         2, { 315,  58, 305,  20 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_LISTBOX,    0,                     0, NULL,                        0, { 315,  80, 305, 115 }, 1, 0, NULL, NULL, &jkGuiCoop_HostEpisodeClicked, jkGuiCoop_listArrows, {0}, 0 },
    { ELEMENT_TEXT,       0,                     0, "GUI_CHOOSELEVEL",           2, { 315, 203, 305,  20 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_LISTBOX,    0,                     0, NULL,                        0, { 315, 225, 305, 145 }, 1, 0, NULL, NULL, &jkGuiCoop_HostLevelClicked, jkGuiCoop_listArrows, {0}, 0 },
    { ELEMENT_TEXT,       0,                     1, jkGuiCoop_wSaveStatus,       2, { 315, 378, 305,  24 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },

    // Bottom buttons
    { ELEMENT_TEXTBUTTON, -1,                    2, "GUI_CANCEL",                3, {  20, 430, 160,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, JKGUICOOP_BTN_LOADSAVE,2, "GUIEXT_COOP_LOAD_SAVE",     3, { 200, 430, 220,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, 1,                     2, "GUI_OK",                    3, { 440, 430, 180,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_END,        0,                     0, NULL,                        0, {   0,   0,   0,   0 }, 0, 0, NULL, NULL, NULL, NULL, {0}, 0 },
};

static jkGuiMenu jkGuiCoop_menuHost = {
    jkGuiCoop_aHostElements, 0, 0xFFFF, 0xFFFF, 0xF, NULL, NULL, jkGui_stdBitmaps, jkGui_stdFonts,
    0, NULL, "thermloop01.wav", "thrmlpu2.wav", NULL, NULL, NULL, 0, NULL, NULL
};

static void jkGuiCoop_RefreshHostConnFields(int bRedraw)
{
    int bJKZone = (jkGuiCoop_connection == JKGUICOOP_CONN_JKZONE);
#ifndef PLATFORM_JKZONE
    bJKZone = 0;
    jkGuiCoop_connection = JKGUICOOP_CONN_GNS;
#endif
    jkGuiCoop_aHostElements[COOPHOST_CONN_GNS].selectedTextEntry = !bJKZone;
    jkGuiCoop_aHostElements[COOPHOST_CONN_JKZONE].selectedTextEntry = bJKZone;

    if (bJKZone)
    {
        jkGuiCoop_aHostElements[COOPHOST_ADDR_LBL].wstr = jkStrings_GetUniStringWithFallback("GUIEXT_COOP_RELAY_LABEL");
#ifdef PLATFORM_JKZONE
        stdComm_JKZone_GetCoopLobby(jkGuiCoop_wPortOrRelay, 256);
#else
        stdString_SafeWStrCopy(jkGuiCoop_wPortOrRelay, u"jediknight.zone", 256);
#endif
        jkGuiCoop_aHostElements[COOPHOST_ADDR_BOX].selectedTextEntry = 128;
    }
    else
    {
        jkGuiCoop_aHostElements[COOPHOST_ADDR_LBL].wstr = jkStrings_GetUniStringWithFallback("GUIEXT_SERVER_PORT");
        jk_snwprintf(jkGuiCoop_wPortOrRelay, 256, u"%d", jkGuiCoop_portNum);
        jkGuiCoop_aHostElements[COOPHOST_ADDR_BOX].selectedTextEntry = 8;
    }
    jkGuiCoop_aHostElements[COOPHOST_ADDR_BOX].wstr = jkGuiCoop_wPortOrRelay;

    if (bRedraw)
    {
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aHostElements[COOPHOST_CONN_GNS], &jkGuiCoop_menuHost, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aHostElements[COOPHOST_CONN_JKZONE], &jkGuiCoop_menuHost, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aHostElements[COOPHOST_ADDR_LBL], &jkGuiCoop_menuHost, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aHostElements[COOPHOST_ADDR_BOX], &jkGuiCoop_menuHost, 1);
        jkGuiRend_Paint(&jkGuiCoop_menuHost);
    }
}

static int jkGuiCoop_HostDifficultyClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw)
{
    if (pElement == &jkGuiCoop_aHostElements[COOPHOST_DIFF_EASY])
        jkGuiCoop_difficulty = 0;
    else if (pElement == &jkGuiCoop_aHostElements[COOPHOST_DIFF_HARD])
        jkGuiCoop_difficulty = 2;
    else
        jkGuiCoop_difficulty = 1;

    jkGuiCoop_aHostElements[COOPHOST_DIFF_EASY].selectedTextEntry = (jkGuiCoop_difficulty == 0);
    jkGuiCoop_aHostElements[COOPHOST_DIFF_MED].selectedTextEntry  = (jkGuiCoop_difficulty == 1);
    jkGuiCoop_aHostElements[COOPHOST_DIFF_HARD].selectedTextEntry = (jkGuiCoop_difficulty == 2);
    if (pMenu)
    {
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aHostElements[COOPHOST_DIFF_EASY], pMenu, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aHostElements[COOPHOST_DIFF_MED], pMenu, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aHostElements[COOPHOST_DIFF_HARD], pMenu, 1);
        jkGuiRend_Paint(pMenu);
    }
    return 0;
}

static int jkGuiCoop_HostConnectionClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw)
{
    int oldConn = jkGuiCoop_connection;
    if (oldConn == JKGUICOOP_CONN_GNS)
    {
        jkGuiCoop_portNum = jkGuiCoop_WstrToIntClamped(jkGuiCoop_wPortOrRelay, 1, 65535);
    }
#ifdef PLATFORM_JKZONE
    else if (jkGuiCoop_wPortOrRelay[0])
    {
        stdComm_JKZone_SetCoopLobby(jkGuiCoop_wPortOrRelay);
    }
#endif

    if (pElement == &jkGuiCoop_aHostElements[COOPHOST_CONN_JKZONE])
        jkGuiCoop_connection = JKGUICOOP_CONN_JKZONE;
    else
        jkGuiCoop_connection = JKGUICOOP_CONN_GNS;

    jkGuiCoop_RefreshHostConnFields(pMenu != NULL);
    return 0;
}

static int jkGuiCoop_HostEpisodeClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw)
{
    if (mouseX != -1 || mouseY != -1)
        jkGuiRend_ClickSound(pElement, pMenu, mouseX, mouseY, redraw);

    jkGuiCoop_bHasLoadedSave = 0;
    jkGuiCoop_wSaveStatus[0] = 0;

    if (!pElement->unistr || pElement->selectedTextEntry < 0 || !pElement->unistr[pElement->selectedTextEntry].c_str)
        return 0;

    jkRes_LoadGob(pElement->unistr[pElement->selectedTextEntry].c_str);
    if (jkEpisode_Load(&jkGui_episodeLoad))
    {
        jkGuiSingleplayer_sub_41AA30(
            &jkGuiCoop_dArrayLevels,
            &jkGuiCoop_aHostElements[COOPHOST_LEVEL_LIST],
            0,
            jkRes_episodeGobName,
            jkGui_episodeLoad.type,
            jkGui_episodeLoad.numSeq,
            jkGui_episodeLoad.currentEpisodeEntryIdx,
            jkGui_episodeLoad.paEntries);
    }
    else
    {
        jkGuiCoop_FreeLevelIds(&jkGuiCoop_dArrayLevels);
        jkGuiRend_DarrayFreeEntry(&jkGuiCoop_dArrayLevels);
        jkGuiRend_DarrayReallocStr(&jkGuiCoop_dArrayLevels, jkStrings_GetUniStringWithFallback("GUI_NO_LEVELS_IN_EPISODE"), 0);
        jkGuiRend_DarrayReallocStr(&jkGuiCoop_dArrayLevels, 0, 0);
        jkGuiRend_SetClickableString(&jkGuiCoop_aHostElements[COOPHOST_LEVEL_LIST], &jkGuiCoop_dArrayLevels);
    }

    if (mouseX != -1 || mouseY != -1)
    {
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aHostElements[COOPHOST_LEVEL_LIST], &jkGuiCoop_menuHost, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aHostElements[COOPHOST_SAVE_STATUS], &jkGuiCoop_menuHost, 1);
    }
    return 0;
}

static int jkGuiCoop_HostLevelClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw)
{
    jkGuiRend_ClickSound(pElement, pMenu, mouseX, mouseY, redraw);
    if (jkGuiCoop_bHasLoadedSave)
    {
        jkGuiCoop_bHasLoadedSave = 0;
        jkGuiCoop_wSaveStatus[0] = 0;
        if (pMenu)
            jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aHostElements[COOPHOST_SAVE_STATUS], pMenu, 1);
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Helper Modal: Co-op Save Picker (for Host Co-op -> Load Co-op Save)

enum jkGuiCoopSaveElmt_t
{
    COOPSAVE_TITLE = 0,
    COOPSAVE_LIST,
    COOPSAVE_DETAIL,
    COOPSAVE_CANCEL,
    COOPSAVE_OK,
    COOPSAVE_END,
};

static int jkGuiCoop_SaveListClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw);

static jkGuiElement jkGuiCoop_aSaveElements[COOPSAVE_END + 1] = {
    { ELEMENT_TEXT,       0, 6, "GUIEXT_COOP_LOAD_SAVE", 3, {  20,  20, 600,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_LISTBOX,    1, 0, NULL,                    0, {  80,  90, 480, 260 }, 1, 0, NULL, NULL, &jkGuiCoop_SaveListClicked, jkGuiCoop_listArrows, {0}, 0 },
    { ELEMENT_TEXT,       0, 1, jkGuiCoop_wSaveDetail,   3, {  40, 368, 560,  28 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON,-1, 2, "GUI_CANCEL",            3, {  20, 430, 200,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, 1, 2, "GUI_OK",                3, { 420, 430, 200,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_END,        0, 0, NULL,                    0, {   0,   0,   0,   0 }, 0, 0, NULL, NULL, NULL, NULL, {0}, 0 },
};

static jkGuiMenu jkGuiCoop_menuSave = {
    jkGuiCoop_aSaveElements, -1, 0xFFFF, 0xFFFF, 0xF, NULL, NULL, jkGui_stdBitmaps, jkGui_stdFonts,
    0, NULL, "thermloop01.wav", "thrmlpu2.wav", NULL, NULL, NULL, 0, NULL, NULL
};

static void jkGuiCoop_UpdateSaveDetail(int idx, int bRedraw)
{
    jkGuiCoop_wSaveDetail[0] = 0;
    if (idx >= 0 && idx < jkGuiCoop_numSaves)
    {
        jkGuiCoop_SaveEntry* pEnt = (jkGuiCoop_SaveEntry*)jkGuiRend_GetId(&jkGuiCoop_dArraySaves, idx);
        if (pEnt)
        {
            char buf[160];
            snprintf(buf, sizeof(buf), "Episode: %s   Level: %s   HP: %d",
                     pEnt->header.episodeName, pEnt->header.jklName, (int)pEnt->header.playerHealth);
            stdString_CharToWchar(jkGuiCoop_wSaveDetail, buf, 159);
            jkGuiCoop_wSaveDetail[159] = 0;
        }
    }
    if (bRedraw)
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aSaveElements[COOPSAVE_DETAIL], &jkGuiCoop_menuSave, 1);
}

static int jkGuiCoop_SaveListClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw)
{
    jkGuiRend_ClickSound(pElement, pMenu, mouseX, mouseY, redraw);
    jkGuiCoop_UpdateSaveDetail(pElement->selectedTextEntry, 1);
    return 0;
}

static int jkGuiCoop_ShowSavePicker(void)
{
    char dirPath[128];
    char filePath[128];
    stdFileSearchResult findRes;
    sithGamesave_Header hdr;

    stdBitmap_EnsureData(jkGui_stdBitmaps[JKGUI_BM_BK_SETUP]);
    jkGui_SetModeMenu(jkGui_stdBitmaps[JKGUI_BM_BK_SETUP]->palette);

    jkGuiRend_DarrayNewStr(&jkGuiCoop_dArraySaves, 32, 1);
    jkGuiCoop_numSaves = 0;

    sithGamesave_GetProfilePath(dirPath, sizeof(dirPath), "");
    stdFileSearch* pSearch = stdFileUtil_NewFind(dirPath, 3, "jks");
    if (pSearch && stdFileUtil_FindNext(pSearch, &findRes))
    {
        do
        {
            if (__strnicmp("_JKAUTO_", findRes.fpath, 8u) != 0)
            {
                sithGamesave_GetProfilePath(filePath, sizeof(filePath), findRes.fpath);
                stdFile_t fd = pLowLevelHS->fileOpen(filePath, "rb");
                if (fd)
                {
                    if (pLowLevelHS->fileRead(fd, &hdr, sizeof(hdr)) == sizeof(hdr) &&
                        hdr.version == COMPAT_SAVE_VERSION)
                    {
                        char16_t* pSep = __wcschr(hdr.saveName, U'~');
                        jkGuiCoop_SaveEntry* pEnt = (jkGuiCoop_SaveEntry*)JK_ALLOC(sizeof(jkGuiCoop_SaveEntry));
                        if (pEnt)
                        {
                            memset(pEnt, 0, sizeof(*pEnt));
                            pEnt->header = hdr;
                            stdString_SafeStrCopy(pEnt->fpath, findRes.fpath, sizeof(pEnt->fpath));
                            if (pSep && pSep[1])
                                stdString_SafeWStrCopy(pEnt->label, pSep + 1, 128);
                            else
                                stdString_SafeWStrCopy(pEnt->label, hdr.saveName, 128);
                            jkGuiRend_DarrayReallocStr(&jkGuiCoop_dArraySaves, pEnt->label, (intptr_t)pEnt);
                            jkGuiCoop_numSaves++;
                        }
                    }
                    pLowLevelHS->fileClose(fd);
                }
            }
        } while (stdFileUtil_FindNext(pSearch, &findRes));
    }
    if (pSearch)
        stdFileUtil_DisposeFind(pSearch);

    if (jkGuiCoop_numSaves == 0)
    {
        jkGuiRend_DarrayReallocStr(&jkGuiCoop_dArraySaves, u"No saved games found", 0);
    }
    jkGuiRend_DarrayReallocStr(&jkGuiCoop_dArraySaves, NULL, 0);
    jkGuiRend_SetClickableString(&jkGuiCoop_aSaveElements[COOPSAVE_LIST], &jkGuiCoop_dArraySaves);
    jkGuiCoop_aSaveElements[COOPSAVE_LIST].selectedTextEntry = 0;
    jkGuiCoop_aSaveElements[COOPSAVE_OK].bIsVisible = (jkGuiCoop_numSaves > 0);
    jkGuiCoop_UpdateSaveDetail(0, 0);

    jkGuiRend_MenuSetReturnKeyShortcutElement(&jkGuiCoop_menuSave, &jkGuiCoop_aSaveElements[COOPSAVE_OK]);
    jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiCoop_menuSave, &jkGuiCoop_aSaveElements[COOPSAVE_CANCEL]);

    int clicked = jkGuiRend_DisplayAndReturnClicked(&jkGuiCoop_menuSave);
    int bPicked = 0;
    if (clicked == 1 && jkGuiCoop_numSaves > 0)
    {
        int sel = jkGuiCoop_aSaveElements[COOPSAVE_LIST].selectedTextEntry;
        if (sel >= 0 && sel < jkGuiCoop_numSaves)
        {
            jkGuiCoop_SaveEntry* pEnt = (jkGuiCoop_SaveEntry*)jkGuiRend_GetId(&jkGuiCoop_dArraySaves, sel);
            if (pEnt)
            {
                jkGuiCoop_bHasLoadedSave = 1;
                stdString_SafeStrCopy(jkGuiCoop_saveFile, pEnt->fpath, sizeof(jkGuiCoop_saveFile));
                stdString_SafeStrCopy(jkGuiCoop_saveEpisode, pEnt->header.episodeName, sizeof(jkGuiCoop_saveEpisode));
                stdString_SafeStrCopy(jkGuiCoop_saveJkl, pEnt->header.jklName, sizeof(jkGuiCoop_saveJkl));
                stdString_SafeWStrCopy(jkGuiCoop_wSaveTitle, pEnt->label, 128);
                jk_snwprintf(jkGuiCoop_wSaveStatus, 128, u"Save: %ls", jkGuiCoop_wSaveTitle);
                bPicked = 1;
            }
        }
    }

    for (int i = 0; i < jkGuiCoop_numSaves; i++)
    {
        jkGuiCoop_SaveEntry* pEnt = (jkGuiCoop_SaveEntry*)jkGuiRend_GetId(&jkGuiCoop_dArraySaves, i);
        if (pEnt)
            JK_FREE(pEnt);
    }
    jkGuiRend_DarrayFree(&jkGuiCoop_dArraySaves);
    jkGuiCoop_numSaves = 0;

    stdBitmap_EnsureData(jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]);
    jkGui_SetModeMenu(jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]->palette);
    return bPicked;
}

// ---------------------------------------------------------------------------
// Screen 3: Join Co-op

enum jkGuiCoopJoinElmt_t
{
    COOPJOIN_HINT = 0,
    COOPJOIN_TITLE,
    COOPJOIN_CONN_GNS,
    COOPJOIN_CONN_JKZONE,
    COOPJOIN_GAMES_LBL,
    COOPJOIN_GAMES_LIST,
    COOPJOIN_ADDR_LBL,
    COOPJOIN_ADDR_BOX,
    COOPJOIN_PW_LBL,
    COOPJOIN_PW_BOX,
    COOPJOIN_DETAIL1,
    COOPJOIN_DETAIL2,
    COOPJOIN_DETAIL3,
    COOPJOIN_DETAIL4,
    COOPJOIN_CANCEL_BTN,
    COOPJOIN_LOBBY_BTN,
    COOPJOIN_OK_BTN,
    COOPJOIN_END,
};

static int jkGuiCoop_JoinConnectionClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw);
static int jkGuiCoop_JoinListClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw);
static void jkGuiCoop_JoinIdle(jkGuiMenu* pMenu);

static jkGuiElement jkGuiCoop_aJoinElements[COOPJOIN_END + 1] = {
    { ELEMENT_TEXT,       0, 0, NULL,                     3, {   0, 410, 640,  18 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0, 6, "GUIEXT_COOP_JOIN_TITLE", 3, {  20,  12, 600,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },

    { ELEMENT_CHECKBOX,   0, 0, NULL,                     0, {  40,  58, 270,  20 }, 1, 0, NULL, NULL, &jkGuiCoop_JoinConnectionClicked, NULL, {0}, 0 },
    { ELEMENT_CHECKBOX,   0, 0, NULL,                     0, { 330,  58, 270,  20 }, 1, 0, NULL, NULL, &jkGuiCoop_JoinConnectionClicked, NULL, {0}, 0 },

    { ELEMENT_TEXT,       0, 0, "GUI_CHOOSEAGAME",        2, {  40,  84, 560,  20 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_LISTBOX,    1, 0, NULL,                     0, {  40, 106, 560, 126 }, 1, 0, "GUI_GAMESTOJOIN_HINT", NULL, &jkGuiCoop_JoinListClicked, jkGuiCoop_listArrows, {0}, 0 },

    { ELEMENT_TEXT,       0, 0, "GUIEXT_COOP_DIRECT_ADDR",2, {  40, 240, 175,  20 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBOX,    0, 0, jkGuiCoop_wJoinAddr,    250, { 220, 240, 380,  20 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },

    { ELEMENT_TEXT,       0, 0, "GUINET_PASSWORD",        2, {  40, 266, 175,  20 }, 0, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBOX,    0, 0, jkGuiCoop_wJoinPassword, 30, { 220, 266, 220,  20 }, 0, 0, NULL, NULL, NULL, NULL, {0}, 0 },

    { ELEMENT_TEXT,       0, 1, jkGuiCoop_wDetail1,       3, {  30, 296, 580,  22 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0, 0, jkGuiCoop_wDetail2,       3, {  30, 320, 580,  22 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0, 0, jkGuiCoop_wDetail3,       3, {  30, 344, 580,  22 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0, 0, jkGuiCoop_wDetail4,       3, {  30, 368, 580,  22 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },

    { ELEMENT_TEXTBUTTON,-1, 2, "GUI_CANCEL",             3, {  20, 430, 180,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
#ifdef PLATFORM_JKZONE
    { ELEMENT_TEXTBUTTON, JKZONEGUI_LOBBY_BUTTON, 2, NULL,3, { 220, 430, 200,  40 }, 0, 0, NULL, NULL, NULL, NULL, {0}, 0 },
#else
    { ELEMENT_TEXT,       0, 0, NULL,                     3, {   0,   0,   0,   0 }, 0, 0, NULL, NULL, NULL, NULL, {0}, 0 },
#endif
    { ELEMENT_TEXTBUTTON, 1, 2, "GUI_OK",                 3, { 440, 430, 180,  40 }, 0, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_END,        0, 0, NULL,                     0, {   0,   0,   0,   0 }, 0, 0, NULL, NULL, NULL, NULL, {0}, 0 },
};

static jkGuiMenu jkGuiCoop_menuJoin = {
    jkGuiCoop_aJoinElements, 0, 0xFFFF, 0xFFFF, 0xF, NULL, NULL, jkGui_stdBitmaps, jkGui_stdFonts,
    0, jkGuiCoop_JoinIdle, "thermloop01.wav", "thrmlpu2.wav", NULL, NULL, NULL, 0, NULL, NULL
};

static int jkGuiCoop_GetEntryMeta(int realIdx, jkCoopSessionConfig* pOut)
{
    if (!pOut)
        return 0;
#ifdef PLATFORM_JKZONE
    if (stdComm_JKZone_bActive)
        return stdComm_JKZone_GetEntryCoopMeta(realIdx, pOut);
#endif
#ifdef PLATFORM_GNS
    return stdComm_GNS_GetLastCoopMeta(pOut);
#else
    return 0;
#endif
}

// The mixed lobby uses the same eligibility check as Join Co-op. Never apply
// a listing's settings here. Only the live welcome can configure a campaign.
int jkGuiCoop_DescribeRoom(int idx, char16_t* detail, int capacity)
{
    jkCoopSessionConfig cfg = {0};
    int compatible = jkGuiCoop_GetEntryMeta(idx, &cfg) && jkCoop_CanJoin(&cfg, Main_bMotsCompat);
    if (detail && capacity > 0)
    {
        if (!compatible)
            stdString_SafeWStrCopy(detail, u"Missing or incompatible Co-op settings", capacity);
        else
        {
            char difficulty[16];
            char line[128];
            jkGuiCoop_FormatDifficultyName(cfg.difficulty, difficulty, sizeof(difficulty));
            snprintf(line, sizeof(line), "Campaign Co-op  /  %s  /  Friendly fire %s%s", difficulty,
                     (cfg.rules & JK_COOP_RULE_FRIENDLY_FIRE) ? "on" : "off",
                     (cfg.metaFlags & JK_COOP_METAFLAG_FROMSAVE) ? "  /  Saved game" : "");
            stdString_CharToWchar(detail, line, capacity - 1);
            detail[capacity - 1] = 0;
        }
    }
    return compatible;
}

static void jkGuiCoop_UpdateJoinDetails(int rowIdx, int bRedraw)
{
    jkGuiCoop_wDetail1[0] = 0;
    jkGuiCoop_wDetail2[0] = 0;
    jkGuiCoop_wDetail3[0] = 0;
    jkGuiCoop_wDetail4[0] = 0;

    int bValid = (rowIdx >= 0 && rowIdx < jkGuiCoop_numShownRooms);
    int realIdx = bValid ? jkGuiCoop_aRoomEntryMap[rowIdx] : -1;
    if (realIdx < 0 || realIdx >= dplay_dword_55D618)
        bValid = 0;

    if (bValid)
    {
        jkMultiEntry* pE = &jkGuiMultiplayer_aEntries[realIdx];
        jkCoopSessionConfig cfg = {0};
        int hasMeta = jkGuiCoop_GetEntryMeta(realIdx, &cfg);
        char diffName[16] = "Unknown";
        if (hasMeta)
            jkGuiCoop_FormatDifficultyName(cfg.difficulty, diffName, sizeof(diffName));

        char line1[160];
        char nameBuf[64];
        stdString_WcharToChar(nameBuf, pE->serverName, sizeof(nameBuf) - 1);
        nameBuf[sizeof(nameBuf) - 1] = 0;
        snprintf(line1, sizeof(line1), "%s  -  %s / %s  [%s]",
                 nameBuf, pE->episodeGobName, pE->mapJklFname, diffName);
        stdString_CharToWchar(jkGuiCoop_wDetail1, line1, 159);
        jkGuiCoop_wDetail1[159] = 0;

        int maxP = pE->maxPlayers;
        if (pE->sessionFlags & SESSIONFLAG_ISDEDICATED)
            maxP -= 1;
        char line2[160];
        snprintf(line2, sizeof(line2), "Players: %d / %d%s%s",
                 pE->numPlayers, maxP,
                 (pE->sessionFlags & SESSIONFLAG_PASSWORD) ? "  [Password]" : "",
                 (cfg.metaFlags & JK_COOP_METAFLAG_FROMSAVE) ? "  [Saved Checkpoint]" : "");
        stdString_CharToWchar(jkGuiCoop_wDetail2, line2, 159);
        jkGuiCoop_wDetail2[159] = 0;

        if (hasMeta)
        {
            char rulesBuf[160];
            jkGuiCoop_FormatRulesSummary(cfg.rules, rulesBuf, sizeof(rulesBuf));
            stdString_CharToWchar(jkGuiCoop_wDetail3, rulesBuf, 159);
            jkGuiCoop_wDetail3[159] = 0;
        }

        if (!hasMeta)
        {
            stdString_SafeWStrCopy(jkGuiCoop_wDetail4, u"Missing or incompatible Co-op settings", 160);
        }
        else if (!jkCoop_CanJoin(&cfg, Main_bMotsCompat))
        {
            char line4[160];
            snprintf(line4, sizeof(line4), "Incompatible campaign or Co-op protocol (v%u)",
                     (unsigned)cfg.protocolVersion);
            stdString_CharToWchar(jkGuiCoop_wDetail4, line4, 159);
            jkGuiCoop_wDetail4[159] = 0;
        }
#ifdef PLATFORM_JKZONE
        else if (stdComm_JKZone_bActive)
        {
            stdComm_JKZone_DescribeEntry(realIdx, jkGuiCoop_wDetail4, 159);
        }
#endif

        if (memcmp(&jkGuiCoop_selectedGuid, &pE->guidInstance, sizeof(GUID_idk)) ||
            !(pE->sessionFlags & SESSIONFLAG_PASSWORD))
            jkGuiCoop_wJoinPassword[0] = 0;
        jkGuiCoop_selectedGuid = pE->guidInstance;

        int bNeedPw = !!(pE->sessionFlags & SESSIONFLAG_PASSWORD);
        int bClosed = !!(pE->sessionFlags & SESSIONFLAG_20);
        int canJoin = !bClosed && hasMeta && jkCoop_CanJoin(&cfg, Main_bMotsCompat);
        if (bClosed)
        {
            stdString_SafeWStrCopy(jkGuiCoop_wDetail2, jkStrings_GetUniStringWithFallback("GUINET_GAMECLOSED"), 160);
        }

        if (bRedraw)
        {
            jkGuiRend_SetVisibleAndDraw(&jkGuiCoop_aJoinElements[COOPJOIN_PW_LBL], &jkGuiCoop_menuJoin, bNeedPw);
            jkGuiRend_SetVisibleAndDraw(&jkGuiCoop_aJoinElements[COOPJOIN_PW_BOX], &jkGuiCoop_menuJoin, bNeedPw);
            jkGuiRend_SetVisibleAndDraw(&jkGuiCoop_aJoinElements[COOPJOIN_OK_BTN], &jkGuiCoop_menuJoin, canJoin);
        }
        else
        {
            jkGuiCoop_aJoinElements[COOPJOIN_PW_LBL].bIsVisible = bNeedPw;
            jkGuiCoop_aJoinElements[COOPJOIN_PW_BOX].bIsVisible = bNeedPw;
            jkGuiCoop_aJoinElements[COOPJOIN_OK_BTN].bIsVisible = canJoin;
        }
    }
    else
    {
        memset(&jkGuiCoop_selectedGuid, 0, sizeof(jkGuiCoop_selectedGuid));
        jkGuiCoop_wJoinPassword[0] = 0;
        if (bRedraw)
        {
            jkGuiRend_SetVisibleAndDraw(&jkGuiCoop_aJoinElements[COOPJOIN_PW_LBL], &jkGuiCoop_menuJoin, 0);
            jkGuiRend_SetVisibleAndDraw(&jkGuiCoop_aJoinElements[COOPJOIN_PW_BOX], &jkGuiCoop_menuJoin, 0);
            jkGuiRend_SetVisibleAndDraw(&jkGuiCoop_aJoinElements[COOPJOIN_OK_BTN], &jkGuiCoop_menuJoin, 0);
        }
        else
        {
            jkGuiCoop_aJoinElements[COOPJOIN_PW_LBL].bIsVisible = 0;
            jkGuiCoop_aJoinElements[COOPJOIN_PW_BOX].bIsVisible = 0;
            jkGuiCoop_aJoinElements[COOPJOIN_OK_BTN].bIsVisible = 0;
        }
    }

    if (bRedraw)
    {
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aJoinElements[COOPJOIN_DETAIL1], &jkGuiCoop_menuJoin, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aJoinElements[COOPJOIN_DETAIL2], &jkGuiCoop_menuJoin, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aJoinElements[COOPJOIN_DETAIL3], &jkGuiCoop_menuJoin, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aJoinElements[COOPJOIN_DETAIL4], &jkGuiCoop_menuJoin, 1);
    }
}

static void jkGuiCoop_PopulateJoinRooms(int bRedraw)
{
    int selRow = -1;
    jkGuiCoop_numShownRooms = 0;
    jkGuiRend_DarrayFreeEntry(&jkGuiCoop_dArrayRooms);

    for (int i = 0; i < dplay_dword_55D618 && jkGuiCoop_numShownRooms < 32; i++)
    {
        jkMultiEntry* pE = &jkGuiMultiplayer_aEntries[i];
        if (!(pE->multiModeFlags & MULTIMODEFLAG_COOP))
            continue;
        jkGuiCoop_aRoomEntryMap[jkGuiCoop_numShownRooms] = i;
        jkGuiRend_DarrayReallocStr(&jkGuiCoop_dArrayRooms, pE->serverName, 0);
        if (!memcmp(&jkGuiCoop_selectedGuid, &pE->guidInstance, sizeof(GUID_idk)))
            selRow = jkGuiCoop_numShownRooms;
        jkGuiCoop_numShownRooms++;
    }

    if (jkGuiCoop_numShownRooms > 0)
    {
        if (selRow < 0)
            selRow = 0;
        jkGuiCoop_aJoinElements[COOPJOIN_GAMES_LIST].enableHover = 0;
    }
    else
    {
        jkGuiRend_DarrayReallocStr(&jkGuiCoop_dArrayRooms, jkStrings_GetUniStringWithFallback("GUIEXT_COOP_NO_GAMES"), 0);
        jkGuiCoop_aJoinElements[COOPJOIN_GAMES_LIST].enableHover = 1;
        selRow = -1;
    }

    jkGuiRend_DarrayReallocStr(&jkGuiCoop_dArrayRooms, NULL, 0);
    jkGuiRend_SetClickableString(&jkGuiCoop_aJoinElements[COOPJOIN_GAMES_LIST], &jkGuiCoop_dArrayRooms);
    jkGuiCoop_aJoinElements[COOPJOIN_GAMES_LIST].selectedTextEntry = selRow;
    jkGuiCoop_UpdateJoinDetails(selRow, bRedraw);
    if (bRedraw)
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aJoinElements[COOPJOIN_GAMES_LIST], &jkGuiCoop_menuJoin, 1);
}

static int jkGuiCoop_OpenJoinTransport(int connIdx)
{
    stdComm_EnumSessions2();
    stdComm_CloseConnection();

#ifdef PLATFORM_JKZONE
    if (connIdx == JKGUICOOP_CONN_JKZONE)
    {
        stdComm_JKZone_SetCoopMode(1);
        stdComm_JKZone_GetCoopLobby(jkGuiCoop_wJoinAddr, 256);
    }
    else
    {
        stdComm_JKZone_SetCoopMode(0);
        wuRegistry_GetWString("lastConnectedHost", jkGuiCoop_wJoinAddr, 256, u"127.0.0.1");
    }
#else
    connIdx = JKGUICOOP_CONN_GNS;
    wuRegistry_GetWString("lastConnectedHost", jkGuiCoop_wJoinAddr, 256, u"127.0.0.1");
#endif

    jkGuiCoop_connection = connIdx;
    stdString_SafeWStrCopy(jkGuiMultiplayer_ipText, jkGuiCoop_wJoinAddr, 256);
    stdString_SafeWStrCopy(jkGuiCoop_wJoinTypedAddr, jkGuiCoop_wJoinAddr, 256);
    jkGuiCoop_msJoinAddrTyped = 0;

    HRESULT hr = stdComm_OpenConnection((void*)(intptr_t)connIdx);
    if (hr)
    {
        char16_t* pMsg = jkStrings_GetUniStringWithFallback(hr == 0x887700FA ? "GUINET_NOTAVAIL" : "GUINET_NOCONNECT");
        char16_t* pTitle = jkStrings_GetUniStringWithFallback("GUINET_NETERROR");
        jkGuiDialog_ErrorDialog(pTitle, pMsg);
        return 0;
    }

    jkGuiCoop_aJoinElements[COOPJOIN_CONN_GNS].selectedTextEntry = (connIdx == JKGUICOOP_CONN_GNS);
    jkGuiCoop_aJoinElements[COOPJOIN_CONN_JKZONE].selectedTextEntry = (connIdx == JKGUICOOP_CONN_JKZONE);
#ifdef PLATFORM_JKZONE
    jkGuiCoop_aJoinElements[COOPJOIN_LOBBY_BTN].bIsVisible = !!stdComm_JKZone_bActive;
#endif
    jkGuiCoop_msLastEnum = 0;
    jkGuiMultiplayer_dword_5564E8 = 0;
    return 1;
}

static int jkGuiCoop_JoinConnectionClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw)
{
    int wanted = (pElement == &jkGuiCoop_aJoinElements[COOPJOIN_CONN_JKZONE]) ? JKGUICOOP_CONN_JKZONE : JKGUICOOP_CONN_GNS;
#ifndef PLATFORM_JKZONE
    wanted = JKGUICOOP_CONN_GNS;
#endif
    if (wanted != jkGuiCoop_connection)
    {
        if (jkGuiCoop_OpenJoinTransport(wanted))
        {
            dplay_dword_55D618 = 0;
            jkGuiCoop_PopulateJoinRooms(1);
        }
    }
    if (pMenu)
    {
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aJoinElements[COOPJOIN_CONN_GNS], pMenu, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aJoinElements[COOPJOIN_CONN_JKZONE], pMenu, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aJoinElements[COOPJOIN_ADDR_BOX], pMenu, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aJoinElements[COOPJOIN_LOBBY_BTN], pMenu, 1);
        jkGuiRend_Paint(pMenu);
    }
    return 0;
}

static int jkGuiCoop_JoinListClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw)
{
    jkGuiRend_ClickSound(pElement, pMenu, mouseX, mouseY, redraw);
    jkGuiCoop_UpdateJoinDetails(pElement->selectedTextEntry, 1);
    return 0;
}

static void jkGuiCoop_JoinIdle(jkGuiMenu* pMenu)
{
    if (!g_app_suspended)
        return;

    // Keep stdComm_GNS's shared jkGuiMultiplayer_ipText synced with our address box.
    stdString_SafeWStrCopy(jkGuiMultiplayer_ipText, jkGuiCoop_wJoinAddr, 256);

#ifdef PLATFORM_JKZONE
    if (stdComm_JKZone_bActive)
    {
        char16_t wCurLobby[256];
        stdComm_JKZone_GetCoopLobby(wCurLobby, 256);
        if (__wcscmp(jkGuiCoop_wJoinTypedAddr, jkGuiCoop_wJoinAddr))
        {
            stdString_SafeWStrCopy(jkGuiCoop_wJoinTypedAddr, jkGuiCoop_wJoinAddr, 256);
            jkGuiCoop_msJoinAddrTyped = stdPlatform_GetTimeMsec();
        }
        else if (__wcscmp(wCurLobby, jkGuiCoop_wJoinAddr) && jkGuiCoop_wJoinAddr[0] &&
                 stdPlatform_GetTimeMsec() - jkGuiCoop_msJoinAddrTyped > 1500)
        {
            stdComm_JKZone_SetCoopLobby(jkGuiCoop_wJoinAddr);
            jkGuiCoop_msLastEnum = 0;
            jkGuiMultiplayer_dword_5564E8 = 0;
        }
        stdComm_JKZone_Idle();
        if (stdComm_JKZone_ListReady())
            jkGuiCoop_PopulateJoinRooms(1);
    }
#endif

    uint32_t now = stdPlatform_GetTimeMsec();
    if (jkGuiCoop_msLastEnum == 0 || now - jkGuiCoop_msLastEnum > 2000)
    {
        jkGuiCoop_msLastEnum = now;
        HRESULT hr = stdComm_EnumSessions(1, jkGuiCoop_wJoinPassword);
        if (!hr)
        {
            jkGuiCoop_PopulateJoinRooms(1);
        }
        else if (hr == 0x88770118)
        {
            pMenu->lastClicked = -1;
        }
        else
        {
            jkGuiDialog_ErrorDialog(jkStrings_GetUniStringWithFallback("GUINET_JOINERROR"),
                                    jkStrings_GetUniStringWithFallback("GUINET_NOCONNECT"));
            pMenu->lastClicked = -1;
        }
    }
}

// ---------------------------------------------------------------------------
// Screen 4: Co-op Character Selector

enum jkGuiCoopCharElmt_t
{
    COOPCHAR_HINT = 0,
    COOPCHAR_TITLE,
    COOPCHAR_MODEL_LBL,
    COOPCHAR_MODEL_LIST,
    COOPCHAR_DETAIL,
    COOPCHAR_SABER_LBL,
    COOPCHAR_SABER_LEFT,
    COOPCHAR_SABER_NAME,
    COOPCHAR_SABER_RIGHT,
    COOPCHAR_CANCEL,
    COOPCHAR_OK,
    COOPCHAR_END,
};

static int jkGuiCoop_CharModelClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw);
static int jkGuiCoop_CharSaberArrowClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw);

static jkGuiElement jkGuiCoop_aCharElements[COOPCHAR_END + 1] = {
    { ELEMENT_TEXT,       0,                    0, NULL,                     3, {   0, 410, 640,  18 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    6, "GUIEXT_COOP_CHAR_TITLE", 3, {  20,  16, 600,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    0, "GUIEXT_COOP_SKIN_LABEL", 2, {  60,  76, 520,  20 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_LISTBOX,    0,                    0, NULL,                     0, {  60, 100, 520, 224 }, 1, 0, NULL, NULL, &jkGuiCoop_CharModelClicked, jkGuiCoop_listArrows, {0}, 0 },
    { ELEMENT_TEXT,       0,                    1, jkGuiCoop_wCharDetail,    3, {  40, 334, 560,  24 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    0, "GUIEXT_COOP_SABER_LABEL",2, {  60, 370, 165,  24 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_PICBUTTON,  JKGUICOOP_BTN_SABER_L,0, NULL,                    33, { 230, 368,  28,  28 }, 1, 0, NULL, NULL, &jkGuiCoop_CharSaberArrowClicked, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    1, jkGuiCoop_wCharSaberName, 3, { 264, 370, 220,  24 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_PICBUTTON,  JKGUICOOP_BTN_SABER_R,0, NULL,                    34, { 490, 368,  28,  28 }, 1, 0, NULL, NULL, &jkGuiCoop_CharSaberArrowClicked, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, -1,                   2, "GUI_CANCEL",             3, {  20, 430, 200,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, 1,                    2, "GUI_OK",                 3, { 420, 430, 200,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_END,        0,                    0, NULL,                     0, {   0,   0,   0,   0 }, 0, 0, NULL, NULL, NULL, NULL, {0}, 0 },
};

static jkGuiMenu jkGuiCoop_menuChar = {
    jkGuiCoop_aCharElements, 0, 0xFFFF, 0xFFFF, 0xF, NULL, NULL, jkGui_stdBitmaps, jkGui_stdFonts,
    0, NULL, "thermloop01.wav", "thrmlpu2.wav", NULL, NULL, NULL, 0, NULL, NULL
};

static void jkGuiCoop_UpdateCharDetail(int selIdx, int bRedraw)
{
    intptr_t id = 0;
    if (jkGuiCoop_pActiveCharDarray && selIdx >= 0 && selIdx < (int)jkGuiCoop_pActiveCharDarray->total)
        id = jkGuiRend_GetId(jkGuiCoop_pActiveCharDarray, selIdx);

    if (id <= 0 || id - 1 >= jkGuiCoop_numModels)
    {
        stdString_SafeWStrCopy(jkGuiCoop_wCharDetail,
                               Main_bMotsCompat ? u"Canonical hero: Kyle (M1-M4) / Mara Jade (M5-M14)"
                                                : u"Canonical hero: Kyle Katarn (JKDF2 Campaign)",
                               160);
    }
    else
    {
        jkGuiCoop_ModelEntry* pM = &jkGuiCoop_aModels[id - 1];
        char buf[160];
        snprintf(buf, sizeof(buf), "Model: %s   Voice: %s", pM->modelFpath, pM->sndFpath);
        stdString_CharToWchar(jkGuiCoop_wCharDetail, buf, 159);
        jkGuiCoop_wCharDetail[159] = 0;
    }

    if (jkGuiCoop_numSabers > 0 && jkGuiCoop_charSaberIdx >= 0 && jkGuiCoop_charSaberIdx < jkGuiCoop_numSabers)
    {
        stdString_SafeWStrCopy(jkGuiCoop_wCharSaberName, jkGuiCoop_aSabers[jkGuiCoop_charSaberIdx].displayName, 64);
    }
    else
    {
        stdString_SafeWStrCopy(jkGuiCoop_wCharSaberName, u"Default", 64);
    }

    if (bRedraw)
    {
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aCharElements[COOPCHAR_DETAIL], &jkGuiCoop_menuChar, 1);
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aCharElements[COOPCHAR_SABER_NAME], &jkGuiCoop_menuChar, 1);
    }
}

static int jkGuiCoop_CharModelClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw)
{
    jkGuiRend_ClickSound(pElement, pMenu, mouseX, mouseY, redraw);
    jkGuiCoop_UpdateCharDetail(pElement->selectedTextEntry, 1);
    return 0;
}

static int jkGuiCoop_CharSaberArrowClicked(jkGuiElement* pElement, jkGuiMenu* pMenu, int32_t mouseX, int32_t mouseY, int redraw)
{
    if (jkGuiCoop_numSabers <= 0)
        return 0;
    if (pElement->hoverId == JKGUICOOP_BTN_SABER_L)
    {
        if (--jkGuiCoop_charSaberIdx < 0)
            jkGuiCoop_charSaberIdx = jkGuiCoop_numSabers - 1;
    }
    else if (pElement->hoverId == JKGUICOOP_BTN_SABER_R)
    {
        if (++jkGuiCoop_charSaberIdx >= jkGuiCoop_numSabers)
            jkGuiCoop_charSaberIdx = 0;
    }
    jkGuiCoop_UpdateCharDetail(jkGuiCoop_aCharElements[COOPCHAR_MODEL_LIST].selectedTextEntry, 1);
    return 0;
}

static void jkGuiCoop_LoadModelsAndSabers(void)
{
    if (jkGuiCoop_aModels)
    {
        JK_FREE(jkGuiCoop_aModels);
        jkGuiCoop_aModels = NULL;
    }
    jkGuiCoop_numModels = 0;

    if (stdConffile_Open("misc\\models.dat"))
    {
        int count = 0;
        if (stdConffile_ReadLine() && _sscanf(stdConffile_g_aLine, "nummodels: %d", &count) == 1 && count > 0 && count <= 512)
        {
            jkGuiCoop_aModels = (jkGuiCoop_ModelEntry*)JK_ALLOC(sizeof(jkGuiCoop_ModelEntry) * count);
            if (jkGuiCoop_aModels)
            {
                memset(jkGuiCoop_aModels, 0, sizeof(jkGuiCoop_ModelEntry) * count);
                jkGuiCoop_numModels = count;
                while (stdConffile_ReadLine())
                {
                    int idx = -1;
                    char tmpModel[64] = {0};
                    char tmpSnd[64] = {0};
                    if (_sscanf(stdConffile_g_aLine, "%d: %63s %63s", &idx, tmpModel, tmpSnd) == 3 &&
                        idx >= 0 && idx < count)
                    {
                        stdString_SafeStrCopy(jkGuiCoop_aModels[idx].modelFpath, tmpModel, 32);
                        stdString_SafeStrCopy(jkGuiCoop_aModels[idx].sndFpath, tmpSnd, 32);
                        char key[32];
                        stdFnames_CopyShortName(key, sizeof(key), tmpModel);
                        jkGuiTitle_sub_4189A0(key);
                        char16_t* pName = jkStrings_GetUniStringWithFallback(key);
                        stdString_SafeWStrCopy(jkGuiCoop_aModels[idx].displayName, pName, 64);
                    }
                }
            }
        }
        stdConffile_Close();
    }

    if (jkGuiCoop_aSabers)
    {
        JK_FREE(jkGuiCoop_aSabers);
        jkGuiCoop_aSabers = NULL;
    }
    jkGuiCoop_numSabers = 0;

    if (stdConffile_Open("misc\\sabers.dat"))
    {
        int count = 0;
        if (stdConffile_ReadLine() && _sscanf(stdConffile_g_aLine, "numsabers: %d", &count) == 1 && count > 0 && count <= 128)
        {
            jkGuiCoop_aSabers = (jkGuiCoop_SaberEntry*)JK_ALLOC(sizeof(jkGuiCoop_SaberEntry) * count);
            if (jkGuiCoop_aSabers)
            {
                memset(jkGuiCoop_aSabers, 0, sizeof(jkGuiCoop_SaberEntry) * count);
                jkGuiCoop_numSabers = count;
                while (stdConffile_ReadLine())
                {
                    int idx = -1;
                    char tmpBm[64] = {0}, tmpSide[64] = {0}, tmpTip[64] = {0};
                    if (_sscanf(stdConffile_g_aLine, "%d: %63s %63s %63s", &idx, tmpBm, tmpSide, tmpTip) == 4 &&
                        idx >= 0 && idx < count)
                    {
                        stdString_SafeStrCopy(jkGuiCoop_aSabers[idx].sideMat, tmpSide, 32);
                        stdString_SafeStrCopy(jkGuiCoop_aSabers[idx].tipMat, tmpTip, 32);
                        char label[48];
                        stdFnames_CopyShortName(label, sizeof(label), tmpSide);
                        stdString_CharToWchar(jkGuiCoop_aSabers[idx].displayName, label, 47);
                        jkGuiCoop_aSabers[idx].displayName[47] = 0;
                    }
                }
            }
        }
        stdConffile_Close();
    }
}

int jkGuiCoop_ShowCharacterSelect(void)
{
    stdBitmap_EnsureData(jkGui_stdBitmaps[JKGUI_BM_BK_SETUP]);
    jkGui_SetModeMenu(jkGui_stdBitmaps[JKGUI_BM_BK_SETUP]->palette);

    jkGuiCoop_LoadModelsAndSabers();

    Darray dModels;
    jkGuiRend_DarrayNewStr(&dModels, jkGuiCoop_numModels + 2, 1);
    jkGuiRend_DarrayReallocStr(&dModels, jkStrings_GetUniStringWithFallback("GUIEXT_COOP_CAMPAIGN_DEFAULT"), 0);

    int initialSel = 0;
    for (int i = 0; i < jkGuiCoop_numModels; i++)
    {
        if (!jkGuiCoop_aModels[i].modelFpath[0])
            continue;
        jkGuiRend_DarrayReallocStr(&dModels, jkGuiCoop_aModels[i].displayName, (intptr_t)(i + 1));
        if (!jkGuiCoop_useCampaignDefault && !__strcmpi(jkGuiCoop_aModels[i].modelFpath, jkGuiCoop_skinModel))
            initialSel = (int)dModels.total - 1;
    }
    jkGuiRend_DarrayReallocStr(&dModels, NULL, 0);
    jkGuiRend_SetClickableString(&jkGuiCoop_aCharElements[COOPCHAR_MODEL_LIST], &dModels);
    jkGuiCoop_aCharElements[COOPCHAR_MODEL_LIST].selectedTextEntry = initialSel;

    jkGuiCoop_charSaberIdx = 0;
    for (int i = 0; i < jkGuiCoop_numSabers; i++)
    {
        if (!__strcmpi(jkGuiCoop_aSabers[i].sideMat, jkGuiCoop_saberSide))
        {
            jkGuiCoop_charSaberIdx = i;
            break;
        }
    }

    int hasSabers = (jkGuiCoop_numSabers > 0);
    jkGuiCoop_aCharElements[COOPCHAR_SABER_LBL].bIsVisible = hasSabers;
    jkGuiCoop_aCharElements[COOPCHAR_SABER_LEFT].bIsVisible = hasSabers;
    jkGuiCoop_aCharElements[COOPCHAR_SABER_NAME].bIsVisible = hasSabers;
    jkGuiCoop_aCharElements[COOPCHAR_SABER_RIGHT].bIsVisible = hasSabers;

    jkGuiCoop_pActiveCharDarray = &dModels;
    jkGuiCoop_UpdateCharDetail(initialSel, 0);
    jkGuiRend_MenuSetReturnKeyShortcutElement(&jkGuiCoop_menuChar, &jkGuiCoop_aCharElements[COOPCHAR_OK]);
    jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiCoop_menuChar, &jkGuiCoop_aCharElements[COOPCHAR_CANCEL]);

    int clicked = jkGuiRend_DisplayAndReturnClicked(&jkGuiCoop_menuChar);
    jkGuiCoop_pActiveCharDarray = NULL;
    if (clicked == 1)
    {
        int sel = jkGuiCoop_aCharElements[COOPCHAR_MODEL_LIST].selectedTextEntry;
        intptr_t id = (sel >= 0 && sel < (int)dModels.total) ? jkGuiRend_GetId(&dModels, sel) : 0;
        if (id <= 0 || id - 1 >= jkGuiCoop_numModels)
        {
            jkGuiCoop_useCampaignDefault = 1;
            jkGuiCoop_skinModel[0] = 0;
            jkGuiCoop_skinSnd[0] = 0;
        }
        else
        {
            jkGuiCoop_useCampaignDefault = 0;
            stdString_SafeStrCopy(jkGuiCoop_skinModel, jkGuiCoop_aModels[id - 1].modelFpath, 32);
            stdString_SafeStrCopy(jkGuiCoop_skinSnd, jkGuiCoop_aModels[id - 1].sndFpath, 32);
        }
        if (jkGuiCoop_numSabers > 0 && jkGuiCoop_charSaberIdx >= 0 && jkGuiCoop_charSaberIdx < jkGuiCoop_numSabers)
        {
            stdString_SafeStrCopy(jkGuiCoop_saberSide, jkGuiCoop_aSabers[jkGuiCoop_charSaberIdx].sideMat, 32);
            stdString_SafeStrCopy(jkGuiCoop_saberTip, jkGuiCoop_aSabers[jkGuiCoop_charSaberIdx].tipMat, 32);
        }
        jkGuiCoop_ApplyCharacterToEngine();
        jkGuiCoop_UpdateCharacterSummary();
        jkGuiCoop_SaveSettings();
    }

    jkGuiRend_DarrayFree(&dModels);
    if (jkGuiCoop_aModels)
    {
        JK_FREE(jkGuiCoop_aModels);
        jkGuiCoop_aModels = NULL;
    }
    jkGuiCoop_numModels = 0;
    if (jkGuiCoop_aSabers)
    {
        JK_FREE(jkGuiCoop_aSabers);
        jkGuiCoop_aSabers = NULL;
    }
    jkGuiCoop_numSabers = 0;
    return clicked;
}

// ---------------------------------------------------------------------------
// Screen 5: Inter-Level Network-Pumped Ready Barrier

enum jkGuiCoopReadyElmt_t
{
    COOPREADY_HINT = 0,
    COOPREADY_TITLE,
    COOPREADY_COUNT,
    COOPREADY_PARTY,
    COOPREADY_NOTE,
    COOPREADY_QUIT_BTN,
    COOPREADY_FORCE_BTN,
    COOPREADY_LAUNCH_BTN,
    COOPREADY_READY_BTN,
    COOPREADY_END,
};

static void jkGuiCoop_ReadyIdle(jkGuiMenu* pMenu);
static void jkGuiCoop_DrawParty(jkGuiElement* pElement, jkGuiMenu* pMenu, tVBuffer* pOut, BOOL bRedraw);

// The background is bright below y 300, where nothing is written, down to the
// buttons. Quit and Ready stand where Quit and Ok do on the results before it.
static jkGuiElement jkGuiCoop_aReadyElements[COOPREADY_END + 1] = {
    { ELEMENT_TEXT,       0,                    0, NULL,                       3, {   0, 460, 640,  18 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    6, "GUIEXT_COOP_READY_TITLE",  3, {  20,  18, 600,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    2, jkGuiCoop_wReadyCount,      3, {  20,  62, 600,  26 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    0, NULL,                       0, {   0, 106, 640, 168 }, 1, 0, NULL, jkGuiCoop_DrawParty, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    1, jkGuiCoop_wReadyNote,      3, {  20, 280, 600,  20 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, -1,                   2, "GUI_QUIT",                 3, {   0, 420, 150,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, JKGUICOOP_BTN_FORCE,  2, "GUIEXT_COOP_FORCE_BTN",    3, { 160, 420, 150,  40 }, 0, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, JKGUICOOP_BTN_LAUNCH, 2, "GUIEXT_COOP_LAUNCH_BTN",   3, { 325, 420, 150,  40 }, 0, 0, "GUIEXT_COOP_LAUNCH_HINT", NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, JKGUICOOP_BTN_READY,  2, "GUIEXT_COOP_READY_BTN",    3, { 490, 420, 150,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_END,        0,                    0, NULL,                       0, {   0,   0,   0,   0 }, 0, 0, NULL, NULL, NULL, NULL, {0}, 0 },
};

static jkGuiMenu jkGuiCoop_menuReady = {
    jkGuiCoop_aReadyElements, 0, 0xFFFF, 0xFFFF, 0xF, NULL, NULL, jkGui_stdBitmaps, jkGui_stdFonts,
    0, jkGuiCoop_ReadyIdle, "thermloop01.wav", "thrmlpu2.wav", NULL, NULL, NULL, 0, NULL, NULL
};

static const char* jkGuiCoop_StageKey(uint8_t stage, int bReady)
{
    if (bReady)
        return "GUIEXT_COOP_WHO_READY";
    switch (stage)
    {
        case JK_COOP_STAGE_READY:    return "GUIEXT_COOP_WHO_HOLDS";
        case JK_COOP_STAGE_TALLY:    return "GUIEXT_COOP_WHO_RESULTS";
        case JK_COOP_STAGE_FORCE:    return "GUIEXT_COOP_WHO_FORCE";
        case JK_COOP_STAGE_VOTE:     return "GUIEXT_COOP_WHO_VOTE";
        case JK_COOP_STAGE_CUTSCENE: return "GUIEXT_COOP_WHO_SCENE";
        case JK_COOP_STAGE_AWAY:     return "GUIEXT_COOP_WHO_AWAY";
        default:                     return "GUIEXT_COOP_WHO_WAITS";
    }
}

static int jkGuiCoop_TextWidth(stdFont* pFont, const char16_t* pText)
{
    return (int)stdFont_Draw1Width(pFont, 0, 0, 0x7FFF, pText, 1, 1.0);
}

// The party, one row each: the name ends and how far they are begins at the
// middle of the row, so that both line up whatever their length. Red as on the
// game's own score screens, and yellow once they're ready. More than four stand
// in two blocks of the same height: that keeps them off the bright light in the
// middle of Mysteries of the Sith's background.
static void jkGuiCoop_DrawParty(jkGuiElement* pElement, jkGuiMenu* pMenu, tVBuffer* pOut, BOOL bRedraw)
{
    if (bRedraw)
        jkGuiRend_CopyVBuffer(pMenu, &pElement->rect);

    int blocks = jkGuiCoop_numParty > PARTY_ROWS / 2 ? 2 : 1;
    int rows = (jkGuiCoop_numParty + blocks - 1) / blocks;
    int width = pElement->rect.width / blocks;
    for (int i = 0; i < jkGuiCoop_numParty; i++)
    {
        jkGuiCoopMember* pMember = &jkGuiCoop_aParty[i];
        stdFont* pFont = pMenu->fonts[pMember->bReady ? 1 : 0];
        int y = pElement->rect.y + (i % rows) * (pElement->rect.height / PARTY_ROWS);
        int left = pElement->rect.x + (i / rows) * width;
        // Two blocks leave a name less room than what stands beside it.
        int middle = left + (blocks == 2 ? 154 : width / 2);

        char16_t name[JK_COOP_NAME_CHARS + 4];
        stdString_SafeWStrCopy(name, pMember->name, JK_COOP_NAME_CHARS);
        for (int len = _wcslen(name); len > 1 && jkGuiCoop_TextWidth(pFont, name) > middle - left - 16; len--)
            stdString_SafeWStrCopy(&name[len - 1], u"...", 4);
        stdFont_Draw1(pOut, pFont, middle - 8 - jkGuiCoop_TextWidth(pFont, name), y, middle - left, name, 1);
        stdFont_Draw1(pOut, pFont, middle + 8, y, left + width - middle - 8, pMember->pStage, 1);
    }
}

static void jkGuiCoop_RefreshReadyUi(int bRedraw)
{
    jkCoopReadyState st;
    jkCoop_GetReadyState(&st);

    int readyCount = 0;
    jkGuiCoop_numParty = 0;
    for (uint32_t i = 0; i < jkPlayer_maxPlayers && i < 32 && jkGuiCoop_numParty < JK_COOP_MAX_PLAYERS; i++)
    {
        if (!(st.connectedMask & (1u << i)))
            continue;
        jkGuiCoopMember* pMember = &jkGuiCoop_aParty[jkGuiCoop_numParty++];
        pMember->bReady = !!(st.readyMask & (1u << i));
        pMember->pStage = jkStrings_GetUniStringWithFallback(jkGuiCoop_StageKey(st.playerStages[i], pMember->bReady));
        readyCount += pMember->bReady;
        if (jkPlayer_playerInfos[i].player_name[0])
            stdString_SafeWStrCopy(pMember->name, jkPlayer_playerInfos[i].player_name, JK_COOP_NAME_CHARS);
        else
            jk_snwprintf(pMember->name, JK_COOP_NAME_CHARS, u"Player %u", (unsigned)(i + 1));
    }
    jk_snwprintf(jkGuiCoop_wReadyCount, 64, jkStrings_GetUniStringWithFallback("GUIEXT_COOP_PARTY_READY"),
                 readyCount, jkGuiCoop_numParty);

    // After the video that opens the next mission there's nothing left to do
    // or to be ready for.
    int stars = jkGuiCoop_bAfterVideo ? 0 : (int)sithPlayer_GetInvItemAmount(SITHBIN_NEW_STARS) +
                                            (int)sithPlayer_GetInvItemAmount(SITHBIN_SPEND_STARS);
    jkGuiCoop_wReadyNote[0] = 0;
    const char* pNote = jkGuiCoop_bAfterVideo ? jkMain_StoryVideoNote() : NULL;
    if (pNote)
        stdString_SafeWStrCopy(jkGuiCoop_wReadyNote, jkStrings_GetUniStringWithFallback(pNote), 96);
    if (stars > 0)
        jk_snwprintf(jkGuiCoop_wReadyNote, 96,
                     jkStrings_GetUniStringWithFallback(stars == 1 ? "GUIEXT_COOP_STAR_LEFT" : "GUIEXT_COOP_STARS_LEFT"), stars);
    if (!jkGuiCoop_bLocalReady)
        jkCoop_SecondsUntil(jkGuiCoop_holdEndMs, "GUIEXT_COOP_HOLDING", jkGuiCoop_wReadyNote, 96);
    const uint32_t goneMs = jkCoop_GetHostGoneMs(); // it's "Away" in the list
    if (goneMs)
        jkCoop_SecondsUntil(goneMs, "GUIEXT_COOP_HOST_SILENT_FOR", jkGuiCoop_wReadyNote, 96);

    jkGuiElement* e = jkGuiCoop_aReadyElements;
    e[COOPREADY_READY_BTN].wstr =
        jkStrings_GetUniStringWithFallback(jkGuiCoop_bLocalReady ? "GUIEXT_COOP_UNREADY_BTN" : "GUIEXT_COOP_READY_BTN");
    // Stars may still come, from a script that ends the mission.
    int bForce = stars > 0, bButtons = e[COOPREADY_FORCE_BTN].bIsVisible != bForce;
    e[COOPREADY_FORCE_BTN].bIsVisible = bForce;
    e[COOPREADY_LAUNCH_BTN].bIsVisible = jkGuiCoop_bReadyIsHost;
    e[COOPREADY_READY_BTN].bIsVisible = !jkGuiCoop_bAfterVideo;

    if (bRedraw && bButtons)
        jkGuiRend_Paint(&jkGuiCoop_menuReady);
    else if (bRedraw)
    {
        jkGuiRend_UpdateAndDrawClickable(&e[COOPREADY_COUNT], &jkGuiCoop_menuReady, 1);
        jkGuiRend_UpdateAndDrawClickable(&e[COOPREADY_PARTY], &jkGuiCoop_menuReady, 1);
        jkGuiRend_UpdateAndDrawClickable(&e[COOPREADY_NOTE], &jkGuiCoop_menuReady, 1);
        jkGuiRend_UpdateAndDrawClickable(&e[COOPREADY_READY_BTN], &jkGuiCoop_menuReady, 1);
    }
}

// Everybody is ready who gets here. Who isn't has asked the others to wait.
static void jkGuiCoop_SetReady(int bReady)
{
    jkGuiCoop_bLocalReady = bReady;
    jkGuiCoop_holdEndMs = stdPlatform_GetTimeMsec() + JKGUICOOP_HOLD_MS;
    jkCoop_SetLocalReady(bReady, JK_COOP_STAGE_READY);
    // Enter closed the results: another one must not hold up the party.
    jkGuiRend_MenuSetReturnKeyShortcutElement(&jkGuiCoop_menuReady,
                                              bReady ? NULL : &jkGuiCoop_aReadyElements[COOPREADY_READY_BTN]);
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
    if (!jkGuiCoop_bLocalReady && (int32_t)(now - jkGuiCoop_holdEndMs) >= 0)
        jkGuiCoop_SetReady(1);
    if (now - jkGuiCoop_msLastReadyRefresh >= 200)
    {
        jkGuiCoop_msLastReadyRefresh = now;
        jkGuiCoop_RefreshReadyUi(1);
    }
}

// Whoever has nothing left to do sees how far the others are, whose results,
// powers or video are still on. The party goes on by itself once all are here.
int jkGuiCoop_ShowIntermissionReady(int bIsHost, int bAfterVideo)
{
    if (!jkGuiCoop_bInitted)
        jkGuiCoop_Startup();

    jkGuiCoop_bReadyIsHost = bIsHost;
    jkGuiCoop_bAfterVideo = bAfterVideo;
    jkGuiCoop_msLastReadyRefresh = 0;
    jkGuiCoop_readyShownMs = stdPlatform_GetTimeMsec();

    stdBitmap_EnsureData(jkGui_stdBitmaps[JKGUI_BM_BK_TALLY]);
    jkGui_SetModeMenu(jkGui_stdBitmaps[JKGUI_BM_BK_TALLY]->palette);

    jkGuiCoop_aReadyElements[COOPREADY_TITLE].wstr =
        jkStrings_GetUniStringWithFallback(bAfterVideo ? "GUIEXT_COOP_WAIT_TITLE" : "GUIEXT_COOP_READY_TITLE");
    jkGuiCoop_SetReady(1);
    jkGuiCoop_RefreshReadyUi(0);

    int ret = 1;
    for (;;)
    {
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
                                        jkCoop_GetAbortText()))
            {
                ret = -1;
                break;
            }
            continue;
        }
        if (clicked == JKGUICOOP_BTN_READY)
        {
            if (stdPlatform_GetTimeMsec() - jkGuiCoop_readyShownMs < JKGUICOOP_DOUBLE_CLICK_MS)
                continue;
            jkGuiCoop_SetReady(!jkGuiCoop_bLocalReady);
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
            jkCoop_SetLocalReady(0, JK_COOP_STAGE_FORCE);
            jkGuiForce_Show(1, 0, 0, NULL, NULL, 0);
            jkGuiCoop_readyShownMs = stdPlatform_GetTimeMsec(); // its Ok stands there too
            jkGuiCoop_SetReady(1);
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

    jkGui_SetModeGame();
    return ret;
}

// ---------------------------------------------------------------------------
// Screen 6: JK1 Level 14 Story-Only Party Vote

enum jkGuiCoopVoteElmt_t
{
    COOPVOTE_TITLE = 0,
    COOPVOTE_RULE,
    COOPVOTE_POWERS,
    COOPVOTE_DARK_BTN,
    COOPVOTE_DARK_VOTES,
    COOPVOTE_LIGHT_BTN,
    COOPVOTE_LIGHT_VOTES,
    COOPVOTE_TIME,
    COOPVOTE_STATUS,
    COOPVOTE_CLOSE,
    COOPVOTE_END,
};

static void jkGuiCoop_VoteIdle(jkGuiMenu* pMenu);

// A lightning bolt runs through the background, from the top right to the
// middle of the bottom. The words keep clear of it, with a side on either side.
static jkGuiElement jkGuiCoop_aVoteElements[COOPVOTE_END + 1] = {
    { ELEMENT_TEXT,       0,                    6, "GUIEXT_COOP_VOTE_TITLE",  3, {  20,  24, 400,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    1, jkGuiCoop_wVoteRule,       3, {  20,  72, 400,  18 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    1, "GUIEXT_COOP_VOTE_POWERS", 3, {  20,  90, 400,  18 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, JKGUICOOP_BTN_VOTE_B, 2, NULL,                      3, {  40, 250, 280,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    1, jkGuiCoop_wVotesDark,      3, {  40, 290, 280,  18 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXTBUTTON, JKGUICOOP_BTN_VOTE_A, 2, NULL,                      3, { 440, 250, 190,  40 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    1, jkGuiCoop_wVotesLight,     3, { 440, 290, 190,  18 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    1, jkGuiCoop_wVoteTime,       3, {  10, 410, 280,  18 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    1, jkGuiCoop_wVoteStatus,     3, {  10, 428, 280,  18 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_TEXT,       0,                    1, jkGuiCoop_wVoteClose,      3, {  10, 446, 280,  18 }, 1, 0, NULL, NULL, NULL, NULL, {0}, 0 },
    { ELEMENT_END,        0,                    0, NULL,                      0, {   0,   0,   0,   0 }, 0, 0, NULL, NULL, NULL, NULL, {0}, 0 },
};

static jkGuiMenu jkGuiCoop_menuVote = {
    jkGuiCoop_aVoteElements, -1, 0x0E1, 0x0FF, 0x0F, NULL, NULL, jkGui_stdBitmaps, jkGui_stdFonts,
    0, jkGuiCoop_VoteIdle, "thermloop01.wav", "thrmlpu2.wav", NULL, NULL, NULL, 0, NULL, NULL
};

static void jkGuiCoop_SetVoteText(char16_t* pOut, const char* pKey, int num)
{
    pOut[0] = 0;
    if (pKey)
        jk_snwprintf(pOut, VOTE_TEXT_CHARS, jkStrings_GetUniStringWithFallback(pKey), num);
}

static const char* jkGuiCoop_VotesKey(int* pNum, int bMine)
{
    if (bMine)
        return --*pNum ? "GUIEXT_COOP_VOTE_YOURS_MORE" : "GUIEXT_COOP_VOTE_YOURS";
    return *pNum == 1 ? "GUIEXT_COOP_VOTE_ONE" : *pNum ? "GUIEXT_COOP_VOTE_SOME" : "GUIEXT_COOP_VOTE_NONE";
}

static void jkGuiCoop_RefreshVoteUi(int bRedraw)
{
    jkCoopVoteState vs;
    jkCoop_GetVoteState(&vs);

    // A host alone just chooses.
    int bParty = vs.totalVoters > 1;
    int waiting = vs.totalVoters - vs.lightVotes - vs.darkVotes;
    const char* pDark = jkGuiCoop_VotesKey(&vs.darkVotes, vs.localVote == JK_COOP_VOTE_DARK && vs.darkVotes > 0);
    const char* pLight = jkGuiCoop_VotesKey(&vs.lightVotes, vs.localVote == JK_COOP_VOTE_LIGHT && vs.lightVotes > 0);
    jkGuiCoop_SetVoteText(jkGuiCoop_wVoteRule, bParty ? "GUIEXT_COOP_VOTE_RULE" : NULL, 0);
    jkGuiCoop_SetVoteText(jkGuiCoop_wVotesDark, bParty ? pDark : NULL, vs.darkVotes);
    jkGuiCoop_SetVoteText(jkGuiCoop_wVotesLight, bParty ? pLight : NULL, vs.lightVotes);

    int bVoted = vs.localVote != JK_COOP_VOTE_NONE;
    const char* pStatus = !bVoted ? "GUIEXT_COOP_VOTE_TIE" : waiting == 1 ? "GUIEXT_COOP_VOTE_WAIT_ONE" : "GUIEXT_COOP_VOTE_WAIT";
    jkGuiCoop_SetVoteText(jkGuiCoop_wVoteStatus, bParty && (!bVoted || waiting > 0) ? pStatus : NULL, waiting);
    jkGuiCoop_SetVoteText(jkGuiCoop_wVoteClose, bParty && bVoted && waiting > 0 && sithNet_isServer ? "GUIEXT_COOP_VOTE_CLOSE" : NULL, 0);

    if (!bParty || !vs.endMs || !jkCoop_SecondsUntil(vs.endMs, "GUIEXT_COOP_VOTE_ENDS", jkGuiCoop_wVoteTime, VOTE_TEXT_CHARS))
        jkGuiCoop_wVoteTime[0] = 0;

    static const int aTexts[] = { COOPVOTE_RULE, COOPVOTE_DARK_VOTES, COOPVOTE_LIGHT_VOTES, COOPVOTE_TIME, COOPVOTE_STATUS, COOPVOTE_CLOSE };
    for (int i = 0; bRedraw && i < (int)(sizeof(aTexts) / sizeof(aTexts[0])); i++)
        jkGuiRend_UpdateAndDrawClickable(&jkGuiCoop_aVoteElements[aTexts[i]], &jkGuiCoop_menuVote, 1);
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
    uint32_t msVoted = 0;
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
        if (clicked == JKGUICOOP_BTN_VOTE_A || clicked == JKGUICOOP_BTN_VOTE_B)
        {
            int choice = clicked == JKGUICOOP_BTN_VOTE_A ? JK_COOP_VOTE_LIGHT : JK_COOP_VOTE_DARK;
            // The host's same choice again ends the vote, for a party where
            // somebody doesn't vote. A double click is one choice: it ended the
            // vote before anybody else had seen it.
            uint32_t msNow = stdPlatform_GetTimeMsec();
            if (!sithNet_isServer || vs.localVote != choice)
                jkCoop_StoryVoteSubmitLocal(choice);
            else if (msNow - msVoted >= JKGUICOOP_DOUBLE_CLICK_MS)
                jkCoop_StoryVoteClose();
            msVoted = msNow;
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

void jkGuiCoop_ToggleNames(void)
{
    if (!jkCoop_IsActive() || !sithNet_isServer)
        return;
    jkCoop_SetNamesOn(!jkCoop_AreNamesOn());
    wuRegistry_SaveBool("coopNames", jkCoop_AreNamesOn());
}

// ---------------------------------------------------------------------------
// Host & Join Flows

int jkGuiCoop_ShowHostScreen(void)
{
    jkGuiCoop_LoadSettings();
    jkGuiCoop_bHasLoadedSave = 0;
    jkGuiCoop_wSaveStatus[0] = 0;

    if (!jkGuiCoop_wGameName[0])
    {
        jk_snwprintf(jkGuiCoop_wGameName, 32, u"%ls's Co-op", jkPlayer_playerShortName);
    }
    jkGuiCoop_wPassword[0] = 0;
    jk_snwprintf(jkGuiCoop_wMaxPlayers, 16, u"%d", jkGuiCoop_maxPlayers);

    jkGuiCoop_aHostElements[COOPHOST_GAMENAME_BOX].wstr = jkGuiCoop_wGameName;
    jkGuiCoop_aHostElements[COOPHOST_GAMENAME_BOX].selectedTextEntry = 24;
    jkGuiCoop_aHostElements[COOPHOST_MAXPLAYERS_BOX].wstr = jkGuiCoop_wMaxPlayers;
    jkGuiCoop_aHostElements[COOPHOST_MAXPLAYERS_BOX].selectedTextEntry = 2;
    jkGuiCoop_aHostElements[COOPHOST_PASSWORD_BOX].wstr = jkGuiCoop_wPassword;
    jkGuiCoop_aHostElements[COOPHOST_PASSWORD_BOX].selectedTextEntry = 16;

    jkGuiCoop_aHostElements[COOPHOST_DIFF_EASY].selectedTextEntry = (jkGuiCoop_difficulty == 0);
    jkGuiCoop_aHostElements[COOPHOST_DIFF_MED].selectedTextEntry  = (jkGuiCoop_difficulty == 1);
    jkGuiCoop_aHostElements[COOPHOST_DIFF_HARD].selectedTextEntry = (jkGuiCoop_difficulty == 2);

    jkGuiCoop_aHostElements[COOPHOST_CONN_GNS].wstr = u"Valve GNS (LAN / Internet)";
    jkGuiCoop_aHostElements[COOPHOST_CONN_JKZONE].wstr = u"JK Zone Online (WebRTC)";
#ifndef PLATFORM_JKZONE
    jkGuiCoop_aHostElements[COOPHOST_CONN_JKZONE].bIsVisible = 0;
#else
    jkGuiCoop_aHostElements[COOPHOST_CONN_JKZONE].bIsVisible = 1;
#endif
    jkGuiCoop_RefreshHostConnFields(0);

    jkGuiCoop_aHostElements[COOPHOST_RULE_FF].selectedTextEntry        = !!(jkGuiCoop_rules & JK_COOP_RULE_FRIENDLY_FIRE);
    jkGuiCoop_aHostElements[COOPHOST_RULE_SCALING].selectedTextEntry   = !!(jkGuiCoop_rules & JK_COOP_RULE_ENEMY_SCALING);
    jkGuiCoop_aHostElements[COOPHOST_RULE_WIPE].selectedTextEntry      = !!(jkGuiCoop_rules & JK_COOP_RULE_CLASSIC_WIPE);
    jkGuiCoop_aHostElements[COOPHOST_RULE_SKINS].selectedTextEntry     = !!(jkGuiCoop_rules & JK_COOP_RULE_ALLOW_CUSTOM_SKINS);
    jkGuiCoop_aHostElements[COOPHOST_RULE_CUTSCENES].selectedTextEntry = !!(jkGuiCoop_rules & JK_COOP_RULE_SYNC_CUTSCENES);
    jkGuiCoop_aHostElements[COOPHOST_RULE_CHEATS].selectedTextEntry    = !!(jkGuiCoop_rules & JK_COOP_RULE_HOST_CHEATS);

    jkGuiRend_DarrayNewStr(&jkGuiCoop_dArrayEpisodes, jkEpisode_var2 + 1, 1);
    int numEps = jkGuiSingleplayer_EnumEpisodes(&jkGuiCoop_dArrayEpisodes,
                                                &jkGuiCoop_aHostElements[COOPHOST_EPISODE_LIST],
                                                0, JK_EPISODE_SINGLEPLAYER);
    jkGuiRend_DarrayNewStr(&jkGuiCoop_dArrayLevels, 16, 1);
    jkGuiRend_DarrayReallocStr(&jkGuiCoop_dArrayLevels, NULL, 0);
    jkGuiRend_SetClickableString(&jkGuiCoop_aHostElements[COOPHOST_LEVEL_LIST], &jkGuiCoop_dArrayLevels);

    jkGuiCoop_aHostElements[COOPHOST_EPISODE_LIST].selectedTextEntry = 0;
    if (numEps > 0)
        jkGuiCoop_HostEpisodeClicked(&jkGuiCoop_aHostElements[COOPHOST_EPISODE_LIST], &jkGuiCoop_menuHost, -1, -1, 0);

    int launched = 0;
    for (;;)
    {
        jkGuiRend_MenuSetReturnKeyShortcutElement(&jkGuiCoop_menuHost, &jkGuiCoop_aHostElements[COOPHOST_OK_BTN]);
        jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiCoop_menuHost, &jkGuiCoop_aHostElements[COOPHOST_CANCEL_BTN]);
        int clicked = jkGuiRend_DisplayAndReturnClicked(&jkGuiCoop_menuHost);

        if (clicked == JKGUICOOP_BTN_LOADSAVE)
        {
            jkGuiCoop_ShowSavePicker();
            continue;
        }
        if (clicked != 1)
            break;

        // Collect all settings from widgets.
        jkGuiCoop_maxPlayers = jkGuiCoop_WstrToIntClamped(jkGuiCoop_wMaxPlayers, JKGUICOOP_MIN_PLAYERS, JKGUICOOP_MAX_PLAYERS);
        uint32_t rules = 0;
        if (jkGuiCoop_aHostElements[COOPHOST_RULE_FF].selectedTextEntry)        rules |= JK_COOP_RULE_FRIENDLY_FIRE;
        if (jkGuiCoop_aHostElements[COOPHOST_RULE_SCALING].selectedTextEntry)   rules |= JK_COOP_RULE_ENEMY_SCALING;
        if (jkGuiCoop_aHostElements[COOPHOST_RULE_WIPE].selectedTextEntry)      rules |= JK_COOP_RULE_CLASSIC_WIPE;
        if (jkGuiCoop_aHostElements[COOPHOST_RULE_SKINS].selectedTextEntry)     rules |= JK_COOP_RULE_ALLOW_CUSTOM_SKINS;
        if (jkGuiCoop_aHostElements[COOPHOST_RULE_CUTSCENES].selectedTextEntry) rules |= JK_COOP_RULE_SYNC_CUTSCENES;
        if (jkGuiCoop_aHostElements[COOPHOST_RULE_CHEATS].selectedTextEntry)    rules |= JK_COOP_RULE_HOST_CHEATS;
        jkGuiCoop_rules = rules;

        if (jkGuiCoop_connection == JKGUICOOP_CONN_GNS)
        {
            jkGuiCoop_portNum = jkGuiCoop_WstrToIntClamped(jkGuiCoop_wPortOrRelay, 1, 65535);
            jkGuiNetHost_portNum = jkGuiCoop_portNum;
        }
#ifdef PLATFORM_JKZONE
        else if (jkGuiCoop_wPortOrRelay[0])
        {
            stdComm_JKZone_SetCoopLobby(jkGuiCoop_wPortOrRelay);
        }
#endif
        jkGuiCoop_SaveSettings();

        char episodeGob[32] = {0};
        char mapJkl[128] = {0};
        if (jkGuiCoop_bHasLoadedSave)
        {
            stdString_SafeStrCopy(episodeGob, jkGuiCoop_saveEpisode, sizeof(episodeGob));
            stdString_SafeStrCopy(mapJkl, jkGuiCoop_saveJkl, sizeof(mapJkl));
        }
        else
        {
            int epSel = jkGuiCoop_aHostElements[COOPHOST_EPISODE_LIST].selectedTextEntry;
            int lvlSel = jkGuiCoop_aHostElements[COOPHOST_LEVEL_LIST].selectedTextEntry;
            if (!jkGuiCoop_aHostElements[COOPHOST_EPISODE_LIST].unistr || epSel < 0 ||
                !jkGuiCoop_aHostElements[COOPHOST_EPISODE_LIST].unistr[epSel].c_str ||
                !jkGuiCoop_aHostElements[COOPHOST_LEVEL_LIST].unistr || lvlSel < 0 ||
                !jkGuiCoop_aHostElements[COOPHOST_LEVEL_LIST].unistr[lvlSel].c_str)
            {
                jkGuiDialog_ErrorDialog(jkStrings_GetUniStringWithFallback("GUINET_HOSTERROR"),
                                        jkStrings_GetUniStringWithFallback("GUI_NO_LEVELS_IN_EPISODE"));
                continue;
            }
            stdString_SafeStrCopy(episodeGob, jkGuiCoop_aHostElements[COOPHOST_EPISODE_LIST].unistr[epSel].c_str, sizeof(episodeGob));
            stdString_SafeStrCopy(mapJkl, jkGuiCoop_aHostElements[COOPHOST_LEVEL_LIST].unistr[lvlSel].c_str + sizeof(int), sizeof(mapJkl));
        }

        // Open selected transport.
        stdComm_CloseConnection();
#ifdef PLATFORM_JKZONE
        stdComm_JKZone_SetCoopMode(jkGuiCoop_connection == JKGUICOOP_CONN_JKZONE);
#endif
        HRESULT hrConn = stdComm_OpenConnection((void*)(intptr_t)jkGuiCoop_connection);
        if (hrConn)
        {
            char16_t* pMsg = jkStrings_GetUniStringWithFallback(hrConn == 0x887700FA ? "GUINET_NOTAVAIL" : "GUINET_NOCONNECT");
            jkGuiDialog_ErrorDialog(jkStrings_GetUniStringWithFallback("GUINET_NETERROR"), pMsg);
            continue;
        }

        // Apply Co-op session config (difficulty + rules + protocol) BEFORE host session opens
        // so both GNSInfoPacket and JKZone host entry advertise exact "JKCP" metadata.
        jkCoopSessionConfig cfg;
        jkCoop_InitDefaultConfig(&cfg);
        cfg.difficulty = (uint8_t)jkGuiCoop_difficulty;
        cfg.rules = jkGuiCoop_rules;
        if (!wuRegistry_GetBool("coopNames", 1))
            cfg.rules |= JK_COOP_RULE_NO_NAMES;
        if (Main_bMotsCompat)
            cfg.metaFlags |= JK_COOP_METAFLAG_MOTS;
        if (jkGuiCoop_bHasLoadedSave)
            cfg.metaFlags |= JK_COOP_METAFLAG_FROMSAVE;
        jkCoop_ApplySessionConfig(&cfg);
        jkGuiCoop_ApplyCharacterToEngine();

        char16_t serverName[32];
        stdString_SafeWStrCopy(serverName, jkGuiCoop_wGameName, 32);
        for (char16_t* pColon = __wcschr(serverName, ':'); pColon; pColon = __wcschr(serverName, ':'))
            *pColon = '-';

        int sessionFlags = 0;
        if (_wcslen(jkGuiCoop_wPassword) > 0)
            sessionFlags |= SESSIONFLAG_PASSWORD;

        int multiModeFlags = MULTIMODEFLAG_COOP | MULTIMODEFLAG_4;
        int tickRateMs = (jkGuiCoop_connection == JKGUICOOP_CONN_JKZONE) ? JKGUICOOP_JKZONE_TICKRATE : JKGUICOOP_DEFAULT_TICKRATE;
        sithNet_scorelimit = 0;
        sithNet_multiplayer_timelimit = 0;
        sithMulti_SetCoopMode(1);

        HRESULT hrHost = sithMulti_CreatePlayer(
            serverName,
            jkGuiCoop_wPassword,
            episodeGob,
            mapJkl,
            jkGuiCoop_maxPlayers,
            sessionFlags,
            multiModeFlags,
            tickRateMs,
            0);
        if (hrHost)
        {
            char16_t* pMsg = jkStrings_GetUniStringWithFallback(hrHost == 0x88770118 ? "GUINET_USERCANCEL" : "GUINET_NOCONNECT");
            char16_t detail[128];
#ifdef PLATFORM_JKZONE
            if (hrHost == STDCOMM_JKZONE_NEEDS_CONTENT)
            {
                if (stdComm_JKZone_JoinErrorText(detail, 128))
                    pMsg = detail;
                else
                    pMsg = u"Start with your own copy of the original campaign and no gameplay mod.";
            }
            else
#endif
            if ((uint32_t)hrHost == 0x80004005u)
            {
                if (jkGuiCoop_connection == JKGUICOOP_CONN_JKZONE)
                    pMsg = u"Could not open a co-op room on JK Zone. Check the relay address or try Valve GNS.";
                else
                {
                    jk_snwprintf(detail, 128, u"Could not start Valve GNS on UDP port %d. Try another port or check the GNS installation.", jkGuiCoop_portNum);
                    pMsg = detail;
                }
            }
            jkGuiDialog_ErrorDialog(jkStrings_GetUniStringWithFallback("GUINET_HOSTERROR"), pMsg);
            sithMulti_ClearCoopFlags();
            jkCoop_ResetSession();
            stdComm_CloseConnection();
            continue;
        }

        int scheduled = jkGuiCoop_bHasLoadedSave
            ? jkMain_LoadCoopSave(episodeGob, mapJkl, jkGuiCoop_saveFile)
            : jkMain_loadFile2(episodeGob, mapJkl);
        if (scheduled)
        {
            launched = 1;
            break;
        }
        sithMulti_Shutdown();
    }

    jkGuiCoop_FreeLevelIds(&jkGuiCoop_dArrayLevels);
    jkGuiRend_DarrayFree(&jkGuiCoop_dArrayLevels);
    jkGuiRend_DarrayFree(&jkGuiCoop_dArrayEpisodes);
    return launched ? 1 : -1;
}

static int jkGuiCoop_ShowJoinScreen(void)
{
    jkGuiCoop_LoadSettings();
    jkGuiCoop_wJoinPassword[0] = 0;
    jkGuiCoop_numShownRooms = 0;
    memset(&jkGuiCoop_selectedGuid, 0, sizeof(jkGuiCoop_selectedGuid));

    jkGuiCoop_aJoinElements[COOPJOIN_CONN_GNS].wstr = u"Valve GNS (LAN / Internet)";
    jkGuiCoop_aJoinElements[COOPJOIN_CONN_JKZONE].wstr = u"JK Zone Online (WebRTC)";
#ifndef PLATFORM_JKZONE
    jkGuiCoop_aJoinElements[COOPJOIN_CONN_JKZONE].bIsVisible = 0;
#else
    jkGuiCoop_aJoinElements[COOPJOIN_CONN_JKZONE].bIsVisible = 1;
    jkGuiCoop_aJoinElements[COOPJOIN_LOBBY_BTN].wstr = u"Lobby and chat";
#endif

    if (!jkGuiCoop_OpenJoinTransport(jkGuiCoop_connection))
    {
        return -1;
    }

    jkGuiRend_DarrayNewStr(&jkGuiCoop_dArrayRooms, 16, 1);
    dplay_dword_55D618 = 0;
    jkGuiCoop_PopulateJoinRooms(0);

    int launched = 0;
    for (;;)
    {
#ifdef PLATFORM_JKZONE
        jkGuiCoop_aJoinElements[COOPJOIN_LOBBY_BTN].bIsVisible = !!stdComm_JKZone_bActive;
#endif
        jkGuiRend_MenuSetReturnKeyShortcutElement(&jkGuiCoop_menuJoin, &jkGuiCoop_aJoinElements[COOPJOIN_OK_BTN]);
        jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiCoop_menuJoin, &jkGuiCoop_aJoinElements[COOPJOIN_CANCEL_BTN]);
        int clicked = jkGuiRend_DisplayAndReturnClicked(&jkGuiCoop_menuJoin);

#ifdef PLATFORM_JKZONE
        if (clicked == JKZONEGUI_LOBBY_BUTTON)
        {
            jkGuiJKZone_ShowLobby();
            jkGuiCoop_msLastEnum = 0;
            jkGuiMultiplayer_dword_5564E8 = 0;
            continue;
        }
#endif
        if (clicked != 1)
            break;

        int row = jkGuiCoop_aJoinElements[COOPJOIN_GAMES_LIST].selectedTextEntry;
        if (row < 0 || row >= jkGuiCoop_numShownRooms)
            continue;
        int realIdx = jkGuiCoop_aRoomEntryMap[row];
        if (realIdx < 0 || realIdx >= dplay_dword_55D618)
            continue;

        jkMultiEntry* pE = &jkGuiMultiplayer_aEntries[realIdx];
        if (pE->field_E0 != 10)
        {
            jkGuiDialog_ErrorDialog(jkStrings_GetUniStringWithFallback("GUINET_JOINERROR"),
                                    jkStrings_GetUniStringWithFallback("GUINET_WRONGVERSION"));
            continue;
        }

        // Check "JKCP" protocol version before attempting join.
        jkCoopSessionConfig cfg;
        int hasMeta = jkGuiCoop_GetEntryMeta(realIdx, &cfg);
        if (!(pE->multiModeFlags & MULTIMODEFLAG_COOP) || (pE->sessionFlags & SESSIONFLAG_20)
            || !hasMeta || !jkCoop_CanJoin(&cfg, Main_bMotsCompat))
        {
            jkGuiDialog_ErrorDialog(jkStrings_GetUniStringWithFallback("GUINET_JOINERROR"),
                                    u"Closed room or incompatible Co-op settings. Check the game and version.");
            continue;
        }

        // Password check (unless JK Zone relay validates password server-side).
        int pwMismatch = __wcscmp(pE->wPassword, jkGuiCoop_wJoinPassword);
#ifdef PLATFORM_JKZONE
        if (stdComm_JKZone_bActive && stdComm_JKZone_LobbyChecksPassword(realIdx))
            pwMismatch = 0;
#endif
        if ((pE->sessionFlags & SESSIONFLAG_PASSWORD) && pwMismatch)
        {
            jkGuiDialog_ErrorDialog(jkStrings_GetUniStringWithFallback("GUINET_JOINERROR"),
                                    jkStrings_GetUniStringWithFallback("GUINET_WRONGPASSWORD"));
            continue;
        }

        // Save last host / relay URL before connecting.
        stdString_SafeWStrCopy(jkGuiMultiplayer_ipText, jkGuiCoop_wJoinAddr, 256);
#ifdef PLATFORM_JKZONE
        if (stdComm_JKZone_bActive)
            stdComm_JKZone_SetCoopLobby(jkGuiCoop_wJoinAddr);
        else
#endif
            wuRegistry_SetWString("lastConnectedHost", jkGuiCoop_wJoinAddr);

        jkGuiCoop_SaveSettings();

        HRESULT hr = stdComm_Open(realIdx, jkGuiCoop_wJoinPassword);
#ifdef PLATFORM_JKZONE
        if (hr && stdComm_JKZone_bActive)
        {
            static char16_t wErr[256];
            int bHandled = 1;
            if (hr == STDCOMM_JKZONE_RESTART)
            {
                jkGuiRend_DarrayFree(&jkGuiCoop_dArrayRooms);
                stdComm_CloseConnection();
                return -1;
            }
            else if (hr == STDCOMM_JKZONE_COOP_VERSION)
                jk_snwprintf(wErr, 256, u"Missing or incompatible Co-op settings. Check the game and version.");
            else if (hr == STDCOMM_JKZONE_NEWER)
                jk_snwprintf(wErr, 256, u"Host plays a newer JK Zone netcode than this build (%d).", STDCOMM_JKZONE_NETCODE);
            else if (hr == STDCOMM_JKZONE_OLDER)
                jk_snwprintf(wErr, 256, u"Host plays an older JK Zone netcode than this build (%d).", STDCOMM_JKZONE_NETCODE);
            else if (hr == STDCOMM_JKZONE_PASSWORD_WAIT)
                jk_snwprintf(wErr, 256, u"Too many wrong passwords for this game. Wait a minute and try again.");
            else if (hr == STDCOMM_JKZONE_NEEDS_CONTENT)
            {
                if (!stdComm_JKZone_JoinErrorText(wErr, 256))
                    jk_snwprintf(wErr, 256, u"Start with your own copy of the original campaign and no gameplay mod.");
            }
            else
                bHandled = 0;

            if (bHandled)
            {
                jkGuiDialog_ErrorDialog(jkStrings_GetUniStringWithFallback("GUINET_JOINERROR"), wErr);
                continue;
            }
        }
#endif
        if (hr)
        {
            char16_t* pMsg;
            if (hr == 0x8877014A)
                pMsg = jkStrings_GetUniStringWithFallback("GUINET_GAMEFULL");
            else if (hr == 0x88770154)
                pMsg = jkStrings_GetUniStringWithFallback("GUINET_WRONGPASSWORD");
            else
                pMsg = jkStrings_GetUniStringWithFallback("GUINET_NOGAMECONNECT");
            jkGuiDialog_ErrorDialog(jkStrings_GetUniStringWithFallback("GUINET_JOINERROR"), pMsg);
            continue;
        }

        // Both transports have validated and applied the current welcome.
        // Never replace it with a prior listing or the other transport's cache.
        jkGuiCoop_ApplyCharacterToEngine();
        sithMulti_multiModeFlags = pE->multiModeFlags;
        sithNet_MultiModeFlags = sithMulti_multiModeFlags;

        char epGob[32];
        char mapJkl[32];
        int tickRate = pE->tickRateMs;
        stdString_SafeStrCopy(epGob, pE->episodeGobName, sizeof(epGob));
        stdString_SafeStrCopy(mapJkl, pE->mapJklFname, sizeof(mapJkl));

        jkGuiRend_DarrayFree(&jkGuiCoop_dArrayRooms);
        sithMulti_InitTick(tickRate);
        if (jkMain_loadFile2(epGob, mapJkl))
            return 1;

        sithMulti_Shutdown();
        return -1;
    }

    jkGuiRend_DarrayFree(&jkGuiCoop_dArrayRooms);
    stdComm_EnumSessions2();
    stdComm_CloseConnection();
    return launched ? 1 : -1;
}

// ---------------------------------------------------------------------------
// Public Entry & Lifecycle

int jkGuiCoop_Show(void)
{
    if (!jkGuiCoop_bInitted)
        jkGuiCoop_Startup();

    stdBitmap_EnsureData(jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]);
    jkGui_SetModeMenu(jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]->palette);
    jkGuiCoop_UpdateCharacterSummary();

    for (;;)
    {
        jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiCoop_menuMain, &jkGuiCoop_aMainElements[COOPMAIN_CANCEL]);
        int clicked = jkGuiRend_DisplayAndReturnClicked(&jkGuiCoop_menuMain);
        switch (clicked)
        {
            case JKGUICOOP_BTN_HOST:
                if (jkGuiCoop_ShowHostScreen() == 1)
                    return 1;
                break;

            case JKGUICOOP_BTN_JOIN:
                if (jkGuiCoop_ShowJoinScreen() == 1)
                    return 1;
                break;

            case JKGUICOOP_BTN_CHAR:
                jkGuiCoop_ShowCharacterSelect();
                stdBitmap_EnsureData(jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]);
                jkGui_SetModeMenu(jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]->palette);
                break;

            case -1:
            default:
                return -1;
        }
    }
}

void jkGuiCoop_Startup(void)
{
    stdPlatform_Printf("OpenJKDF2: %s\n", __func__);

    jkGui_InitMenu(&jkGuiCoop_menuMain,  jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]);
    jkGui_InitMenu(&jkGuiCoop_menuHost,  jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]);
    jkGui_InitMenu(&jkGuiCoop_menuJoin,  jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]);
    jkGui_InitMenu(&jkGuiCoop_menuChar,  jkGui_stdBitmaps[JKGUI_BM_BK_SETUP]);
    jkGui_InitMenu(&jkGuiCoop_menuSave,  jkGui_stdBitmaps[JKGUI_BM_BK_SETUP]);
    jkGui_InitMenu(&jkGuiCoop_menuReady, jkGui_stdBitmaps[JKGUI_BM_BK_TALLY]);
    jkGui_InitMenu(&jkGuiCoop_menuVote,  jkGui_stdBitmaps[JKGUI_BM_BK_DECISION]);

    // Bind dynamic wide-string buffers after InitMenu so restart re-init never
    // mistakes dynamic text for UNI string table keys.
    jkGuiCoop_aMainElements[COOPMAIN_CHAR_SUMMARY].wstr = jkGuiCoop_wCharSummary;
    jkGuiCoop_aHostElements[COOPHOST_SAVE_STATUS].wstr = jkGuiCoop_wSaveStatus;
    jkGuiCoop_aJoinElements[COOPJOIN_ADDR_BOX].wstr = jkGuiCoop_wJoinAddr;
    jkGuiCoop_aJoinElements[COOPJOIN_PW_BOX].wstr = jkGuiCoop_wJoinPassword;
    jkGuiCoop_aJoinElements[COOPJOIN_DETAIL1].wstr = jkGuiCoop_wDetail1;
    jkGuiCoop_aJoinElements[COOPJOIN_DETAIL2].wstr = jkGuiCoop_wDetail2;
    jkGuiCoop_aJoinElements[COOPJOIN_DETAIL3].wstr = jkGuiCoop_wDetail3;
    jkGuiCoop_aJoinElements[COOPJOIN_DETAIL4].wstr = jkGuiCoop_wDetail4;
    jkGuiCoop_aCharElements[COOPCHAR_DETAIL].wstr = jkGuiCoop_wCharDetail;
    jkGuiCoop_aCharElements[COOPCHAR_SABER_NAME].wstr = jkGuiCoop_wCharSaberName;
    jkGuiCoop_aSaveElements[COOPSAVE_DETAIL].wstr = jkGuiCoop_wSaveDetail;
    jkGuiCoop_aReadyElements[COOPREADY_COUNT].wstr = jkGuiCoop_wReadyCount;
    jkGuiCoop_aReadyElements[COOPREADY_NOTE].wstr = jkGuiCoop_wReadyNote;
    // Retail JK does not define the single-player decision menu's keys
    // in every release. Never render an unresolved narrow key as UTF-16.
    const char16_t* light = jkStrings_GetUniString("GUI_LIGHTSIDE");
    const char16_t* dark = jkStrings_GetUniString("GUI_DARKSIDE");
    jkGuiCoop_aVoteElements[COOPVOTE_LIGHT_BTN].wstr = light ? light : u"Light Side";
    jkGuiCoop_aVoteElements[COOPVOTE_DARK_BTN].wstr = dark ? dark : u"Dark Side";
    jkGuiCoop_aVoteElements[COOPVOTE_RULE].wstr = jkGuiCoop_wVoteRule;
    jkGuiCoop_aVoteElements[COOPVOTE_DARK_VOTES].wstr = jkGuiCoop_wVotesDark;
    jkGuiCoop_aVoteElements[COOPVOTE_LIGHT_VOTES].wstr = jkGuiCoop_wVotesLight;
    jkGuiCoop_aVoteElements[COOPVOTE_TIME].wstr = jkGuiCoop_wVoteTime;
    jkGuiCoop_aVoteElements[COOPVOTE_STATUS].wstr = jkGuiCoop_wVoteStatus;
    jkGuiCoop_aVoteElements[COOPVOTE_CLOSE].wstr = jkGuiCoop_wVoteClose;
    jkGuiCoop_LoadSettings();
    jkCoop_SetIntermissionUiHooks(jkGuiCoop_ShowIntermissionReady, jkGuiCoop_ShowStoryVote);
    jkGuiCoop_bInitted = 1;
}

void jkGuiCoop_Shutdown(void)
{
    stdPlatform_Printf("OpenJKDF2: %s\n", __func__);

    jkCoop_SetIntermissionUiHooks(NULL, NULL);
    if (jkGuiCoop_bInitted)
    {
        jkGuiCoop_SaveSettings();
        jkGuiCoop_bInitted = 0;
    }

    if (jkGuiCoop_aModels)
    {
        JK_FREE(jkGuiCoop_aModels);
        jkGuiCoop_aModels = NULL;
    }
    jkGuiCoop_numModels = 0;
    if (jkGuiCoop_aSabers)
    {
        JK_FREE(jkGuiCoop_aSabers);
        jkGuiCoop_aSabers = NULL;
    }
    jkGuiCoop_numSabers = 0;

    jkGuiCoop_bHasLoadedSave = 0;
    jkGuiCoop_saveFile[0] = 0;
    jkGuiCoop_numShownRooms = 0;
    jkGuiCoop_numSaves = 0;
    jkGuiCoop_bLocalReady = 0;
}
