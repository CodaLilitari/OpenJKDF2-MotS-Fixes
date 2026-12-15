#include "jkGUIMultiplayer.h"
#ifdef PLATFORM_JKZONE
#include "Platform/Networking/JKZone/stdComm_JKZone.h" // Added: JK Zone, the second connection
#include "Platform/Networking/JKZone/jkzone_gui.h"
#include "Platform/Networking/JKZone/jkzone_netcode.h"
#endif
#include "AI/jkBot.h"
#include "AI/jkBotMots.h"
#include "AI/red_custom.h"
#include "AI/jkBotPersona.h"
#include "AI/jkBotLoadout.h"
#include "Gameplay/sithPlayer.h"
#include "World/jkPlayer.h"
#include "Dss/jkDSS.h"
#include "Main/Main.h"
#include "Main/jkRes.h"
#include "General/stdConffile.h"
#include "World/sithWorld.h"
#include <stdlib.h>
#include <string.h>
#ifdef SDL2_RENDER
#include <SDL3/SDL.h>
#endif

#include "General/stdBitmap.h"
#include "General/stdFont.h"
#include "Engine/rdMaterial.h" // TODO move tVBuffer
#include "Dss/sithMulti.h"
#include "stdPlatform.h"
#include "jk.h"
#include "Gui/jkGUIRend.h"
#include "Gui/jkGUI.h"
#include "Gui/jkGUIBuildMulti.h"
#include "Gui/jkGUINetHost.h"
#include "Gui/jkGUIDialog.h"
#include "Main/jkStrings.h"
#include "Main/jkMain.h"
#include "Win95/stdComm.h"
#include "Platform/wuRegistry.h"
#include "General/stdString.h"
#include "Devices/sithComm.h"

static int jkGuiMultiplayer_bInitted = 0;
static int32_t jkGuiMultiplayer_aElements2_aIdk[2] = {0xd, 0xe};
static int32_t jkGuiMultiplayer_aElements3_aIdk[2] = {0xd, 0xe};

static jkGuiElement jkGuiMultiplayer_aElements[6] = {
    {ELEMENT_TEXT,  0,  6, "GUI_MULTIPLAYER",  3, {0x4, 20, 0x258, 0x28},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXTBUTTON, 0x64,  2, "GUI_JOINGAME",  3, {0x50, 0x50, 0xC8, 0x28},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXTBUTTON, 0x65,  2, "GUI_STARTGAME",  3, {0x168, 0x50, 0xC8, 0x28},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXTBUTTON, 0x66,  2, "GUI_MULTIPLAYER_CHARACTERS",  3, {170, 0x78, 300, 0x28},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXTBUTTON, -1,  2, "GUI_CANCEL",  3, {20, 0x1AE, 0xC8, 0x28},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_END,  0,  0,  0,  0, {0},  0,  0,  0,  0,  0,  0, {0},  0},
};

static jkGuiElement jkGuiMultiplayer_aElements2[7] = {
    {ELEMENT_TEXT,  0,  0,  0,  3, {0, 0x19A, 0x280, 20},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXT,  0,  6, "GUI_MULTIPLAYER",  3, {20, 20, 0x258, 0x28},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXT,  0,  2, "GUI_CHOOSEAPROVIDER",  2, {170, 0x82, 0x1D6, 0x28},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_LISTBOX,  1,  0,  0,  0, {100, 0xB4, 0x1B8, 0x6E},  1,  0, "GUI_PROVIDER_HINT",  0,  0, jkGuiMultiplayer_aElements2_aIdk, {0},  0},
    {ELEMENT_TEXTBUTTON,  1,  2, "GUI_OK",  3, {0x1A4, 0x1AE, 0xC8, 0x28},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXTBUTTON, -1,  2, "GUI_CANCEL",  3, {20, 0x1AE, 0xC8, 0x28},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_END,  0,  0,  0,  0, {0},  0,  0,  0,  0,  0,  0, {0},  0},
};

#ifdef PLATFORM_JKZONE
#define JKGUIMULTIPLAYER_JKZONE_LOBBY_IDX (12) // Added: "Lobby and chat", while JK Zone is the connection
static jkGuiElement jkGuiMultiplayer_aElements3[14] = {
#else
static jkGuiElement jkGuiMultiplayer_aElements3[13] = {
#endif
    {ELEMENT_TEXT,  0,  0,  0,  3, { 0, 0x19A, 0x280, 20},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXT,  0,  6, "GUI_MULTIPLAYER",  3, {20, 20, 0x258, 0x28},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXT,  0,  0, "GUI_CHOOSEAGAME",  2, {170, 0x82, 0x1C2, 20},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_LISTBOX,  1,  0,  0,  0, {170, 0xA0, 320, 0x6E},  1,  0, "GUI_GAMESTOJOIN_HINT",  0, jkGuiMultiplayer_sub_413E00, jkGuiMultiplayer_aElements3_aIdk, {0},  0},
#ifdef QOL_IMPROVEMENTS
    {ELEMENT_TEXT,  0,  0, "GUINET_PASSWORD",  2, {170, 300+5, 100, 20},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXTBOX,  0,  0, jkGuiMultiplayer_stru_556168.field_300, 0x20, {280, 295+10, 210, 20},  1,  0,  0,  0,  0,  0, {0},  0},
#else
    {ELEMENT_TEXT,  0,  0, "GUINET_PASSWORD",  2, {170, 300, 100, 20},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXTBOX,  0,  0, jkGuiMultiplayer_stru_556168.field_300, 0x20, {280, 295, 210, 20},  1,  0,  0,  0,  0,  0, {0},  0},
#endif
    {ELEMENT_TEXT,  0,  1, jkGuiMultiplayer_stru_556168.field_0,  3, {0x32, 0x14A, 0x21C, 20},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXT,  0,  0, jkGuiMultiplayer_stru_556168.field_100,  3, {0x32, 0x163, 0x21C, 20},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXT,  0,  0, jkGuiMultiplayer_stru_556168.field_200,  3, {0x32, 0x17C, 0x21C, 20},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXTBUTTON,  1,  2, "GUI_OK",  3, {0x1A4, 0x1AE, 0xC8, 0x28},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXTBUTTON, -1,  2, "GUI_CANCEL",  3, {20, 0x1AE, 0xC8, 0x28},  1,  0,  0,  0,  0,  0, {0},  0},
#ifdef QOL_IMPROVEMENTS
    { ELEMENT_TEXTBOX, 0, 0, NULL, 255, { 170, 280, 320, 20 }, 1, 0, NULL, NULL, NULL, NULL, { 0, 0, 0, 0, 0, { 0, 0, 0, 0 } }, 0 },
#endif
#ifdef PLATFORM_JKZONE
    {ELEMENT_TEXTBUTTON, JKZONEGUI_LOBBY_BUTTON,  2, NULL,  3, {0xDC, 0x1AE, 0xC8, 0x28},  0,  0,  0,  0,  0,  0, {0},  0},
#endif
    {ELEMENT_END,  0,  0,  0,  0, {0},  0,  0,  0,  0,  0,  0, {0},  0},
};

static jkGuiElement jkGuiMultiplayer_aElements4[4] = {
    {ELEMENT_TEXT,  0,  6, "GUI_MULTIPLAYER",  3, {20, 20, 0x258, 0x28},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXT,  0,  2, "GUI_SYNCHRONIZING",  3, { 0, 0xD2, 0x280, 0x28},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXTBUTTON, -1,  2, "GUI_CANCEL",  3, {20, 0x1AE, 0xC8, 0x28},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_END,  0,  0,  0,  0, {0},  0,  0,  0,  0,  0,  0, {0},  0},
};

static jkGuiMenu jkGuiMultiplayer_menu = {jkGuiMultiplayer_aElements, -1, 0xFFFF, 0xFFFF, 0xF, 0, 0, jkGui_stdBitmaps, jkGui_stdFonts, 0, 0, "thermloop01.wav", "thrmlpu2.wav", 0, 0, 0, 0, 0, 0};
static jkGuiMenu jkGuiMultiplayer_menu2 = {jkGuiMultiplayer_aElements2, 0, 0xFFFF, 0xFFFF, 0xF, 0, 0, jkGui_stdBitmaps, jkGui_stdFonts, 0, 0, "thermloop01.wav", "thrmlpu2.wav", 0, 0, 0, 0, 0, 0};
static jkGuiMenu jkGuiMultiplayer_menu3 = {jkGuiMultiplayer_aElements3, 0, 0xFFFF, 0xFFFF, 0xF, 0, 0, jkGui_stdBitmaps, jkGui_stdFonts, 0, jkGuiMultiplayer_sub_4140B0, "thermloop01.wav", "thrmlpu2.wav", 0, 0, 0, 0, 0, 0};
static jkGuiMenu jkGuiMultiplayer_menu4 = {jkGuiMultiplayer_aElements4, -1, 0xFFFF, 0xFFFF, 0xF, 0, 0, jkGui_stdBitmaps, jkGui_stdFonts, 0, jkGuiMultiplayer_idk, "thermloop01.wav", "thrmlpu2.wav", 0, 0, 0, 0, 0, 0};

char16_t jkGuiMultiplayer_ipText[256];

void jkGuiMultiplayer_Startup()
{
    stdPlatform_Printf("OpenJKDF2: %s\n", __func__); // Added
    
    jkGui_InitMenu(&jkGuiMultiplayer_menu, jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]);
    jkGui_InitMenu(&jkGuiMultiplayer_menu2, jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]);
    jkGui_InitMenu(&jkGuiMultiplayer_menu3, jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]);
    jkGui_InitMenu(&jkGuiMultiplayer_menu4, jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]);
#ifdef PLATFORM_JKZONE
    jkGuiMultiplayer_aElements3[JKGUIMULTIPLAYER_JKZONE_LOBBY_IDX].wstr = u"Lobby and chat"; // Added
#endif
    jkGuiMultiplayer_bInitted = 1;

#ifdef QOL_IMPROVEMENTS
    wuRegistry_GetWString("lastConnectedHost", jkGuiMultiplayer_ipText, 0x100, u"127.0.0.1");
    jkGuiMultiplayer_aElements3[11].wstr = jkGuiMultiplayer_ipText;
    jkGuiMultiplayer_aElements3[11].selectedTextEntry = 255;
#endif
}

void jkGuiMultiplayer_Shutdown()
{
    stdPlatform_Printf("OpenJKDF2: %s\n", __func__); // Added

    jkGuiMultiplayer_bInitted = 0;
}

