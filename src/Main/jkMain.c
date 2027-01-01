#include "jkMain.h"

#include "../jk.h"
#include "Engine/rdroid.h"
#include "Main/sithMain.h"
#include "Devices/sithControl.h"
#include "Devices/sithSoundMixer.h"
#include "Dss/sithGamesave.h"
#include "Engine/sithCamera.h"
#include "Dss/sithMulti.h"
#include "Engine/sithRender.h"
#include "Engine/sithCamera.h"
#include "Gameplay/sithTime.h"
#include "Gameplay/jkRoleplay.h"
#include "Gameplay/jkCoop.h"
#include "Gameplay/jkCoopLoadout.h"
#include "Gameplay/jkCoopReached.h"
#include "Main/jkSmack.h"
#include "Main/jkGame.h"
#include "Main/stdCapture.h"
#include "Main/Main.h"
#include "Main/jkCredits.h"
#include "Main/jkCutscene.h"

#include "Main/jkHudInv.h"
#include "Main/jkHud.h"
#include "Main/jkHudScope.h"
#include "Main/jkHudCameraView.h"
#include "Main/jkDev.h"
#include "Main/jkEpisode.h"
#include "Main/jkRes.h"
#include "Main/jkStrings.h"
#include "Gui/jkGUIRend.h"
#include "Gui/jkGUI.h"
#include "Gui/jkGUIMultiTally.h"
#include "Gui/jkGUIForce.h"
#include "Gui/jkGUIMain.h"
#include "Gui/jkGUITitle.h"
#include "Gui/jkGUIDialog.h"
#include "Gui/jkGUIEsc.h"
#include "Gui/jkGUISingleplayer.h"
#include "Gui/jkGUISingleTally.h"
#include "Gui/jkGUIMultiplayer.h"
#include "Gui/jkGUIDisplay.h"
#include "World/jkPlayer.h"
#include "Dw/dwMain.h"
#include "Indy/indyGame.h"
#if defined(QOL_IMPROVEMENTS) && defined(PLATFORM_JKZONE)
#include "Platform/Networking/JKZone/stdComm_JKZone.h" // Added: JK Zone games
#include "Platform/Networking/JKZone/jkzone_level.h"
static int jkMain_JKZoneFollowLevel(void); // Added: the next level the host named
#endif
#include "Gameplay/jkSaber.h"
#include "World/sithWorld.h"
#include "Platform/stdControl.h"
#include "Platform/std3D_scene.h"
#include "Win95/Windows.h"
#include "Win95/Video.h"
#include "Win95/stdComm.h"
#include "Win95/stdDisplay.h"
#include "Win95/Window.h"
#include "General/util.h"
#include "General/stdBitmap.h"
#include "General/stdPalEffects.h"
#include "General/stdString.h"
#include "World/jkPlayer.h"
#include "Dss/jkDSS.h"
#include "stdPlatform.h"

#if defined(TARGET_RETRO_HOMEBREW)
#define TICKRATE_MS (0) // no cap
#elif defined(QOL_IMPROVEMENTS)
#define TICKRATE_MS (jkPlayer_fpslimit ? 1000 / jkPlayer_fpslimit : 0) // no cap
#else
#define TICKRATE_MS (20) // 50fps
#endif

char jkMain_aLevelJklFnameMots[128];
char jkMain_motsIdk[128];

jkEpisodeEntry* jkMain_pEpisodeEnt = NULL;
jkEpisodeEntry* jkMain_pEpisodeEnt2 = NULL;

// Added: Track whether the level being loaded is a cinematic JKL.
int jkMain_bLoadingCinematicJkl = 0;
static char jkMain_pendingCoopSave[128];
// Added: Track standalone videos launched through Debug Play.
static int jkMain_bDebugVideoPlayback = 0;

static jkGuiStateFuncs jkMain_aGuiStateFuncs[16] = {
    {0,  0,  0},
    {jkMain_VideoShow, jkMain_VideoTick, jkMain_VideoLeave},
    {jkMain_TitleShow, jkMain_TitleTick, jkMain_TitleLeave},
    {jkMain_MainShow, jkMain_MainTick, jkMain_MainLeave},
    {jkMain_VideoShow, jkMain_VideoTick, jkMain_VideoLeave},
    {jkMain_GameplayShow, jkMain_GameplayTick, jkMain_GameplayLeave},
    {jkMain_EscapeMenuShow, jkMain_EscapeMenuTick, jkMain_EscapeMenuLeave},
    {jkMain_CdSwitchShow,  0,  0},
    {jkMain_VideoShow, jkMain_VideoTick, jkMain_VideoLeave},
    {jkMain_EndLevelScreenShow, jkMain_EndLevelScreenTick, jkMain_EndLevelScreenLeave},
    {jkMain_VideoShow, jkMain_VideoTick, jkMain_VideoLeave},
    {jkMain_ChoiceShow, jkMain_ChoiceTick, jkMain_ChoiceLeave},
    {jkMain_CutsceneShow, jkMain_CutsceneTick, jkMain_CutsceneLeave},
    {jkMain_CreditsShow, jkMain_CreditsTick, jkMain_CreditsLeave},
    {jkMain_UnkShow, jkMain_UnkTick, jkMain_UnkLeave},
    {jkMain_VideoShow, jkMain_VideoTick, jkMain_VideoLeave}, // MOTS added
};

void jkMain_Startup()
{
    jkPlayer_Startup();
    jkPlayer_InitForceBins();
    jkCoop_Startup();
    jkMain_bInit = 1;
}

void jkMain_Shutdown()
{
    jkCoop_Shutdown();
    jkPlayer_Shutdown();
    sithClose();

    // Added: memleak
    if ( jkEpisode_mLoad.paEntries )
    {
        JK_FREE(jkEpisode_mLoad.paEntries);
        jkEpisode_mLoad.paEntries = 0;
    }

    // Added: prevent UAF
    jkMain_pEpisodeEnt = NULL;
    jkMain_pEpisodeEnt2 = NULL;

    jkMain_bInit = 0;
}

// TODO merge SDL2 in
#if !defined(SDL2_RENDER) && !defined(TARGET_RETRO_HOMEBREW)
int jkMain_SetVideoMode()
{
    signed int result; // eax
    char16_t *v1; // eax
    char16_t *v2; // eax
    char16_t *v3; // [esp-4h] [ebp-10h]
    char16_t *v4; // [esp-4h] [ebp-10h]

    if ( jkGame_isDDraw )
        return 0;
    jkPlayer_Open();
    if ( Video_SetVideoDesc(sithWorld_g_pCurrentWorld->colormaps->colors) )
        goto LABEL_12;
    if ( !sithNet_isMulti )
    {
        jkMain_bInModalGui = 1;
        sithControl_Close();
        v3 = jkStrings_GetUniStringWithFallback("ERR_CHANGING_VIDEO_DESC");
        v1 = jkStrings_GetUniStringWithFallback("ERR_CHANGING_VIDEO_MODE");
        jkGuiDialog_ErrorDialog(v1, v3);
        sithControl_Open();
        jkMain_bInModalGui = 0;
    }
    _memcpy(&Video_modeStruct, &Video_modeStruct2, sizeof(Video_modeStruct));
    jkGuiDisplay_sub_4149C0();
    if ( Video_SetVideoDesc(sithWorld_g_pCurrentWorld->colormaps->colors) )
    {
LABEL_12:
        Windows_InitGdi(stdDisplay_pCurDevice->video_device[0].windowedMaybe);
        jkGame_isDDraw = 1;
        result = 1;
    }
    else
    {
        jkPlayer_Close();
        if ( sithControl_IsOpen() )
            sithControl_Close();
        if ( jkGuiRend_menuNestDepth )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = 3;
        v4 = jkStrings_GetUniStringWithFallback("ERR_CHANGING_VIDEO_ABORT");
        v2 = jkStrings_GetUniStringWithFallback("ERR_CHANGING_VIDEO_MODE");
        jkGuiDialog_ErrorDialog(v2, v4);
        result = 0;
    }
    return result;
}
#endif

void jkMain_SetVideoModeGdi()
{
    if ( jkGame_isDDraw )
    {
        Windows_ShutdownGdi();
        Video_SwitchToGDI();
        jkPlayer_Close();
        jkGame_isDDraw = 0;
    }
}

void jkMain_InitPlayerThings()
{
    jkPlayer_InitThings();
}

int jkMain_SwitchTo5_2()
{
    signed int result; // eax

    result = 1;
    jkSmack_gameMode = 4;
    jkPlayer_bLoadingSomething = 1;
    if ( jkGuiRend_menuNestDepth )
        jkGuiRend_bStateChangePending = 1;
    jkSmack_stopTick = 1;
    jkSmack_nextGuiState = 5;
    return result;
}

int jkMain_SwitchTo5(char *pJklFname)
{
    signed int result; // eax

    _strncpy(jkMain_aLevelJklFname, pJklFname, 0x7Fu);
    jkMain_aLevelJklFname[127] = 0;
    jkSmack_gameMode = 3;
    result = 1;
    if ( jkGuiRend_menuNestDepth )
        jkGuiRend_bStateChangePending = 1;
    jkSmack_stopTick = 1;
    jkSmack_nextGuiState = 5;
    return result;
}

// MOTS altered
void jkMain_GuiAdvance()
{
    unsigned int v1; // esi
    int v3; // esi
    int v4; // esi
    void (__cdecl *v5)(int, int); // ecx
    void (__cdecl *v7)(int, int); // ecx
    void (__cdecl *v8)(int); // ecx

    // Added: Droidworks mode replaces the jk app layer wholesale
    if (Main_bDroidWorks) {
        dwMain_GuiAdvance();
        return;
    }
#ifdef OPENJEDAII_INDY_DESKTOP
    if (Main_bIndy) {
        ojIndyGame_Advance();
        return;
    }
#endif

    if ( !g_app_suspended )
    {
        if ( jkMain_bAppResumed )
            stdControl_SetActivation(0);
        if ( jkMain_bLevelActive )
        {
            if ( sithNet_isMulti && !jkMain_bInModalGui)
            {
                v1 = stdPlatform_GetTimeMsec();
                
                if (v1 > jkMain_lastTickMs + TICKRATE_MS)
                {
                    jkMain_lastTickMs = v1;
                    if (!sithUpdate()) return;
                }
                
                if ( g_sithMode == 5 )
                {
                    if ( jkGuiRend_menuNestDepth )
                        jkGuiRend_bStateChangePending = 1;
                    jkSmack_stopTick = 1;
                    jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
                    jkMain_bAppResumed = 0;
                    return;
                }
                if ( sithMulti_bTimelimitMet )
                {
                    sithMulti_bTimelimitMet = 0;
                    if ( sithNet_isServer )
                        jkDSS_SendEndLevel();
                }
                if ( sithMain_bEndLevel )
                {
                    sithMain_bEndLevel = 0;
                    if (Main_bMotsCompat)
                        jkPlayer_idkEndLevel(); // MOTS added
                    jkMain_EndLevel(sithMulti_IsCoop() ? jkCoop_GetPendingEndLevelPath() : 1);
                }
                jkPlayer_nullsub_1(&playerThings[playerThingIdx]);
                jkGame_dword_552B5C += stdPlatform_GetTimeMsec() - v1;
                v3 = stdPlatform_GetTimeMsec();
                if ( g_app_suspended && jkSmack_currentGuiState != 6 ) {
#if defined(SDL2_RENDER) || defined(TARGET_RETRO_HOMEBREW)
                    if (jkMain_lastTickMs == v1)
#endif
                    jkGame_Update();
                }
                jkGame_updateMsecsTotal += stdPlatform_GetTimeMsec() - v3;
            }
        }
        jkMain_bAppResumed = 0;
        return;
    }

    if ( !jkMain_bAppResumed )
    {
        switch ( jkSmack_currentGuiState )
        {
            case JK_GAMEMODE_VIDEO:
            case JK_GAMEMODE_VIDEO2:
            case JK_GAMEMODE_VIDEO3:
            case JK_GAMEMODE_VIDEO4:
            case JK_GAMEMODE_MOTS_CUTSCENE: // MOTS added
                jkCutscene_PauseShow(0);
                break;
            case JK_GAMEMODE_GAMEPLAY:
                stdControl_SetActivation(1);
                jkGame_ddraw_idk_palettes();
                break;
            default:
                break;
        }
        stdControl_Flush();
        jkMain_bAppResumed = 1;
    }
    if ( jkSmack_stopTick && !jkGuiRend_menuNestDepth )
    {
        jkGuiRend_bStateChangePending = 0;
        v4 = jkSmack_currentGuiState;
        v5 = jkMain_aGuiStateFuncs[jkSmack_currentGuiState].leaveFunc;
        if ( v5 )
            v5(jkSmack_currentGuiState, jkSmack_nextGuiState);
        //jk_printf("leave %u\n", jkSmack_currentGuiState);

        jkSmack_stopTick = 0;
        jkSmack_currentGuiState = jkSmack_nextGuiState;
        v7 = jkMain_aGuiStateFuncs[jkSmack_nextGuiState].showFunc;
        if ( !v7 )
            goto LABEL_35;
        //jk_printf("show %u\n", jkSmack_currentGuiState);
        v7(jkSmack_nextGuiState, v4);
        //jk_printf("showed %u\n", jkSmack_currentGuiState);
    }
LABEL_35:
    if ( !jkSmack_stopTick )
    {
        //jk_printf("tick %u %x\n", jkSmack_currentGuiState, jkMain_aGuiStateFuncs[jkSmack_currentGuiState].tickFunc);
        v8 = jkMain_aGuiStateFuncs[jkSmack_currentGuiState].tickFunc;
        if ( v8 )
            v8(jkSmack_currentGuiState);
    }
}

