#include "jkHudNames.h"

#include "Gameplay/jkCoop.h"
#include "Engine/sithCamera.h"
#include "Engine/sithCollision.h"
#include "General/stdBitmap.h"
#include "General/stdFont.h"
#include "Main/jkDev.h"
#include "Main/jkHud.h"
#include "Platform/std3D.h"
#include "Primitives/rdPrimit3.h"
#include "Primitives/rdVector.h"
#include "World/jkPlayer.h"
#include "Win95/Video.h"
#include "Win95/stdDisplay.h"
#include "stdPlatform.h"
#include "../jk.h"

#define NAMES_MAX (32)
#define NAMES_SIGHT_MS (120)  // between two looks whether a wall is in the way
#define NAMES_FADE_MS (180)   // from nothing to all of it

#define NAMES_NEAR ((flex_t)1.5) // about 15 metres: all of it up to here
#define NAMES_GONE ((flex_t)2.0) // nothing from here, unless they're under the crosshair
#define NAMES_WHITE (90) // of 255: a picture this white doesn't give away who stands where

typedef struct jkHudName
{
    flex_t alpha;     // 0..1, as drawn
    int bSeen;        // no wall in the way
    uint32_t msSight; // when that was looked at
    // this frame
    int bWanted, bAim;
    flex_t want, dist;
    rdRect rect;
} jkHudName;

static jkHudName s_aNames[NAMES_MAX];
static uint32_t s_msLast;
static stdFont* s_pFont; // the message font in shades of grey, to be drawn in any colour

void jkHudNames_Reset(void)
{
    _memset(s_aNames, 0, sizeof(s_aNames));
    if (s_pFont)
        stdFont_Free(s_pFont);
    s_pFont = NULL;
}

static stdFont* jkHudNames_GetFont(void)
{
    if (s_pFont)
        return s_pFont;
    s_pFont = stdFont_Load("ui\\sft\\msgFont16.sft", 0, 0);
    if (!s_pFont)
        return NULL;
    tVBuffer* pStrip = s_pFont->pBitmap->mipSurfaces[0];
    if (!pStrip || pStrip->format.format.bpp != 16)
        return s_pFont;
    stdDisplay_VBufferLock(pStrip);
    for (int y = 0; y < (int)pStrip->format.height; y++)
    {
        uint16_t* p = (uint16_t*)((uint8_t*)pStrip->surface_lock_alloc + y * pStrip->format.rowSize);
        for (int x = 0; x < (int)pStrip->format.width; x++)
        {
            if (p[x] == (uint16_t)s_pFont->pBitmap->colorkey)
                continue;
            int r = p[x] >> 11, g = (p[x] >> 6) & 31;
            int v = r > g ? r : g;
            v = v < 12 ? 0 : v >= 30 ? 31 : v;
            p[x] = (uint16_t)((v << 11) | (v << 6) | v);
        }
    }
    stdDisplay_VBufferUnlock(pStrip);
#ifdef SDL2_RENDER
    std3D_PurgeBitmapRefs(s_pFont->pBitmap); // it's on the graphics card already, in gold
    std3D_AddBitmapToTextureCache(s_pFont->pBitmap, 0, !(s_pFont->pBitmap->palFmt & 1), 0);
#endif
    return s_pFont;
}

static void jkHudNames_Text(stdFont* pFont, int x, int y, const char16_t* pText, flex_t scale, flex_t alpha)
{
    stdFont_aTint[0] = (uint8_t)(235 * alpha); // the colour goes with the alpha: glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA)
    stdFont_aTint[1] = (uint8_t)(242 * alpha);
    stdFont_aTint[2] = (uint8_t)(250 * alpha);
    stdFont_aTint[3] = (uint8_t)(255 * alpha);
    stdFont_Draw1GPU(pFont, x, y, 0x7fff, pText, 1, scale);
    stdFont_aTint[0] = stdFont_aTint[1] = stdFont_aTint[2] = stdFont_aTint[3] = 255;
}