// MOTS altered?
#ifdef PLATFORM_JKZONE
// Added: the join screen, with JK Zone's "Lobby and chat" button while JK
// Zone is the connection: the lobby screen (jkzone_gui.c), then back here.
static int jkGuiMultiplayer_DisplayJoinScreen(void)
{
    int clicked;
    for (;;)
    {
        jkGuiMultiplayer_aElements3[JKGUIMULTIPLAYER_JKZONE_LOBBY_IDX].bIsVisible = stdComm_JKZone_bActive;
        clicked = jkGuiRend_DisplayAndReturnClicked(&jkGuiMultiplayer_menu3);
        if ( clicked != JKZONEGUI_LOBBY_BUTTON )
            return clicked;
        jkGuiJKZone_ShowLobby();
        jkGuiRend_MenuSetReturnKeyShortcutElement(&jkGuiMultiplayer_menu3, &jkGuiMultiplayer_aElements3[9]);
        jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiMultiplayer_menu3, &jkGuiMultiplayer_aElements3[10]);
        // Ask for the games again at once.
        jkGuiMultiplayer_dword_5564E8 = 0;
    }
}
#define JKGUIMULTIPLAYER_DISPLAY_JOIN() jkGuiMultiplayer_DisplayJoinScreen()
#else
#define JKGUIMULTIPLAYER_DISPLAY_JOIN() jkGuiRend_DisplayAndReturnClicked(&jkGuiMultiplayer_menu3)
#endif

int jkGuiMultiplayer_Show()
{
    int result; // eax
    uint32_t v1; // esi
    sith_dplay_connection *v2; // edi
    int v3; // esi
    HRESULT v4; // eax
    char16_t *v5; // eax
    char16_t *v6; // eax
    int v7; // esi
    BOOL v8; // ecx
    HRESULT v10; // eax
    char16_t *v11; // eax
    int v12; // esi
    int v13; // eax
    uint32_t v14; // esi
    sith_dplay_connection *v15; // edi
    int v16; // esi
    HRESULT v17; // eax
    char16_t *v18; // eax
    char16_t *v19; // eax
    char16_t *v20; // eax
    int v21; // eax
    char16_t *v22; // eax
    char16_t *v23; // eax
    char16_t *v24; // [esp-4h] [ebp-268h]
    char16_t *v25; // [esp-4h] [ebp-268h]
    char16_t *v27; // [esp-4h] [ebp-268h]
    char16_t *v28; // [esp-4h] [ebp-268h]
    char16_t *v29; // [esp-4h] [ebp-268h]
    char16_t *v30; // [esp-4h] [ebp-268h]
    char16_t *v31; // [esp-4h] [ebp-268h]
    Darray array; // [esp+10h] [ebp-254h] BYREF
    Darray a1; // [esp+28h] [ebp-23Ch] BYREF
    jkMultiEntry3 v34; // [esp+40h] [ebp-224h] BYREF
    jkMultiEntry4 v35; // [esp+180h] [ebp-E4h] BYREF

LABEL_1:
    while ( 2 )
    {
        while ( 2 )
        {
            jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiMultiplayer_menu, &jkGuiMultiplayer_aElements[4]);
            result = jkGuiRend_DisplayAndReturnClicked(&jkGuiMultiplayer_menu);
            switch ( result )
            {
                case -1:
                    return result;
                case 100:
                    jkGuiRend_DarrayNewStr(&a1, 4, 1);
                    jkGuiRend_DarrayFreeEntry(&a1);
                    v1 = 0;
                    if ( jkGuiMultiplayer_numConnections )
                    {
                        v2 = jkGuiMultiplayer_aConnections;
                        do
                        {
                            jkGuiRend_DarrayReallocStr(&a1, v2->name, 0);
                            ++v1;
                            ++v2;
                        }
                        while ( v1 < jkGuiMultiplayer_numConnections );
                    }
                    jkGuiRend_AddStringEntry(&a1, 0, 0);
                    jkGuiRend_SetClickableString(&jkGuiMultiplayer_aElements2[3], &a1);
                    jkGuiMultiplayer_aElements2[3].selectedTextEntry = 0;
                    jkGuiRend_MenuSetReturnKeyShortcutElement(&jkGuiMultiplayer_menu2, &jkGuiMultiplayer_aElements2[4]);
                    jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiMultiplayer_menu2, &jkGuiMultiplayer_aElements2[5]);
                    v3 = jkGuiRend_DisplayAndReturnClicked(&jkGuiMultiplayer_menu2);
                    if ( v3 > 0 )
                    {
                        // TODO if this is a ptr, fix it
                        v4 = stdComm_OpenConnection((void*)(intptr_t)jkGuiMultiplayer_aElements2[3].selectedTextEntry);
                        if ( v4 == 0x887700FA )
                        {
                            v24 = jkStrings_GetUniStringWithFallback("GUINET_NOTAVAIL");
                            v5 = jkStrings_GetUniStringWithFallback("GUINET_NETERROR");
                            jkGuiDialog_ErrorDialog(v5, v24);
                            v3 = -1;
                        }
                        else if ( v4 )
                        {
                            v25 = jkStrings_GetUniStringWithFallback("GUINET_NOCONNECT");
                            v6 = jkStrings_GetUniStringWithFallback("GUINET_NETERROR");
                            jkGuiDialog_ErrorDialog(v6, v25);
                            v3 = -1;
                        }
                        else
                        {
                            v3 = 1;
                        }
                    }
                    jkGuiRend_DarrayFree(&a1);
                    if ( v3 != 1 )
                        continue;
                    _memset(&v35, 0, sizeof(v35));
                    _memset(&jkGuiMultiplayer_stru_556168, 0, sizeof(jkGuiMultiplayer_stru_556168));
                    memset(&jkGui_guid_556040, 0, sizeof(GUID));
                    jkGuiRend_DarrayNewStr(&jkGuiMultiplayer_stru_5564A8, 8, 1);
                    jkGuiRend_DarrayReallocStr(&jkGuiMultiplayer_stru_5564A8, 0, 0);
                    jkGuiRend_SetClickableString(&jkGuiMultiplayer_aElements3[3], &jkGuiMultiplayer_stru_5564A8);
                    jkGuiRend_SetVisibleAndDraw(&jkGuiMultiplayer_aElements3[9], &jkGuiMultiplayer_menu3, 0);
                    jkGuiRend_SetVisibleAndDraw(&jkGuiMultiplayer_aElements3[5], &jkGuiMultiplayer_menu3, 0);
                    jkGuiRend_SetVisibleAndDraw(&jkGuiMultiplayer_aElements3[4], &jkGuiMultiplayer_menu3, 0);
                    jkGuiRend_MenuSetReturnKeyShortcutElement(&jkGuiMultiplayer_menu3, &jkGuiMultiplayer_aElements3[9]);
                    jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiMultiplayer_menu3, &jkGuiMultiplayer_aElements3[10]);
                    if ( JKGUIMULTIPLAYER_DISPLAY_JOIN() != 1 )
                        goto LABEL_29;
                    break;
                case 101:
                    _memset(&v34, 0, sizeof(v34));
                    jkGuiRend_DarrayNewStr(&array, 4, 1);
                    jkGuiRend_DarrayFreeEntry(&array);
                    v14 = 0;
                    if ( jkGuiMultiplayer_numConnections )
                    {
                        v15 = jkGuiMultiplayer_aConnections;
                        do
                        {
                            jkGuiRend_DarrayReallocStr(&array, v15->name, 0);
                            ++v14;
                            ++v15;
                        }
                        while ( v14 < jkGuiMultiplayer_numConnections );
                    }
                    jkGuiRend_AddStringEntry(&array, 0, 0);
                    jkGuiRend_SetClickableString(&jkGuiMultiplayer_aElements2[3], &array);
                    jkGuiMultiplayer_aElements2[3].selectedTextEntry = 0;
                    jkGuiRend_MenuSetReturnKeyShortcutElement(&jkGuiMultiplayer_menu2, &jkGuiMultiplayer_aElements2[4]);
                    jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiMultiplayer_menu2, &jkGuiMultiplayer_aElements2[5]);
                    v16 = jkGuiRend_DisplayAndReturnClicked(&jkGuiMultiplayer_menu2);
                    if ( v16 > 0 )
                    {
                        // TODO if this is a ptr, fix it
                        v17 = stdComm_OpenConnection((void*)(intptr_t)jkGuiMultiplayer_aElements2[3].selectedTextEntry);
                        if ( v17 == 0x887700FA )
                        {
                            v28 = jkStrings_GetUniStringWithFallback("GUINET_NOTAVAIL");
                            v18 = jkStrings_GetUniStringWithFallback("GUINET_NETERROR");
                            jkGuiDialog_ErrorDialog(v18, v28);
                            v16 = -1;
                        }
                        else if ( v17 )
                        {
                            v29 = jkStrings_GetUniStringWithFallback("GUINET_NOCONNECT");
                            v19 = jkStrings_GetUniStringWithFallback("GUINET_NETERROR");
                            jkGuiDialog_ErrorDialog(v19, v29);
                            v16 = -1;
                        }
                        else
                        {
                            v16 = 1;
                        }
                    }
                    jkGuiRend_DarrayFree(&array);
                    if ( v16 != 1 )
                        continue;
                    v20 = jkStrings_GetUniStringWithFallback("GUI_DEFAULT_GAME_NAME");
                    jk_snwprintf(v34.serverName, 0x20u, v20, jkPlayer_playerShortName);
                    if ( jkGuiNetHost_Show(&v34) != 1 )
                        goto LABEL_51;
                    do
                    {
                        sithNet_scorelimit = v34.scoreLimit;
                        sithNet_multiplayer_timelimit = v34.timeLimit;
                        if ( jkGuiBuildMulti_ShowLoad(&jkGuiMultiplayer_mpcInfo, v34.episodeGobName, v34.mapJklFname, 0, v34.maxRank, v34.multiModeFlags & MULTIMODEFLAG_1000) == 1 ) // MOTS altered: last arg
                        {
                            v21 = sithMulti_CreatePlayer(
                                      v34.serverName,
                                      v34.wPassword,
                                      v34.episodeGobName,
                                      v34.mapJklFname,
                                      v34.maxPlayers,
                                      v34.sessionFlags,
                                      v34.multiModeFlags,
                                      v34.tickRateMs,
                                      v34.maxRank);
                            if ( v21 == 0x88770118 )
                            {
                                v31 = jkStrings_GetUniStringWithFallback("GUINET_USERCANCEL");
                                v23 = jkStrings_GetUniStringWithFallback("GUINET_HOSTERROR");
                                jkGuiDialog_ErrorDialog(v23, v31);
                            }
                            else if ( v21 )
                            {
                                v30 = jkStrings_GetUniStringWithFallback("GUINET_NOCONNECT");
                                v22 = jkStrings_GetUniStringWithFallback("GUINET_HOSTERROR");
                                jkGuiDialog_ErrorDialog(v22, v30);
                            }
                            else if ( jkMain_loadFile2(v34.episodeGobName, v34.mapJklFname) )
                            {
                                return 1;
                            }
                        }
                    }
                    while ( jkGuiNetHost_Show(&v34) == 1 );