void jkMain_EscapeMenuShow(int a1, int a2)
{
    if ( !sithNet_isMulti ){
        sithTime_Pause();
    }

    // Added
    stdBitmap_EnsureData(jkGui_stdBitmaps[JKGUI_BM_BK_ESC]);
    
    jkGui_SetModeMenu(jkGui_stdBitmaps[JKGUI_BM_BK_ESC]->palette);
    jkGuiEsc_Show();
}

void jkMain_EscapeMenuTick(int a2)
{
    unsigned int v1; // esi
    int v3; // esi

    if (!sithNet_isMulti) {
        return;
    }

    if (jkMain_bInModalGui) {
        return;
    }
    
    if (!jkMain_bLevelActive) {
        return;
    }

    v1 = stdPlatform_GetTimeMsec();
    
    if (v1 > jkMain_lastTickMs + TICKRATE_MS)
    {
        jkMain_lastTickMs = v1;
        if (sithUpdate()) return;
    }
    
    if ( g_sithMode == 5 )
    {
        if ( jkGuiRend_menuNestDepth )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
    }
    else
    {
        if ( sithMulti_bTimelimitMet )
        {
            sithMulti_bTimelimitMet = 0;
            if ( sithNet_isServer )
                jkDSS_SendEndLevel();
        }
        if ( sithMain_bEndLevel )
        {
            sithMain_bEndLevel = 0;
            if (Main_bMotsCompat)
                jkPlayer_idkEndLevel(); // MOTS added
            jkMain_EndLevel(sithMulti_IsCoop() ? jkCoop_GetPendingEndLevelPath() : 1);
        }
        jkPlayer_nullsub_1(&playerThings[playerThingIdx]);
        jkGame_dword_552B5C += stdPlatform_GetTimeMsec() - v1;
        v3 = stdPlatform_GetTimeMsec();
        if ( g_app_suspended && a2 != 6 ) {
#ifdef SDL2_RENDER
        if (jkMain_lastTickMs == v1)
#endif
            jkGame_Update();
        }
        jkGame_updateMsecsTotal += stdPlatform_GetTimeMsec() - v3;
    }
}

// MOTS altered
void jkMain_EscapeMenuLeave(int a2, int a3)
{
    int v3; // eax
    int bCoop = sithMulti_IsCoop(); // Added: not known any more once the game is left

    if ( !sithNet_isMulti )
        sithTime_Resume();

    // MOTS added
    if ( a3 != JK_GAMEMODE_GAMEPLAY && a3 != JK_GAMEMODE_MOTS_CUTSCENE)
    {
        if ( a3 == JK_GAMEMODE_ESCAPE )
        {
            stdControl_SetActivation(0);
            sithSoundMixer_StopAll();
        }
        if ( jkGame_isDDraw )
        {
            Windows_ShutdownGdi();
            Video_SwitchToGDI();
            jkPlayer_Close();
            jkGame_isDDraw = 0;
        }
        if ( a3 != JK_GAMEMODE_ESCAPE && jkMain_bInit )
        {
            jkPlayer_Shutdown();
            sithClose();
            jkMain_bInit = 0;
            jkMain_bLevelActive = 0;
        }
        if ( sithNet_isMulti && a3 != JK_GAMEMODE_ESCAPE )
        {
            jkMain_bLevelActive = 0;
            if ( a3 == 3 ) {
                // MOTS added
                if (Main_bMotsCompat) {
                    sithMulti_LobbyMessage();
                }
                sithMulti_Shutdown();
            }
            else {
                sithMulti_LobbyMessage();
            }
            if ( sithNet_isServer )
                DirectPlay_SetSessionFlagidk(0);
            if ( !sithMulti_IsCoop() || a3 == JK_GAMEMODE_MAIN )
            {
                jkMain_bInModalGui = 1;
                v3 = jkGuiMultiTally_ShowOf(sithNet_isMulti, bCoop);
                jkMain_bInModalGui = 0;
                if ( v3 == -1 )
                {
                    sithMulti_Shutdown();
                    if ( jkGuiRend_menuNestDepth )
                        jkGuiRend_bStateChangePending = 1;
                    jkSmack_stopTick = 1;
                    jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
                }
            }
        }
    }
    jkGui_SetModeGame();
}


// MOTS altered
void jkMain_EndLevelScreenShow(int a1, int a2)
{
    stdControl_SetActivation(0); // Added

    if ( sithMulti_IsCoop() )
    {
        jkCoop_IntermissionBegin(JK_COOP_STEP_RESULTS, JK_COOP_STAGE_TALLY);
        int tallyRet = Main_bHeadless ? 1 : jkGuiSingleTally_Show();
        if ( tallyRet != -1 )
        {
            if ( sithPlayer_GetInvItemAmount(SITHBIN_NEW_STARS) > 0.0 || sithPlayer_GetInvItemAmount(SITHBIN_SPEND_STARS) > 0.0 )
            {
                jkCoop_SetLocalReady(0, JK_COOP_STAGE_FORCE);
                if ( Main_bMotsCompat )
                    jkPlayer_idkEndLevel();
                if ( !Main_bHeadless && jkGuiForce_Show(1, 0.0, jkMain_dword_552B98, 0, 0, 1) == -1 )
                {
                    jkCoop_IntermissionEnd();
                    sithMulti_Shutdown();
                    if ( jkGuiRend_menuNestDepth )
                        jkGuiRend_bStateChangePending = 1;
                    jkSmack_stopTick = 1;
                    jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
                    return;
                }
            }
            jkCoopLoadout_Keep();
            if ( jkCoop_RunIntermissionReady(0) )
            {
                jkCoop_IntermissionEnd();
                jkMain_StartNextLevelInEpisode(0, 1);
                return;
            }
        }
        jkCoop_IntermissionEnd();
        sithMulti_Shutdown();
        if ( jkGuiRend_menuNestDepth )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
        return;
    }

    // Ordinary matches already showed the multiplayer scores. The single-player
    // tally has no countdown and would stall MotS until each player clicked.
    if (jkEpisode_mLoad.type != JK_EPISODE_SINGLEPLAYER && jkSmack_gameMode == 2)
    {
        jkMain_StartNextLevelInEpisode(0, 1);
        return;
    }

    if (!Main_bMotsCompat) {
        if (jkGuiSingleTally_Show() != -1
            && ((sithPlayer_GetInvItemAmount(SITHBIN_NEW_STARS) <= 0.0
                 && sithPlayer_GetInvItemAmount(SITHBIN_SPEND_STARS) <= 0.0)
                || jkGuiForce_Show(1, 0.0, jkMain_dword_552B98, 0, 0, 1) != -1))
        {
            jkMain_StartNextLevelInEpisode(0, 1);
            return;
        }
    }
    else 
    { 
        // Added: a match has shown its scores by now, and goes on from there, as in
        // JKM.EXE (0x404780) and in Jedi Knight above. The single-player screen has
        // no countdown, so the next level waited for the host to click it away.
        if ( jkEpisode_mLoad.type != JK_EPISODE_SINGLEPLAYER && jkSmack_gameMode == 2 )
        {
            jkMain_StartNextLevelInEpisode(0, 1);
            return;
        }

        // MOTS added
        if (jkGuiSingleTally_Show() != -1) {
            if (sithPlayer_GetInvItemAmount(SITHBIN_NEW_STARS) <= 0.0 && sithPlayer_GetInvItemAmount(SITHBIN_SPEND_STARS) <= 0.0) {
                jkMain_StartNextLevelInEpisode(0, 1);
                return;
            }

            jkPlayer_idkEndLevel();
            if (jkGuiForce_Show(1, 0.0, jkMain_dword_552B98, 0, 0, 1) != -1) {
                jkMain_StartNextLevelInEpisode(0, 1);
                return;
            }
        }
    }

    if ( jkGuiRend_menuNestDepth )
        jkGuiRend_bStateChangePending = 1;
    jkSmack_stopTick = 1;
    jkSmack_nextGuiState = 3;
    return;
}

void jkMain_EndLevelScreenTick(int a1)
{
    ;
}

void jkMain_EndLevelScreenLeave(int a1, int a2)
{
    ;
}