// Whether no wall and no closed door is between the eye and them: other people
// don't count, or in a party somebody would always be in the way.
static int jkHudNames_Sees(SithSector* pSector, const rdVector3* pFrom, const rdVector3* pTo)
{
    rdVector3 dir;
    rdVector_Sub3(&dir, pTo, pFrom);
    const flex_t dist = rdVector_Normalize3Acc(&dir);
    int bSees = 1;
    // As sithCollision_HasLOS looks: a window or a force field can be seen through.
    sithCollision_SearchForCollisions(pSector, NULL, pFrom, &dir, dist, 0.0, RAYCAST_2000 | RAYCAST_100 | RAYCAST_20 | RAYCAST_2);
    const int stackIdx = sithCollision_searchStackIdx;
    SithCollision* pIter = sithCollision_aCollisions[stackIdx].collisions;
    for (int i = 0; i < sithCollision_aNumStackCollisions[stackIdx] && bSees; i++, pIter++)
    {
        if (pIter->distance >= dist)
            continue;
        if (pIter->type & SITHCOLLISION_WORLD)
            bSees = 0;
        else if ((pIter->type & SITHCOLLISION_THING) && pIter->pThingCollided && pIter->pThingCollided->type == SITH_THING_COG)
            bSees = 0;
    }
    sithCollision_aNumStackCollisions[stackIdx] = 0;
    sithCollision_aNumSearchedSectors[stackIdx] = 0;
    sithCollision_searchStackIdx = stackIdx - 1;
    return bSees;
}

static int jkHudNames_Touch(const rdRect* a, const rdRect* b)
{
    return a->x < b->x + b->width && b->x < a->x + a->width && a->y < b->y + b->height && b->y < a->y + a->height;
}

// Whether names have a place in what's on the screen now: the player looks out
// of their own eyes, or over their own shoulder, and sees something.
static int jkHudNames_IsTheirView(const SithCamera* pCam)
{
    SithThing* pMe = sithPlayer_g_pLocalPlayerThing;
    if (!pCam || !pMe || !pCam->sector || (pCam != &sithCamera_g_aCameras[0] && pCam != &sithCamera_g_aCameras[1]))
        return 0;
    if (pCam->pPrimaryFocusThing != pMe) // a scene, a security camera, Farsight, somebody else's game
        return 0;
    if (jkHud_bViewScores || (pMe->actorParams.flags & SITH_AF_COMBO_BLIND) || rdroid_curColorEffects.fade < (flex_t)0.3)
        return 0;
    // A flash bomb turns the picture white, but nothing that's drawn after it.
    return rdroid_curColorEffects.add.x < NAMES_WHITE || rdroid_curColorEffects.add.y < NAMES_WHITE || rdroid_curColorEffects.add.z < NAMES_WHITE;
}

