/*
 * OpenJedaii. Infernal Machine levels in OpenJedaii's own engine.
 *
 * Main_Startup brings up the window, the renderer and the settings, as it does
 * for DroidWorks. Everything else that the mode needs is here.
 */
#include "Indy/indyGame.h"
#include "Indy/indyAudio.h"
#include "Indy/indyDesktop.h"
#include "Indy/indyMinds.h"
#include "Indy/indyPlayer.h"
#include "Indy/indyPoses.h"
#include "Indy/indyScene.h"
#include "Indy/indyScripts.h"
#include "Indy/indyThings.h"
#include "Indy/indyVerbs.h"
#include "Indy/indyWorld.h"

#include "AI/sithAI.h"
#include "Cog/sithCog.h"
#include "Devices/sithConsole.h"
#include "Devices/sithControl.h"
#include "Devices/sithSoundMixer.h"
#include "Engine/rdCamera.h"
#include "Engine/rdCanvas.h"
#include "Engine/rdroid.h"
#include "Engine/sithCamera.h"
#include "Engine/sithCollision.h"
#include "Engine/sithIntersect.h"
#include "Engine/sithRender.h"
#include "Gameplay/sithEvent.h"
#include "Gameplay/sithTime.h"
#include "General/stdMath.h"
#include "General/stdPalEffects.h"
#include "Main/jkGame.h"
#include "Main/jkGob.h"
#include "Main/jkRes.h"
#include "Main/sithMain.h"
#include "Platform/std3D.h"
#include "Platform/stdControl.h"
#include "Primitives/rdMatrix.h"
#include "Primitives/rdVector.h"
#include "Win95/Video.h"
#include "Win95/Window.h"
#include "Win95/stdDisplay.h"
#include "Win95/stdGob.h"
#include "World/jkPlayer.h"
#include "World/sithSurface.h"
#include "World/sithThing.h"
#include "World/sithWorld.h"
#include "stdPlatform.h"
#include "jk.h"

#include <math.h>

extern int Window_resized;

#define OJ_INDY_FLY_SPEED   (1.0)   // a person runs about this far in a second
#define OJ_INDY_FAST        (4.0)
#define OJ_INDY_FLY_RADIUS  (0.05)
#define OJ_INDY_MOUSE       (0.12)  // degrees per count
#define OJ_INDY_KEY_TURN    (90.0)  // degrees per second
#define OJ_INDY_WALK_TURN   (150.0) // the same on foot
#define OJ_INDY_SIDEWAYS    (2.0f)  // with a key for ahead or back too, he goes more to the side
#define OJ_INDY_FRAME_MSEC  (34)    // while a picture is taken, or a scene passes by
#define OJ_INDY_LONG_SCENE  (600000) // milliseconds. No scene takes longer

static ojIndyGameRequest ojIndyGame_request;
static rdVector3 ojIndyGame_pos;
static rdVector3 ojIndyGame_pyr;
static SithSector* ojIndyGame_pSector;
static int ojIndyGame_bOpen;
static int ojIndyGame_bWalking;
static uint32_t ojIndyGame_keys;    // held in the last frame, see OJ_INDY_KEY_FORWARD
static int ojIndyGame_frames;
static flex_t ojIndyGame_rest;      // time that is too short for a step yet
static uint32_t ojIndyGame_steps;
static int ojIndyGame_bBegun;       // the level's opening knows that it can go on
static int ojIndyGame_exitCode = -1;

void ojIndyGame_Request(const ojIndyGameRequest* pRequest)
{
    ojIndyGame_request = *pRequest;
    ojIndyGame_exitCode = 2;
    Main_bIndy = 1;
}

int ojIndyGame_ExitCode(void)
{
    return ojIndyGame_exitCode;
}

int ojIndyGame_IsPicture(void)
{
    return ojIndyGame_request.shotPath[0] != 0;
}

void ojIndyGame_EndLevel(void)
{
    if (!ojIndyGame_IsPicture())
        g_should_exit = 1;
}

static void ojIndyGame_FreeRequest(void)
{
    free(ojIndyGame_request.pLevel);
    free(ojIndyGame_request.pShared);
    ojIndyGame_request.pLevel = ojIndyGame_request.pShared = NULL;
}

// ---- the camera ----