LABEL_51:
                    stdComm_CloseConnection();
                    continue;
                case 102:
                    jkGuiBuildMulti_Show();
                    continue;
                default:
                    continue;
            }
            break;
        }
        while ( 1 )
        {
            stdString_SafeWStrCopy(v35.sessionName, jkGuiMultiplayer_aElements3[5].wstr, 0x20);
            v7 = jkGuiMultiplayer_aElements3[3].selectedTextEntry;
            if ( jkGuiMultiplayer_aElements3[3].selectedTextEntry < 0 )
                v8 = 0;
            else
                v8 = jkGuiMultiplayer_aElements3[3].selectedTextEntry <= dplay_dword_55D618 - 1;
            if ( !v8 )
                goto LABEL_51;
            if ( jkGuiMultiplayer_aEntries[jkGuiMultiplayer_aElements3[3].selectedTextEntry].field_E0 == 10 )
                break;
            jkGuiDialog_ErrorDialog(jkStrings_GetUniStringWithFallback("GUINET_JOINERROR"), jkStrings_GetUniStringWithFallback("GUINET_WRONGVERSION"));
LABEL_28:
            jkGuiRend_MenuSetReturnKeyShortcutElement(&jkGuiMultiplayer_menu3, &jkGuiMultiplayer_aElements3[9]);
            jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiMultiplayer_menu3, &jkGuiMultiplayer_aElements3[10]);
            if ( JKGUIMULTIPLAYER_DISPLAY_JOIN() != 1 )
            {
LABEL_29:
                stdComm_EnumSessions2();
                stdComm_CloseConnection();
                goto LABEL_1;
            }
        }
        if ( jkGuiBuildMulti_ShowLoad(
                 &jkGuiMultiplayer_mpcInfo,
                 jkGuiMultiplayer_aEntries[jkGuiMultiplayer_aElements3[3].selectedTextEntry].episodeGobName,
                 jkGuiMultiplayer_aEntries[jkGuiMultiplayer_aElements3[3].selectedTextEntry].mapJklFname,
                 0,
                 jkGuiMultiplayer_aEntries[jkGuiMultiplayer_aElements3[3].selectedTextEntry].maxRank,
                 jkGuiMultiplayer_aEntries[jkGuiMultiplayer_aElements3[3].selectedTextEntry].multiModeFlags & MULTIMODEFLAG_1000) != 1 )
            goto LABEL_28;
#ifdef QOL_IMPROVEMENTS
        // HACK: Actually do passwords correctly
        int check = __wcscmp((const char16_t*)jkGuiMultiplayer_aEntries[jkGuiMultiplayer_aElements3[3].selectedTextEntry].wPassword, (const char16_t*)jkGuiMultiplayer_stru_556168.field_300);
#ifdef PLATFORM_JKZONE
        // Added: a JK Zone lobby that checks passwords lists none to check the
        // one typed against; it gets the one typed (stdComm_JKZone_Open).
        if ( stdComm_JKZone_bActive && stdComm_JKZone_LobbyChecksPassword(jkGuiMultiplayer_aElements3[3].selectedTextEntry) )
            check = 0;
#endif
        if (check) {
            v27 = jkStrings_GetUniStringWithFallback("GUINET_WRONGPASSWORD");
            v11 = jkStrings_GetUniStringWithFallback("GUINET_JOINERROR");
            jkGuiDialog_ErrorDialog(v11, v27);
            goto LABEL_28;
        }

#ifdef PLATFORM_JKZONE
        // Added: with JK Zone, the address box holds the lobby's address
        if ( stdComm_JKZone_bActive )
            stdComm_JKZone_SetLobby(jkGuiMultiplayer_ipText);
        else
#endif
        wuRegistry_SetWString("lastConnectedHost", jkGuiMultiplayer_ipText);
#endif
        v10 = stdComm_Open(v7, v35.sessionName);
#ifdef PLATFORM_JKZONE
        // Added: JK Zone's own reasons a join didn't go through
        if ( v10 && stdComm_JKZone_bActive )
        {
            static char16_t wJKZoneErr[256];
            int bJKZoneErr = 1;
            if ( v10 == STDCOMM_JKZONE_RESTART )
            {
                // The engine restarts into the host's mod; the player joins
                // again from there.
                jkGuiRend_DarrayFree(&jkGuiMultiplayer_stru_5564A8);
                stdComm_CloseConnection();
                return -1;
            }
            else if ( v10 == STDCOMM_JKZONE_NEWER )
                jk_snwprintf(wJKZoneErr, 256, u"This game's host plays a newer JK Zone netcode than this build (%d). Update OpenJKDF2-MotS-Fixes to join it.", STDCOMM_JKZONE_NETCODE);
            else if ( v10 == STDCOMM_JKZONE_OLDER )
                jk_snwprintf(wJKZoneErr, 256, u"This game's host plays an older JK Zone netcode than this build (%d), so it can't be joined from here.", STDCOMM_JKZONE_NETCODE);
            else if ( v10 == STDCOMM_JKZONE_PASSWORD_WAIT )
                jk_snwprintf(wJKZoneErr, 256, u"Too many wrong passwords for this game. Wait a minute and try again.");
            else if ( v10 == STDCOMM_JKZONE_NEEDS_CONTENT )
            {
                if ( !stdComm_JKZone_JoinErrorText(wJKZoneErr, 256) )
                    jk_snwprintf(wJKZoneErr, 256, u"This game needs a level or mod that this game couldn't get.");
            }
            else
                bJKZoneErr = 0;
            if ( bJKZoneErr )
            {
                jkGuiDialog_ErrorDialog(jkStrings_GetUniStringWithFallback("GUINET_JOINERROR"), wJKZoneErr);
                goto LABEL_28;
            }
        }
#endif
        if ( v10 )
        {
            if ( v10 == 0x8877014A )
            {
                v27 = jkStrings_GetUniStringWithFallback("GUINET_GAMEFULL");
                v11 = jkStrings_GetUniStringWithFallback("GUINET_JOINERROR");
            }
            else if ( v10 == 0x88770154 )
            {
                v27 = jkStrings_GetUniStringWithFallback("GUINET_WRONGPASSWORD");
                v11 = jkStrings_GetUniStringWithFallback("GUINET_JOINERROR");
            }
            else
            {
                v27 = jkStrings_GetUniStringWithFallback("GUINET_NOGAMECONNECT");
                v11 = jkStrings_GetUniStringWithFallback("GUINET_JOINERROR");
            }
            jkGuiDialog_ErrorDialog(v11, v27);
            goto LABEL_28;
        }
        v12 = v7;
#ifdef QOL_IMPROVEMENTS
        sithMulti_multiModeFlags = jkGuiMultiplayer_aEntries[v12].multiModeFlags; // TODO: why?
#endif
        stdString_SafeStrCopy(v35.mapJklFname, (const char *)jkGuiMultiplayer_aEntries[v12].mapJklFname, 0x20);
        stdString_SafeStrCopy(v35.episodeGobName, (const char *)jkGuiMultiplayer_aEntries[v12].episodeGobName, 0x20);
        v13 = jkGuiMultiplayer_aEntries[v12].tickRateMs;
        v35.tickRateMs = v13;
        jkGuiRend_DarrayFree(&jkGuiMultiplayer_stru_5564A8);
        sithMulti_InitTick(v35.tickRateMs);
        if ( !jkMain_loadFile2(v35.episodeGobName, v35.mapJklFname) )
            continue;
        return 1;
    }
}

/* Count throwable SITH_THING_DEBRIS (type=debris, move=physics, mass>0) and
 * total world pickups (SITH_THING_ITEM) generically from either an already-loaded
 * SithWorld or the episode's .jkl file before saving the bot's legal multiplayer
 * character. Zero map-name checks. */
static int jkGuiMultiplayer_MapDebrisCount(const char *episodeGobName, const char *mapJklFname, int *itemCountOut)
{
    if (itemCountOut) *itemCountOut = 0;
    if (sithWorld_g_pCurrentWorld && sithWorld_g_pCurrentWorld->aThings &&
        sithWorld_g_pCurrentWorld->numThingsLoaded > 0 && mapJklFname &&
        !__strcmpi(sithWorld_g_pCurrentWorld->map_jkl_fname, mapJklFname)) {
        int count = 0, items = 0;
        int last = sithWorld_g_pCurrentWorld->numThings;
        if (last >= sithWorld_g_pCurrentWorld->numThingsLoaded)
            last = sithWorld_g_pCurrentWorld->numThingsLoaded - 1;
        for (int i = 0; i <= last; ++i) {
            const SithThing *t = &sithWorld_g_pCurrentWorld->aThings[i];
            if (t->flags & (SITH_TF_DISABLED | SITH_TF_DESTROYED | SITH_TF_DEAD)) continue;
            if (t->type == SITH_THING_DEBRIS &&
                t->moveType == SITH_MT_PHYSICS && t->physicsParams.mass > 0.0f) {
                ++count;
            } else if (t->type == SITH_THING_ITEM) {
                ++items;
            }
        }
        if (itemCountOut) *itemCountOut = items;
        return count;
    }
    if (!episodeGobName || !*episodeGobName || !mapJklFname || !*mapJklFname) return 0;
    jkRes_LoadGob((char *)episodeGobName);
    char paths[3][160];
    snprintf(paths[0], sizeof(paths[0]), "jkl\\%s", mapJklFname);
    snprintf(paths[1], sizeof(paths[1]), "jkl/%s", mapJklFname);
    snprintf(paths[2], sizeof(paths[2]), "%s", mapJklFname);
    int opened = 0;
    for (int i = 0; i < 3; ++i) {
        if (stdConffile_Open(paths[i])) { opened = 1; break; }
    }
    if (!opened) return 0;
    static jkBotDebrisScan scan;
    jkBotDebrisScan_Init(&scan);
    while (stdConffile_ReadLine()) {
        if (stdConffile_g_aLine)
            jkBotDebrisScan_FeedLine(&scan, stdConffile_g_aLine);
    }
    stdConffile_Close();
    if (itemCountOut) *itemCountOut = jkBotDebrisScan_ItemCount(&scan);
    return jkBotDebrisScan_Count(&scan);
}