void jkHudNames_Draw(void)
{
    const uint32_t now = stdPlatform_GetTimeMsec();
    flex_t step = (flex_t)(now - s_msLast) / (flex_t)NAMES_FADE_MS;
    s_msLast = now;
    if (step > (flex_t)1.0)
        step = 1.0;
    if (!jkCoop_IsActive() || !jkCoop_AreNamesOn())
        return;
    const SithCamera* pCam = sithCamera_g_pCurCamera;
    if (!jkHudNames_IsTheirView(pCam))
        return;
    stdFont* pFont = jkHudNames_GetFont();
    if (!pFont)
        return;

    const rdVector3* pEye = &pCam->orient.scale;
    const flex_t scale = jkPlayer_hudScale;
    const int bScope = Main_bMotsCompat && (sithPlayer_g_pLocalPlayerThing->actorParams.flags & SITH_AF_SCOPEHUD);
    const int textH = (int)((flex_t)stdFont_GetHeight(pFont) * scale);
    const int pad = (int)scale;
    int midX = Video_format.width / 2, midY = Video_format.height / 2;
    if (pCam == &sithCamera_g_aCameras[1] && !jkHud_GetThirdPersonAimPoint(&midX, &midY)) // where the crosshair is in third person
        midX = midY = -Video_format.height;
    int aOrder[NAMES_MAX], num = 0;

    for (int i = 0; i < NAMES_MAX && i < (int)jkPlayer_maxPlayers; i++)
    {
        jkHudName* n = &s_aNames[i];
        SithThing* pMate = jkPlayer_playerInfos[i].pLocalPlayer;
        n->bWanted = 0;
        n->want = 0.0;
        if (!jkCoop_IsPlayerAlive(i) || pMate == sithPlayer_g_pLocalPlayerThing || !pMate->sector
            || (pMate->flags & (SITH_TF_DISABLED | SITH_TF_10 | SITH_TF_DESTROYED)))
        {
            n->alpha = 0.0;
            continue;
        }
        rdVector3 pos, d;
#ifdef SITHINTERP_COOP
        if (!sithInterp_CoopDrawnPos(pMate, &pos))
#endif
#ifdef SITHINTERP_ENABLED
        sithInterp_GetRenderPos(pMate, &pos);
#else
        rdVector_Copy3(&pos, &pMate->position);
#endif
        rdVector_Sub3(&d, &pos, pEye);
        n->dist = rdVector_Len3(&d);

        rdVector3 top = pos, foot = pos;
        top.z += pMate->actorParams.eyeOffset.z + (flex_t)0.028;
        foot.z -= (flex_t)0.08;
        rdScreenPoint at, low;
        if (!rdPrimit3_GetScreenCoord(&top, &at))
        {
            n->alpha = 0.0;
            continue;
        }
        if (!rdPrimit3_GetScreenCoord(&foot, &low)) // below the picture
            low.y = Video_format.height;
        const int tall = low.y - at.y;
        const int side = tall * 2 / 10 + Video_format.height / 90;
        n->bAim = midX >= at.x - side && midX <= at.x + side && midY >= at.y - Video_format.height / 90 && midY <= low.y + Video_format.height / 90;

        if (n->bAim)
            n->want = 1.0;
        else if (!bScope && n->dist < NAMES_GONE)
            n->want = n->dist <= NAMES_NEAR ? (flex_t)1.0 : (NAMES_GONE - n->dist) / (NAMES_GONE - NAMES_NEAR);
        if (n->want > (flex_t)0.0 && now - n->msSight >= NAMES_SIGHT_MS)
        {
            n->msSight = now - (i & 3) * 7; // not all in the same frame
            n->bSeen = pMate->renderFrame + 2 >= jkPlayer_currentTickIdx && jkHudNames_Sees(pCam->sector, &pCam->orient.scale, &pMate->position);
        }
        if (!n->bSeen)
            n->want = 0.0;

        const int w = (int)stdFont_Draw1Width(pFont, 0, 0, 0x7fff, jkPlayer_playerInfos[i].player_name, 1, scale);
        n->rect.width = w + 2 * pad;
        n->rect.height = textH + 2 * pad;
        n->rect.x = at.x - n->rect.width / 2;
        n->rect.y = at.y - n->rect.height;
        if (n->rect.x > Video_format.width - n->rect.width - textH / 4) // whole, beside the edge
            n->rect.x = Video_format.width - n->rect.width - textH / 4;
        if (n->rect.x < textH / 4)
            n->rect.x = textH / 4;
        n->bWanted = 1;
        int k = num++;
        const flex_t key = n->dist * (n->alpha > (flex_t)0.5 ? (flex_t)0.85 : (flex_t)1.0) - (n->bAim ? (flex_t)1000.0 : (flex_t)0.0);
        for (; k > 0; k--)
        {
            jkHudName* o = &s_aNames[aOrder[k - 1]];
            if (o->dist * (o->alpha > (flex_t)0.5 ? (flex_t)0.85 : (flex_t)1.0) - (o->bAim ? (flex_t)1000.0 : (flex_t)0.0) <= key)
                break;
            aOrder[k] = aOrder[k - 1];
        }
        aOrder[k] = i;
    }

    // In a crowd the nearest have theirs, and whoever is under the crosshair: a
    // name over another one couldn't be read, and one moved away would be of
    // nobody.
    for (int k = 0; k < num; k++)
    {
        jkHudName* n = &s_aNames[aOrder[k]];
        for (int j = 0; j < k && n->want > (flex_t)0.0; j++)
        {
            const jkHudName* o = &s_aNames[aOrder[j]];
            if (o->want > (flex_t)0.0 && jkHudNames_Touch(&n->rect, &o->rect))
                n->want = 0.0;
        }
        if (n->rect.y < jkDev_GetLogBottom()) // never over the game's own messages
            n->want = 0.0;
        if (n->alpha < n->want)
            n->alpha = n->alpha + step < n->want ? n->alpha + step : n->want;
        else
            n->alpha = n->alpha - step > n->want ? n->alpha - step : n->want;
    }
    for (int k = num - 1; k >= 0; k--)
    {
        jkHudName* n = &s_aNames[aOrder[k]];
        if (n->alpha <= (flex_t)0.02)
            continue;
        const char16_t* pName = jkPlayer_playerInfos[aOrder[k]].player_name;
        jkHudNames_Text(pFont, n->rect.x + pad, n->rect.y + pad, pName, scale, n->alpha);
    }
}
