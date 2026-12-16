#include "jkGUIMain.h"

#include "General/stdBitmap.h"
#include "General/stdFont.h"
#include "Engine/rdMaterial.h" // TODO move tVBuffer
#include "stdPlatform.h"
#include "jk.h"
#include "Gui/jkGUIRend.h"
#include "Gui/jkGUI.h"
#include "World/jkPlayer.h"
#include "Main/jkStrings.h"
#include "General/stdFnames.h"
#include "General/Darray.h"
#include "Gui/jkGUITitle.h"
#include "Gui/jkGUISingleplayer.h"
#ifndef TARGET_NO_MULTIPLAYER_MENUS
#include "Gui/jkGUICoop.h"
#endif
#include "Gui/jkGUIMultiplayer.h"
#include "Gui/jkGUIDialog.h"
#include "Gui/jkGUIPlayer.h"
#include "Gui/jkGUISetup.h"
#include "Gui/jkGUIMods.h"
#include "Win95/stdComm.h"
#include "Win95/stdGdi.h"
#include "Win95/Windows.h"
#include "Main/Main.h"
#include "Main/jkMain.h"
#include "Main/jkRes.h"
#include "General/stdString.h"
#include "General/util.h"
#include "General/stdFnames.h"
#include "Main/sithCvar.h"
#include "stdPlatform.h"

// Added
extern int jkCredits_cdOverride;
static char16_t jkGuiMain_versionBuffer[64];

static int jkGuiMain_bIdk = 1;
#ifdef QOL_IMPROVEMENTS
static int jkGuiMain_keepProfileOnRestart;
#endif
static int jkGuiCutscenes_initted;

static int32_t jkGuiMain_listboxIdk[2] = {0xd, 0xe};

static jkGuiElement jkGuiMain_cutscenesElements[5] = {
    {ELEMENT_TEXT, 0, 5, "GUI_VIEWCUTSCENES", 3, {0, 50, 640, 60}, 1, 0, 0, 0, 0, 0, {0}, 0},
    {ELEMENT_LISTBOX, 1, 2, 0, 0, {160, 135, 320, 240}, 1, 0, 0, 0, 0, jkGuiMain_listboxIdk, {0}, 0},
    {ELEMENT_TEXTBUTTON, 1, 2, "GUI_OK", 3, {340, 400, 140, 40}, 1, 0, 0, 0, 0, 0, {0}, 0},
    {ELEMENT_TEXTBUTTON, -1, 2, "GUI_CANCEL", 3, {150, 400, 180, 40}, 1, 0, 0, 0, 0, 0, {0}, 0},
    {ELEMENT_END, 0, 0, 0, 0, {0}, 0, 0, 0, 0, 0, 0, {0}, 0}
};

static jkGuiMenu jkGuiMain_cutscenesMenu = {jkGuiMain_cutscenesElements, -1, 0xFFFF, 0xFFFF, 0xF, 0, 0, jkGui_stdBitmaps, jkGui_stdFonts, 0, 0, "thermloop01.wav", "thrmlpu2.wav", 0, 0, 0, 0, 0, 0};

enum jkGuiMainElement_t
{
    JKGUIMAIN_SINGLEPLAYER = 0,
    JKGUIMAIN_COOP         = 1,
    JKGUIMAIN_MULTIPLAYER  = 2,
    JKGUIMAIN_QUIT         = 3,
    JKGUIMAIN_CHOOSEPLAYER = 4,
    JKGUIMAIN_VIEWCUTSCENES= 5,
    JKGUIMAIN_SETUP        = 6,
    JKGUIMAIN_CREDITS      = 7,
#ifdef QOL_IMPROVEMENTS
    JKGUIMAIN_MODS         = 8,
    JKGUIMAIN_VERSION      = 9,
    JKGUIMAIN_COMMIT       = 10,
    JKGUIMAIN_END          = 11,
#else
    JKGUIMAIN_END          = 8,
#endif
};