// The room around a point. Rooms can overlap a little at their openings, so look near the last one first.
static SithSector* ojIndyGame_FindSector(const rdVector3* pPos)
{
    SithWorld* pWorld = sithWorld_g_pCurrentWorld;
    if (ojIndyGame_pSector && sithIntersect_IsSphereInSector(pPos, 0.0, ojIndyGame_pSector))
        return ojIndyGame_pSector;
    for (int i = 0; i < pWorld->numSectors; i++)
    {
        if (sithIntersect_IsSphereInSector(pPos, 0.0, &pWorld->aSectors[i]))
            return &pWorld->aSectors[i];
    }
    return NULL;
}

// A place with something to see: dry, and with more walls than sky.
static int ojIndyGame_IsScenery(const SithSector* pSector)
{
    int walls = 0;
    for (int i = 0; i < pSector->numSurfaces; i++)
    {
        const SithSurface* pSurface = &pSector->surfaces[i];
        if (pSurface->flags & (SITH_SURFACE_HORIZONSKY | SITH_SURFACE_CEILINGSKY))
            walls--;
        else if (!pSurface->pAdjoin && pSurface->surfaceInfo.face.material)
            walls++;
    }
    return walls > 0 && !(pSector->flags & SITH_SECTOR_UNDERWATER)
        && sithIntersect_IsSphereInSector(&pSector->center, 0.0, pSector);
}

static void ojIndyGame_PlaceCamera(void)
{
    SithWorld* pWorld = sithWorld_g_pCurrentWorld;
    rdVector_Zero3(&ojIndyGame_pyr);
    ojIndyGame_pSector = NULL;
    if (ojIndyGame_request.bHasView)
    {
        const float* v = ojIndyGame_request.view;
        rdVector_Set3(&ojIndyGame_pos, v[0], v[1], v[2]);
        rdVector_Set3(&ojIndyGame_pyr, v[3], v[4], 0.0);
        ojIndyGame_pSector = ojIndyGame_FindSector(&ojIndyGame_pos);
        if (ojIndyGame_pSector)
            return;
        stdPlatform_Printf("OpenJedaii Indy: no room at %f %f %f.\n", v[0], v[1], v[2]);
    }

    for (int i = 0; i < pWorld->numSectors; i++)
    {
        SithSector* pSector = &pWorld->aSectors[i];
        if (ojIndyGame_IsScenery(pSector) && (!ojIndyGame_pSector || pSector->radius > ojIndyGame_pSector->radius))
            ojIndyGame_pSector = pSector;
    }
    if (!ojIndyGame_pSector)
        ojIndyGame_pSector = pWorld->aSectors;
    ojIndyGame_pos = ojIndyGame_pSector->center;
}

// Teotihuacan starts outside in the dark, and its opening scene takes him into the pyramid before the player gets to
// move him. If it doesn't run, he goes there at once, unless somebody has edited where the level starts.
static void ojIndyGame_FollowOpening(void)
{
    const rdVector3 start = {0.0, -4.075, 1.442};
    rdVector3 way, place = {0.0, -2.764276, 0.39};
    rdVector_Sub3(&way, &ojIndyPlayer_GetThing()->position, &start);
    if (!__strcmpi(sithWorld_g_pCurrentWorld->map_jkl_fname, "08_teo.cnd") && rdVector_Len3(&way) < 0.01)
        ojIndyPlayer_Place(&place, ojIndyGame_FindSector(&place), 0.0);
}

// Through Indy's eyes, or as a scene wants it.
static void ojIndyGame_FollowIndy(void)
{
    SithSector* pScene = ojIndyScene_GetCamera(&ojIndyGame_pos, &ojIndyGame_pyr);
    if (!pScene)
    {
        ojIndyGame_pSector = ojIndyPlayer_GetCamera(&ojIndyGame_pos, &ojIndyGame_pyr);
        return;
    }
    ojIndyGame_pSector = pScene;
    ojIndyGame_pSector = ojIndyGame_FindSector(&ojIndyGame_pos);
    if (!ojIndyGame_pSector)
        ojIndyGame_pSector = pScene;
}

// He stands at the level's start, or at the place that was asked for.
static void ojIndyGame_PlaceIndy(void)
{
    ojIndyGame_bWalking = 0;
    if (!ojIndyPlayer_GetThing())
    {
        if (ojIndyGame_request.bWalk)
            stdPlatform_Printf("OpenJedaii Indy: this level has no place where Indy starts.\n");
        return;
    }
    if (!ojIndyScripts_AreReady())
        ojIndyGame_FollowOpening();
    if (!ojIndyGame_request.bWalk)
        return;
    if (ojIndyGame_request.bHasView && ojIndyGame_FindSector(&ojIndyGame_pos))
        ojIndyPlayer_Place(&ojIndyGame_pos, ojIndyGame_pSector, ojIndyGame_pyr.y);
    ojIndyGame_bWalking = 1;
    ojIndyGame_FollowIndy();
}