/* Configure an isolated saved character after discovering the actual host
 * rank, before the ordinary world/join lifecycle loads its inventory. */
static int jkGuiMultiplayer_BotCharacter(int rank, int multiModeFlags, int debrisCount, int itemCount)
{
    if (Main_bMotsCompat) {
        extern const char *Main_GetBotModel(void);
        extern const char *Main_GetBotSound(void);
        int reqPers = jkBotMots_ParsePersonality(getenv("JK_BOT_PERSONALITY"));
        if (reqPers < 0) return 0;
        const char *origModel = Main_GetBotModel();
        const char *origSound = Main_GetBotSound();
        if (origModel && origModel[0])
            stdString_SafeStrCopy(jkPlayer_model, origModel, sizeof(jkPlayer_model));
        if (origSound && origSound[0])
            stdString_SafeStrCopy(jkPlayer_soundClass, origSound, sizeof(jkPlayer_soundClass));
        uint32_t seed = jkBotMots_Hash(jkPlayer_model) ^ (uint32_t)rank;
        int effPers = jkBotMots_EffectivePersonality(multiModeFlags, reqPers, seed);
        const char *teamEnv = getenv("JK_BOT_TEAM");
        int teamNum = (teamEnv && (teamEnv[0] == '1' || teamEnv[0] == '2')) ? (teamEnv[0] - '0') : 0;
        int skinTeams = (multiModeFlags & (MULTIMODEFLAG_TEAMS | MULTIMODEFLAG_100)) ==
                        (MULTIMODEFLAG_TEAMS | MULTIMODEFLAG_100);
        jkBotMots_ApplySkin(jkPlayer_model, sizeof(jkPlayer_model),
                            jkPlayer_soundClass, sizeof(jkPlayer_soundClass),
                            effPers, skinTeams, teamNum);
        jkPlayer_SetMpcInfo(jkPlayer_name, jkPlayer_model, jkPlayer_soundClass,
                            jkGuiMultiplayer_mpcInfo.sideMat[0] ? jkGuiMultiplayer_mpcInfo.sideMat : "sabergreen1.mat",
                            jkGuiMultiplayer_mpcInfo.tipMat[0] ? jkGuiMultiplayer_mpcInfo.tipMat : "sabergreen0.mat");
        int sabers = (multiModeFlags & MULTIMODEFLAG_2000) != 0;
        if (!jkBotMots_PlanLoadout(rank, multiModeFlags, reqPers, sabers, seed, NULL))
            return 0;
        if (!jkPlayer_MPCWrite(NULL, jkPlayer_playerShortName, jkPlayer_name) ||
            !jkPlayer_MPCParse(&jkGuiMultiplayer_mpcInfo, NULL,
                              jkPlayer_playerShortName, jkPlayer_name, 1))
            return 0;
        return 1;
    }
    const char *side = getenv("JK_BOT_FORCE_SIDE");
    const char *style = getenv("JK_BOT_FORCE_STYLE");
    int dark = side && !strcmp(side, "dark");
    int forceStyle = jkBotLoadout_Style(style);
    int throwTier = jkBotLoadout_ThrowTier(debrisCount, itemCount);
    jkBotLoadout plan;
    if ((side && strcmp(side, "dark") && strcmp(side, "light")) ||
        !jkBotLoadout_PlanEx(rank, dark, forceStyle, throwTier, &plan)) return 0;
    _Static_assert(SITHBIN_F_JUMP == 21 && SITHBIN_F_HEALING == 25 &&
                   SITHBIN_F_THROW == 30 && SITHBIN_F_DEADLYSIGHT == 34,
                   "Saved character planner requires original JK inventory bins");
    for (int bin = SITHBIN_F_JUMP; bin <= SITHBIN_F_DEADLYSIGHT; ++bin)
        sithPlayer_SetInvItemAmount(bin, (flex_t)plan.stars[bin]);
    jkPlayer_SetRank(rank);
    jkPlayer_SetChoice(0);
    sithPlayer_SetInvItemAmount(SITHBIN_NEW_STARS, 0);
    sithPlayer_SetInvItemAmount(SITHBIN_SPEND_STARS, (flex_t)plan.unspent);
    jkPlayer_SetAccessiblePowers(rank);
    jkPlayer_SetProtectionDeadlysight();
    jkPlayer_DisallowOtherSide(rank);
    jkPlayer_InitForceBins();
    jkPlayer_CalcAlignment(1);
    if (!jkPlayer_MPCWrite(NULL, jkPlayer_playerShortName, jkPlayer_name) ||
        !jkPlayer_MPCParse(&jkGuiMultiplayer_mpcInfo, NULL,
                          jkPlayer_playerShortName, jkPlayer_name, 1)) return 0;
    fprintf(stderr, "BOT_LOADOUT rank=%d side=%s style=%s spent=%d remaining=%d\n",
            rank, dark ? "dark" : "light", style ? style : "balanced",
            rank*3-plan.unspent, plan.unspent);
    fprintf(stderr, "BOT_LOADOUT_DEBRIS side=%s debris=%d items=%d throw=%d lightning=%d\n",
            dark ? "dark" : "light", debrisCount, itemCount, plan.stars[SITHBIN_F_THROW], plan.stars[SITHBIN_F_LIGHTNING]);
    fflush(stderr);
    return 1;
}

/* Ordinary native client discovery/open path with only its GUI replaced. */
int jkGuiMultiplayer_BotConnect(const char *endpoint)
{
#ifdef SDL2_RENDER
    uint32_t started = stdPlatform_GetTimeMsec();
    jkMultiEntry entry;
    char16_t password[32] = {0};
    stdString_CharToWchar(jkGuiMultiplayer_ipText, endpoint, 255);
    jkGuiMultiplayer_ipText[255] = 0;
    if (stdComm_OpenConnection(NULL)) return 0;
    for (;;) {
        if (stdComm_EnumSessions(1, password)) return 0;
        if (dplay_dword_55D618 > 0) break;
        if ((uint32_t)(stdPlatform_GetTimeMsec() - started) > 30000) {
            fprintf(stderr, "BOT_JOIN_REJECTED discovery timeout\n");
            exit(6);
        }
        SDL_Delay(100);
    }
    entry = jkGuiMultiplayer_aEntries[0];
    int custom=Custom_Admission(endpoint,entry.episodeGobName,entry.mapJklFname,
        !!(entry.multiModeFlags&MULTIMODEFLAG_TEAMS),!!(entry.multiModeFlags&MULTIMODEFLAG_100));
    if (custom<0) { fprintf(stderr,"BOT_JOIN_REJECTED custom_admission_mismatch\n"); exit(6); }
    int isCtf = custom==2 || (!Main_bMotsCompat && !__strcmpi(entry.episodeGobName, "JK1CTF"));
    int isKtfy = Main_bMotsCompat && !__strcmpi(entry.episodeGobName, "JKM_KFY");
    int isStockMots = Main_bMotsCompat &&
        (!__strcmpi(entry.episodeGobName, "JKM_MP") ||
         !__strcmpi(entry.episodeGobName, "JKM_KFY") ||
         !__strcmpi(entry.episodeGobName, "JKM_SABER"));
    int allowedModes = MULTIMODEFLAG_TEAMS | MULTIMODEFLAG_2 | MULTIMODEFLAG_4 |
        MULTIMODEFLAG_TIMELIMIT | MULTIMODEFLAG_SCORELIMIT | MULTIMODEFLAG_20 |
        MULTIMODEFLAG_SINGLE_LEVEL | MULTIMODEFLAG_100 |
        (Main_bMotsCompat ? (MULTIMODEFLAG_1000 | MULTIMODEFLAG_2000) : 0);
    if ((!custom && !isCtf && !isStockMots && (Main_bMotsCompat || __strcmpi(entry.episodeGobName, "JK1MP"))) || entry.field_E0 != 10 ||
        entry.maxRank < 0 || entry.maxRank > 8
        || entry.wPassword[0] || (entry.sessionFlags & (SESSIONFLAG_PASSWORD | SESSIONFLAG_20))
        || (entry.multiModeFlags & ~allowedModes) ||
        (!isCtf && !isKtfy && (entry.multiModeFlags & MULTIMODEFLAG_TEAMS) &&
         !(entry.multiModeFlags & MULTIMODEFLAG_100))) {
        fprintf(stderr, "BOT_JOIN_REJECTED requires open stock JK1MP/JK1CTF or MotS JKM_MP/JKM_KFY/JKM_SABER, rank 0..8; team deathmatch requires team skins\n");
        exit(6);
    }
    int itemCount = 0;
    int debrisCount = jkGuiMultiplayer_MapDebrisCount(entry.episodeGobName, entry.mapJklFname, &itemCount);
    if (!jkGuiMultiplayer_BotCharacter(entry.maxRank, entry.multiModeFlags, debrisCount, itemCount)) {
        fprintf(stderr, "BOT_JOIN_REJECTED cannot prepare legal saved character\n");
        exit(6);
    }
    /* Open uses the discovered native transport and its genuine player ID. */
    if (stdComm_Open(0, password)) return 0;
    sithMulti_multiModeFlags = entry.multiModeFlags;
    sithMulti_InitTick(entry.tickRateMs);
    return jkMain_loadFile2(entry.episodeGobName, entry.mapJklFname);
#else
    (void)endpoint;
    return 0;
#endif
}

#ifdef PLATFORM_JKZONE
static int jkGuiMultiplayer_BotParseIntEnv(const char *envName, int defaultVal, int minVal, int maxVal, int *outVal)
{
    const char *s = getenv(envName);
    if (!s || !*s) {
        *outVal = defaultVal;
        return 1;
    }
    char *end = NULL;
    long v = strtol(s, &end, 0);
    if (!end || *end != '\0' || v < minVal || v > maxVal) {
        fprintf(stderr, "BOT_JOIN_REJECTED invalid %s=%s (expected %d..%d)\n", envName, s, minVal, maxVal);
        return 0;
    }
    *outVal = (int)v;
    return 1;
}