static jkGuiElement jkGuiMain_elements[JKGUIMAIN_END + 1] = {
#ifndef TARGET_NO_MULTIPLAYER_MENUS
    {ELEMENT_TEXTBUTTON, 10, 5, "GUI_SINGLEPLAYER", 3, {0, 155, 640, 50}, 1, 0, 0, 0, 0, 0, {0}, 0},
    {ELEMENT_TEXTBUTTON, 18, 5, "GUIEXT_COOP_MENU", 3, {0, 205, 640, 50}, 1, 0, 0, 0, 0, 0, {0}, 0},
    {ELEMENT_TEXTBUTTON, 11, 5, "GUI_MULTIPLAYER",  3, {0, 255, 640, 50}, 1, 0, 0, 0, 0, 0, {0}, 0},
#else
    {ELEMENT_TEXTBUTTON, 10, 5, "GUI_SINGLEPLAYER", 3, {0, 220, 640, 60}, 1, 0, 0, 0, 0, 0, {0}, 0},
    {ELEMENT_TEXT,       18, 5, NULL,               3, {0, 0,   0,   0},  0, 0, 0, 0, 0, 0, {0}, 0},
    {ELEMENT_TEXT,       11, 5, NULL,               3, {0, 0,   0,   0},  0, 0, 0, 0, 0, 0, {0}, 0},
#endif
    {ELEMENT_TEXTBUTTON, 12, 5, "GUI_QUIT",         3, {0, 305, 640, 50}, 1, 0, 0, 0, 0, 0, {0}, 0},
    {ELEMENT_TEXTBUTTON, 14, 2, "GUI_CHOOSEPLAYER", 3, {20, 380, 150, 40}, 1, 0, 0, 0, 0, 0, {0}, 0},
    {ELEMENT_TEXTBUTTON, 15, 2, "GUI_VIEWCUTSCENES", 3, {250, 380, 150, 40}, 1, 0, 0, 0, 0, 0, {0}, 0},
    {ELEMENT_TEXTBUTTON, 13, 2, "GUI_SETUP", 3, {470, 380, 150, 40}, 1, 0, 0, 0, 0, 0, {0}, 0},
#ifdef QOL_IMPROVEMENTS
    {ELEMENT_TEXTBUTTON, 16, 2, "GUI_CREDITS", 3, {130, 430, 150, 40}, 1, 0, 0, 0, 0, 0, {0}, 0},
    {ELEMENT_TEXTBUTTON, 17, 2, u"Expansions & Mods", 3, {370, 430, 150, 40}, 1, 0, 0, 0, 0, 0, {0}, 0},
    {ELEMENT_TEXT,  0,  0,  NULL,  3, {560, 440, 70, 15},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXT,  0,  0,  NULL,  3, {560, 455, 70, 15},  1,  0,  0,  0,  0,  0, {0},  0},
#else
    {ELEMENT_TEXTBUTTON, 16, 2, "GUI_CREDITS", 3, {250, 420, 150, 40}, 1, 0, 0, 0, 0, 0, {0}, 0},
#endif
    {ELEMENT_END, 0, 0, 0, 0, {0}, 0, 0, 0, 0, 0, 0, {0}, 0}
};

static jkGuiMenu jkGuiMain_menu = {jkGuiMain_elements, -1, 0xFFFF, 0xFFFF, 0xF, 0, 0, jkGui_stdBitmaps, jkGui_stdFonts, 0, 0, "thermloop01.wav", "thrmlpu2.wav", 0, 0, 0, 0, 0, 0};