// Everybody takes his pose before the first picture.
static void ojIndyGame_Settle(void)
{
    const flex_t seconds = sithTime_g_frameTimeFlex;
    sithTime_g_frameTimeFlex = 0.05;
    for (int i = 0; i < 4; i++)
        ojIndyThings_Advance(sithTime_g_frameTimeFlex, NULL);
    sithTime_g_frameTimeFlex = seconds;
}

// Moves the camera until it meets a wall, then along that wall.
static void ojIndyGame_Move(rdVector3 move)
{
    for (int i = 0; i < 4; i++)
    {
        rdVector3 dir = move;
        const flex_t dist = rdVector_Normalize3Acc(&dir);
        if (dist < 0.00001)
            return;

        flex_t moved = dist;
        rdVector3 wall = {0};
        SithSector* pSector = ojIndyGame_pSector;
        sithCollision_SearchForCollisions(pSector, NULL, &ojIndyGame_pos, &dir, dist, OJ_INDY_FLY_RADIUS, RAYCAST_1);
        for (SithCollision* pHit = sithCollision_PopStack(); pHit; pHit = sithCollision_PopStack())
        {
            if (pHit->type & SITHCOLLISION_ADJOINCROSS)
            {
                pSector = pHit->surface->pAdjoin->sector;
            }
            else if (pHit->type & SITHCOLLISION_WORLD)
            {
                moved = stdMath_Clamp(pHit->distance, 0.0, dist);
                wall = pHit->hitNorm;
                break;
            }
        }
        sithCollision_DecreaseStackLevel();

        rdVector_ScaleAdd3Acc(&ojIndyGame_pos, &dir, moved);
        ojIndyGame_pSector = pSector;
        if (moved >= dist)
            return;
        rdVector_Scale3(&move, &dir, dist - moved);
        rdVector_ScaleAdd3Acc(&move, &wall, -rdVector_Dot3(&move, &wall));
    }
}

static flex_t ojIndyGame_Keys(uint32_t keys, uint32_t more, uint32_t less)
{
    return ((keys & more) != 0) - ((keys & less) != 0);
}

static void ojIndyGame_Fly(uint32_t keys, flex_t turn, flex_t look, flex_t seconds)
{
    ojIndyGame_pyr.x = stdMath_Clamp(ojIndyGame_pyr.x + look, -85.0, 85.0);
    ojIndyGame_pyr.y += turn + ojIndyGame_Keys(keys, OJ_INDY_KEY_TURNLEFT, OJ_INDY_KEY_TURNRIGHT) * OJ_INDY_KEY_TURN * seconds;
    ojIndyGame_pyr.y = stdMath_NormalizeAngle(ojIndyGame_pyr.y);

    rdVector3 move;
    move.x = ojIndyGame_Keys(keys, OJ_INDY_KEY_RIGHT, OJ_INDY_KEY_LEFT);
    move.y = ojIndyGame_Keys(keys, OJ_INDY_KEY_FORWARD, OJ_INDY_KEY_BACK);
    move.z = 0.0;
    rdMatrix34 orient;
    rdMatrix_BuildRotate34(&orient, &ojIndyGame_pyr);
    rdMatrix_TransformVector34Acc(&move, &orient);
    move.z += ojIndyGame_Keys(keys, OJ_INDY_KEY_UP, OJ_INDY_KEY_DOWN);
    if (rdVector_Normalize3Acc(&move) > 0.0)
    {
        rdVector_Scale3Acc(&move, OJ_INDY_FLY_SPEED * (keys & OJ_INDY_KEY_SHIFT ? OJ_INDY_FAST : 1.0) * seconds);
        ojIndyGame_Move(move);
    }
}