void jkMain_GameplayShow(int a1, int a2)
{
    signed int level_loaded; // esi
    signed int v3; // eax
    char16_t *v4; // eax
    DWORD v5; // eax
    char16_t *v6; // [esp-4h] [ebp-Ch]

    level_loaded = 0;
    std3D_sceneResetHistory(std3D_sceneGetCurrentFrame());

    // MOTS added something here TODO
    if (a2 == JK_GAMEMODE_MOTS_CUTSCENE) {
        stdString_SafeStrCopy(jkMain_aLevelJklFname,jkMain_aLevelJklFnameMots, 128);
    }
    else if ( a2 == JK_GAMEMODE_ESCAPE )
    {
        sithSoundMixer_ResumeAll();
        sithSoundMixer_ResumeMusic(1);
#ifdef SDL2_RENDER
        jkGame_isDDraw = 0;
        Window_RemoveMsgHandler(Windows_GdiHandler);
#endif
    }
    else if ( jkSmack_gameMode == JK_GAMEMODE_VIDEO2 )
    {
        jkPlayer_Startup();
        jkPlayer_InitForceBins();
        jkMain_bInit = 1;
        jkPlayer_InitSaber();
        sithOpenPostProcess();
    }
    else {
        // MOTS added
        jkMain_motsIdk[0] = 0;

        if ( jkSmack_gameMode == 1 )
        {
            jkGui_copies_string(gamemode_1_str);
            jkGuiTitle_ShowLoading(gamemode_1_str, 0);
        }
        else
        {
#if defined(QOL_IMPROVEMENTS) && defined(PLATFORM_JKZONE)
            // Added: the next level the JK Zone game's host named
            if ( jkSmack_gameMode == 2 )
                jkMain_JKZoneFollowLevel();
#endif
            jkGui_copies_string(jkMain_aLevelJklFname);
            jkGuiTitle_ShowLoading(jkMain_aLevelJklFname, 0);
        }

        // MOTS added:
        // jkEpisode_Shutdown
        v3 = 0; // Added
        if ( jkSmack_gameMode == 0)
        {
#ifdef JKM_DSS
            jkPlayer_SetAmmoMaximums(0);
#endif
            v3 = sithMain_Mode1Init(jkMain_aLevelJklFname);
        }
        else if ( jkSmack_gameMode == 1 )
        {
#ifdef JKM_DSS
            jkPlayer_SetAmmoMaximums(0);
#endif
            v3 = sithGamesave_Restore(jkMain_aLevelJklFname, 0, 1);
        }
        else if ( jkSmack_gameMode == 2 )
        {
            if ( sithMulti_IsCoop() )
            {
                jkCoop_UseSessionDifficulty();
                jkCoopLoadout_Load(&jkEpisode_mLoad, jkEpisode_GetCurrentEpisodeEntry(&jkEpisode_mLoad));
            }
#ifdef JKM_DSS
            jkPlayer_SetAmmoMaximums(sithMulti_IsCoop() ? 0 : jkPlayer_personality);
#endif
#if defined(QOL_IMPROVEMENTS) && defined(PLATFORM_JKZONE)
            // Added: not the level by that name in the episode we still have
            if ( jkZoneLevel_ErrorText()[0] )
                v3 = 0;
            else
#endif
            v3 = sithOpenMulti(jkMain_aLevelJklFname);
        }

        level_loaded = v3;
        jkGuiTitle_LoadingFinalize();
        // Added: Clear cinematic JKL status after loading.
        jkMain_bLoadingCinematicJkl = 0;
        if ( !level_loaded )
        {
            jkMain_pendingCoopSave[0] = 0;
            if ( jkGame_isDDraw )
            {
                Windows_ShutdownGdi();
                Video_SwitchToGDI();
                jkPlayer_Close();
                jkGame_isDDraw = 0;
            }
            if ( jkGuiRend_menuNestDepth )
                jkGuiRend_bStateChangePending = 1;
            jkSmack_stopTick = 1;
            jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
            v6 = jkStrings_GetUniStringWithFallback("ERR_CANNOT_LOAD_LEVEL");
            v4 = jkStrings_GetUniStringWithFallback("ERROR");
#if defined(QOL_IMPROVEMENTS) && defined(PLATFORM_JKZONE)
            // Added: the JK Zone game's host went on to a level this game
            // couldn't get
            if ( jkZoneLevel_ErrorText()[0] )
            {
                static char16_t wMsg[256];
                stdString_SafeWStrCopy(wMsg, jkZoneLevel_ErrorText(), 256);
                v6 = wMsg;
                jkZoneLevel_ClearError();
            }
#endif
            jkGuiDialog_ErrorDialog(v4, v6);
            return;
        }

        // Added: Reset crouch toggle when entering a newly loaded level.
        sithControl_ResetCrouchToggle();

        // MOTS added:
        //sithWorld_GetMemoryUsage(sithWorld_g_pCurrentWorld,local_44,local_88);

        if ( !sithNet_isMulti )
        {
            jkPlayer_Startup();
            jkPlayer_InitForceBins();
            jkMain_bInit = 1;
            if ( jkSmack_gameMode == 2 || !jkSmack_gameMode )
            {
                sithCamera_ResetAllCameras();
                jkPlayer_InitSaber();
                sithOpenPostProcess();
            }
        }
        else if ( sithNet_isServer )
        {
LABEL_28:
            if ( sithMulti_IsCoop() )
            {
                // sithPlayer_Reset initialized each slot before synchronization.
                // Reinitializing here would erase shared items received during join.
                jkCoopLoadout_Bring(sithPlayer_g_pLocalPlayerThing);
                if ( !jkCoop_IsWatching() )
                    jkCoopReached_Begin(&jkEpisode_mLoad);
                sithInventory_g_bInitInventory = 0;
            }
            else
            {
                sithInventory_InitInventory(sithPlayer_g_pLocalPlayerThing);
                jkPlayer_MpcInitBins(sithPlayer_g_pLocalPlayer);
            }
            
            jkPlayer_Startup();
            jkPlayer_InitForceBins();
            jkMain_bInit = 1;
            if ( jkSmack_gameMode == 2 || !jkSmack_gameMode )
            {
                sithCamera_ResetAllCameras();
                jkPlayer_InitSaber();
                sithOpenPostProcess();
            }
            // Local startup resets inventory after the client received its
            // welcome. Finish the join with the party's quest state.
            jkCoop_GiveSharedBins(sithPlayer_g_pLocalPlayerThing);
            if ( sithNet_isMulti )
            {
                if ( sithNet_isServer )
                {
                    if ( sithMulti_IsCoop() )
                    {
                        int line = jkEpisode_GetCurrentEpisodeEntry(&jkEpisode_mLoad)->lineNum;
                        jkCoop_SetDarkSide(jkEpisode_GetSide(&jkEpisode_mLoad, line) == JK_EPISODE_DARK_SIDE);
                        // Added: Apply the pending save after mission startup and before admitting guests.
                        if (jkMain_pendingCoopSave[0])
                        {
                            int ok = sithGamesave_RestoreFile(jkMain_pendingCoopSave);
                            jkMain_pendingCoopSave[0] = 0;
                            if (!ok)
                            {
                                sithMulti_Shutdown();
                                jkMain_bInit = 0;
                                jkMain_bLevelActive = 0;
                                if (jkGuiRend_menuNestDepth)
                                    jkGuiRend_bStateChangePending = 1;
                                jkSmack_stopTick = 1;
                                jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
                                jkGuiDialog_ErrorDialog(jkStrings_GetUniStringWithFallback("ERROR"),
                                    u"Could not load the co-op save. Match the original map and difficulty.");
                                return;
                            }
                        }
                        jkCoop_SendSessionConfig(-1);
                    }
                    DirectPlay_SetSessionFlagidk(1);
                    v5 = idx_13b4_related;
                    if ( idx_13b4_related >= (unsigned int)jkPlayer_maxPlayers )
                        v5 = jkPlayer_maxPlayers;
                    DirectPlay_SetSessionDesc(jkMain_aLevelJklFname, v5);
                }
                if ( sithNet_isMulti )
                    jkDSS_wrap_SendSaberInfo_alt();
            }
        }
        else {
            jkMain_bInModalGui = 1;
            stdControl_SetActivation(0);
#if !defined(TARGET_NO_MULTIPLAYER_MENUS)
            int synced = jkGuiMultiplayer_ShowSynchronizing();
            if ( synced == 1 )
            {
                jkMain_bInModalGui = 0;
                stdControl_SetActivation(1);
                goto LABEL_28;
            }
            // Added: into the mission the party is in by now (jkMain_FollowParty)
            if ( synced == JKGUIMULTIPLAYER_SYNC_FOLLOW )
            {
                jkMain_bInModalGui = 0;
                sithClose();
                jkPlayer_bLoadingSomething = 1;
                if ( jkGuiRend_menuNestDepth )
                    jkGuiRend_bStateChangePending = 1;
                jkSmack_stopTick = 1;
                jkSmack_nextGuiState = JK_GAMEMODE_GAMEPLAY;
                return;
            }
#endif
            sithClose();
            sithMulti_Shutdown();
            if ( jkGuiRend_menuNestDepth )
                jkGuiRend_bStateChangePending = 1;
            jkSmack_stopTick = 1;
            jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
            jkMain_bInModalGui = 0;
            return;
        }

        if (Main_bMotsCompat) {
            sithPlayer_SetInvItemAmount(SITHBIN_NEW_STARS, 0);
            if (jkMain_motsIdk[0] != 0) {
                stdString_SafeStrCopy(jkMain_aLevelJklFnameMots, jkMain_aLevelJklFname,128);
                stdString_SafeStrCopy(jkMain_aLevelJklFname,jkMain_motsIdk,128);
                if (jkGuiRend_menuNestDepth != 0) {
                    jkGuiRend_bStateChangePending = 1;
                }
                jkMain_aLevelJklFname[127] = '\0';
                jkSmack_stopTick = 1;
                jkSmack_nextGuiState = JK_GAMEMODE_MOTS_CUTSCENE;
                return;
            }
        }
    }

    if ( jkMain_SetVideoMode() )
    {
        stdControl_SetActivation(1);
        stdControl_Flush();
        jkGame_Update();
        jkMain_bLevelActive = 1;
    }
    else
    {
        if ( jkGuiRend_menuNestDepth )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        jkMain_bLevelActive = 1;
        jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
    }
}

static void jkMain_TellMissedVideo(void); // Added

void jkMain_GameplayTick(int a2)
{
    unsigned int v1; // esi
    int v3; // esi

    if (jkMain_bInModalGui) {
        return;
    }

    if (!jkMain_bLevelActive) {
        return;
    }
    jkMain_TellMissedVideo(); // Added

#ifdef DC_AUTOEXIT_MS
    // Added: quit to menu after N ms of gameplay (headless soak/teardown tests;
    // pairs with DC_AUTOBOOT_MAP, e.g. -DDC_AUTOEXIT_MS=90000).
    {
        static uint32_t dcAutoExitStartMs = 0;
        uint32_t nowMs = stdPlatform_GetTimeMsec();
        if (!dcAutoExitStartMs)
            dcAutoExitStartMs = nowMs;
        if (nowMs - dcAutoExitStartMs > (DC_AUTOEXIT_MS)) {
            dcAutoExitStartMs = nowMs;
#ifdef DC_AUTOEXIT_NEXTMAP
            stdPlatform_Printf("DC_AUTOEXIT: transitioning to " DC_AUTOEXIT_NEXTMAP "\n");
            jkMain_LoadLevelSingleplayer("JK1", DC_AUTOEXIT_NEXTMAP);
#else
            stdPlatform_Printf("DC_AUTOEXIT: leaving gameplay\n");
            jkMain_MenuReturn();
#endif
            return;
        }
    }
#endif

    v1 = stdPlatform_GetTimeMsec();

    if (stdCapture_FixedStepMs() || v1 > jkMain_lastTickMs + TICKRATE_MS)
    {
        jkMain_lastTickMs = v1;
        if (sithUpdate()) return;
    }
    
    if ( g_sithMode == 5 )
    {
        if ( jkGuiRend_menuNestDepth )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
    }
    else
    {
        if ( sithMulti_bTimelimitMet )
        {
            sithMulti_bTimelimitMet = 0;
            if ( sithNet_isServer )
                jkDSS_SendEndLevel();
        }
        if ( sithMain_bEndLevel )
        {
            sithMain_bEndLevel = 0;
            if (Main_bMotsCompat)
                jkPlayer_idkEndLevel(); // MOTS added
            jkMain_EndLevel(sithMulti_IsCoop() ? jkCoop_GetPendingEndLevelPath() : 1);
        }
        jkPlayer_nullsub_1(&playerThings[playerThingIdx]);
        jkGame_dword_552B5C += stdPlatform_GetTimeMsec() - v1;
        v3 = stdPlatform_GetTimeMsec();
        if ( g_app_suspended && a2 != 6 ) {
#ifdef SDL2_RENDER
            if (jkMain_lastTickMs == v1)
#endif
            jkGame_Update();
        }
        jkGame_updateMsecsTotal += stdPlatform_GetTimeMsec() - v3;
    }
}

