/*
 * OpenJedaii. Infernal Machine levels in OpenJedaii's own engine.
 *
 * Main_Startup brings up the window, the renderer and the settings, as it does
 * for DroidWorks. Everything else that the mode needs is here.
 */
#include "Indy/indyGame.h"
#include "Indy/indyWorld.h"

#include "Cog/sithCog.h"
#include "Devices/sithConsole.h"
#include "Devices/sithControl.h"
#include "Engine/rdCamera.h"
#include "Engine/rdCanvas.h"
#include "Engine/rdroid.h"
#include "Engine/sithCamera.h"
#include "Engine/sithCollision.h"
#include "Engine/sithIntersect.h"
#include "Engine/sithRender.h"
#include "Gameplay/sithTime.h"
#include "General/stdMath.h"
#include "General/stdPalEffects.h"
#include "Main/jkGame.h"
#include "Main/sithMain.h"
#include "Platform/std3D.h"
#include "Platform/stdControl.h"
#include "Primitives/rdMatrix.h"
#include "Primitives/rdVector.h"
#include "Win95/Video.h"
#include "Win95/Window.h"
#include "Win95/stdDisplay.h"
#include "World/jkPlayer.h"
#include "World/sithWorld.h"
#include "stdPlatform.h"
#include "jk.h"

extern int Window_resized;

#define OJ_INDY_FLY_SPEED   (1.0)   // a person runs about this far in a second
#define OJ_INDY_FAST        (4.0)
#define OJ_INDY_FLY_RADIUS  (0.05)
#define OJ_INDY_MOUSE       (0.12)  // degrees per count
#define OJ_INDY_KEY_TURN    (90.0)  // degrees per second

static ojIndyGameRequest ojIndyGame_request;
static rdVector3 ojIndyGame_pos;
static rdVector3 ojIndyGame_pyr;
static SithSector* ojIndyGame_pSector;
static int ojIndyGame_bOpen;
static int ojIndyGame_frames;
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

static flex_t ojIndyGame_Keys(int more, int moreToo, int less, int lessToo)
{
    flex_t value = 0.0;
    if (stdControl_ReadKey(more, NULL) || stdControl_ReadKey(moreToo, NULL)) value += 1.0;
    if (stdControl_ReadKey(less, NULL) || stdControl_ReadKey(lessToo, NULL)) value -= 1.0;
    return value;
}

static void ojIndyGame_Steer(flex_t seconds)
{
    ojIndyGame_pyr.y -= Window_lastXRel * OJ_INDY_MOUSE;
    ojIndyGame_pyr.x -= Window_lastYRel * OJ_INDY_MOUSE;
    Window_lastXRel = Window_lastYRel = 0;

    stdControl_ReadControls();
    if (stdControl_ReadKey(DIK_ESCAPE, NULL))
        g_should_exit = 1;
    ojIndyGame_pyr.y += ojIndyGame_Keys(DIK_LEFT, DIK_Q, DIK_RIGHT, DIK_E) * OJ_INDY_KEY_TURN * seconds;
    ojIndyGame_pyr.x += ojIndyGame_Keys(DIK_PRIOR, DIK_PRIOR, DIK_NEXT, DIK_NEXT) * OJ_INDY_KEY_TURN * seconds;
    ojIndyGame_pyr.x = stdMath_Clamp(ojIndyGame_pyr.x, -85.0, 85.0);
    ojIndyGame_pyr.y = stdMath_NormalizeAngle(ojIndyGame_pyr.y);

    rdVector3 move;
    move.x = ojIndyGame_Keys(DIK_D, DIK_D, DIK_A, DIK_A);
    move.y = ojIndyGame_Keys(DIK_W, DIK_UP, DIK_S, DIK_DOWN);
    move.z = 0.0;
    rdMatrix34 orient;
    rdMatrix_BuildRotate34(&orient, &ojIndyGame_pyr);
    rdMatrix_TransformVector34Acc(&move, &orient);
    move.z += ojIndyGame_Keys(DIK_SPACE, DIK_SPACE, DIK_LCONTROL, DIK_C);
    if (rdVector_Normalize3Acc(&move) > 0.0)
    {
        flex_t speed = OJ_INDY_FLY_SPEED;
        if (stdControl_ReadKey(DIK_LSHIFT, NULL) || stdControl_ReadKey(DIK_RSHIFT, NULL))
            speed *= OJ_INDY_FAST;
        rdVector_Scale3Acc(&move, speed * seconds);
        ojIndyGame_Move(move);
    }
    stdControl_FinishRead();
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

static void ojIndyGame_Draw(void)
{
    SithCamera* pCamera = sithCamera_g_pCurCamera;
    pCamera->sector = ojIndyGame_pSector;
    pCamera->lookPos = ojIndyGame_pos;
    pCamera->lookPYR = ojIndyGame_pyr;
    rdMatrix_Build34(&pCamera->orient, &ojIndyGame_pyr, &ojIndyGame_pos);
    // Under water the engine sways the view around these, see sithRender_Draw.
    pCamera->fov = jkPlayer_fov;
    pCamera->aspectRatio = sithMain_lastAspect = pCamera->rdCamera.pCanvas->half_screen_height / pCamera->rdCamera.pCanvas->half_screen_width;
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

    if (ojIndyGame_request.shotPath[0] && ojIndyGame_frames == 2)
    {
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

static int ojIndyGame_OpenLevel(void)
{
    const char* pError = NULL;
    if (ojIndyGame_request.pShared)
    {
        sithWorld_g_pStaticWorld = ojIndyWorld_New(ojIndyGame_request.pShared, ojIndyGame_request.sharedSize, NULL, &pError);
        if (sithWorld_g_pStaticWorld)
            sithWorld_g_pStaticWorld->level_type_maybe |= 1;
    }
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
    if (!sithMain_Startup(pHS) || !sithControl_Startup())
        return 0;
    sithConsole_Startup(0x40);
    sithConsole_Open(0x10);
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
    ojIndyGame_PlaceCamera();
    ojIndyGame_frames = 0;
    ojIndyGame_bOpen = 1;
    if (!ojIndyGame_request.shotPath[0])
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
    sithCloseStatic();
    sithConsole_Close();
    sithConsole_Shutdown();
    sithControl_Shutdown();
    sithShutdown();
}