// What the player wants Indy to do. Nothing in a scene.
static void ojIndyGame_GetWish(ojIndyWish* pWish, uint32_t keys, uint32_t pressed, flex_t turn, flex_t look)
{
    _memset(pWish, 0, sizeof(*pWish));
    if (!ojIndyGame_bWalking || ojIndyScene_IsLocked())
        return;
    pWish->way[0] = (float)ojIndyGame_Keys(keys, OJ_INDY_KEY_RIGHT, OJ_INDY_KEY_LEFT) * OJ_INDY_SIDEWAYS;
    pWish->way[1] = (float)ojIndyGame_Keys(keys, OJ_INDY_KEY_FORWARD, OJ_INDY_KEY_BACK);
    pWish->up = (float)ojIndyGame_Keys(keys, OJ_INDY_KEY_UP, OJ_INDY_KEY_DOWN);
    pWish->turn = turn;
    pWish->turnSpeed = ojIndyGame_Keys(keys, OJ_INDY_KEY_TURNLEFT, OJ_INDY_KEY_TURNRIGHT) * OJ_INDY_WALK_TURN;
    pWish->look = look;
    pWish->bSlowly = (keys & OJ_INDY_KEY_SHIFT) != 0;
    pWish->bJump = (pressed & OJ_INDY_KEY_UP) != 0; // once for every press
    pWish->bUse = (pressed & OJ_INDY_KEY_USE) != 0;
}

// ---- time ----

// The clock knows whole milliseconds only, and a second has 150 steps. So some take 6 of them and others 7.
static uint32_t ojIndyGame_NextStepMsec(void)
{
    const uint32_t perSecond = (uint32_t)TARGET_PHYSTICK_FPS;
    const uint32_t step = ojIndyGame_steps++ % perSecond;
    return (step + 1) * 1000 / perSecond - step * 1000 / perSecond;
}

// One step of everything in a level that has scripts, as sithUpdate does it.
static void ojIndyGame_StepLevel(void)
{
    sithEvent_Process();
    sithAI_Process();
    sithSurface_Tick(sithTime_g_frameTimeFlex);
    sithThing_Update(sithTime_g_frameTimeFlex, sithTime_g_frameTime);
    ojIndyPlayer_Step(sithTime_g_frameTimeFlex);
    ojIndyScene_Advance(sithTime_g_frameTimeFlex);
    sithCog_ProcessCogs();
}

// What happens in this frame. The clock has gone on already, and every step sees the time that it stands for.
static void ojIndyGame_Live(const ojIndyWish* pWish, flex_t seconds)
{
    const int bScripts = ojIndyScripts_AreReady();
    const uint32_t frameTime = sithTime_g_frameTime;
    const flex_t frameSeconds = sithTime_g_frameTimeFlex;
    const uint32_t end = sithTime_g_msecGameTime;
    if (bScripts || ojIndyGame_bWalking)
        ojIndyPlayer_Steer(pWish, seconds);

    sithTime_g_msecGameTime -= frameTime;
    sithTime_g_frameTimeFlex = DELTA_PHYSTICK_FPS;
    for (ojIndyGame_rest += seconds; ojIndyGame_rest >= DELTA_PHYSTICK_FPS; ojIndyGame_rest -= DELTA_PHYSTICK_FPS)
    {
        sithTime_g_frameTime = ojIndyGame_NextStepMsec();
        sithTime_g_secGameTime = (flex32_t)sithTime_g_msecGameTime * 0.001;
        if (bScripts)
            ojIndyGame_StepLevel();
        else if (ojIndyGame_bWalking)
            ojIndyPlayer_Step(DELTA_PHYSTICK_FPS);
        sithTime_g_msecGameTime += sithTime_g_frameTime;
    }
    sithTime_g_msecGameTime = end;
    sithTime_g_secGameTime = (flex32_t)end * 0.001;
    sithTime_g_frameTime = frameTime;
    sithTime_g_frameTimeFlex = frameSeconds;

    if (bScripts || ojIndyGame_bWalking)
        ojIndyPlayer_Finish(seconds);
    if (!bScripts)
        ojIndyThings_Advance(seconds, ojIndyGame_bWalking ? ojIndyPlayer_GetThing() : NULL);
    else if (!ojIndyGame_bBegun && seconds > 0.0)
    {
        // The original does this once it has saved the game at the start of a level. An opening waits for that.
        ojIndyGame_bBegun = 1;
        sithCog_SendMessage(sithCog_g_pMasterCog, SITH_MESSAGE_USER0, 0, 0, 0, 0, 0);
    }
}

static void ojIndyGame_SetFrameTime(uint32_t msec)
{
    sithTime_g_msecGameTime += msec - sithTime_g_frameTime;
    sithTime_g_secGameTime = sithTime_g_msecGameTime * 0.001;
    sithTime_g_frameTime = msec;
    sithTime_g_frameTimeFlex = msec * 0.001;
}