// MOTS altered
void jkMain_GameplayLeave(int a2, int a3)
{
    int v3; // eax
    int bCoop = sithMulti_IsCoop(); // Added: not known any more once the game is left

    // MOTS added
    if (a3 == JK_GAMEMODE_MOTS_CUTSCENE) return;

    if ( a3 == JK_GAMEMODE_ESCAPE )
    {
        stdControl_SetActivation(0);
        sithSoundMixer_StopAll();
    }
    if ( jkGame_isDDraw )
    {
        Windows_ShutdownGdi();
        Video_SwitchToGDI();
        jkPlayer_Close();
        jkGame_isDDraw = 0;
    }
    if ( a3 != 6 && jkMain_bInit )
    {
        if ( sithMulti_IsCoop() && a3 != JK_GAMEMODE_MAIN )
            jkCoopLoadout_Keep();
        jkRoleplay_OnLevelReset();
        jkPlayer_Shutdown();
        sithClose();
        jkMain_bInit = 0;
        jkMain_bLevelActive = 0;
    }
    if ( sithNet_isMulti && a3 != 6 )
    {
        jkMain_bLevelActive = 0;
        if ( a3 == 3 ) {
            // MOTS added
            if (Main_bMotsCompat) {
                sithMulti_LobbyMessage();
            }
            sithMulti_Shutdown();
        }
        else {
            sithMulti_LobbyMessage();
        }
        if ( sithNet_isServer )
            DirectPlay_SetSessionFlagidk(0);
        // Added: co-op campaigns go from level to level through their own
        // intermission, without the deathmatch score screen in between.
        if ( !sithMulti_IsCoop() || a3 == JK_GAMEMODE_MAIN )
        {
            jkMain_bInModalGui = 1;
            v3 = jkGuiMultiTally_ShowOf(sithNet_isMulti, bCoop);
            jkMain_bInModalGui = 0;
            if ( v3 == -1 )
            {
                sithMulti_Shutdown();
                if ( jkGuiRend_menuNestDepth )
                    jkGuiRend_bStateChangePending = 1;
                jkSmack_stopTick = 1;
                jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
            }
        }
    }
}

void jkMain_TitleShow(int a1, int a2)
{
    jkGuiTitle_ShowLoadingStatic();
    sithOpenStatic("static.jkl");
    jkHudInv_InitItems(); // MOTS inlined?
}

void jkMain_TitleTick(int a1)
{
    jkGuiTitle_LoadingFinalize();
    if ( jkGuiRend_menuNestDepth )
        jkGuiRend_bStateChangePending = 1;
    jkSmack_stopTick = 1;
    jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
}

void jkMain_TitleLeave(int a1, int a2)
{
    ;
}

void jkMain_MainShow(int a1, int a2)
{
    stdControl_ShowMouseCursor(1);
    stdControl_SetActivation(0); // Added
    jkGuiMain_Show();
}

void jkMain_MainTick(int a1)
{
    ;
}

void jkMain_MainLeave(int a1, int a2)
{
    ;
}

void jkMain_ChoiceShow(int a1, int a2)
{
    int v1; // [esp+0h] [ebp-4h] BYREF

    if ( sithMulti_IsCoop() )
    {
        // Story-Only Party Vote (JK1 Level 14 DECIDE): selects gotoA (Light) vs gotoB (Dark)
        // for the campaign branch without locking any player's Force powers.
        jkCoop_IntermissionBegin(JK_COOP_STEP_MISSION_END, JK_COOP_STAGE_VOTE);
        int winner = jkCoop_RunStoryVote();
        jkCoop_IntermissionEnd();
        if ( winner == JK_COOP_VOTE_NONE )
        {
            sithMulti_Shutdown();
            if ( jkGuiRend_menuNestDepth )
                jkGuiRend_bStateChangePending = 1;
            jkSmack_stopTick = 1;
            jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
        }
        else
        {
            jkCoopLoadout_GiveSidesPower();
            jkMain_StartNextLevelInEpisode(0, winner == JK_COOP_VOTE_LIGHT ? 1 : 0);
        }
        return;
    }

    if ( jkGuiForce_Show(0, 0.0, 1, 0, &v1, 1) == -1 )
    {
        if ( jkGuiRend_menuNestDepth )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
    }
    else
    {
        jkMain_StartNextLevelInEpisode(0, v1);
    }
}

void jkMain_ChoiceTick(int a1)
{
    ;
}

void jkMain_ChoiceLeave(int a1, int a2)
{
    ;
}

void jkMain_UnkShow(int a1, int a2)
{
    jkPlayer_SetAmmoMaximums(0); // MOTS added
}

void jkMain_UnkTick(int a1)
{
    jkRes_LoadGob(jkMain_strIdk);
    if ( jkEpisode_mLoad.paEntries )
    {
        JK_FREE(jkEpisode_mLoad.paEntries);
        jkEpisode_mLoad.paEntries = 0;

        // Added: prevent UAF
        jkMain_pEpisodeEnt = NULL;
        jkMain_pEpisodeEnt2 = NULL;
    }
    jkEpisode_Load(&jkEpisode_mLoad);

    jkSmack_gameMode = 1;
    if ( jkGuiRend_menuNestDepth )
        jkGuiRend_bStateChangePending = 1;
    jkSmack_stopTick = 1;
    jkSmack_nextGuiState = JK_GAMEMODE_GAMEPLAY;
}

void jkMain_UnkLeave(int a1, int a2)
{
    ;
}

int jkMain_sub_403470(char *a1)
{
    int result; // eax

    sithMulti_ClearCoopFlags();
    jkCoop_ResetSession();
    sithInventory_g_bInitInventory = 1;
    _strncpy(jkMain_aLevelJklFname, a1, 0x7Fu);
    result = 0;
    jkMain_aLevelJklFname[127] = 0;
    jkSmack_gameMode = 0;
    if ( jkGuiRend_menuNestDepth )
        jkGuiRend_bStateChangePending = 1;
    jkSmack_stopTick = 1;
    jkSmack_nextGuiState = JK_GAMEMODE_GAMEPLAY;
    return result;
}

int jkMain_LoadFile(char *a1)
{
    sithMulti_ClearCoopFlags();
    jkCoop_ResetSession();
    if (jkRes_LoadCD(1))
    {
        sithInventory_g_bInitInventory = 1;
        jkRes_LoadGob(a1);
        if ( jkEpisode_mLoad.paEntries )
        {
            JK_FREE(jkEpisode_mLoad.paEntries);
            jkEpisode_mLoad.paEntries = 0;

            // Added: prevent UAF
            jkMain_pEpisodeEnt = NULL;
            jkMain_pEpisodeEnt2 = NULL;
        }
        if ( jkEpisode_Load(&jkEpisode_mLoad) )
        {
            return jkMain_StartNextLevelInEpisode(1, 1);
        }
        else
        {
            // Added: %s wants char16_t*, a1 is narrow
            char16_t wTmp[128];
            stdString_CharToWchar(wTmp, a1, 127);
            wTmp[127] = 0;
            Windows_ErrorMsgboxWide("ERR_CANNOT_LOAD_FILE %s", wTmp);
            return 0;
        }
    }
    return 0;
}

int jkMain_LoadCoopSave(char *episode, char *map, char *saveFile)
{
    char path[sizeof(jkMain_pendingCoopSave)];
    if (!sithNet_isServer || !sithMulti_IsCoop() || !saveFile || !saveFile[0])
        return 0;
    int len = sithGamesave_GetProfilePath(path, sizeof(path), saveFile);
    if (len <= 0 || (size_t)len >= sizeof(path) - 1 || !jkMain_loadFile2(episode, map))
        return 0;
    // loadFile2 schedules the world load. The save must be applied to that world.
    stdString_SafeStrCopy(jkMain_pendingCoopSave, path, sizeof(jkMain_pendingCoopSave));
    return 1;
}

int jkMain_loadFile2(char *pGobPath, char *pEpisodeName)
{
    jkMain_pendingCoopSave[0] = 0;
    BOOL v2; // esi
    int result; // eax

    _strncpy(jkMain_aLevelJklFname, pEpisodeName, 0x7Fu);
    jkMain_aLevelJklFname[127] = 0;
    jkSmack_gameMode = 2;
    jkRes_LoadGob(pGobPath);
#if defined(QOL_IMPROVEMENTS) && defined(PLATFORM_JKZONE)
    jkZoneLevel_GameStarted(); // Added: sync host playlist to starting episode/map; clear stale named level
#endif
    if ( jkEpisode_mLoad.paEntries )
    {
        JK_FREE(jkEpisode_mLoad.paEntries);
        jkEpisode_mLoad.paEntries = 0;

        // Added: prevent UAF
        jkMain_pEpisodeEnt = NULL;
        jkMain_pEpisodeEnt2 = NULL;
    }
    v2 = jkEpisode_Load(&jkEpisode_mLoad);
    jkEpisode_idk4(&jkEpisode_mLoad, pEpisodeName);
    if ( v2 )
    {
        result = 1;
        jkPlayer_bLoadingSomething = 1;
        if ( jkGuiRend_menuNestDepth )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = 5;
    }
    else
    {
        // Added: %s wants char16_t*, pGobPath is narrow
        char16_t wTmp[128];
        stdString_CharToWchar(wTmp, pGobPath, 127);
        wTmp[127] = 0;
        Windows_ErrorMsgboxWide("ERR_CANNOT_LOAD_FILE %s", wTmp);
        result = 0;
    }
    return result;
}

// Added
int jkMain_LoadLevelSingleplayer(char *pGobPath, char *pEpisodeName)
{
    BOOL v2; // esi
    int result; // eax

    sithMulti_ClearCoopFlags();
    jkCoop_ResetSession();
    _strncpy(jkMain_aLevelJklFname, pEpisodeName, 0x7Fu);
    jkMain_aLevelJklFname[127] = 0;
    jkSmack_gameMode = 0;
    jkRes_LoadGob(pGobPath);
    if ( jkEpisode_mLoad.paEntries )
    {
        JK_FREE(jkEpisode_mLoad.paEntries);
        jkEpisode_mLoad.paEntries = 0;

        // Added: prevent UAF
        jkMain_pEpisodeEnt = NULL;
        jkMain_pEpisodeEnt2 = NULL;
    }
    v2 = jkEpisode_Load(&jkEpisode_mLoad);
    jkEpisode_idk4(&jkEpisode_mLoad, pEpisodeName);
    if ( v2 )
    {
        result = 1;
        jkPlayer_bLoadingSomething = 1;
        if ( jkGuiRend_menuNestDepth )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = 5;
    }
    else
    {
        // Added: %s wants char16_t*, pGobPath is narrow
        char16_t wTmp[128];
        stdString_CharToWchar(wTmp, pGobPath, 127);
        wTmp[127] = 0;
        Windows_ErrorMsgboxWide("ERR_CANNOT_LOAD_FILE %s", wTmp);
        result = 0;
    }
    return result;
}

#if defined(QOL_IMPROVEMENTS) && defined(PLATFORM_JKZONE)
// Added: JK Zone games (netcode 2): when a level ends, a host hosting its
// playlist names the next level, episode and all (jkDSS_ProcessEndLevel,
// jkzone_level.h), and this game goes on to that one instead of working the
// next level out from its own copy of the episode. After tristamus' jkdf2mp
// browser build (src/Main/jkMain.c, jkMain_FollowPlaylist; 0BSD).