// MOTS altered
void jkGuiMain_Show()
{
    int v1; // esi
    char16_t *v2; // eax
    char16_t *v4; // [esp-4h] [ebp-Ch]

#ifdef JKGUI_SMOL_SCREEN
    for (int i = 0; i < JKGUIMAIN_END + 1; i++) {
        jkGuiMain_elements[i].rect = jkGuiMain_elements[i].rectOrig;
        jkGuiMain_elements[i].bIsSmolDirty = 1; 
    }
#endif

    if (!Main_bMotsCompat) {
#ifndef TARGET_NO_MULTIPLAYER_MENUS
        jkGuiMain_elements[JKGUIMAIN_SINGLEPLAYER].rect.y = 155;
        jkGuiMain_elements[JKGUIMAIN_SINGLEPLAYER].rect.height = 50;
        jkGuiMain_elements[JKGUIMAIN_COOP].rect.y = 205;
        jkGuiMain_elements[JKGUIMAIN_COOP].rect.height = 50;
        jkGuiMain_elements[JKGUIMAIN_MULTIPLAYER].rect.y = 255;
        jkGuiMain_elements[JKGUIMAIN_MULTIPLAYER].rect.height = 50;
        jkGuiMain_elements[JKGUIMAIN_QUIT].rect.y = 305;
        jkGuiMain_elements[JKGUIMAIN_QUIT].rect.height = 50;
#else
        jkGuiMain_elements[JKGUIMAIN_SINGLEPLAYER].rect.y = 220;
        jkGuiMain_elements[JKGUIMAIN_SINGLEPLAYER].rect.height = 60;
        jkGuiMain_elements[JKGUIMAIN_QUIT].rect.y = 280;
        jkGuiMain_elements[JKGUIMAIN_QUIT].rect.height = 60;
#endif
        jkGuiMain_elements[JKGUIMAIN_CHOOSEPLAYER].rect.y = 380;
        jkGuiMain_elements[JKGUIMAIN_VIEWCUTSCENES].rect.y = 380;
        jkGuiMain_elements[JKGUIMAIN_SETUP].rect.y = 380;
#ifdef QOL_IMPROVEMENTS
        jkGuiMain_elements[JKGUIMAIN_CREDITS].rect.y = 430;
        jkGuiMain_elements[JKGUIMAIN_MODS].rect.y = 430;
#else
        jkGuiMain_elements[JKGUIMAIN_CREDITS].rect.y = 420;
#endif
    }
    else {
#ifndef TARGET_NO_MULTIPLAYER_MENUS
        jkGuiMain_elements[JKGUIMAIN_SINGLEPLAYER].rect.y = 175;
        jkGuiMain_elements[JKGUIMAIN_SINGLEPLAYER].rect.height = 48;
        jkGuiMain_elements[JKGUIMAIN_COOP].rect.y = 225;
        jkGuiMain_elements[JKGUIMAIN_COOP].rect.height = 48;
        jkGuiMain_elements[JKGUIMAIN_MULTIPLAYER].rect.y = 275;
        jkGuiMain_elements[JKGUIMAIN_MULTIPLAYER].rect.height = 48;
        jkGuiMain_elements[JKGUIMAIN_QUIT].rect.y = 325;
        jkGuiMain_elements[JKGUIMAIN_QUIT].rect.height = 48;
#else
        jkGuiMain_elements[JKGUIMAIN_SINGLEPLAYER].rect.y = 220+25;
        jkGuiMain_elements[JKGUIMAIN_SINGLEPLAYER].rect.height = 60;
        jkGuiMain_elements[JKGUIMAIN_QUIT].rect.y = 280+25;
        jkGuiMain_elements[JKGUIMAIN_QUIT].rect.height = 60;
#endif
        jkGuiMain_elements[JKGUIMAIN_CHOOSEPLAYER].rect.y = 380+5;
        jkGuiMain_elements[JKGUIMAIN_VIEWCUTSCENES].rect.y = 380+5;
        jkGuiMain_elements[JKGUIMAIN_SETUP].rect.y = 380+5;
#ifdef QOL_IMPROVEMENTS
        jkGuiMain_elements[JKGUIMAIN_CREDITS].rect.y = 430;
        jkGuiMain_elements[JKGUIMAIN_MODS].rect.y = 430;
#else
        jkGuiMain_elements[JKGUIMAIN_CREDITS].rect.y = 420+5;
#endif
    }

#ifdef JKGUI_SMOL_SCREEN
    for (int i = 0; i < JKGUIMAIN_END + 1; i++) {
        jkGuiMain_elements[i].rect.y -= 60;
    }
    
#ifdef TARGET_NO_MULTIPLAYER_MENUS
    jkGuiMain_elements[JKGUIMAIN_SINGLEPLAYER].rect.y += 70; // Singleplayer
#endif
#ifdef QOL_IMPROVEMENTS
    jkGuiMain_elements[JKGUIMAIN_MODS].rect.height += 15; // Expansions & Mods
    jkGuiMain_elements[JKGUIMAIN_VERSION].rect.height += 10; // Version
    jkGuiMain_elements[JKGUIMAIN_COMMIT].rect.height += 10; // git hash
    jkGuiMain_elements[JKGUIMAIN_VERSION].rect.y += 20;
    jkGuiMain_elements[JKGUIMAIN_COMMIT].rect.y += 40; // git hash
    jkGuiMain_elements[JKGUIMAIN_COMMIT].rect.x -= 15;
#endif
    jkGui_SmolScreenFixup(&jkGuiMain_menu, 0);
#endif

#ifdef QOL_IMPROVEMENTS
    // Added: OpenJKDF2 version
    jkGuiMain_elements[JKGUIMAIN_VERSION].wstr = openjkdf2_waReleaseVersion;
    jkGuiMain_elements[JKGUIMAIN_COMMIT].wstr = openjkdf2_waReleaseCommitShort;
#endif

    // Added
    stdBitmap_EnsureData(jkGui_stdBitmaps[JKGUI_BM_BK_MAIN]);

    jkGui_SetModeMenu(jkGui_stdBitmaps[JKGUI_BM_BK_MAIN]->palette);
#ifdef QOL_IMPROVEMENTS
    if (!jkGuiMain_bIdk && !jkPlayer_bHasLoadedSettingsOnce &&
        (!jkPlayer_playerShortName[0] || !jkPlayer_ReadConf(jkPlayer_playerShortName)))
        jkGuiPlayer_ShowNewPlayer(1);
#endif
    if ( !jkGuiMain_bIdk || (jkGuiMain_bIdk = 0, jkGuiPlayer_ShowNewPlayer(1), !stdComm_dword_8321F8)
#ifndef TARGET_NO_MULTIPLAYER_MENUS 
        || jkGuiMultiplayer_Show2() != 1 
#endif
        )
    {
        if (Main_bMotsCompat) {
            jkGuiMain_elements[JKGUIMAIN_VIEWCUTSCENES].bIsVisible = Main_bDevMode; // MOTS added
        }
        else {
            jkGuiMain_elements[JKGUIMAIN_VIEWCUTSCENES].bIsVisible = 1;
        }

        do
        {
            if (g_should_exit) return; // Added

            jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiMain_menu, &jkGuiMain_elements[JKGUIMAIN_QUIT]);
            v1 = jkGuiRend_DisplayAndReturnClicked(&jkGuiMain_menu);
            switch ( v1 )
            {
                case 10:
                    v1 = jkGuiSingleplayer_Show();
                    break;
#ifndef TARGET_NO_MULTIPLAYER_MENUS
                case 18:
                    v1 = jkGuiCoop_Show();
                    break;
                case 11:
                    v1 = jkGuiMultiplayer_Show();
                    break;
#endif
                case 12:
                    v4 = jkStrings_GetUniStringWithFallback("GUI_QUITCONFIRM_Q");
                    v2 = jkStrings_GetUniStringWithFallback("GUI_QUITCONFIRM");
                    if ( !jkGuiDialog_YesNoDialog(v2, v4) )
                        goto LABEL_12;

                    // TODO proper shutdown?
#ifdef WIN32_BLOBS
                    jk_PostMessageA(stdGdi_GetHwnd(), 16, 0, 0);
#else
                    sithCvar_SaveGlobals();
#ifdef QOL_IMPROVEMENTS
                    if (jkPlayer_bHasLoadedSettingsOnce && jkPlayer_playerShortName[0])
#endif
                        jkPlayer_WriteConf(jkPlayer_playerShortName);
                    g_should_exit = 1;
                    //exit(0);
                    return;
#endif
                    break;
                case 13:
                    jkGuiSetup_Show();
                    v1 = -1;
                    break;
                case 14:
                    jkGuiPlayer_ShowNewPlayer(0);
LABEL_12:
                    v1 = -1;
                    break;
                case 15:
                    jkMain_SwitchTo12();
                    break;
                case 16:
                    jkCredits_cdOverride = 1; // Added: Simulate disk 1 in menu for jkCredits
                    jkMain_SwitchTo13();
                    break;
#ifdef QOL_IMPROVEMENTS
                case 17:
                    jkGuiMods_Show();
                    v1 = -1;
                    break;
#endif
                default:
                    break;
            }
        }
        while ( v1 == -1 );
    }
    jkGui_SetModeGame();
}