static void ojIndyGame_PassTime(void)
{
    const ojIndyWish wish = {{0}};
    sithTime_g_frameTime = 0;
    ojIndyGame_SetFrameTime(OJ_INDY_FRAME_MSEC);
    ojIndyGame_Live(&wish, sithTime_g_frameTimeFlex);
}

// A scene passes by, and nobody sees or hears it.
static void ojIndyGame_SkipScene(void)
{
    const uint32_t frameTime = sithTime_g_frameTime;
    const flex_t frameSeconds = sithTime_g_frameTimeFlex;
    ojIndyScene_SetSilent(1);
    for (int i = 0; ojIndyScene_IsLocked() && i < OJ_INDY_LONG_SCENE / OJ_INDY_FRAME_MSEC; i++)
        ojIndyGame_PassTime();
    ojIndyScene_SetSilent(0);
    sithTime_g_frameTime = frameTime;
    sithTime_g_frameTimeFlex = frameSeconds;
}

// Starts the level's scripts. Its opening scene is for whoever plays.
static void ojIndyGame_Begin(void)
{
    ojIndyScripts_Start();
    if (ojIndyGame_request.bWalk && !ojIndyGame_request.bHasView && (ojIndyGame_request.bScene || !ojIndyGame_IsPicture()))
        return;
    for (int i = 0; !ojIndyScene_IsLocked() && i < 1000 / OJ_INDY_FRAME_MSEC; i++)
        ojIndyGame_PassTime();
    ojIndyGame_SkipScene();
}

static uint32_t ojIndyGame_ReadKeys(void)
{
    static const struct { int key, also; uint32_t bit; } aKeys[] = {
        {DIK_W, DIK_UP, OJ_INDY_KEY_FORWARD}, {DIK_S, DIK_DOWN, OJ_INDY_KEY_BACK},
        {DIK_A, DIK_A, OJ_INDY_KEY_LEFT}, {DIK_D, DIK_D, OJ_INDY_KEY_RIGHT},
        {DIK_LEFT, DIK_LEFT, OJ_INDY_KEY_TURNLEFT}, {DIK_RIGHT, DIK_RIGHT, OJ_INDY_KEY_TURNRIGHT},
        {DIK_PRIOR, DIK_PRIOR, OJ_INDY_KEY_LOOKUP}, {DIK_NEXT, DIK_NEXT, OJ_INDY_KEY_LOOKDOWN},
        {DIK_SPACE, DIK_SPACE, OJ_INDY_KEY_UP}, {DIK_LCONTROL, DIK_C, OJ_INDY_KEY_DOWN},
        {DIK_LSHIFT, DIK_RSHIFT, OJ_INDY_KEY_SHIFT}, {DIK_F, DIK_F, OJ_INDY_KEY_FLY},
        {DIK_E, DIK_RETURN, OJ_INDY_KEY_USE}};
    uint32_t keys = 0;
    stdControl_ReadControls();
    if (stdControl_ReadKey(DIK_ESCAPE, NULL))
        g_should_exit = 1;
    for (int i = 0; i < (int)(sizeof(aKeys) / sizeof(aKeys[0])); i++)
    {
        if (stdControl_ReadKey(aKeys[i].key, NULL) || stdControl_ReadKey(aKeys[i].also, NULL))
            keys |= aKeys[i].bit;
    }
    stdControl_FinishRead();
    return keys;
}

// The keys that are held for a picture, frame by frame. The first pictures of all are for the graphics driver only.
static uint32_t ojIndyGame_NextPress(void)
{
    ojIndyPress* pPress = ojIndyGame_request.aPresses;
    if (ojIndyGame_frames < 2)
        return 0;
    while (ojIndyGame_request.numPresses && !pPress->frames)
    {
        ojIndyGame_request.numPresses--;
        memmove(pPress, pPress + 1, sizeof(ojIndyPress) * ojIndyGame_request.numPresses);
    }
    if (!ojIndyGame_request.numPresses)
        return 0;
    pPress->frames--;
    return pPress->keys;
}