// In the episode that's loaded.
static int jkMain_JKZoneLevelExists(const char* pJkl)
{
    char path[160];
    intptr_t f;
    if ( !jkRes_episodeGobName[0] )
        return 0;
    stdString_snprintf(path, sizeof(path), "jkl\\%s", pJkl);
    f = pHS->fileOpen(path, "r");
    if ( !f )
        return 0;
    pHS->fileClose(f);
    return 1;
}

// Loads another episode (its GOB and episode.jk) for the level pJkl, as
// joining a game does (jkMain_loadFile2). 0 if it can't be loaded.
static int jkMain_JKZoneLoadEpisode(const char* pGob, const char* pJkl)
{
    char aGob[64];
    char aJkl[128];
    stdString_SafeStrCopy(aGob, pGob, sizeof(aGob));
    stdString_SafeStrCopy(aJkl, pJkl, sizeof(aJkl));
    jkRes_LoadGob(aGob);
    if ( jkEpisode_mLoad.paEntries )
    {
        JK_FREE(jkEpisode_mLoad.paEntries);
        jkEpisode_mLoad.paEntries = 0;
        jkMain_pEpisodeEnt = NULL;
        jkMain_pEpisodeEnt2 = NULL;
    }
    if ( !jkEpisode_Load(&jkEpisode_mLoad) )
        return 0;
    jkEpisode_idk4(&jkEpisode_mLoad, aJkl);
    jkPlayer_bLoadingSomething = 1;
    return 1;
}

static int jkMain_JKZoneSwitchEpisode(const char* pGob, const char* pJkl)
{
    char aOld[64];
    if ( !__strcmpi(pGob, jkRes_episodeGobName) )
    {
        char aJkl[128];
        stdString_SafeStrCopy(aJkl, pJkl, sizeof(aJkl));
        jkEpisode_idk4(&jkEpisode_mLoad, aJkl);
        return 1;
    }
    stdString_SafeStrCopy(aOld, jkRes_episodeGobName, sizeof(aOld));
    stdPlatform_Printf("OpenJKDF2: JK Zone: episode %s -> %s\n", aOld, pGob);
    if ( jkMain_JKZoneLoadEpisode(pGob, pJkl) )
        return 1;
    jkMain_JKZoneLoadEpisode(aOld, jkMain_aLevelJklFname); // back to the one we had
    return 0;
}

// About to load the next level: the one the host named as the last one
// ended, in its episode. 0 if none was named. When this game can't go on to
// it, jkZoneLevel_ErrorText says why and nothing is loaded.
static int jkMain_JKZoneFollowLevel(void)
{
    char aGob[JKZONE_LEVEL_GOB_LEN], aJkl[JKZONE_LEVEL_JKL_LEN];
    char16_t wTitle[JKZONE_LEVEL_TITLE_LEN];
    char aName[JKZONE_LEVEL_GOB_LEN + JKZONE_LEVEL_JKL_LEN + 4];
    char16_t wName[JKZONE_LEVEL_GOB_LEN + JKZONE_LEVEL_JKL_LEN + 4];
    char16_t wErr[256];

    jkZoneLevel_ClearError();
    if ( !sithNet_isMulti || !stdComm_JKZone_bActive || !jkZoneLevel_next.bNamed || jkZoneLevel_next.bEnd )
        return 0;
    stdString_SafeStrCopy(aGob, jkZoneLevel_next.gob, sizeof(aGob));
    stdString_SafeStrCopy(aJkl, jkZoneLevel_next.jkl, sizeof(aJkl));
    stdString_SafeWStrCopy(wTitle, jkZoneLevel_next.title, JKZONE_LEVEL_TITLE_LEN);
    jkZoneLevel_LevelStarted();

    stdString_snprintf(aName, sizeof(aName), "%s (%s)", aJkl, aGob);
    stdString_CharToWchar(wName, aName, sizeof(aName) - 1);
    wName[sizeof(aName) - 1] = 0;
    if ( !wTitle[0] )
        stdString_SafeWStrCopy(wTitle, wName, JKZONE_LEVEL_TITLE_LEN);
    stdPlatform_Printf("OpenJKDF2: JK Zone: going on to %s\n", aName);

    // Its GOB, from the host, if it's still coming.
    if ( !stdComm_JKZone_NextLevelReady(aGob, wErr, 256) )
    {
        char16_t wWhy[256];
        stdString_SafeWStrCopy(wWhy, wErr, 256);
        jk_snwprintf(wErr, 256, u"The host went on to %s, which this game couldn't get: %s", wTitle, wWhy);
        jkZoneLevel_SetError(wErr);
        return 1;
    }

    if ( !jkMain_JKZoneSwitchEpisode(aGob, aJkl) || !jkMain_JKZoneLevelExists(aJkl) )
    {
        stdPlatform_Printf("OpenJKDF2: JK Zone: no %s here\n", aName);
        if ( sithNet_isServer )
            jk_snwprintf(wErr, 256, u"The playlist's next level, %s, isn't in your game any more: %s", wTitle, wName);
        else
            jk_snwprintf(wErr, 256, u"The host went on to %s, which isn't in this game: %s", wTitle, wName);
        jkZoneLevel_SetError(wErr);
        return 1;
    }
    stdString_SafeStrCopy(jkMain_aLevelJklFname, aJkl, sizeof(jkMain_aLevelJklFname));
    // MotS saber-only flag tracks the episode type across mixed playlists.
    if ( Main_bMotsCompat && (sithMulti_multiModeFlags & MULTIMODEFLAG_1000) )
    {
        if ( jkEpisode_mLoad.type & JKM_EPISODE_SABER )
        {
            sithMulti_multiModeFlags |= MULTIMODEFLAG_2000;
            sithNet_MultiModeFlags |= MULTIMODEFLAG_2000;
        }
        else
        {
            sithMulti_multiModeFlags &= ~MULTIMODEFLAG_2000;
            sithNet_MultiModeFlags &= ~MULTIMODEFLAG_2000;
        }
    }
    return 1;
}
#endif

// Added: a player on the way into a campaign whose party has gone on to
// another mission meanwhile: that one, by its row in the episode, is the next
// to load. Returns 0 if this game doesn't have it.
int jkMain_FollowParty(int line, const char* pMap)
{
    for ( int i = 0; i < jkEpisode_mLoad.numSeq; ++i )
    {
        const jkEpisodeEntry* pEntry = &jkEpisode_mLoad.paEntries[i];
        if ( pEntry->type != 0 || pEntry->lineNum != line || __strcmpi(pEntry->fileName, pMap) )
            continue;
        jkEpisode_mLoad.currentEpisodeEntryIdx = i;
        stdString_SafeStrCopy(jkMain_aLevelJklFname, pEntry->fileName, 128);
        return 1;
    }
    return 0;
}

int jkMain_StartNextLevelInEpisode(int a1, int bIsAPath)
{
    jkEpisodeEntry *v2; // eax
    jkEpisodeEntry *v3; // ecx
    int v4; // eax
    signed int result; // eax

#if defined(QOL_IMPROVEMENTS) && defined(PLATFORM_JKZONE)
    // Added: the JK Zone game's host named the next level
    // (jkMain_JKZoneFollowLevel loads it), or said its playlist is over,
    // whatever the episode's own order and Single-level only say.
    if ( sithNet_isMulti && stdComm_JKZone_bActive && jkZoneLevel_next.bNamed )
    {
        if ( jkGuiRend_menuNestDepth )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        if ( jkZoneLevel_next.bEnd )
        {
            jkZoneLevel_LevelStarted();
            jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
            return 0;
        }
        jkSmack_gameMode = 2;
        jkSmack_nextGuiState = JK_GAMEMODE_GAMEPLAY;
        return 1;
    }
#endif

    if ( !jkEpisode_mLoad.numSeq )
    {
        if ( jkGuiRend_menuNestDepth )
        {
            jkGuiRend_bStateChangePending = 1;
        }
        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
        return 0;
    }
    if ( a1 )
    {
        v2 = jkEpisode_GetCurrentEpisodeEntry(&jkEpisode_mLoad);
        v3 = v2;
        jkMain_pEpisodeEnt = v2;
        jkMain_pEpisodeEnt2 = v2;
        jkPlayer_bLoadingSomething = 0;
    }
    else
    {
        v3 = jkMain_pEpisodeEnt;
        v2 = jkMain_pEpisodeEnt2;
    }
    if ( jkPlayer_bLoadingSomething )
    {
        jkMain_pEpisodeEnt = jkEpisode_GetCurrentEpisodeEntry(&jkEpisode_mLoad);
        v3 = jkMain_pEpisodeEnt;
        if ( sithMulti_IsCoop() && !bIsAPath && v3 && v3->type == 0 && v3->gotoB == -1 )
        {
            // Mission fail / Classic Wipe retry in Co-op: reload the current mission
            // instead of dropping the party back to the main menu.
            v2 = v3;
            jkMain_pEpisodeEnt2 = v3;
            jkPlayer_bLoadingSomething = 1;
            jkMain_cd_swap_reverify(v3);
            return 1;
        }
        v2 = jkEpisode_GetNextEntryInDecisionPath(&jkEpisode_mLoad, bIsAPath);
        v3 = jkMain_pEpisodeEnt;
        jkMain_pEpisodeEnt2 = v2;
        jkPlayer_bLoadingSomething = 0;
    }
    if ( !v2 )
    {
        v4 = jkGuiRend_menuNestDepth;
        if ( v3->gotoA == -1 )
        {
            if ( jkGuiRend_menuNestDepth )
                jkGuiRend_bStateChangePending = 1;
            jkSmack_stopTick = 1;
            jkSmack_nextGuiState = JK_GAMEMODE_CREDITS;
            return 1;
        }
        if ( v4 )
            jkGuiRend_bStateChangePending = 1;

        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
        return 0;
    }
    if ( sithNet_isMulti && (sithNet_MultiModeFlags & MULTIMODEFLAG_SINGLE_LEVEL) != 0 )
    {
        v4 = jkGuiRend_menuNestDepth;
        
        if ( v4 )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
        return 0;
    }
    if ( v3->level == v2->level || jkSmack_currentGuiState == JK_GAMEMODE_ENDLEVEL )
    {
        if ( v2->type == 1 && jkSmack_currentGuiState == JK_GAMEMODE_GAMEPLAY )
        {
            if ( jkGuiRend_menuNestDepth )
                jkGuiRend_bStateChangePending = 1;
            jkSmack_stopTick = 1;
            jkSmack_nextGuiState = JK_GAMEMODE_CD_SWITCH;
            result = 1;
        }
        else
        {
            jkPlayer_bLoadingSomething = 1;
            jkMain_cd_swap_reverify(v2);
            result = 1;
        }
    }
    else
    {
        if ( jkGuiRend_menuNestDepth )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = JK_GAMEMODE_ENDLEVEL;
        result = 1;
    }
    return result;
}

// Added: a campaign's story videos. Every player sees their own copy, all at
// the same time, and the next mission waits for the last of them. Who doesn't
// have a video goes through the same steps without it.
static char jkMain_aStoryVideo[32];           // the one that's on
static jkEpisodeEntry* jkMain_pVideoOpens;    // the mission to load after it, if not the episode's next row
static int jkMain_bStoryVideo;                // VIDEO3 or VIDEO4 is a campaign's
static int jkMain_bStoryVideoMissing;         // this player doesn't have the last one
static const char* jkMain_pMissedVideo;       // what to say about it once the mission is on
static int jkMain_bToldMissing;               // once is enough for one that isn't there
static int jkMain_bStoryEnds;                 // the credits follow
static uint32_t jkMain_storyVideoMs;          // when it began

// How long the host's game stays open once the story's last video has begun, for
// a friend whose game is slower to get there.
#define JKMAIN_STORY_END_MS (5000)