void jkGuiMain_ShowCutscenes()
{
    char *v0; // ebx
    char *v1; // ebp
    char *v2; // edx
    char16_t *v3; // eax
    int v4; // eax
    const char *v5; // eax
    const char *v6; // eax
    int v7; // esi
    void *i; // eax
    int v9; // [esp+10h] [ebp-15Ch]
    Darray darray; // [esp+14h] [ebp-158h] BYREF
    char16_t v11[64]; // [esp+2Ch] [ebp-140h] BYREF // Added: was char -- %s in this codebase's tiny-printf reads a wide char16_t*, so a narrow buffer here produced garbage
    char v12[256]; // [esp+6Ch] [ebp-100h] BYREF

    if ( !jkGuiCutscenes_initted )
        jkGui_InitMenu(&jkGuiMain_cutscenesMenu, jkGui_stdBitmaps[JKGUI_BM_BK_SETUP]);
    jkGuiCutscenes_initted = 1;

    // Added
    stdBitmap_EnsureData(jkGui_stdBitmaps[JKGUI_BM_BK_MAIN]);
    
    jkGui_SetModeMenu(jkGui_stdBitmaps[JKGUI_BM_BK_MAIN]->palette);
    jkGuiRend_DarrayNewStr(&darray, 32, 1);
    if ( !jkPlayer_ReadConf(jkPlayer_playerShortName) )
    {
        stdString_SafeWStrCopy(v11, jkPlayer_playerShortName, 32); // Added: keep wide -- %s wants char16_t*
        Windows_ErrorMsgboxWide("ERR_CANNOT_SET_PLAYER %s", v11);
    }
    
    jkGuiMain_PopulateCutscenes(&darray, &jkGuiMain_cutscenesElements[1]);
    do
    {
        while ( 1 )
        {
            jkGuiRend_MenuSetReturnKeyShortcutElement(&jkGuiMain_cutscenesMenu, &jkGuiMain_cutscenesElements[2]);
            jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiMain_cutscenesMenu, &jkGuiMain_cutscenesElements[3]);
            v4 = jkGuiRend_DisplayAndReturnClicked(&jkGuiMain_cutscenesMenu);
            if ( v4 != 1 )
                break;

            // Added: Moved these up
            v5 = (const char *)jkGuiRend_GetId(&darray, jkGuiMain_cutscenesElements[1].selectedTextEntry);
            snprintf(v12, 256, "video%c%s", '\\', v5); // Added: sprintf -> snprintf
            if ( util_FileExists(v12) || jkRes_LoadCD(jkPlayer_aCutsceneVal[jkGuiMain_cutscenesElements[1].selectedTextEntry]) ) // Added: Don't need a CD switch if it exists.
            {
                // Added: move up
                //v5 = (const char *)jkGuiRend_GetId(&darray, jkGuiMain_cutscenesElements[1].selectedTextEntry);
                //snprintf(v12, 256, "video%c%s", '\\', v5); // Added: sprintf -> snprintf
                if ( util_FileExists(v12) )
                {
                    jkMain_SwitchTo4(v12);
                    goto LABEL_17;
                }
                v6 = (const char *)jkGuiRend_GetId(&darray, jkGuiMain_cutscenesElements[1].selectedTextEntry);
                stdPrintf(pHS->errorPrint, ".\\Gui\\jkGUIMain.c", 297, "Cannot find cutscene '%s'.\n", v6);
            }
        }
    }
    while ( v4 != -1 );
    jkMain_MenuReturn();