static void ojIndyGame_Steer(flex_t seconds)
{
    const int bPicture = ojIndyGame_IsPicture();
    uint32_t keys = ojIndyGame_ReadKeys();
    flex_t turn = -Window_lastXRel * OJ_INDY_MOUSE;
    flex_t look = -Window_lastYRel * OJ_INDY_MOUSE;
    Window_lastXRel = Window_lastYRel = 0;
    if (bPicture)
    {
        keys = ojIndyGame_NextPress();
        turn = look = 0.0;
        if (ojIndyGame_frames < 2)
            seconds = 0.0;
    }
    uint32_t pressed = keys & ~ojIndyGame_keys;
    ojIndyGame_keys = keys;
    look += ojIndyGame_Keys(keys, OJ_INDY_KEY_LOOKUP, OJ_INDY_KEY_LOOKDOWN) * OJ_INDY_KEY_TURN * seconds;

    if ((pressed & OJ_INDY_KEY_UP) && ojIndyGame_bWalking && ojIndyScene_GetKind() > 0)
    {
        ojIndyGame_SkipScene();
        pressed = 0; // he doesn't jump as well
    }
    else if ((pressed & OJ_INDY_KEY_FLY) && !(ojIndyGame_bWalking && ojIndyScene_IsLocked()))
    {
        if (ojIndyGame_bWalking)
        {
            ojIndyGame_bWalking = 0; // the camera stays where it is
            ojIndyPlayer_GetThing()->fading = 0.0;
        }
        else
        {
            ojIndyGame_bWalking = ojIndyPlayer_Place(&ojIndyGame_pos, ojIndyGame_pSector, ojIndyGame_pyr.y);
        }
    }
    ojIndyWish wish;
    ojIndyGame_GetWish(&wish, keys, pressed, turn, look);
    ojIndyGame_Live(&wish, seconds);
    if (ojIndyGame_bWalking)
        ojIndyGame_FollowIndy();
    else
        ojIndyGame_Fly(keys, turn, look, seconds);
    sithSoundMixer_Update(seconds);
}

// ---- the picture ----

static void ojIndyGame_OpenView(void)
{
    _memcpy(&Video_format, &Video_menuBuffer.format, sizeof(Video_format)); // detail distances grow with the window
    Video_pCanvas = rdCanvas_New(2, Video_pMenuBuffer, Video_pVbufIdk, 0, 0, Video_menuBuffer.format.width, Video_menuBuffer.format.height, 6);
    sithCamera_g_pCurCamera = NULL; // sithCamera_Open would follow a player, and there is none yet
    sithCamera_Open(Video_pCanvas, 1.0);
    sithCamera_g_pCurCamera = &sithCamera_g_aCameras[0];
    rdCamera_SetCurrent(&sithCamera_g_pCurCamera->rdCamera);
}

static void ojIndyGame_CloseView(void)
{
    sithCamera_g_pCurCamera = NULL;
    sithCamera_Close();
    rdCanvas_Free(Video_pCanvas);
    Video_pCanvas = NULL;
}

static int ojIndyGame_IsPressing(void)
{
    for (int i = 0; i < ojIndyGame_request.numPresses; i++)
    {
        if (ojIndyGame_request.aPresses[i].frames)
            return 1;
    }
    return 0;
}

// Says where everybody is, for whoever took the picture.
static void ojIndyGame_Report(void)
{
    const SithThing* pIndy = ojIndyPlayer_GetThing();
    printf("{\"game\":\"indy\",\"camera\":{\"position\":[%.6f,%.6f,%.6f],\"pitch\":%.4f,\"yaw\":%.4f,\"sector\":%d}",
           (double)ojIndyGame_pos.x, (double)ojIndyGame_pos.y, (double)ojIndyGame_pos.z, (double)ojIndyGame_pyr.x,
           (double)ojIndyGame_pyr.y, (int)(ojIndyGame_pSector - sithWorld_g_pCurrentWorld->aSectors));
    if (pIndy)
    {
        rdVector3 pyr;
        rdMatrix_ExtractAngles34(&pIndy->orient, &pyr);
        printf(",\"indy\":{\"position\":[%.6f,%.6f,%.6f],\"yaw\":%.4f,\"sector\":%d,\"onFloor\":%s,\"treasure\":%d}",
               (double)pIndy->position.x, (double)pIndy->position.y, (double)pIndy->position.z, (double)pyr.y,
               (int)(pIndy->sector - sithWorld_g_pCurrentWorld->aSectors), pIndy->attach_flags ? "true" : "false",
               ojIndyPlayer_GetTreasure());
    }
    printf(",\"scripts\":%s,\"scene\":%s", ojIndyScripts_AreReady() ? "true" : "false", ojIndyScene_IsLocked() ? "true" : "false");
    printf("}\n");
    fflush(stdout);
}