static int jkGuiMultiplayer_BotSafeFileToken(const char *s, size_t maxLen, const char *suffix)
{
    size_t len = s ? strlen(s) : 0;
    if (!len || len > maxLen) return 0;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
              || (c >= '0' && c <= '9') || c == '_' || c == '-'
              || (suffix && c == '.'))) return 0;
    }
    if (suffix) {
        size_t n = strlen(suffix);
        if (len <= n || __strcmpi(s + len - n, suffix)) return 0;
        if (strchr(s, '.') != s + len - n) return 0;
    }
    return 1;
}

static int jkGuiMultiplayer_BotSafeAsciiText(const char *s, size_t maxLen)
{
    size_t len = s ? strlen(s) : 0;
    if (len > maxLen) return 0;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c > 0x7e) return 0;
    }
    return 1;
}
#endif

int jkGuiMultiplayer_BotHostJKZone(void)
{
#if defined(PLATFORM_JKZONE) && defined(SDL2_RENDER)
    extern const char *Main_GetBotName(void);
    const char *roomEnv = getenv("JK_BOT_ROOM_NAME");
    const char *pwEnv = getenv("JK_BOT_PASSWORD");
    const char *epEnv = getenv("JK_BOT_EPISODE");
    const char *mapEnv = getenv("JK_BOT_MAP");
    const char *flagsEnv = getenv("JK_BOT_MULTI_FLAGS");
    const char *hitRulesEnv = getenv("JK_BOT_HIT_RULES");

    char roomName[32];
    if (roomEnv && roomEnv[0]) {
        if (!jkGuiMultiplayer_BotSafeAsciiText(roomEnv, 31)) {
            fprintf(stderr, "BOT_JOIN_REJECTED invalid JK_BOT_ROOM_NAME\n");
            exit(6);
        }
        stdString_SafeStrCopy(roomName, roomEnv, sizeof(roomName));
    } else {
        const char *bn = Main_GetBotName();
        snprintf(roomName, sizeof(roomName), "%s's Game", (bn && bn[0]) ? bn : "Bot_Player");
    }
    for (char *p = roomName; *p; ++p)
        if (*p == ':') *p = '-';

    char16_t wideRoom[32] = {0};
    stdString_CharToWchar(wideRoom, roomName, 31);
    wideRoom[31] = 0;

    char16_t widePw[32] = {0};
    int sessionFlags = 0;
    if (pwEnv && pwEnv[0]) {
        if (!jkGuiMultiplayer_BotSafeAsciiText(pwEnv, 31)) {
            fprintf(stderr, "BOT_JOIN_REJECTED invalid JK_BOT_PASSWORD\n");
            exit(6);
        }
        stdString_CharToWchar(widePw, pwEnv, 31);
        widePw[31] = 0;
        sessionFlags |= SESSIONFLAG_PASSWORD;
    }

    char episode[32];
    const char *epSrc = (epEnv && epEnv[0]) ? epEnv : (Main_bMotsCompat ? "JKM_MP" : "JK1MP");
    stdString_SafeStrCopy(episode, epSrc, sizeof(episode));
    size_t epLen = strlen(episode);
    if (epLen > 4 && (!__strcmpi(episode + epLen - 4, ".gob") || !__strcmpi(episode + epLen - 4, ".goo")))
        episode[epLen - 4] = '\0';
    if (!jkGuiMultiplayer_BotSafeFileToken(episode, 31, NULL)) {
        fprintf(stderr, "BOT_JOIN_REJECTED invalid JK_BOT_EPISODE=%s\n", epSrc);
        exit(6);
    }

    char mapName[32];
    const char *mapSrc = (mapEnv && mapEnv[0]) ? mapEnv : (Main_bMotsCompat ? "jkm_mp1.jkl" : "m4.jkl");
    if (!jkGuiMultiplayer_BotSafeFileToken(mapSrc, 31, ".jkl")) {
        fprintf(stderr, "BOT_JOIN_REJECTED invalid JK_BOT_MAP=%s\n", mapSrc);
        exit(6);
    }
    stdString_SafeStrCopy(mapName, mapSrc, sizeof(mapName));

    int maxPlayers = 10, scoreLimit = 100, timeLimitMin = 0, hitReach = STDCOMM_JKZONE_REACH_DEFAULT, tickRateMs = 16;
    if (!jkGuiMultiplayer_BotParseIntEnv("JK_BOT_MAX_PLAYERS", 10, 2, 32, &maxPlayers) ||
        !jkGuiMultiplayer_BotParseIntEnv("JK_BOT_SCORE_LIMIT", 100, 0, 999, &scoreLimit) ||
        !jkGuiMultiplayer_BotParseIntEnv("JK_BOT_TIME_LIMIT", 0, 0, 1000, &timeLimitMin) ||
        !jkGuiMultiplayer_BotParseIntEnv("JK_BOT_HIT_REACH", STDCOMM_JKZONE_REACH_DEFAULT, STDCOMM_JKZONE_REACH_MIN, STDCOMM_JKZONE_REACH_MAX, &hitReach) ||
        !jkGuiMultiplayer_BotParseIntEnv("JK_BOT_TICK_RATE", 16, TICKRATE_MIN, TICKRATE_MAX, &tickRateMs)) {
        exit(6);
    }

    int multiModeFlags = 0;
    if (flagsEnv && flagsEnv[0]) {
        char *end = NULL;
        long v = strtol(flagsEnv, &end, 0);
        if (!end || *end != '\0' || v < 0) {
            fprintf(stderr, "BOT_JOIN_REJECTED invalid JK_BOT_MULTI_FLAGS=%s\n", flagsEnv);
            exit(6);
        }
        multiModeFlags = (int)v;
    } else {
        multiModeFlags = MULTIMODEFLAG_SINGLE_LEVEL;
        if (scoreLimit > 0) multiModeFlags |= MULTIMODEFLAG_SCORELIMIT;
        if (timeLimitMin > 0) multiModeFlags |= MULTIMODEFLAG_TIMELIMIT;
        if (!Main_bMotsCompat && !__strcmpi(episode, "JK1CTF"))
            multiModeFlags |= MULTIMODEFLAG_TEAMS;
        if (Main_bMotsCompat && !__strcmpi(episode, "JKM_SABER"))
            multiModeFlags |= (MULTIMODEFLAG_1000 | MULTIMODEFLAG_2000);
    }

    int defaultRank = (Main_bMotsCompat && !(multiModeFlags & MULTIMODEFLAG_1000)) ? 7 : 8;
    int maxRank = defaultRank;
    if (!jkGuiMultiplayer_BotParseIntEnv("JK_BOT_MAX_RANK", defaultRank, 0, 8, &maxRank))
        exit(6);

    int bClassicHits = 1;
    if (hitRulesEnv && hitRulesEnv[0]) {
        if (!strcmp(hitRulesEnv, "classic")) bClassicHits = 1;
        else if (!strcmp(hitRulesEnv, "hit-what-you-see")) bClassicHits = 0;
        else {
            fprintf(stderr, "BOT_JOIN_REJECTED unknown JK_BOT_HIT_RULES=%s\n", hitRulesEnv);
            exit(6);
        }
    }

    int itemCount = 0;
    int debrisCount = jkGuiMultiplayer_MapDebrisCount(episode, mapName, &itemCount);
    if (!jkGuiMultiplayer_BotCharacter(maxRank, multiModeFlags, debrisCount, itemCount)) {
        fprintf(stderr, "BOT_JOIN_REJECTED cannot prepare host saved character\n");
        exit(6);
    }

    jkGuiNetHost_bIsDedicated = 0;
    stdComm_JKZone_SetHostHitRules(bClassicHits, hitReach);
    if (stdComm_OpenConnection((void *)(intptr_t)STDCOMM_JKZONE_CONNECTION)) {
        fprintf(stderr, "BOT_JOIN_REJECTED cannot open JKZone connection\n");
        exit(6);
    }

    sithNet_scorelimit = scoreLimit;
    sithNet_multiplayer_timelimit = timeLimitMin * 60000;
    sithMulti_multiModeFlags = multiModeFlags;

    HRESULT hr = sithMulti_CreatePlayer(
        wideRoom, widePw, episode, mapName, maxPlayers,
        sessionFlags, multiModeFlags, tickRateMs, maxRank);
    if (hr != 0 || !stdComm_JKZone_IsHosting() || stdComm_JKZone_GetRoomId() <= 0) {
        fprintf(stderr, "BOT_JOIN_REJECTED JKZone lobby did not open room (hr=%x)\n", (unsigned)hr);
        stdComm_CloseConnection();
        exit(6);
    }

    printf("BOT_JKZONE_HOST room=%d episode=%s map=%s hit_rules=%s\n",
           stdComm_JKZone_GetRoomId(), episode, mapName,
           bClassicHits ? "classic" : "hit-what-you-see");
    fflush(stdout);
    return jkMain_loadFile2(episode, mapName);
#else
    fprintf(stderr, "BOT_JOIN_REJECTED JKZone not built\n");
    return 0;
#endif
}