static void jkMain_PlayStoryVideo(const char* pName, int guiState)
{
    stdString_SafeStrCopy(jkMain_aStoryVideo, pName, sizeof(jkMain_aStoryVideo));
    if ( jkGuiRend_menuNestDepth )
        jkGuiRend_bStateChangePending = 1;
    jkSmack_stopTick = 1;
    jkSmack_nextGuiState = guiState;
}

// Most missions of Mysteries of the Sith open with a video that isn't in the
// episode: the level starts it (jkMain_StartupCutscene). A campaign shows it
// before the level loads instead, as Jedi Knight does, or a player would stand
// in the level meanwhile.
static const char* jkMain_FindOpeningVideo(const jkEpisodeEntry* pMission)
{
    static const char* const aOpenings[][2] = {
        {"s1l1_rebelbase.jkl", "s1l1ocs.san"},
        {"s1l2_astcrust.jkl", "s1l2ocs.san"},
        {"s1l3_astcore.jkl", "s1l3ocs.san"},
        {"s2l1_palace.jkl", "s2l1ocs.san"},
        {"s2l2a_katraasii.jkl", "s2l2ocs.san"},
        {"s4l1_escortship.jkl", "s4l1ocs.san"},
        {"s4l2_shipyards.jkl", "s4l2ocs.san"},
        {"s4l3_kaerobanibase.jkl", "s4l3ocs.san"},
        {"s5l2_darkswamp.jkl", "s5l2ocs.san"},
    };
    if ( Main_bMotsCompat )
    {
        for ( size_t i = 0; i < sizeof(aOpenings) / sizeof(aOpenings[0]); ++i )
        {
            if ( !__strcmpi(pMission->fileName, aOpenings[i][0]) )
                return aOpenings[i][1];
        }
    }
    return NULL;
}

static int jkMain_PlayOpeningVideo(jkEpisodeEntry* pMission)
{
    const char* pName = jkMain_FindOpeningVideo(pMission);
    if ( !pName )
        return 0;
    jkMain_pVideoOpens = pMission;
    jkMain_PlayStoryVideo(pName, JK_GAMEMODE_VIDEO4);
    return 1;
}

// A campaign's first mission opens with its video too, for its host, who is
// alone then. Called with the mission loaded as the next one (jkMain_loadFile2).
void jkMain_PlayFirstOpeningVideo(void)
{
    jkEpisodeEntry* pMission = jkEpisode_GetCurrentEpisodeEntry(&jkEpisode_mLoad);
    if ( !pMission || jkMain_PlayOpeningVideo(pMission) || !jkEpisode_mLoad.currentEpisodeEntryIdx )
        return;
    const jkEpisodeEntry* pBefore = pMission - 1;
    if ( pBefore->type != 1 || pBefore->level != pMission->level )
        return;
    jkMain_pVideoOpens = pMission;
    jkMain_PlayStoryVideo(pBefore->fileName, JK_GAMEMODE_VIDEO4);
}

int jkMain_cd_swap_reverify(jkEpisodeEntry *ent)
{
    jkMain_bLoadingCinematicJkl = 0;  // Added: Reset cinematic JKL status for each episode entry.
    int v1; // eax
    int v2; // eax
    signed int result; // eax
    signed int v4; // edi
    int v5; // edi
    signed int v6; // esi
    char16_t *v7; // eax
    char16_t *v8; // [esp-4h] [ebp-94h]
    char v9[128]; // [esp+10h] [ebp-80h] BYREF

    v1 = ent->type;
    if ( !v1 )
    {
        if ( sithMulti_IsCoop() && jkSmack_currentGuiState == JK_GAMEMODE_ENDLEVEL && jkMain_PlayOpeningVideo(ent) )
            return 1;
        v5 = 0;
        v6 = 0;
        while ( !v6 )
        {
            if ( Windows_installType < 9 )
                v6 = jkRes_LoadCD(ent->cdNum);
            else
                v6 = 1;
            if ( !v6 )
            {
                v8 = jkStrings_GetUniStringWithFallback("GUI_CONFIRM_ABORTCD");
                v7 = jkStrings_GetUniStringWithFallback("GUI_ABORTCDREQUEST");
                if ( jkGuiDialog_YesNoDialog(v7, v8) )
                    v5 = 1;
            }
            if ( v5 )
            {
                if ( !v6 )
                {
                    if ( jkGuiRend_menuNestDepth )
                        jkGuiRend_bStateChangePending = 1;
                    jkSmack_stopTick = 1;
                    jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
                    return 1;
                }
                break;
            }
        }
        stdString_SafeStrCopy(jkMain_aLevelJklFname, ent->fileName, 128);
        jkSmack_gameMode = sithNet_isMulti != 0 ? 2 : 0;
        if ( jkGuiRend_menuNestDepth )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = JK_GAMEMODE_GAMEPLAY;
        return 1;
    }
    v2 = v1 - 1;
    if ( v2 )
    {
        if ( v2 == 1 )
        {
            if ( jkGuiRend_menuNestDepth )
                jkGuiRend_bStateChangePending = 1;
            jkSmack_stopTick = 1;
            jkSmack_nextGuiState = JK_GAMEMODE_CHOICE; // force select/choice?
            return 1;
        }
        return 1;
    }

    // Added: Move down
    //if ( jkPlayer_setDisableCutscenes )
    //    v4 = 0;
    //else
    //    v4 = jkRes_LoadCD(ent->cdNum);

    jkPlayer_WriteConfSwap(&playerThings[playerThingIdx], ent->cdNum, ent->fileName);
    // Added: Move down
    //if ( !v4 )
    //    return jkMain_StartNextLevelInEpisode(0, 1);

    // MotS can use a playable JKL for a cinematic CUT entry. It must stay
    // in the same co-op session as the levels on either side.
    const char *ext = strrchr(ent->fileName, '.');
    if ( sithMulti_IsCoop() && ext && !__strcmpi(ext, ".jkl") )
    {
        stdString_SafeStrCopy(jkMain_aLevelJklFname, ent->fileName, sizeof(jkMain_aLevelJklFname));
        jkSmack_gameMode = 2;
        if ( jkGuiRend_menuNestDepth )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = JK_GAMEMODE_GAMEPLAY;
        return 1;
    }
    if ( sithMulti_IsCoop() )
    {
        jkMain_PlayStoryVideo(ent->fileName, jkSmack_currentGuiState == JK_GAMEMODE_ENDLEVEL ? JK_GAMEMODE_VIDEO4 : JK_GAMEMODE_VIDEO3);
        return 1;
    }

    // Added: Cutscenes disabled
    if ( jkPlayer_setDisableCutscenes )
        return jkMain_StartNextLevelInEpisode(0, 1);

    // Added: Allow JKL files to be used as CUT episode entries.
    // These cinematic levels are skipped entirely when cutscenes are disabled.
    const char* pExt = strrchr(ent->fileName, '.');

    if (pExt && !__strcmpi(pExt, ".jkl"))
    {
        // Added: Skip mission confirmation for this cinematic JKL.
        jkMain_bLoadingCinematicJkl = 1;

        // Added: Load a cinematic JKL using the normal level-loading state.
        stdString_SafeStrCopy(jkMain_aLevelJklFname, ent->fileName, 128);

        // Keep multiplayer/Co-op game mode active across MotS CUT .jkl entries.
        jkSmack_gameMode = sithNet_isMulti != 0 ? 2 : 0;

        if (jkGuiRend_menuNestDepth)
            jkGuiRend_bStateChangePending = 1;

        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = JK_GAMEMODE_GAMEPLAY;

        return 1;
    }

    _sprintf(v9, "video%c%s", 92, ent->fileName);
    if ( !util_FileExists(v9) ) {
        // Added: check file first before asking for CDs
        v4 = jkRes_LoadCD(ent->cdNum);

        if ( !v4 ) {
            return jkMain_StartNextLevelInEpisode(0, 1);
        }

        if ( !util_FileExists(v9) ) {
            return jkMain_StartNextLevelInEpisode(0, 1);
        }
    }
    jkRes_FileExists(v9, jkMain_aLevelJklFname, 128);
    switch ( jkSmack_currentGuiState )
    {
        case 3:
        case 9:
            if ( jkGuiRend_menuNestDepth )
                jkGuiRend_bStateChangePending = 1;
            jkSmack_stopTick = 1;
            jkSmack_nextGuiState = JK_GAMEMODE_VIDEO4;
            result = 1;
            break;
        case 5:
        case 7:
        case 8:
            if ( jkGuiRend_menuNestDepth )
                jkGuiRend_bStateChangePending = 1;
            jkSmack_stopTick = 1;
            jkSmack_nextGuiState = JK_GAMEMODE_VIDEO3;
            result = 1;
            break;
        default:
            return 1;
    }
    return result;
}

int jkMain_SetMap(int levelNum)
{
    jkEpisode_EndLevel(&jkEpisode_mLoad, levelNum);
    return jkMain_cd_swap_reverify(jkEpisode_GetCurrentEpisodeEntry(&jkEpisode_mLoad));
}

void jkMain_do_guistate6()
{
    if ( !jkSmack_stopTick )
    {
        if ( jkGuiRend_menuNestDepth )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = JK_GAMEMODE_ESCAPE;
    }
}

int jkMain_sub_4034D0(char *a1, char *a2, char *a3, char16_t *a4)
{
    sithInventory_g_bInitInventory = 0;
    _strncpy(jkMain_aLevelJklFname, a2, 0x7Fu);
    jkMain_aLevelJklFname[127] = 0;
    _strncpy(jkMain_strIdk, a1, 0x7Fu);
    jkMain_strIdk[127] = 0;
    _strncpy(gamemode_1_str, a3, 0x7Fu);
    gamemode_1_str[127] = 0;
    _wcsncpy(jkMain_wstrIdk, a4, 0x7Fu);

    jkMain_wstrIdk[127] = 0;
    jkPlayer_bLoadingSomething = 1;
    if ( jkGuiRend_menuNestDepth )
        jkGuiRend_bStateChangePending = 1;
    jkSmack_stopTick = 1;
    jkSmack_nextGuiState = JK_GAMEMODE_UNK;
    return 1;
}

int jkMain_MissionReload()
{
    signed int result; // eax

    result = 1;
    if ( jkGuiRend_menuNestDepth )
        jkGuiRend_bStateChangePending = 1;
    jkSmack_stopTick = 1;
    jkSmack_nextGuiState = JK_GAMEMODE_GAMEPLAY;
    return result;
}

int jkMain_MenuReturn()
{
    signed int result; // eax

    result = 1;
    if ( jkGuiRend_menuNestDepth )
        jkGuiRend_bStateChangePending = 1;
    jkSmack_stopTick = 1;
    jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
    return result;
}