// How many degrees the picture shows. What scripts count as 90 is what the player has chosen. A scene's own camera shows
// everybody the same from bottom to top, however wide his screen is.
static flex_t ojIndyGame_GetFov(flex_t aspectRatio)
{
    const float half = 0.5f * 3.14159265f / 180.0f;
    const float zoom = tanf((float)ojIndyScene_GetFov() * half);
    rdVector3 pos, pyr;
    if (ojIndyGame_bWalking && ojIndyScene_GetCamera(&pos, &pyr))
        return atanf(zoom * 0.5625f / (jkPlayer_fovIsVertical ? 1.0f : (float)aspectRatio)) / half;
    if (ojIndyGame_bWalking && ojIndyScene_GetFov() != 90.0)
        return atanf(zoom * tanf((float)jkPlayer_fov * half)) / half;
    return jkPlayer_fov;
}

static void ojIndyGame_Draw(void)
{
    SithCamera* pCamera = sithCamera_g_pCurCamera;
    pCamera->sector = ojIndyGame_pSector;
    pCamera->lookPos = ojIndyGame_pos;
    pCamera->lookPYR = ojIndyGame_pyr;
    rdMatrix_Build34(&pCamera->orient, &ojIndyGame_pyr, &ojIndyGame_pos);
    // Under water the engine sways the view around these, see sithRender_Draw.
    pCamera->aspectRatio = sithMain_lastAspect = pCamera->rdCamera.pCanvas->half_screen_height / pCamera->rdCamera.pCanvas->half_screen_width;
    pCamera->fov = ojIndyGame_GetFov(pCamera->aspectRatio);
    rdCamera_SetAspectRatio(&pCamera->rdCamera, pCamera->aspectRatio);
    rdCamera_SetFOV(&pCamera->rdCamera, pCamera->fov);

    // Color 0 of the menu picture is see-through, so the level shows wherever nothing is written on it.
    stdDisplay_VBufferFill(Video_pMenuBuffer, 0, NULL);
    stdPalEffect effect;
    stdPalEffects_ResetEffect(&effect);
    effect.tint = ojIndyGame_pSector->tint; // under water
    rdSetColorEffects(&effect);
    rdAdvanceFrame();
    std3DFogParams fog;
    ojIndyWorld_GetFog(&fog);
    std3D_SetFogParams(&fog); // a profile of the user's replaces it, see sithFog_UpdateFrame
    sithAdvanceRenderTick();
    sithCamera_RenderScene();
    std3D_DrawMenu();
    rdFinishFrame();

    if (ojIndyGame_IsPicture() && ojIndyGame_frames >= 2 && !ojIndyGame_IsPressing())
    {
        ojIndyGame_Report();
        std3D_ScreenshotWindow(ojIndyGame_request.shotPath);
        FILE* pShot = fopen(ojIndyGame_request.shotPath, "rb");
        if (pShot)
        {
            fclose(pShot);
            ojIndyGame_exitCode = 0;
        }
        else
        {
            fprintf(stderr, "OpenJedaii Indy: cannot save the picture\n");
        }
        g_should_exit = 1;
    }
    ++ojIndyGame_frames;
    stdDisplay_DDrawGdiSurfaceFlip();
}

// ---- start and end ----

// The archives take the place of Jedi Knight's resource folder. A loose file or an archive in the settings folder's
// own `resource` or `mods` goes first, as for the other games.
static void ojIndyGame_OpenArchives(void)
{
    jkGob_Startup();
    jkRes_Startup(pHS);
    jkResGobDirectory* pResources = &jkRes_gCtx.aGobDirectories[3];
    for (int i = 0; i < 3 && pResources->numGobs < STDGOB_MAX_GOBS; i++)
    {
        // The engine keeps short names only, and the game can be anywhere. So go there.
        char* pPath = ojIndyGame_request.aArchives[i];
        char* pName = pPath;
        for (char* p = pPath; *p; p++)
        {
            if (*p == '/' || *p == '\\')
                pName = p + 1;
        }
        if (pName == pPath)
            continue;
        const char first = *pName;
        *pName = 0;
        const int bThere = ojIndy_EnterFolder(pPath);
        *pName = first;
        Gob* pGob = bThere ? stdGob_Load(pName, 16, 0) : NULL;
        if (pGob && pGob->pDirHash)
            pResources->gobs[pResources->numGobs++] = pGob;
        else
            stdGob_Free(pGob);
    }
    ojIndy_EnterFolder(ojIndyGame_request.folder);
}

