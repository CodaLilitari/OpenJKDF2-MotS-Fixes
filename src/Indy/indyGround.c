/*
 * OpenJedaii. The ground of an Infernal Machine level.
 *
 * The numbers were measured on the game itself. Its slopes of 36 degrees can be walked on and those of 41 can't. This
 * takes one of three to four, which some ramps have, as the last one that can.
 */
#include "Indy/indyGround.h"
#include "Indy/indyPoses.h"

#include "Engine/sithCollision.h"
#include "General/stdMath.h"
#include "Primitives/rdVector.h"
#include "World/sithSurface.h"
#include "jk.h"

#define OJ_INDY_STEEP      (0.799) // how much of a floor's normal points up
#define OJ_INDY_SLIDE      (0.449) // units per second, along the floor
#define OJ_INDY_FOOT       (0.2)   // seconds that a pose needs to end

flex_t ojIndyGround_Reach(SithThing* pThing, SithSector** ppSector, rdVector3* pPos, const rdVector3* pDir, flex_t distance,
                          flex_t radius, const SithSurface** ppHit)
{
    flex_t reached = distance;
    const SithSurface* pFound = NULL;
    sithCollision_SearchForCollisions(*ppSector, pThing, pPos, pDir, distance, radius, RAYCAST_1);
    for (SithCollision* pHit = sithCollision_PopStack(); pHit; pHit = sithCollision_PopStack())
    {
        if (pHit->type & SITHCOLLISION_ADJOINCROSS)
        {
            *ppSector = pHit->surface->pAdjoin->sector;
        }
        else if (pHit->type & SITHCOLLISION_WORLD)
        {
            reached = stdMath_Clamp(pHit->distance, 0.0, distance);
            pFound = pHit->surface;
            break;
        }
    }
    sithCollision_DecreaseStackLevel();
    rdVector_ScaleAdd3Acc(pPos, pDir, reached);
    if (ppHit)
        *ppHit = pFound;
    return reached;
}

static int ojIndyGround_IsSteepFloor(const SithSurface* pSurface)
{
    return pSurface && (pSurface->flags & SITH_SURFACE_FLOOR) && pSurface->surfaceInfo.face.normal.z < OJ_INDY_STEEP;
}

int ojIndyGround_IsSteep(const SithThing* pThing, rdVector3* pDown)
{
    if (!(pThing->attach_flags & SITH_ATTACH_SURFACE) || !ojIndyGround_IsSteepFloor(pThing->attachedSurface))
        return 0;
    const rdVector3* pNormal = &pThing->attachedSurface->surfaceInfo.face.normal;
    rdVector_Scale3(pDown, pNormal, pNormal->z);
    pDown->z -= 1.0;
    rdVector_Normalize3Acc(pDown);
    return 1;
}

int ojIndyGround_IsSteepAhead(SithThing* pThing, const rdVector3* pWay)
{
    const rdVector3 down = {0.0, 0.0, -1.0};
    rdVector3 way = *pWay;
    rdVector3 position = pThing->position;
    SithSector* pSector = pThing->sector;
    const SithSurface* pSurface = NULL;
    way.z = 0.0;
    if (!pSector || rdVector_Normalize3Acc(&way) <= 0.0)
        return 0;
    ojIndyGround_Reach(pThing, &pSector, &position, &way, pThing->moveSize, 0.0, &pSurface); // as wide as he is
    if (!pSurface)
        ojIndyGround_Reach(pThing, &pSector, &position, &down, 2.0 * pThing->physicsParams.height, 0.0, &pSurface);
    return ojIndyGround_IsSteepFloor(pSurface) && rdVector_Dot3(&way, &pSurface->surfaceInfo.face.normal) < 0.0;
}

void ojIndyGround_Slide(SithThing* pThing, flex_t seconds)
{
    static const int aPoses[] = {OJ_INDY_POSE_SLIDE_AHEAD, OJ_INDY_POSE_SLIDE_BACK};
    rdVector3 down;
    const int bSteep = ojIndyGround_IsSteep(pThing, &down);
    int bSlides = 0;
    for (int i = 0; i < 2; i++)
    {
        const int bPlays = ojIndyPoses_IsPlaying(pThing, aPoses[i]);
        bSlides |= bPlays && bSteep;
        if (bPlays && !bSteep)
            ojIndyPoses_Stop(pThing, aPoses[i], OJ_INDY_FOOT);
    }
    if (!bSteep)
        return;
    if (!bSlides && ojIndyPoses_Play(pThing, aPoses[rdVector_Dot3(&down, &pThing->orient.lvec) < 0.0]) < 0)
        return;
    // What stays of his step is that he keeps his height above the floor.
    SithPhysicsInfo* pPhysics = &pThing->physicsParams;
    rdVector_ScaleAdd3Acc(&pPhysics->deltaVelocity, &pPhysics->vel, -seconds);
    rdVector_ScaleAdd3Acc(&pPhysics->deltaVelocity, &down, OJ_INDY_SLIDE * seconds);
    rdVector_Zero3(&pPhysics->vel);
}