int jkMain_EndLevel(int bIsAPath)
{
    // Added: who watches a campaign has no rewards and no row of the episode to
    // go on to, but its players to go after (jkMain_WatchBetweenMissions).
    if ( jkCoop_IsWatching() )
    {
        if ( jkGuiRend_menuNestDepth )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = JK_GAMEMODE_ENDLEVEL;
        return 1;
    }
    if ( sithMulti_IsCoop() )
    {
        jkCoop_MissionDone(jkEpisode_mLoad.currentEpisodeEntryIdx);
        jkCoopReached_Done(&jkEpisode_mLoad, bIsAPath);
    }

    if (!Main_bMotsCompat && jkEpisode_mLoad.numSeq )
    {
        jkEpisodeEntry* pEpisodeEnt = jkEpisode_GetCurrentEpisodeEntry(&jkEpisode_mLoad);
        if ( pEpisodeEnt->darkpow || pEpisodeEnt->lightpow )
        {
            if ( pEpisodeEnt->lightpow )
            {
                if ( pEpisodeEnt->lightpow >= SITHBIN_FP_START && pEpisodeEnt->lightpow <= SITHBIN_FP_END && (!jkCoop_IsForceAlignmentLocked() || jkPlayer_GetChoice() != 2) )
                    sithInventory_SetCarries(playerThings[playerThingIdx].actorThing, pEpisodeEnt->lightpow, 1);
            }
            if ( pEpisodeEnt->darkpow )
            {
                if ( pEpisodeEnt->darkpow >= SITHBIN_FP_START && pEpisodeEnt->darkpow <= SITHBIN_FP_END && (!jkCoop_IsForceAlignmentLocked() || jkPlayer_GetChoice() != 1) )
                    sithInventory_SetCarries(playerThings[playerThingIdx].actorThing, pEpisodeEnt->darkpow, 1);
            }
        }
    }

    if (Main_bMotsCompat) {
        jkPlayer_idkEndLevel();
    }

    return jkMain_StartNextLevelInEpisode(0, bIsAPath);
}

void jkMain_CdSwitchShow(int a1, int a2)
{
    jkMain_StartNextLevelInEpisode(0, 1);
}

static void jkMain_StoryVideoShow(int guiState)
{
    jkMain_bStoryVideo = 1;
    jkCoop_IntermissionBegin(guiState == JK_GAMEMODE_VIDEO3 ? JK_COOP_STEP_MISSION_END : JK_COOP_STEP_NEXT_MISSION,
                             JK_COOP_STAGE_CUTSCENE);

    // Nothing is left to play together after the story's last video. The host's
    // friends leave its game now, or they'd be told in the middle of it that
    // the host has left.
    const jkEpisodeEntry* pRow = jkEpisode_GetCurrentEpisodeEntry(&jkEpisode_mLoad);
    jkMain_bStoryEnds = !jkMain_pVideoOpens && pRow && pRow->type == 1 && pRow->gotoA == -1;
    jkMain_storyVideoMs = stdPlatform_GetTimeMsec();
    if ( jkMain_bStoryEnds && !sithNet_isServer )
        sithMulti_Shutdown();

    jkMain_bStoryVideoMissing = 0;
    if ( jkPlayer_setDisableCutscenes || Main_bHeadless )
        return;
#ifdef ARCH_WASM
    jkMain_bStoryVideoMissing = !jkCutsceneWeb_Show(jkMain_aStoryVideo);
#else
    char aPath[64], aFound[128];
    _sprintf(aPath, "video%c%s", '\\', jkMain_aStoryVideo);
    jkMain_bStoryVideoMissing = !util_FileExists(aPath);
    if ( !jkMain_bStoryVideoMissing )
    {
        jkRes_FileExists(aPath, aFound, sizeof(aFound));
        jkCutscene_sub_421310(aFound);
    }
#endif
}

// What to tell a player who has just been without a video: the text's key, or
// NULL if they have seen it, or don't want to.
const char* jkMain_StoryVideoNote(void)
{
#ifdef ARCH_WASM
    if ( jkCutsceneWeb_HasFailed() )
        return "GUIEXT_COOP_VIDEO_BROKEN";
    if ( jkMain_bStoryVideoMissing && jkCutsceneWeb_CanChooseFolder() )
        return "GUIEXT_COOP_VIDEO_CHOOSE";
#endif
    return jkMain_bStoryVideoMissing ? "GUIEXT_COOP_VIDEO_NONE" : NULL;
}

// The screen where the party waits says so too, but only who waits a while gets
// to see that, and a host alone never does: the mission just began, with
// nothing to say why no cutscene had come (Antonio, 2026-12-23).
static void jkMain_TellMissedVideo(void)
{
    if ( !jkMain_pMissedVideo )
        return;
    jkDev_PrintUniString(jkStrings_GetUniStringWithFallback(jkMain_pMissedVideo));
    jkMain_pMissedVideo = NULL;
}

static int jkMain_StoryVideoTick(void)
{
    if ( sithMulti_IsCoop() )
        jkCoop_PumpNetwork();
#ifdef ARCH_WASM
    int bOver = jkCutsceneWeb_Tick();
#else
    int bOver = jkCutscene_smack_related_loops();
#endif
    if ( bOver && jkMain_bStoryEnds && sithMulti_IsCoop() && jkCoop_GetActivePlayerCount() > 1
         && stdPlatform_GetTimeMsec() - jkMain_storyVideoMs < JKMAIN_STORY_END_MS )
        return 0;
    return bOver;
}

static void jkMain_StoryVideoLeave(int guiState)
{
#ifdef ARCH_WASM
    jkCutsceneWeb_Leave();
#else
    jkCutscene_sub_421410();
#endif
    jkMain_bStoryVideo = 0;
    jkMain_pMissedVideo = NULL;
    if ( !jkMain_bStoryVideoMissing || !jkMain_bToldMissing )
        jkMain_pMissedVideo = jkMain_StoryVideoNote();
    jkMain_bToldMissing |= jkMain_bStoryVideoMissing;

    jkEpisodeEntry* pMission = jkMain_pVideoOpens;
    jkMain_pVideoOpens = NULL;
    if ( pMission )
        jkMain_cd_swap_reverify(pMission);
    else
        jkMain_StartNextLevelInEpisode(0, 1);

    int bGoOn = sithMulti_IsCoop() && sithMulti_quitGameState != 2;
    if ( bGoOn && jkSmack_nextGuiState == JK_GAMEMODE_GAMEPLAY )
    {
        // Everybody starts the mission together, also one that starts over
        // after the video of how it was lost.
        if ( guiState == JK_GAMEMODE_VIDEO3 )
            jkCoop_IntermissionBegin(JK_COOP_STEP_NEXT_MISSION, JK_COOP_STAGE_READY);
        bGoOn = jkCoop_RunIntermissionReady(1);
    }
    jkCoop_IntermissionEnd();

    // The story's end: the credits are for each player alone. They see them too
    // if the host has closed the game before them.
    if ( jkSmack_nextGuiState == JK_GAMEMODE_CREDITS )
        bGoOn = 0;
    else if ( !bGoOn )
        jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
    if ( !bGoOn )
        sithMulti_Shutdown();
}

// MOTS altered
void jkMain_VideoShow(int a1, int a2)
{
    signed int result; // eax

    // Added: Fix a bug with the door on Level 10?
    //if (Main_bMotsCompat && !sithNet_isMulti )
    //    sithTime_Pause();

    // Added
    if ( sithMulti_IsCoop() && (a1 == JK_GAMEMODE_VIDEO3 || a1 == JK_GAMEMODE_VIDEO4) )
    {
        jkMain_StoryVideoShow(a1);
        return;
    }

    result = jkCutscene_sub_421310(jkMain_aLevelJklFname);
    if ( !result )
    {
        // Added: %s wants char16_t*, jkMain_aLevelJklFname is narrow
        char16_t wTmp[128];
        stdString_CharToWchar(wTmp, jkMain_aLevelJklFname, 127);
        wTmp[127] = 0;
        Windows_ErrorMsgboxWide("ERR_CANNOT_LOAD_FILE %s", wTmp);
        switch ( a1 )
        {
            case JK_GAMEMODE_VIDEO:
                result = 1;
                if ( jkGuiRend_menuNestDepth )
                    jkGuiRend_bStateChangePending = 1;
                jkSmack_stopTick = 1;
                jkSmack_nextGuiState = JK_GAMEMODE_TITLE;
                break;
            case JK_GAMEMODE_VIDEO2:
                result = 1;
                if (jkGuiRend_menuNestDepth)
                    jkGuiRend_bStateChangePending = 1;
                jkSmack_stopTick = 1;

                // Added: Return debug-launched videos to the main menu.
                jkSmack_nextGuiState = jkMain_bDebugVideoPlayback
                    ? JK_GAMEMODE_MAIN
                    : JK_GAMEMODE_CUTSCENE;

                jkMain_bDebugVideoPlayback = 0;
                break;
            case JK_GAMEMODE_VIDEO3:
            case JK_GAMEMODE_VIDEO4:
                result = jkMain_StartNextLevelInEpisode(0, 1);
                break;
            case JK_GAMEMODE_MOTS_CUTSCENE: // MOTS added
                if (jkGuiRend_menuNestDepth != 0) {
                    jkGuiRend_bStateChangePending = 1;
                }
                jkSmack_stopTick = 1;
                jkSmack_nextGuiState = JK_GAMEMODE_GAMEPLAY;
                return;
            default:
                result = 1;
                if ( jkGuiRend_menuNestDepth )
                    jkGuiRend_bStateChangePending = 1;
                jkSmack_stopTick = 1;
                jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
                break;
        }
    }
    return;
}

void jkMain_VideoTick(int a2)
{
    signed int result; // eax

    if ( jkMain_bStoryVideo ) // Added
        result = jkMain_StoryVideoTick();
    else
        result = jkCutscene_smack_related_loops();
    if ( result )
    {
        result = a2 - 1;
        switch ( a2 )
        {
            case JK_GAMEMODE_VIDEO:
                result = 1;
                if ( jkGuiRend_menuNestDepth )
                    jkGuiRend_bStateChangePending = 1;
                jkSmack_stopTick = 1;
                jkSmack_nextGuiState = JK_GAMEMODE_TITLE;
                break;
            case JK_GAMEMODE_VIDEO2:
                result = 1;
                if (jkGuiRend_menuNestDepth)
                    jkGuiRend_bStateChangePending = 1;
                jkSmack_stopTick = 1;

                // Added: Return debug-launched videos to the main menu.
                jkSmack_nextGuiState = jkMain_bDebugVideoPlayback
                    ? JK_GAMEMODE_MAIN
                    : JK_GAMEMODE_CUTSCENE;

                jkMain_bDebugVideoPlayback = 0;
                break;
            case JK_GAMEMODE_VIDEO3:
                result = 1;
                if ( jkGuiRend_menuNestDepth )
                    jkGuiRend_bStateChangePending = 1;
                jkSmack_stopTick = 1;
                jkSmack_nextGuiState = JK_GAMEMODE_ENDLEVEL;
                break;
            case JK_GAMEMODE_VIDEO4:
            case JK_GAMEMODE_MOTS_CUTSCENE: // MOTS added
                result = 1;
                if ( jkGuiRend_menuNestDepth )
                    jkGuiRend_bStateChangePending = 1;
                jkSmack_stopTick = 1;
                jkSmack_nextGuiState = JK_GAMEMODE_GAMEPLAY;
                break;
            default:
                return;
        }
    }
    return;
}

void jkMain_VideoLeave(int a1, int a2)
{
    // Added: Fix a bug with the door on Level 10?
    //if (Main_bMotsCompat && !sithNet_isMulti )
    //    sithTime_Resume();

    if ( jkMain_bStoryVideo ) // Added
    {
        jkMain_StoryVideoLeave(a1);
        return;
    }

    jkCutscene_sub_421410();
    if ( a1 == JK_GAMEMODE_VIDEO3 || a1 == JK_GAMEMODE_VIDEO4 )
    {
        jkMain_StartNextLevelInEpisode(0, 1);
    }
    else if ( sithMulti_IsCoop() && a1 == JK_GAMEMODE_MOTS_CUTSCENE )
    {
        jkCoop_IntermissionEnd();
    }
}

// Added: a campaign goes from its last level to the credits, and nothing on the
// way closed its game. The room stayed in the lobby, and the next campaign began
// with what the player carried at the end of this one. A guest leaves at once,
// the host some seconds later: the guest has yet to hear that the level is over.
static uint32_t jkMain_msecCredits;