int jkGuiMultiplayer_BotJoinJKZone(void)
{
#if defined(PLATFORM_JKZONE) && defined(SDL2_RENDER)
    const char *roomIdEnv = getenv("JK_BOT_JKZONE_ROOM");
    const char *roomNameEnv = getenv("JK_BOT_JKZONE_ROOM_NAME");
    const char *pwEnv = getenv("JK_BOT_PASSWORD");

    int targetRoomId = 0;
    char16_t wideTarget[32] = {0};
    if (roomIdEnv && roomIdEnv[0]) {
        char *end = NULL;
        long v = strtol(roomIdEnv, &end, 10);
        if (!end || *end != '\0' || v <= 0 || v > 2147483647L) {
            fprintf(stderr, "BOT_JOIN_REJECTED invalid JK_BOT_JKZONE_ROOM=%s\n", roomIdEnv);
            exit(6);
        }
        targetRoomId = (int)v;
    } else if (roomNameEnv && roomNameEnv[0]) {
        if (!jkGuiMultiplayer_BotSafeAsciiText(roomNameEnv, 31)) {
            fprintf(stderr, "BOT_JOIN_REJECTED invalid JK_BOT_JKZONE_ROOM_NAME\n");
            exit(6);
        }
        stdString_CharToWchar(wideTarget, roomNameEnv, 31);
        wideTarget[31] = 0;
    } else {
        fprintf(stderr, "BOT_JOIN_REJECTED requires JK_BOT_JKZONE_ROOM or JK_BOT_JKZONE_ROOM_NAME\n");
        exit(6);
    }

    char16_t widePw[32] = {0};
    if (pwEnv && pwEnv[0]) {
        if (!jkGuiMultiplayer_BotSafeAsciiText(pwEnv, 31)) {
            fprintf(stderr, "BOT_JOIN_REJECTED invalid JK_BOT_PASSWORD\n");
            exit(6);
        }
        stdString_CharToWchar(widePw, pwEnv, 31);
        widePw[31] = 0;
    }

    jkGuiNetHost_bIsDedicated = 0;
    if (stdComm_OpenConnection((void *)(intptr_t)STDCOMM_JKZONE_CONNECTION)) {
        fprintf(stderr, "BOT_JOIN_REJECTED cannot open JKZone connection\n");
        exit(6);
    }

    uint32_t started = stdPlatform_GetTimeMsec();
    uint32_t lastEnum = started - 1000;
    int found = -1;
    while (found < 0) {
        uint32_t now = stdPlatform_GetTimeMsec();
        if ((uint32_t)(now - started) > 30000) {
            fprintf(stderr, "BOT_JOIN_REJECTED JKZone room discovery timeout\n");
            stdComm_CloseConnection();
            exit(6);
        }
        stdComm_JKZone_Idle();
        int checkList = stdComm_JKZone_ListReady();
        if (!checkList && (uint32_t)(now - lastEnum) >= 500) {
            lastEnum = now;
            if (stdComm_EnumSessions(1, widePw)) {
                fprintf(stderr, "BOT_JOIN_REJECTED JKZone EnumSessions failed\n");
                stdComm_CloseConnection();
                exit(6);
            }
            checkList = 1;
        }
        if (checkList) {
            for (int i = 0; i < dplay_dword_55D618 && i < 32; ++i) {
                if (targetRoomId > 0) {
                    if (stdComm_JKZone_BotRoomId(i) == targetRoomId) {
                        found = i;
                        break;
                    }
                } else if (!__wcscmp(wideTarget, jkGuiMultiplayer_aEntries[i].serverName)) {
                    found = i;
                    break;
                }
            }
        }
        if (found < 0)
            SDL_Delay(25);
    }

    jkMultiEntry entry = jkGuiMultiplayer_aEntries[found];
    if (entry.field_E0 != 10 || entry.maxRank < 0 || entry.maxRank > 8) {
        fprintf(stderr, "BOT_JOIN_REJECTED incompatible JKZone room version=%d rank=%d\n",
                entry.field_E0, entry.maxRank);
        stdComm_CloseConnection();
        exit(6);
    }
    if ((entry.sessionFlags & SESSIONFLAG_PASSWORD) &&
        !stdComm_JKZone_LobbyChecksPassword(found) &&
        __wcscmp(entry.wPassword, widePw) != 0) {
        fprintf(stderr, "BOT_JOIN_REJECTED wrong room password\n");
        stdComm_CloseConnection();
        exit(6);
    }

    char preModel[32], preSound[32];
    stdString_SafeStrCopy(preModel, jkPlayer_model, sizeof(preModel));
    stdString_SafeStrCopy(preSound, jkPlayer_soundClass, sizeof(preSound));

    int roomId = stdComm_JKZone_BotRoomId(found);
    HRESULT err = stdComm_Open(found, widePw);
    if (err == STDCOMM_JKZONE_RESTART) {
        printf("BOT_JKZONE_RESTART room=%d\n", roomId);
        fflush(stdout);
        stdComm_CloseConnection();
        return 2;
    }
    if (err != 0) {
        char16_t wErr[256] = {0};
        char errDetail[256] = {0};
        if (stdComm_JKZone_JoinErrorText(wErr, 256))
            stdString_WcharToChar(errDetail, wErr, sizeof(errDetail) - 1);
        fprintf(stderr, "BOT_JOIN_REJECTED JKZone open failed hr=%x%s%s\n",
                (unsigned)err, errDetail[0] ? ": " : "", errDetail);
        stdComm_CloseConnection();
        exit(6);
    }

    /* Preserve any demo-room skin/sound clamp applied during content::JoinReady. */
    if (!Main_bMotsCompat) {
        if (!strcmp(jkPlayer_model, preModel) && jkGuiMultiplayer_mpcInfo.model[0] &&
            strcmp(jkGuiMultiplayer_mpcInfo.model, preModel) != 0)
            stdString_SafeStrCopy(jkPlayer_model, jkGuiMultiplayer_mpcInfo.model, sizeof(jkPlayer_model));
        if (!strcmp(jkPlayer_soundClass, preSound) && jkGuiMultiplayer_mpcInfo.soundClass[0] &&
            strcmp(jkGuiMultiplayer_mpcInfo.soundClass, preSound) != 0)
            stdString_SafeStrCopy(jkPlayer_soundClass, jkGuiMultiplayer_mpcInfo.soundClass, sizeof(jkPlayer_soundClass));
    }

    int itemCount = 0;
    int debrisCount = jkGuiMultiplayer_MapDebrisCount(entry.episodeGobName, entry.mapJklFname, &itemCount);
    if (!jkGuiMultiplayer_BotCharacter(entry.maxRank, entry.multiModeFlags, debrisCount, itemCount)) {
        fprintf(stderr, "BOT_JOIN_REJECTED cannot prepare joiner saved character\n");
        stdComm_CloseConnection();
        exit(6);
    }

    sithMulti_multiModeFlags = entry.multiModeFlags;
    sithMulti_InitTick(entry.tickRateMs);
    return jkMain_loadFile2(entry.episodeGobName, entry.mapJklFname);
#else
    fprintf(stderr, "BOT_JOIN_REJECTED JKZone not built\n");
    return 0;
#endif
}

void jkGuiMultiplayer_BotHostLevelReady(void)
{
    if (!jkBot_IsEnabled() || !sithNet_isMulti || !sithNet_isServer ||
        !sithPlayer_g_pLocalPlayerThing || !sithPlayer_g_pLocalPlayer)
        return;
    const char *requestedTeam = getenv("JK_BOT_TEAM");
    if ((sithNet_MultiModeFlags & (MULTIMODEFLAG_TEAMS | MULTIMODEFLAG_100)) ==
        (MULTIMODEFLAG_TEAMS | MULTIMODEFLAG_100) && requestedTeam &&
        (!strcmp(requestedTeam, "1") || !strcmp(requestedTeam, "2")))
        jkDSS_SendSetTeam((int16_t)(requestedTeam[0] - '0'));
    jkBot_OnJoined();
    jkBotPersona_OnJoined();
    printf("BOT_JOINED slot=%d net=%u\n", playerThingIdx,
           (unsigned)sithPlayer_g_pLocalPlayer->playerNetId);
    fflush(stdout);
}

int jkGuiMultiplayer_ShowSynchronizing()
{
#ifdef SDL2_RENDER
    if (jkBot_IsEnabled()) {
        uint32_t started = stdPlatform_GetTimeMsec();
        uint32_t lastRequest = started - 2001;
        g_submodeFlags |= 8u;
        while (g_submodeFlags & 8u) {
            uint32_t now = stdPlatform_GetTimeMsec();
            if (!stdComm_dword_8321E0 || (uint32_t)(now - started) > 60000) {
                fprintf(stderr, "BOT_JOIN_REJECTED synchronization timeout or closed connection\n");
                exit(6);
            }
            if ((uint32_t)(now - lastRequest) >= 2000) {
                lastRequest = now;
                if (!sithMulti_SendJoinRequest(sithNet_serverNetId)) {
                    fprintf(stderr, "BOT_JOIN_REJECTED join request failed\n");
                    exit(6);
                }
            }
            sithMessage_ProcessMessages();
            SDL_Delay(10);
        }
        if (!sithPlayer_g_pLocalPlayerThing || !sithPlayer_g_pLocalPlayer) {
            fprintf(stderr, "BOT_JOIN_REJECTED welcome has no local player\n");
            exit(6);
        }
        /* The stock team command applies only to skin-team deathmatch.
         * CTF deliberately clears bit 0x100: its normal lobby corridors
         * select the team, so the input driver must walk through them. */
        const char *requestedTeam = getenv("JK_BOT_TEAM");
        if ((sithNet_MultiModeFlags & (MULTIMODEFLAG_TEAMS | MULTIMODEFLAG_100)) ==
            (MULTIMODEFLAG_TEAMS | MULTIMODEFLAG_100) && requestedTeam &&
            (!strcmp(requestedTeam, "1") || !strcmp(requestedTeam, "2")))
            jkDSS_SendSetTeam((int16_t)(requestedTeam[0]-'0'));
        jkBot_OnJoined();
        jkBotPersona_OnJoined();
        printf("BOT_JOINED slot=%d net=%u\n", playerThingIdx,
               (unsigned)sithPlayer_g_pLocalPlayer->playerNetId);
        fflush(stdout);
        return 1;
    }
#endif
    int v0; // esi
    void *v2; // [esp-4h] [ebp-8h]

    // Added
    stdBitmap_EnsureData(jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]);

    v2 = jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]->palette;
    g_submodeFlags |= 8u;
    jkGui_SetModeMenu(v2);
    jkGuiMultiplayer_aElements4[1].wstr = jkStrings_GetUniStringWithFallback("GUI_SYNCHRONIZING");
    jkGuiMultiplayer_menu4.idkFunc = jkGuiMultiplayer_idk;
    jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiMultiplayer_menu4, &jkGuiMultiplayer_aElements4[2]);
    v0 = jkGuiRend_DisplayAndReturnClicked(&jkGuiMultiplayer_menu4);
    jkGui_SetModeGame();
    return v0;
}