static int ojIndyGame_OpenLevel(void)
{
    const char* pError = NULL;
    if (ojIndyGame_request.pShared)
    {
        sithWorld_g_pStaticWorld = ojIndyWorld_New(ojIndyGame_request.pShared, ojIndyGame_request.sharedSize, NULL, &pError);
    }
    ojIndyVerbs_AddItems();
    if (!pError)
    {
        SithWorld* pWorld = ojIndyWorld_New(ojIndyGame_request.pLevel, ojIndyGame_request.levelSize, sithWorld_g_pStaticWorld, &pError);
        if (pWorld && !pWorld->numSectors)
        {
            sithWorld_FreeEntry(pWorld);
            pWorld = NULL;
            pError = "this file has no rooms";
        }
        sithWorld_g_pCurrentWorld = sithWorld_g_pLastLoadedWorld = pWorld;
        if (pWorld && !sithWorld_LoadPostProcess(pWorld))
            pError = "out of memory for the level";
    }
    ojIndyGame_FreeRequest();
    if (pError)
        fprintf(stderr, "OpenJedaii Indy: %s\n", pError);
    return !pError;
}

int ojIndyGame_Startup(void)
{
    ojIndyGame_OpenArchives();
    if (!sithMain_Startup(pHS) || !sithControl_Startup())
        return 0;
    sithConsole_Startup(0x40);
    sithConsole_Open(0x10);
    ojIndyVerbs_Register();
    if (!ojIndyGame_OpenLevel())
        return 0;

    stdDisplay_Open(0);
    if (!stdDisplay_SetMode(0, sithWorld_g_pCurrentWorld->colormaps->colors, 1))
        return 0;
    rdOpen(1);
    rdroid_curAcceleration = 1;
    sithRender_SetRenderFlags(0x2a);
    ojIndyGame_OpenView();
    stdPalEffects_RefreshPalette();

    sithTime_Startup();
    sithOpen();
    sithControl_Open();
    sithTime_Startup();
    ojIndyGame_keys = 0;
    ojIndyGame_frames = 0;
    ojIndyGame_steps = 0;
    ojIndyGame_rest = 0.0;
    ojIndyGame_bBegun = 0;
    ojIndyScene_Open();
    ojIndyPlayer_Open();
    if (ojIndyScripts_AreReady())
        ojIndyGame_Begin();
    ojIndyGame_PlaceCamera();
    ojIndyGame_PlaceIndy();
    if (!ojIndyScripts_AreReady())
        ojIndyGame_Settle();
    ojIndyGame_bOpen = 1;
    if (!ojIndyGame_IsPicture())
        ojIndyGame_exitCode = 0;
    jkGame_isDDraw = 1; // the engine draws the whole window, no menu
    return 1;
}

void ojIndyGame_Advance(void)
{
    if (!ojIndyGame_bOpen)
        return;
    // A new window also means a new graphics context, whose first textures take the numbers of the old
    // one's. So replace the menu picture's before anything is drawn.
    if (Window_resized)
    {
        ojIndyGame_CloseView();
        stdDisplay_SetMode(0, NULL, 0);
        ojIndyGame_OpenView();
        Window_resized = 0;
    }
    sithTime_Advance();
    if (ojIndyGame_IsPicture()) // the same picture every time
        ojIndyGame_SetFrameTime(OJ_INDY_FRAME_MSEC);
    ++jkPlayer_currentTickIdx;
    ojIndyGame_Steer(sithTime_g_frameTimeFlex);
    ojIndyGame_Draw();
}

void ojIndyGame_Shutdown(void)
{
    ojIndyGame_FreeRequest();
    if (ojIndyGame_bOpen)
        ojIndyGame_CloseView();
    ojIndyGame_bOpen = 0;
    jkGame_isDDraw = 0;
    sithClose();
    ojIndyScene_Close();
    ojIndyPlayer_Close();
    ojIndyPoses_Close();
    ojIndyMinds_Close();
    ojIndyVerbs_Close();
    ojIndyScripts_Close();
    sithCloseStatic();
    ojIndyAudio_Close();
    sithConsole_Close();
    sithConsole_Shutdown();
    sithControl_Shutdown();
    sithShutdown();
    jkRes_Shutdown();
    jkGob_Shutdown();
}