LABEL_17:
    v7 = 0;
    for ( i = (void *)jkGuiRend_GetId(&darray, 0); i; i = (void *)jkGuiRend_GetId(&darray, v7) )
    {
        JK_FREE(i);
        ++v7;
    }
    jkGui_SetModeGame();
}

void jkGuiMain_Startup()
{
    stdPlatform_Printf("OpenJKDF2: %s\n", __func__); // Added
    
    jkGui_InitMenu(&jkGuiMain_menu, jkGui_stdBitmaps[JKGUI_BM_BK_MAIN]);
#ifndef TARGET_NO_MULTIPLAYER_MENUS
    jkGuiCoop_Startup();
#endif

    // Added: clean reset
#ifdef QOL_IMPROVEMENTS
    jkGuiMain_bIdk = !jkGuiMain_keepProfileOnRestart;
    jkGuiMain_keepProfileOnRestart = 0;
#else
    jkGuiMain_bIdk = 1;
#endif
}

void jkGuiMain_Shutdown()
{
    stdPlatform_Printf("OpenJKDF2: %s\n", __func__); // Added

    // Added: clean reset
#ifndef TARGET_NO_MULTIPLAYER_MENUS
    jkGuiCoop_Shutdown();
#endif
    jkGuiCutscenes_initted = 0;
#ifdef QOL_IMPROVEMENTS
    jkGuiMain_keepProfileOnRestart = openjkdf2_restartMode == OPENJKDF2_RESTART_PATH;
#endif
}