int jkGuiMultiplayer_CogMsgHandleJoining(SithMessage *msg)
{
    if (jkBot_IsEnabled() && (g_submodeFlags & 8u)) {
        unsigned status = msg->pktData[0];
        if (status >= 3 && status <= 6) {
            fprintf(stderr, "BOT_JOIN_REJECTED server status=%u\n", status);
            exit(6);
        }
        return 1;
    }
    char16_t *v2; // eax
    char16_t *v3; // [esp-4h] [ebp-4h]

    if ( (g_submodeFlags & 8) != 0 )
    {
        switch ( msg->pktData[0] )
        {
            case 0:
                jkGuiMultiplayer_aElements4[1].wstr = jkStrings_GetUniStringWithFallback("GUINET_JOININGOK");
                jkGuiRend_UpdateAndDrawClickable(&jkGuiMultiplayer_aElements4[1], &jkGuiMultiplayer_menu4, 1);
                return 1;
            case 1:
                jkGuiMultiplayer_aElements4[1].wstr = jkStrings_GetUniStringWithFallback("GUINET_JOININGBUSY");
                jkGuiRend_UpdateAndDrawClickable(&jkGuiMultiplayer_aElements4[1], &jkGuiMultiplayer_menu4, 1);
                return 1;
            case 3:
                v3 = jkStrings_GetUniStringWithFallback("GUINET_JOINCANCEL");
                v2 = jkStrings_GetUniStringWithFallback("GUINET_JOINERROR");
                goto LABEL_9;
            case 4:
                v3 = jkStrings_GetUniStringWithFallback("GUINET_WRONGCHECKSUM");
                v2 = jkStrings_GetUniStringWithFallback("GUINET_JOINERROR");
                goto LABEL_9;
            case 5:
                v3 = jkStrings_GetUniStringWithFallback("GUINET_GAMEFULL");
                v2 = jkStrings_GetUniStringWithFallback("GUINET_JOINERROR");
                goto LABEL_9;
            case 6:
                v3 = jkStrings_GetUniStringWithFallback("GUINET_WRONGLEVEL");
                v2 = jkStrings_GetUniStringWithFallback("GUINET_JOINERROR");
LABEL_9:
                jkGuiDialog_ErrorDialog(v2, v3);
                jkGuiMultiplayer_menu4.lastClicked = -2;
                sithMessage_StopProcessMessages();
                break;
            default:
                return 1;
        }
    }
    return 1;
}

#ifdef PLATFORM_JKZONE
// Added: puts jkGuiMultiplayer_aEntries up in the join screen's list, as the
// refresh below does after stdComm_EnumSessions, for JK Zone's lists that
// come in later.
static void jkGuiMultiplayer_JKZoneShowList(void)
{
    int v2 = -1;
    jkGuiRend_DarrayFreeEntry(&jkGuiMultiplayer_stru_5564A8);
    if ( dplay_dword_55D618 > 0 )
    {
        for (int v5 = 0; v5 < dplay_dword_55D618; v5++)
        {
            jkGuiRend_DarrayReallocStr(&jkGuiMultiplayer_stru_5564A8, jkGuiMultiplayer_aEntries[v5].serverName, 0);
            if ( !memcmp(&jkGui_guid_556040, &jkGuiMultiplayer_aEntries[v5].guidInstance, sizeof(GUID)) )
                v2 = v5;
        }
        jkGuiMultiplayer_aElements3[3].enableHover = 0;
    }
    else
    {
        jkGuiRend_DarrayReallocStr(&jkGuiMultiplayer_stru_5564A8, jkStrings_GetUniStringWithFallback("GUI_NOGAMESTOJOIN"), 0);
        jkGuiMultiplayer_aElements3[3].enableHover = 1;
    }
    jkGuiRend_DarrayReallocStr(&jkGuiMultiplayer_stru_5564A8, 0, 0);
    jkGuiRend_SetClickableString(&jkGuiMultiplayer_aElements3[3], &jkGuiMultiplayer_stru_5564A8);
    jkGuiMultiplayer_aElements3[3].selectedTextEntry = v2;
    jkGuiMultiplayer_sub_413E50(v2);
    jkGuiRend_UpdateAndDrawClickable(&jkGuiMultiplayer_aElements3[3], &jkGuiMultiplayer_menu3, 1);
}
#endif

void jkGuiMultiplayer_sub_4140B0(jkGuiMenu *pMenu)
{
    uint32_t v1; // eax
    int v2; // esi
    HRESULT v3; // eax
    char16_t *v4; // eax
    int v5; // ebp
    jkMultiEntry *v6; // ebx
    char16_t *v7; // eax
    int v8; // [esp-14h] [ebp-18h]
    char16_t *v9; // [esp-14h] [ebp-18h]
    int v10; // [esp+0h] [ebp-4h]

#ifdef PLATFORM_JKZONE
    // Added: JK Zone's games come in some time after they're asked for
    // (stdComm_JKZone_EnumSessions); they go up when they're here.
    if ( stdComm_JKZone_bActive && g_app_suspended )
    {
        // Another lobby typed in the address box: its games instead, once
        // the typing has stopped for a moment.
        static char16_t wTyped[256];
        static uint32_t msTyped = 0;
        char16_t wLobby[256];
        stdComm_JKZone_GetLobby(wLobby, 256);
        if ( __wcscmp(wTyped, jkGuiMultiplayer_ipText) )
        {
            stdString_SafeWStrCopy(wTyped, jkGuiMultiplayer_ipText, 256);
            msTyped = stdPlatform_GetTimeMsec();
        }
        else if ( __wcscmp(wLobby, jkGuiMultiplayer_ipText) && jkGuiMultiplayer_ipText[0]
                  && stdPlatform_GetTimeMsec() - msTyped > 1500 )
        {
            stdComm_JKZone_SetLobby(jkGuiMultiplayer_ipText);
            jkGuiMultiplayer_dword_5564E8 = 0;
        }
        stdComm_JKZone_Idle();
        if ( stdComm_JKZone_ListReady() )
            jkGuiMultiplayer_JKZoneShowList();
    }
#endif
    if ( g_app_suspended )
    {
        v1 = stdPlatform_GetTimeMsec();
        if ( v1 > jkGuiMultiplayer_dword_5564E8 + 5000 )
        {
            v2 = -1;
            jkGuiMultiplayer_dword_5564E8 = v1;
            v10 = -1;
            v3 = stdComm_EnumSessions(1, (char16_t *)jkGuiMultiplayer_aElements3[5].wstr);
            if ( !v3 )
            {
                jkGuiRend_DarrayFreeEntry(&jkGuiMultiplayer_stru_5564A8);
                if ( dplay_dword_55D618 )
                {
                    v5 = 0;
                    if ( dplay_dword_55D618 > 0 )
                    {
                        v6 = jkGuiMultiplayer_aEntries;
                        do
                        {
                            jkGuiRend_DarrayReallocStr(&jkGuiMultiplayer_stru_5564A8, v6->serverName, 0);
                            if ( !memcmp(&jkGui_guid_556040, &v6->guidInstance, sizeof(GUID)) )
                                v10 = v5;
                            ++v5;
                            ++v6;
                        }
                        while ( v5 < dplay_dword_55D618 );
                        v2 = v10;
                    }
                    jkGuiRend_DarrayReallocStr(&jkGuiMultiplayer_stru_5564A8, 0, 0);
                    jkGuiRend_SetClickableString(&jkGuiMultiplayer_aElements3[3], &jkGuiMultiplayer_stru_5564A8);
                    jkGuiMultiplayer_aElements3[3].enableHover = 0;
                }
                else
                {
                    v8 = dplay_dword_55D618;
                    v4 = jkStrings_GetUniStringWithFallback("GUI_NOGAMESTOJOIN");
                    jkGuiRend_DarrayReallocStr(&jkGuiMultiplayer_stru_5564A8, v4, v8);
                    jkGuiMultiplayer_aElements3[3].enableHover = 1;
                }
                jkGuiMultiplayer_aElements3[3].selectedTextEntry = v2;
                jkGuiMultiplayer_sub_413E50(v2);
                v3 = 0;
            }
            if ( v3 == 0x88770118 )
            {
                pMenu->lastClicked = -1;
            }
            else if ( v3 )
            {
                v9 = jkStrings_GetUniStringWithFallback("GUINET_NOCONNECT");
                v7 = jkStrings_GetUniStringWithFallback("GUINET_JOINERROR");
                jkGuiDialog_ErrorDialog(v7, v9);
                pMenu->lastClicked = -1;
            }
            jkGuiRend_UpdateAndDrawClickable(&jkGuiMultiplayer_aElements3[3], &jkGuiMultiplayer_menu3, 1);
        }
    }
}

void jkGuiMultiplayer_sub_413E50(int idx)
{
    char16_t *v1; // eax
    char16_t *v2; // eax
    char16_t *v3; // eax
    char16_t *v4; // eax
    char16_t *v5; // eax
    int v6; // [esp-10h] [ebp-38h]
    int v7; // [esp-Ch] [ebp-34h]
    char16_t *v8; // [esp-8h] [ebp-30h]
    int v9; // [esp-4h] [ebp-2Ch]
    char v10[32]; // [esp+8h] [ebp-20h] BYREF

    if ( idx >= 0 )
    {
        v1 = jkStrings_GetUniStringWithFallback("GUI_LEVEL");
        jk_snwprintf(
            jkGuiMultiplayer_stru_556168.field_0,
            0x80u,
            v1,
            jkGuiMultiplayer_aEntries[idx].serverName,
            jkGuiMultiplayer_aEntries[idx].episodeGobName,
            jkGuiMultiplayer_aEntries[idx].mapJklFname);
        stdString_snprintf(v10, 32, "RANK_%d_L", jkGuiMultiplayer_aEntries[idx].maxRank);
        v9 = jkGuiMultiplayer_aEntries[idx].maxRank;
        v8 = jkStrings_GetUniStringWithFallback(v10);
        v7 = jkGuiMultiplayer_aEntries[idx].maxPlayers;
        // Added: dedicated
        if (jkGuiMultiplayer_aEntries[idx].sessionFlags & SESSIONFLAG_ISDEDICATED) {
            v7 -= 1;
        }
        v6 = jkGuiMultiplayer_aEntries[idx].numPlayers;
        v2 = jkStrings_GetUniStringWithFallback("GUI_NUM_PLAYERS");
        jk_snwprintf(jkGuiMultiplayer_stru_556168.field_100, 0x80u, v2, v6, v7, v8, v9);
        jkGui_guid_556040 = jkGuiMultiplayer_aEntries[idx].guidInstance;
        if ( (jkGuiMultiplayer_aEntries[idx].sessionFlags & SESSIONFLAG_PASSWORD) != 0 )
        {
            v3 = jkStrings_GetUniStringWithFallback("GUINET_GAMEPASSWORD");
            __wcscat(jkGuiMultiplayer_stru_556168.field_100, v3);
            jkGuiRend_SetVisibleAndDraw(&jkGuiMultiplayer_aElements3[5], &jkGuiMultiplayer_menu3, 1);
            jkGuiRend_SetVisibleAndDraw(&jkGuiMultiplayer_aElements3[4], &jkGuiMultiplayer_menu3, 1);
        }
        else
        {
            jkGuiRend_SetVisibleAndDraw(&jkGuiMultiplayer_aElements3[5], &jkGuiMultiplayer_menu3, 0);
            jkGuiRend_SetVisibleAndDraw(&jkGuiMultiplayer_aElements3[4], &jkGuiMultiplayer_menu3, 0);
        }
        if ( (jkGuiMultiplayer_aEntries[idx].multiModeFlags & MULTIMODEFLAG_TEAMS) != 0 )
        {
            v4 = jkStrings_GetUniStringWithFallback("GUINET_GAMETEAM");
            __wcscat(jkGuiMultiplayer_stru_556168.field_100, v4);
        }
#ifdef PLATFORM_JKZONE
        // Added: a JK Zone game's mod and hit rules, on the third line
        if ( stdComm_JKZone_bActive )
            stdComm_JKZone_DescribeEntry(idx, (char16_t*)jkGuiMultiplayer_stru_556168.field_200, 0x80); // 0x100 bytes of wide text
#endif
        if ( (jkGuiMultiplayer_aEntries[idx].sessionFlags & SESSIONFLAG_20) != 0 )
        {
            v5 = jkStrings_GetUniStringWithFallback("GUINET_GAMECLOSED");
            jk_snwprintf(jkGuiMultiplayer_stru_556168.field_100, 0x80u, v5);
            jkGuiRend_SetVisibleAndDraw(&jkGuiMultiplayer_aElements3[9], &jkGuiMultiplayer_menu3, 0);
        }
        else
        {
            jkGuiRend_SetVisibleAndDraw(&jkGuiMultiplayer_aElements3[9], &jkGuiMultiplayer_menu3, 1);
        }
    }
    else
    {
        memset(&jkGuiMultiplayer_stru_556168.field_0, 0, 0x100u);
        memset(jkGuiMultiplayer_stru_556168.field_100, 0, 0x100u);
        memset(&jkGuiMultiplayer_stru_556168.field_200, 0, 0x100u);
        jkGuiRend_SetVisibleAndDraw(&jkGuiMultiplayer_aElements3[9], &jkGuiMultiplayer_menu3, 0);
        jkGuiRend_SetVisibleAndDraw(&jkGuiMultiplayer_aElements3[5], &jkGuiMultiplayer_menu3, 0);
        jkGuiRend_SetVisibleAndDraw(&jkGuiMultiplayer_aElements3[4], &jkGuiMultiplayer_menu3, 0);
        memset(&jkGui_guid_556040, 0, sizeof(GUID));
    }
    jkGuiRend_UpdateAndDrawClickable(&jkGuiMultiplayer_aElements3[6], &jkGuiMultiplayer_menu3, 1);
    jkGuiRend_UpdateAndDrawClickable(&jkGuiMultiplayer_aElements3[7], &jkGuiMultiplayer_menu3, 1);
    jkGuiRend_UpdateAndDrawClickable(&jkGuiMultiplayer_aElements3[8], &jkGuiMultiplayer_menu3, 1);
}