void jkMain_CreditsShow(int a1, int a2)
{
    jkMain_msecCredits = stdPlatform_GetTimeMsec();
    if ( !jkCredits_Show() )
    {
        if ( jkGuiRend_menuNestDepth )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
    }
}

void jkMain_CreditsTick(int a1)
{
    if ( sithNet_isMulti && (!sithNet_isServer || stdPlatform_GetTimeMsec() - jkMain_msecCredits >= 5000) )
        sithMulti_Shutdown();

    if ( jkCredits_Tick() )
    {
        if ( jkGuiRend_menuNestDepth )
            jkGuiRend_bStateChangePending = 1;
        jkSmack_stopTick = 1;
        jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
    }
}

void jkMain_CreditsLeave(int a1, int a2)
{
    if ( sithNet_isMulti ) // Added: skipped before that
        sithMulti_Shutdown();

    jkCredits_Skip();
}

void jkMain_CutsceneShow(int a1, int a2)
{
    jkGuiMain_ShowCutscenes();
}

void jkMain_CutsceneTick(int a1)
{
    ;
}

void jkMain_CutsceneLeave(int a1, int a2)
{
    ;
}

int jkMain_SwitchTo13()
{
    signed int result; // eax

    result = 1;
    if ( jkGuiRend_menuNestDepth )
        jkGuiRend_bStateChangePending = 1;
    jkSmack_stopTick = 1;
    jkSmack_nextGuiState = JK_GAMEMODE_CREDITS;
    return result;
}

int jkMain_SwitchTo12()
{
    signed int result; // eax

    result = 1;
    if ( jkGuiRend_menuNestDepth )
        jkGuiRend_bStateChangePending = 1;
    jkSmack_stopTick = 1;
    jkSmack_nextGuiState = JK_GAMEMODE_CUTSCENE;
    return result;
}

int jkMain_SwitchTo4(const char *pFpath)
{
    int result; // eax

    jkRes_FileExists(pFpath, jkMain_aLevelJklFname, 128);
    result = 1;
    if ( jkGuiRend_menuNestDepth )
        jkGuiRend_bStateChangePending = 1;
    jkSmack_stopTick = 1;
    jkSmack_nextGuiState = JK_GAMEMODE_VIDEO2;
    return result;
}

// Added: Launch a standalone video from Debug Play.
int jkMain_SwitchToDebugVideo(const char* pFpath)
{
    jkMain_bDebugVideoPlayback = 1;
    return jkMain_SwitchTo4(pFpath);
}

// Added: Launch a Debug Play video as a campaign cutscene,
// allowing normal episode progression when playback finishes.
int jkMain_SwitchToDebugEpisodeVideo(const char* pFpath)
{
    if (!pFpath)
        return 0;

    jkRes_FileExists(pFpath, jkMain_aLevelJklFname, 128);

    if (jkGuiRend_menuNestDepth)
        jkGuiRend_bStateChangePending = 1;

    jkSmack_stopTick = 1;
    jkSmack_nextGuiState = JK_GAMEMODE_VIDEO4;

    return 1;
}

// MOTS added
void jkMain_StartupCutscene(char *pCutsceneStr)
{
    char local_80 [128];

    if ( sithMulti_IsCoop() ) // Added: seen before the level (jkMain_FindOpeningVideo)
        return;

    jkPlayer_WriteConfSwap(playerThings + playerThingIdx, 1, pCutsceneStr);
    _sprintf(local_80,"video%c%s", '\\', pCutsceneStr);

    if (util_FileExists(local_80)) {
        jkRes_FileExists(local_80, jkMain_motsIdk, 0x80);
    }
}

#if defined(SDL2_RENDER) || defined(TARGET_RETRO_HOMEBREW)
void jkMain_FixRes()
{
    if (!jkGame_isDDraw)
        return;
    
    uint32_t newW = Window_xSize;
    uint32_t newH = Window_ySize;

    //if (jkGame_isDDraw)
    {
        newW = (uint32_t)((flex_t)Window_xSize * ((480.0*2.0)/Window_ySize));
        newH = 480*2;
    }

    if (newW > Window_xSize)
    {
        newW = Window_xSize;
        newH = Window_ySize;
    }

    if (newW < 640)
        newW = 640;
    if (newH < 480)
        newH = 480;

#ifdef TARGET_DREAMCAST
    newW = 640;
    newH = 480;
#endif

    Video_modeStruct.viewSizeIdx = 0;
    Video_modeStruct.aViewSizes[Video_modeStruct.viewSizeIdx].xMin = 0;
    Video_modeStruct.aViewSizes[Video_modeStruct.viewSizeIdx].yMin = 0;
    Video_modeStruct.aViewSizes[Video_modeStruct.viewSizeIdx].xMax = newW / 2;
    Video_modeStruct.aViewSizes[Video_modeStruct.viewSizeIdx].yMax = newH / 2;
    
    stdDisplay_pCurVideoMode->format.width = newW;
    stdDisplay_pCurVideoMode->format.height = newH;
    stdDisplay_pCurVideoMode->widthMaybe = newW;
    stdDisplay_pCurVideoMode->format.rowWidth = newW;
    stdDisplay_pCurVideoMode->format.rowSize = newW;
    
    Video_menuBuffer.format.rowWidth = newW;
    Video_otherBuf.format.rowWidth = newW;
    Video_menuBuffer.format.rowSize = newW;
    Video_otherBuf.format.rowSize = newW;
    Video_menuBuffer.format.width = newW;
    Video_otherBuf.format.width = newW;
    Video_menuBuffer.format.height = newH;
    Video_otherBuf.format.height = newH;
    
    _memcpy(&Video_format, &stdDisplay_pCurVideoMode->format, sizeof(tRasterInfo));
    _memcpy(&Video_format2, &stdDisplay_pCurVideoMode->format, sizeof(tRasterInfo));
    
    Video_format.width = newW;
    Video_format.height = newH;
    
    jkDev_Close();
    jkHud_Close();
    if (Main_bMotsCompat) {
        jkHudScope_Close();
        jkHudCameraView_Close();
    }
    jkHudInv_Close();
    sithCamera_Close();
    rdCanvas_Free(Video_pCanvas);

#if defined(SDL2_RENDER)
    rdCanvas_Free(Video_pCanvasOverlayMap);
#endif

    jkHudInv_LoadItemRes();
    jkHud_Open();
    if (Main_bMotsCompat) {
        jkHudScope_Open();
        jkHudCameraView_Open();
    }
    jkDev_Open();
    
    Video_pCanvas = rdCanvas_New(2, Video_pMenuBuffer, Video_pVbufIdk, 0, 0, newW, newH, 6);
#if defined(SDL2_RENDER)
    Video_pCanvasOverlayMap = rdCanvas_New(2, Video_pOverlayMapBuffer, Video_pOverlayMapBuffer, 0, 0, newW, newH, 6);
#endif
    sithCamera_Open(Video_pCanvas, stdDisplay_pCurVideoMode->widthMaybe);
}

int jkMain_SetVideoMode()
{
    signed int result; // eax
    char16_t *v1; // eax
    char16_t *v2; // eax
    char16_t *v3; // [esp-4h] [ebp-10h]
    char16_t *v4; // [esp-4h] [ebp-10h]

    if ( jkGame_isDDraw )
        return 0;
    
    /*if ( !sithNet_isMulti )
    {
        jkMain_bInModalGui = 1;
        //sithControl_Close();
        v3 = jkStrings_GetUniStringWithFallback("ERR_CHANGING_VIDEO_DESC");
        v1 = jkStrings_GetUniStringWithFallback("ERR_CHANGING_VIDEO_MODE");
        jkGuiDialog_ErrorDialog(v1, v3);
        //sithControl_Open();
        jkMain_bInModalGui = 0;
    }*/
    
    sithControl_Open();
    sithRender_SetExtraThingRenderFunc(jkPlayer_renderSaberWeaponMesh);

    uint32_t newW = Window_xSize;
    uint32_t newH = Window_ySize;

    //if (jkGame_isDDraw)
    {
        newW = (uint32_t)((flex_t)Window_xSize * ((480.0*2.0)/Window_ySize));
        newH = 480*2;
    }

    if (newW > Window_xSize)
    {
        newW = Window_xSize;
        newH = Window_ySize;
    }

    if (newW < 640)
        newW = 640;
    if (newH < 480)
        newH = 480;

    Video_modeStruct.viewSizeIdx = 0;
    Video_modeStruct.aViewSizes[Video_modeStruct.viewSizeIdx].xMin = 0;
    Video_modeStruct.aViewSizes[Video_modeStruct.viewSizeIdx].yMax = 0;
    Video_modeStruct.aViewSizes[Video_modeStruct.viewSizeIdx].xMax = newW / 2;
    Video_modeStruct.aViewSizes[Video_modeStruct.viewSizeIdx].yMax = newH / 2;

    stdDisplay_pCurVideoMode->format.width = newW;
    stdDisplay_pCurVideoMode->format.height = newH;
    stdDisplay_pCurVideoMode->widthMaybe = newW;
    stdDisplay_pCurVideoMode->format.rowWidth = newW;
    stdDisplay_pCurVideoMode->format.rowSize = newW;
    
    Video_menuBuffer.format.rowWidth = newW;
    Video_otherBuf.format.rowWidth = newW;
    Video_menuBuffer.format.rowSize = newW;
    Video_otherBuf.format.rowSize = newW;
    Video_menuBuffer.format.width = newW;
    Video_otherBuf.format.width = newW;
    Video_menuBuffer.format.height = newH;
    Video_otherBuf.format.height = newH;
    
    _memcpy(&Video_format, &stdDisplay_pCurVideoMode->format, sizeof(tRasterInfo));
    _memcpy(&Video_format2, &stdDisplay_pCurVideoMode->format, sizeof(tRasterInfo));
    
    Video_format.width = newW;
    Video_format.height = newH;
    
    Window_AddMsgHandler(Windows_GdiHandler);
    
    stdPalEffects_RefreshPalette();
    sithRender_SetPalette(stdDisplay_GetPalette());

    jkHudInv_LoadItemRes();
    // Added close
    jkHud_Close();
    if (Main_bMotsCompat) {
        jkHudScope_Close();
        jkHudCameraView_Close();
    }
    jkHud_Open();
    if (Main_bMotsCompat) {
        jkHudScope_Open();
        jkHudCameraView_Open();
    }
    jkDev_Open();
    
    rdroid_curAcceleration = 1;
    Video_pCanvas = rdCanvas_New(2, Video_pMenuBuffer, Video_pVbufIdk, 0, 0, newW, newH, 6);
#if defined(SDL2_RENDER)
    Video_pCanvasOverlayMap = rdCanvas_New(2, Video_pOverlayMapBuffer, Video_pOverlayMapBuffer, 0, 0, newW, newH, 6);
#endif
#ifdef JKM_LIGHTING
    if (Main_bMotsCompat) {
        sithRender_SetRenderFlags(0xaa);
    }
    else {
        sithRender_SetRenderFlags(0x2a);
    }
#else
    sithRender_SetRenderFlags(0x2a);
#endif
    sithRender_SetGeoMode(Video_modeStruct.geoMode);
    sithRender_SetLightingMode(Video_modeStruct.lightMode);
    sithRender_SetTexMode(Video_modeStruct.texMode);
    sithCamera_Open(Video_pCanvas, stdDisplay_pCurVideoMode->widthMaybe);

    stdDisplay_SetMode(0, 0, 0);

    Video_bOpened = 1;
    jkGame_isDDraw = 1;
    return 1;
}
#endif