void jkGuiMain_PopulateCutscenes(Darray *list, jkGuiElement *element)
{
    char* v2;
    char *v3; // ebx
    char16_t *v5; // eax
    int v6; // [esp+4h] [ebp-44h]
    char key[64]; // [esp+8h] [ebp-40h] BYREF

    v2 = jkPlayer_cutscenePath;
    for (v6 = 0; v6 < jkPlayer_setNumCutscenes; v6++)
    {
        v3 = _strcpy((char *)JK_ALLOC(_strlen(v2) + 1), v2);
        stdFnames_CopyShortName(key, 64, v3); // TODO aaaaaaa ??? disassembly was wrong?
        jkGuiTitle_sub_4189A0(key);
        v5 = jkStrings_GetUniString(key);
        jkGuiRend_DarrayReallocStr(list, v5, (intptr_t)v3);
        v2 += 32;
    }
    jkGuiRend_AddStringEntry(list, 0, 0);
    jkGuiRend_SetClickableString(element, list);
    element->selectedTextEntry = 0;
}

void jkGuiMain_FreeCutscenes(Darray *a1)
{
    int v1; // esi
    void *i; // eax

    v1 = 0;
    for ( i = (void *)jkGuiRend_GetId(a1, 0); i; i = (void *)jkGuiRend_GetId(a1, v1) )
    {
        JK_FREE(i);
        ++v1;
    }
}