int jkGuiMultiplayer_sub_413E00(jkGuiElement *pElement, jkGuiMenu *pMenu, int32_t mouseX, int32_t mouseY, int bRedraw)
{
    int v5; // eax

    jkGuiRend_ClickSound(pElement, pMenu, mouseX, mouseY, bRedraw);
    if ( jkGuiMultiplayer_aElements3[3].selectedTextEntry < 0 )
        v5 = 0;
    else
        v5 = jkGuiMultiplayer_aElements3[3].selectedTextEntry <= dplay_dword_55D618 - 1;
    if ( v5 )
        jkGuiMultiplayer_sub_413E50(jkGuiMultiplayer_aElements3[3].selectedTextEntry);
    return 0;
}

// MOTS added: Weird random waits?
void jkGuiMultiplayer_idk(jkGuiMenu *pMenu)
{
    uint32_t v1; // eax
    char16_t *v2; // eax
    char16_t *v3; // [esp-4h] [ebp-4h]

    if ( stdComm_dword_8321E0 && (g_submodeFlags & 8) != 0 )
    {
        v1 = stdPlatform_GetTimeMsec();
        if ( v1 <= jkGuiMultiplayer_dword_5564EC + 2000 || (jkGuiMultiplayer_dword_5564EC = v1, sithMulti_SendJoinRequest(sithNet_serverNetId)) )
        {
            sithMessage_ProcessMessages();
            if ( (g_submodeFlags & 8) == 0 )
                pMenu->lastClicked = 1;
        }
        else
        {
            v3 = jkStrings_GetUniStringWithFallback("GUINET_NOGAMECONNECT");
            v2 = jkStrings_GetUniStringWithFallback("GUINET_JOINERROR");
            jkGuiDialog_ErrorDialog(v2, v3);
            pMenu->lastClicked = -2;
        }
    }
}

int jkGuiMultiplayer_Show2()
{
    int result; // eax
    int v1; // eax
    int v2; // esi
    HRESULT v3; // eax
    char16_t *v4; // eax
    char16_t *v5; // eax
    char16_t *v6; // [esp-4h] [ebp-14Ch]
    char16_t *v7; // [esp-4h] [ebp-14Ch]
    jkMultiEntry3 v8; // [esp+8h] [ebp-140h] BYREF

    memset(&v8, 0, sizeof(v8));
    if ( stdComm_dword_8321F8 )
    {
        if ( stdComm_dword_8321F8 != 1 )
        {
            result = stdComm_dword_8321F8 - 2;
            if ( stdComm_dword_8321F8 != 2 )
                return result;
            g_submodeFlags |= 8;

            // Added
            stdBitmap_EnsureData(jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]);

            jkGui_SetModeMenu(jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]->palette);
            jkGuiMultiplayer_aElements4[1].wstr = jkStrings_GetUniStringWithFallback("GUINET_WAITHOSTSETTINGS");
            jkGuiMultiplayer_menu4.idkFunc = jkGuiMultiplayer_sub_4142C0;
            jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiMultiplayer_menu4, &jkGuiMultiplayer_aElements4[2]);
            v2 = jkGuiRend_DisplayAndReturnClicked(&jkGuiMultiplayer_menu4);
            jkGui_SetModeGame();
            if ( v2 == 1
              && jkGuiBuildMulti_ShowLoad(&jkGuiMultiplayer_mpcInfo, jkGuiMultiplayer_multiEntry.episodeGobName, jkGuiMultiplayer_multiEntry.mapJklFname, 0, jkGuiMultiplayer_multiEntry.maxRank, jkGuiMultiplayer_multiEntry.multiModeFlags & MULTIMODEFLAG_1000) == 1 )
            {
                sithMulti_InitTick(jkGuiMultiplayer_multiEntry.tickRateMs);
                jkMain_loadFile2(jkGuiMultiplayer_multiEntry.episodeGobName, jkGuiMultiplayer_multiEntry.mapJklFname);
                return 1;
            }
            goto LABEL_10;
        }
        if ( jkGuiNetHost_Show(&v8) != 1
          || (sithNet_scorelimit = v8.scoreLimit,
              sithNet_multiplayer_timelimit = v8.timeLimit,
              jkGuiBuildMulti_ShowLoad(&jkGuiMultiplayer_mpcInfo, v8.episodeGobName, v8.mapJklFname, 0, v8.maxRank, v8.multiModeFlags & MULTIMODEFLAG_1000) != 1) )
        {
LABEL_10:
            stdComm_CloseConnection();
            return -1;
        }
        v3 = sithMulti_CreatePlayer(
                 v8.serverName,
                 v8.wPassword,
                 v8.episodeGobName,
                 v8.mapJklFname,
                 v8.maxPlayers,
                 v8.sessionFlags,
                 v8.multiModeFlags,
                 v8.tickRateMs,
                 v8.maxRank);
        if ( v3 == 0x88770118 )
        {
            v7 = jkStrings_GetUniStringWithFallback("GUINET_USERCANCEL");
            v5 = jkStrings_GetUniStringWithFallback("GUINET_HOSTERROR");
            jkGuiDialog_ErrorDialog(v5, v7);
        }
        else
        {
            if ( !v3 )
            {
                jkMain_loadFile2(v8.episodeGobName, v8.mapJklFname);
                return 1;
            }
            v6 = jkStrings_GetUniStringWithFallback("GUINET_NOCONNECT");
            v4 = jkStrings_GetUniStringWithFallback("GUINET_HOSTERROR");
            jkGuiDialog_ErrorDialog(v4, v6);
        }
    }
    return -1;
}

void jkGuiMultiplayer_sub_4142C0(jkGuiMenu *pMenu)
{
    uint32_t v1; // eax

    if ( stdComm_dword_8321E0 )
    {
        v1 = stdPlatform_GetTimeMsec();
        if ( v1 > jkGuiMultiplayer_dword_5564F0 + 2000 )
        {
            jkGuiMultiplayer_dword_5564F0 = v1;
            DirectPlay_IdkSessionDesc(&jkGuiMultiplayer_multiEntry);
            if ( jkGuiMultiplayer_multiEntry.field_E0 )
            {
                jkGuiMultiplayer_checksumSeed = jkGuiMultiplayer_multiEntry.checksumSeed;
                pMenu->lastClicked = 1;
            }
        }
    }
}

int jkGuiMultiplayer_sub_413C80(Darray *pDarray, jkGuiElement *pElement, int a3)
{
    uint32_t v3; // esi
    sith_dplay_connection *v4; // edi
    int result; // eax

    jkGuiRend_DarrayFreeEntry(pDarray);
    v3 = 0;
    if ( jkGuiMultiplayer_numConnections )
    {
        v4 = jkGuiMultiplayer_aConnections;
        do
        {
            jkGuiRend_DarrayReallocStr(pDarray, v4->name, 0);
            ++v3;
            ++v4;
        }
        while ( v3 < jkGuiMultiplayer_numConnections );
    }
    jkGuiRend_AddStringEntry(pDarray, 0, 0);
    jkGuiRend_SetClickableString(pElement, pDarray);
    result = a3;
    pElement->selectedTextEntry = a3;
    return result;
}

int jkGuiMultiplayer_ShowWaitHostSettings()
{
    int v0; // esi
    void *v2; // [esp-4h] [ebp-8h]

    // Added
    stdBitmap_EnsureData(jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]);

    v2 = jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]->palette;
    g_submodeFlags |= 8u;
    jkGui_SetModeMenu(v2);
    jkGuiMultiplayer_aElements4[1].wstr = jkStrings_GetUniStringWithFallback("GUINET_WAITHOSTSETTINGS");
    jkGuiMultiplayer_menu4.idkFunc = jkGuiMultiplayer_sub_4142C0;
    jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiMultiplayer_menu4, &jkGuiMultiplayer_aElements4[2]);
    v0 = jkGuiRend_DisplayAndReturnClicked(&jkGuiMultiplayer_menu4);
    jkGui_SetModeGame();
    return v0;
}
