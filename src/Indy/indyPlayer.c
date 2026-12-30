/*
 * OpenJedaii. Indy himself in the engine's own Infernal Machine mode.
 *
 * The engine moves him as it moves Kyle, against walls, floors and objects. Only his speed on firm ground, how he
 * swims and the camera follow rules of their own, see indyWalk.h. There are no scripts yet, so nothing hurts him.
 */
#include "Indy/indyPlayer.h"
#include "Indy/indyThings.h"
#include "Indy/indyWalk.h"

#include "Engine/rdPuppet.h"
#include "Engine/sithCamera.h"
#include "Engine/sithCollision.h"
#include "Engine/sithIntersect.h"
#include "Engine/sithPhysics.h"
#include "Engine/sithPuppet.h"
#include "Gameplay/sithPlayer.h"
#include "Gameplay/sithPlayerActions.h"
#include "General/stdHashtbl.h"
#include "General/stdMath.h"
#include "Primitives/rdMatrix.h"
#include "Primitives/rdVector.h"
#include "World/jkPlayer.h"
#include "World/sithThing.h"
#include "World/sithWorld.h"
#include "jk.h"

#define OJ_INDY_BODY_TURN   (720.0) // degrees per second, towards where he goes
#define OJ_INDY_CAMERA_ROOM (0.02)
#define OJ_INDY_HEIGHT      (0.09)  // above the floor. His model says a little more
#define OJ_INDY_FLOAT_SPEED (0.2)   // up to the surface of the water and down from it
#define OJ_INDY_WADE        (0.04)  // where he can stand in the water: so far above its surface

typedef enum ojIndyWater
{
    OJ_INDY_DRY,
    OJ_INDY_UNDER,  // the surface, and he swims where he looks
    OJ_INDY_AFLOAT, // at the surface
    OJ_INDY_RISING, // to it, after he fell in
    OJ_INDY_DIVING, // away from it
} ojIndyWater;

// The way out of the water: an animation that carries him over the edge.
typedef struct ojIndyClimb
{
    rdKeyframe* pKey;
    int track;
    flex_t seconds;     // since it began
    rdVector3 from;
    rdVector3 to;
} ojIndyClimb;

static SithThing* ojIndyPlayer_pThing;
static flex_t ojIndyPlayer_yaw;         // where the player looks
static flex_t ojIndyPlayer_look;        // and how far up
static flex_t ojIndyPlayer_bodyYaw;     // where Indy himself faces, from there
static float ojIndyPlayer_velocity[2];  // to the right and forward
static int ojIndyPlayer_bLeaping;       // in a jump that he ran into
static ojIndyWater ojIndyPlayer_water;
static int ojIndyPlayer_bUpHeld;        // since the dive, so it doesn't take him up again
static ojIndyClimb ojIndyPlayer_climb;
static flex_t ojIndyPlayer_rest;        // time that is too short for a step yet
static int ojIndyPlayer_bJump;          // the player wants to jump, and there was no step since
static flex_t ojIndyPlayer_speed;       // how fast he got on in the last steps
static rdVector3 ojIndyPlayer_camera;
static flex_t ojIndyPlayer_lookHeight;

static void ojIndyPlayer_Ahead(rdMatrix34* pOut, flex_t pitch, flex_t yaw)
{
    rdVector3 pyr;
    rdVector_Set3(&pyr, pitch, yaw, 0.0);
    rdMatrix_BuildRotate34(pOut, &pyr);
}

static int ojIndyPlayer_IsInWater(void)
{
    const SithThing* pIndy = ojIndyPlayer_pThing;
    return pIndy->sector && !pIndy->attach_flags && (pIndy->sector->flags & SITH_SECTOR_UNDERWATER);
}

static void ojIndyPlayer_CameraGoal(rdVector3* pOut)
{
    float place[3];
    rdMatrix34 ahead;
    ojIndy_CameraPlace((float)ojIndyPlayer_look, place);
    ojIndyPlayer_Ahead(&ahead, 0.0, ojIndyPlayer_yaw);
    rdVector_Set3(pOut, place[0], place[1], 0.0);
    rdMatrix_TransformVector34Acc(pOut, &ahead);
    rdVector_Add3Acc(pOut, &ojIndyPlayer_pThing->position);
    pOut->z = ojIndyPlayer_lookHeight + place[2] - OJ_INDY_LOOK_ABOVE;
    if (ojIndyPlayer_water == OJ_INDY_AFLOAT)
        pOut->z += OJ_INDY_FLOAT_CAMERA;
}

// ---- his animations ----

// Only this file moves him, so an animation mustn't carry him along in its pictures too.
static void ojIndyPlayer_KeepInPlace(const rdKeyframe* pKey)
{
    const rdJoint* pRoot = pKey->numJoints ? &pKey->aNodes[0] : NULL;
    for (uint32_t i = 0; pRoot && i < pRoot->numEntries; i++)
    {
        rdVector_Zero3(&pRoot->aEntries[i].pos);
        rdVector_Zero3(&pRoot->aEntries[i].vel);
    }
}

// The last picture of a jump stays up to the landing.
static void ojIndyPlayer_PrepareJump(int anim)
{
    SithPuppetClassSubmode* pPose = &ojIndyPlayer_pThing->pPuppetClass->modes[0].keyframe[anim];
    if (!pPose->keyframe)
        return;
    pPose->flags = (pPose->flags & ~(0x2 | 0x20)) | 0x4; // see sithPuppet_PlayKey
    ojIndyPlayer_KeepInPlace(pPose->keyframe);
}

// His list has poses for two ways to swim, and the engine wants a mode for each: the first one in the water is under it
// here, the second one at the surface. He turns to where he goes, so there is only one direction.
static void ojIndyPlayer_PrepareSwim(void)
{
    static const int aWays[] = {SITH_ANIM_WALK, SITH_ANIM_RUN, SITH_ANIM_WALKBACK, SITH_ANIM_STRAFELEFT, SITH_ANIM_STRAFERIGHT};
    sithAnimclassMode* pUnder = &ojIndyPlayer_pThing->pPuppetClass->modes[3];
    sithAnimclassMode* pAfloat = &ojIndyPlayer_pThing->pPuppetClass->modes[4];
    *pAfloat = *pUnder;
    if (!pUnder->keyframe[SITH_ANIM_RISING].keyframe || !pUnder->keyframe[SITH_ANIM_RUN].keyframe)
        return;
    for (int i = 0; i < (int)(sizeof(aWays) / sizeof(aWays[0])); i++)
    {
        pUnder->keyframe[aWays[i]] = pUnder->keyframe[SITH_ANIM_RUN];
        pAfloat->keyframe[aWays[i]] = pAfloat->keyframe[SITH_ANIM_WALK];
    }
    pUnder->keyframe[SITH_ANIM_STAND] = pUnder->keyframe[SITH_ANIM_RISING];
    pUnder->keyframe[SITH_ANIM_TURNLEFT] = pUnder->keyframe[SITH_ANIM_RISING];
    pUnder->keyframe[SITH_ANIM_TURNRIGHT] = pUnder->keyframe[SITH_ANIM_RISING];
}

// The engine picks his animation by how fast he goes and turns. Walls slow him down more than it knows, and a leap is
// one animation up to the landing. stepped is the time that the steps of this frame took. On a fast screen there may
// be none.
static void ojIndyPlayer_Animate(const rdVector3* pBefore, flex_t turned, flex_t seconds, flex_t stepped)
{
    SithThing* pIndy = ojIndyPlayer_pThing;
    const rdVector3 velocity = pIndy->physicsParams.vel;
    const int pose = pIndy->puppet ? pIndy->puppet->currentAnimation : 0;
    if (pIndy->attach_flags || ojIndyPlayer_water != OJ_INDY_DRY)
    {
        rdVector3 moved;
        rdVector_Sub3(&moved, &pIndy->position, pBefore);
        if (ojIndyPlayer_water != OJ_INDY_UNDER)
            moved.z = 0.0;
        if (stepped > 0.0)
            ojIndyPlayer_speed = rdVector_Len3(&moved) / stepped;
        rdVector_Scale3(&pIndy->physicsParams.vel, &pIndy->orient.lvec, ojIndyPlayer_speed < 0.03 ? 0.0 : ojIndyPlayer_speed);
        pIndy->physicsParams.angularVelocity.y = turned / seconds;
    }
    else if (ojIndyPlayer_bLeaping && velocity.z > -1.0)
    {
        rdVector_Scale3(&pIndy->physicsParams.vel, &pIndy->orient.lvec, OJ_INDY_JUMP_AHEAD);
        pIndy->physicsParams.vel.z = OJ_INDY_JUMP_UP;
    }
    sithPuppet_UpdatePuppet(pIndy, seconds);
    if (pIndy->puppet && pIndy->puppet->currentAnimation != pose && pIndy->puppet->otherTrack >= 0 && ojIndyPlayer_water == OJ_INDY_DRY)
    {
        // Both animations start with a run-up that he doesn't wait for here.
        if (pIndy->puppet->currentAnimation == SITH_ANIM_LEAP)
            rdPuppet_AdvanceTrack(pIndy->renderData.puppet, pIndy->puppet->otherTrack, 11.0);
        else if (pIndy->puppet->currentAnimation == SITH_ANIM_RISING)
            rdPuppet_AdvanceTrack(pIndy->renderData.puppet, pIndy->puppet->otherTrack, 17.0);
    }
    pIndy->physicsParams.vel = velocity;
    rdVector_Zero3(&pIndy->physicsParams.angularVelocity);
}

// ---- where he is ----

// He takes his hat off in the water.
static void ojIndyPlayer_SetWater(ojIndyWater water)
{
    SithThing* pIndy = ojIndyPlayer_pThing;
    ojIndyPlayer_water = water;
    if (pIndy->puppet && pIndy->puppet->field_0 != (water == OJ_INDY_AFLOAT))
        sithPuppet_SetArmedMode(pIndy, water == OJ_INDY_AFLOAT);
    if (pIndy->renderData.type != RD_THING_MODEL3 || !pIndy->renderData.paJointAmputationFlags)
        return;
    const rdModel3* pModel = pIndy->renderData.model3;
    for (int i = 0; i < (int)pModel->numHNodes; i++)
    {
        if (!__strcmpi(pModel->aHierarchyNodes[i].name, "inhat"))
            pIndy->renderData.paJointAmputationFlags[i] = water != OJ_INDY_DRY;
    }
}

// Where one level starts, an invisible plate holds him in the air until a script lets him go after the opening. There
// are no scripts yet, so such plates go at once.
static void ojIndyPlayer_LetGo(void)
{
    const SithThing* pIndy = ojIndyPlayer_pThing;
    SithWorld* pWorld = sithWorld_g_pCurrentWorld;
    for (int i = 0; i <= pWorld->numThings; i++)
    {
        SithThing* pThing = &pWorld->aThings[i];
        if (!pThing->type || pThing == pIndy || !pThing->collide || !(pThing->flags & SITH_TF_10))
            continue;
        rdVector3 way;
        rdVector_Sub3(&way, &pThing->position, &pIndy->position);
        const flex_t below = -way.z;
        way.z = 0.0;
        if (rdVector_Len3(&way) < pThing->collideSize + pIndy->collideSize && stdMath_Fabs(below) < 2.0 * OJ_INDY_HEIGHT)
            pThing->flags |= SITH_TF_DISABLED;
    }
}

int ojIndyPlayer_Open(void)
{
    ojIndyPlayer_pThing = NULL;
    if (!jkPlayer_maxPlayers || !jkPlayer_playerInfos[0].pLocalPlayer || !jkPlayer_playerInfos[0].pInSector)
        return 0;
    sithPlayer_SetLocalPlayer(0);
    SithThing* pIndy = ojIndyPlayer_pThing = sithPlayer_g_pLocalPlayerThing;
    pIndy->flags &= ~SITH_TF_DISABLED;
    pIndy->actorParams.flags |= SITH_AF_INVULNERABLE | SITH_AF_BREATHEUNDERWATER;
    pIndy->physicsParams.surfDrag = 0.0; // his speed on the ground is ojIndy_Walk's
    pIndy->physicsParams.height = OJ_INDY_HEIGHT;
    ojIndyThings_Wear(pIndy, "inwhip", "weap_whip_hip.3do");
    if (pIndy->renderData.type == RD_THING_MODEL3 && _strcmp(pIndy->renderData.model3->filename, "gen_in.3do"))
        ojIndyThings_Wear(pIndy, "inholster", "holster_in_revolver.3do"); // his jacket covers it
    if (pIndy->pPuppetClass)
    {
        ojIndyPlayer_PrepareJump(SITH_ANIM_LEAP);
        ojIndyPlayer_PrepareJump(SITH_ANIM_RISING);
        ojIndyPlayer_PrepareSwim();
    }

    ojIndyPlayer_LetGo();

    rdVector3 pyr;
    rdMatrix_ExtractAngles34(&pIndy->orient, &pyr);
    if (ojIndyPlayer_Place(&pIndy->position, pIndy->sector, pyr.y))
        return 1;
    ojIndyPlayer_pThing = NULL;
    return 0;
}

void ojIndyPlayer_Close(void)
{
    ojIndyPlayer_pThing = NULL;
}

SithThing* ojIndyPlayer_GetThing(void)
{
    return ojIndyPlayer_pThing;
}

static void ojIndyPlayer_StopClimb(void)
{
    rdPuppet* pPuppet = ojIndyPlayer_pThing->renderData.puppet;
    if (ojIndyPlayer_climb.pKey && ojIndyPlayer_climb.track >= 0 && pPuppet->aTracks[ojIndyPlayer_climb.track].keyframe == ojIndyPlayer_climb.pKey)
        rdPuppet_FadeOutTrack(pPuppet, ojIndyPlayer_climb.track, 0.1);
    ojIndyPlayer_climb.pKey = NULL;
}

int ojIndyPlayer_Place(const rdVector3* pPos, SithSector* pSector, flex_t yaw)
{
    SithThing* pIndy = ojIndyPlayer_pThing;
    if (!pIndy || !pSector || !sithIntersect_IsSphereInSector(pPos, 0.0, pSector))
        return 0;

    rdMatrix34 ahead;
    rdVector3 position = *pPos;
    ojIndyPlayer_Ahead(&ahead, 0.0, yaw);
    ojIndyPlayer_StopClimb();
    if (pIndy->attach_flags)
        sithThing_DetachThing(pIndy);
    if (pIndy->sector)
        sithThing_ExitSector(pIndy);
    sithThing_SetPositionAndOrient(pIndy, &position, &ahead);
    sithThing_EnterSector(pIndy, pSector, 1, 1);
    sithPhysics_ResetThingMovement(pIndy);
    if (!(pSector->flags & SITH_SECTOR_UNDERWATER))
        sithPhysics_FindFloor(pIndy, 1);

    ojIndyPlayer_yaw = yaw;
    ojIndyPlayer_look = 0.0;
    ojIndyPlayer_bodyYaw = 0.0;
    ojIndyPlayer_velocity[0] = ojIndyPlayer_velocity[1] = 0.0f;
    ojIndyPlayer_bLeaping = 0;
    ojIndyPlayer_bUpHeld = 0;
    ojIndyPlayer_SetWater(ojIndyPlayer_IsInWater() ? OJ_INDY_UNDER : OJ_INDY_DRY);
    ojIndyPlayer_rest = 0.0;
    ojIndyPlayer_bJump = 0;
    ojIndyPlayer_speed = 0.0;
    ojIndyPlayer_lookHeight = pIndy->position.z + OJ_INDY_LOOK_ABOVE;
    ojIndyPlayer_CameraGoal(&ojIndyPlayer_camera);
    return 1;
}

// ---- in the water ----

// Goes straight on through the rooms, until something solid. Returns how far that is and where it ends.
static flex_t ojIndyPlayer_Reach(SithSector** ppSector, rdVector3* pPos, const rdVector3* pDir, flex_t distance, flex_t radius)
{
    flex_t reached = distance;
    sithCollision_SearchForCollisions(*ppSector, ojIndyPlayer_pThing, pPos, pDir, distance, radius, RAYCAST_1);
    for (SithCollision* pHit = sithCollision_PopStack(); pHit; pHit = sithCollision_PopStack())
    {
        if (pHit->type & SITHCOLLISION_ADJOINCROSS)
        {
            *ppSector = pHit->surface->pAdjoin->sector;
        }
        else if (pHit->type & SITHCOLLISION_WORLD)
        {
            reached = stdMath_Clamp(pHit->distance, 0.0, distance);
            break;
        }
    }
    sithCollision_DecreaseStackLevel();
    rdVector_ScaleAdd3Acc(pPos, pDir, reached);
    return reached;
}

// How far he is below the surface, or -1 if it isn't near.
static flex_t ojIndyPlayer_GetDepth(void)
{
    SithThing* pIndy = ojIndyPlayer_pThing;
    flex_t depth = -1.0;
    sithCollision_SearchForCollisions(pIndy->sector, pIndy, &pIndy->position, &rdroid_zVector3, 2.0 * OJ_INDY_FLOAT_DEPTH, 0.0, RAYCAST_1);
    for (SithCollision* pHit = sithCollision_PopStack(); pHit && depth < 0.0; pHit = sithCollision_PopStack())
    {
        if ((pHit->type & SITHCOLLISION_ADJOINCROSS) && !(pHit->surface->pAdjoin->sector->flags & SITH_SECTOR_UNDERWATER))
            depth = pHit->distance;
    }
    sithCollision_DecreaseStackLevel();
    return depth;
}

// If there is an edge in front of him and a floor behind it, he pulls himself out of the water. His list has an
// animation for an edge at the surface and one for a higher one.
static int ojIndyPlayer_ClimbOut(void)
{
    static const struct { const char* pName; flex_t forward, up; } aWays[] = {
        {"in_swim_mount.key", 0.0833, 0.0997}, {"in_swim_pullup.key", 0.0781, 0.185}};
    SithThing* pIndy = ojIndyPlayer_pThing;
    const flex_t surface = pIndy->position.z + OJ_INDY_FLOAT_DEPTH;
    for (int i = 0; i < 2; i++)
    {
        rdKeyframe* pKey = (rdKeyframe*)stdHashtbl_Find(sithPuppet_pKeyHashtable, aWays[i].pName);
        rdVector3 to = pIndy->position;
        rdVector3 down = {0.0, 0.0, -1.0};
        SithSector* pSector = pIndy->sector;
        const flex_t up = aWays[i].up + 0.02;
        const flex_t forward = aWays[i].forward + 0.02;
        if (!pKey || !pIndy->renderData.puppet
            || ojIndyPlayer_Reach(&pSector, &to, &rdroid_zVector3, up, 0.02) < up
            || ojIndyPlayer_Reach(&pSector, &to, &pIndy->orient.lvec, forward, 0.02) < forward
            || ojIndyPlayer_Reach(&pSector, &to, &down, up + 0.1, 0.0) >= up + 0.1
            || (pSector->flags & SITH_SECTOR_UNDERWATER))
        {
            continue;
        }
        // In shallow water the surface itself is what he stands on, and he stands a little lower.
        const flex_t height = to.z < surface + 0.01 ? OJ_INDY_WADE : OJ_INDY_HEIGHT;
        if (to.z + height > pIndy->position.z + up)
            continue;

        ojIndyClimb* pClimb = &ojIndyPlayer_climb;
        ojIndyPlayer_KeepInPlace(pKey);
        pClimb->track = sithPuppet_PlayKey(pIndy->renderData.puppet, pKey, 5, 5, 0x10 | 0x4, NULL);
        pClimb->pKey = pKey;
        pClimb->seconds = 0.0;
        pClimb->from = pClimb->to = pIndy->position;
        rdVector_ScaleAdd3Acc(&pClimb->to, &pIndy->orient.lvec, aWays[i].forward);
        pClimb->to.z = to.z + height;
        sithPhysics_ResetThingMovement(pIndy);
        return 1;
    }
    return 0;
}

static void ojIndyPlayer_Climb(flex_t seconds)
{
    SithThing* pIndy = ojIndyPlayer_pThing;
    ojIndyClimb* pClimb = &ojIndyPlayer_climb;
    pClimb->seconds += seconds;
    // Both animations go evenly, and stand still in the end.
    const flex_t length = pClimb->pKey->numFrames * 0.78 / (pClimb->pKey->fps > 0.0 ? pClimb->pKey->fps : 30.0);
    const flex_t part = stdMath_Clamp(pClimb->seconds / length, 0.0, 1.0);

    rdVector3 to, from = pIndy->position;
    rdVector_Sub3(&to, &pClimb->to, &pClimb->from);
    rdVector_Scale3Acc(&to, part);
    rdVector_Add3Acc(&to, &pClimb->from);
    SithSector* pSector = sithCollision_FindSectorInRadius(pIndy->sector, &from, &to, 0.0);
    rdVector_Copy3(&pIndy->position, &to);
    if (pSector && pSector != pIndy->sector)
        sithThing_SetSector(pIndy, pSector, 1);
    sithPuppet_UpdatePuppet(pIndy, seconds);
    if (part < 1.0)
        return;

    ojIndyPlayer_StopClimb();
    sithPhysics_FindFloor(pIndy, 1);
    ojIndyPlayer_SetWater(ojIndyPlayer_IsInWater() ? OJ_INDY_UNDER : OJ_INDY_DRY);
}

// Which way he swims. The engine pushes along the body, so the wish is turned from where the player looks to there. The
// push is what the drag of the water leaves this speed of, see sithPhysics_UpdateUnderwaterThingPhysics.
static void ojIndyPlayer_Swim(const ojIndyWish* pWish)
{
    SithPhysicsInfo* pPhysics = &ojIndyPlayer_pThing->physicsParams;
    const int bUnder = ojIndyPlayer_water == OJ_INDY_UNDER;
    rdMatrix34 ahead;
    rdVector3 push;
    ojIndyPlayer_Ahead(&ahead, bUnder ? ojIndyPlayer_look : 0.0, ojIndyPlayer_yaw);
    rdVector_Set3(&push, pWish->way[0], pWish->way[1], 0.0);
    rdMatrix_TransformVector34Acc(&push, &ahead);
    if (bUnder && !(ojIndyPlayer_bUpHeld && pWish->up > 0.0f))
        push.z += pWish->up;
    rdVector_Normalize3Acc(&push);
    rdMatrix_TransformVectorOrtho34(&pPhysics->acceleration, &push, &ojIndyPlayer_pThing->orient);
    rdVector_Scale3Acc(&pPhysics->acceleration, (bUnder ? OJ_INDY_SWIM_UNDER : OJ_INDY_SWIM) * pPhysics->airDrag * 4.0 / 0.6);
}

// How high he is in the water. Between sithPhysics_UpdateThing and sithThing_UpdateMove. Returns how far he should get
// on his way up to the surface or down from it.
static flex_t ojIndyPlayer_Float(const ojIndyWish* pWish, flex_t seconds)
{
    SithPhysicsInfo* pPhysics = &ojIndyPlayer_pThing->physicsParams;
    const flex_t depth = ojIndyPlayer_GetDepth();
    const int bNear = depth >= 0.0;
    ojIndyWater water = ojIndyPlayer_water;
    if (pWish->up <= 0.0f)
        ojIndyPlayer_bUpHeld = 0;

    if (water == OJ_INDY_AFLOAT && (pWish->bJump || pWish->up < 0.0f))
    {
        if (pWish->bJump && ojIndyPlayer_ClimbOut())
            return 0.0;
        water = OJ_INDY_DIVING;
        ojIndyPlayer_bUpHeld = pWish->bJump;
    }
    else if (water == OJ_INDY_RISING && pWish->up < 0.0f)
    {
        water = OJ_INDY_UNDER;
    }
    if (water == OJ_INDY_DIVING && !(bNear && depth < 2.0 * OJ_INDY_FLOAT_DEPTH - 0.0001))
    {
        water = OJ_INDY_UNDER;
        pPhysics->vel.z = 0.0;
        pPhysics->deltaVelocity.z = 0.0;
    }
    else if ((water == OJ_INDY_RISING || water == OJ_INDY_UNDER) && bNear && depth <= OJ_INDY_FLOAT_DEPTH + 0.0001 && pPhysics->vel.z > -OJ_INDY_FLOAT_SPEED)
    {
        water = OJ_INDY_AFLOAT;
    }

    // Who falls into the water goes on falling until it has slowed him down.
    if (water != OJ_INDY_UNDER && pPhysics->vel.z >= -OJ_INDY_FLOAT_SPEED)
    {
        const flex_t most = OJ_INDY_FLOAT_SPEED * seconds;
        pPhysics->vel.z = 0.0;
        pPhysics->deltaVelocity.z = water == OJ_INDY_DIVING ? -most
            : water == OJ_INDY_RISING ? most : stdMath_Clamp(depth - OJ_INDY_FLOAT_DEPTH, -most, most);
        if (water == OJ_INDY_AFLOAT && !bNear)
            water = OJ_INDY_RISING; // the surface is higher here
    }
    if (water != ojIndyPlayer_water)
        ojIndyPlayer_SetWater(water);
    return water == OJ_INDY_RISING || water == OJ_INDY_DIVING ? stdMath_Fabs(pPhysics->deltaVelocity.z) : 0.0;
}

// ---- one step ----

static void ojIndyPlayer_Step(const ojIndyWish* pWish, flex_t seconds)
{
    SithThing* pIndy = ojIndyPlayer_pThing;
    SithPhysicsInfo* pPhysics = &pIndy->physicsParams;
    const int bWasOnFloor = pIndy->attach_flags != 0;
    rdMatrix34 ahead;
    ojIndyPlayer_Ahead(&ahead, 0.0, ojIndyPlayer_yaw);
    rdVector_Zero3(&pPhysics->acceleration);

    if (bWasOnFloor)
    {
        ojIndy_Walk(ojIndyPlayer_velocity, pWish->way, pWish->bSlowly, (float)seconds);
        rdVector_Set3(&pPhysics->vel, ojIndyPlayer_velocity[0], ojIndyPlayer_velocity[1], 0.0);
        ojIndyPlayer_bLeaping = 0;
        if (pWish->bJump)
        {
            ojIndyPlayer_bLeaping = !rdVector_IsZero3(&pPhysics->vel);
            rdVector_Normalize3Acc(&pPhysics->vel);
            rdVector_Scale3Acc(&pPhysics->vel, OJ_INDY_JUMP_AHEAD * (pWish->bSlowly ? OJ_INDY_WALK / OJ_INDY_RUN : 1.0));
        }
        rdMatrix_TransformVector34Acc(&pPhysics->vel, &ahead);
        if (pWish->bJump && pIndy->actorParams.jumpSpeed > 0.0)
            sithPlayerActions_JumpWithVel(pIndy, OJ_INDY_JUMP_UP / pIndy->actorParams.jumpSpeed);
    }
    else if (ojIndyPlayer_water != OJ_INDY_DRY)
    {
        ojIndyPlayer_Swim(pWish);
    }

    flex_t rise = 0.0;
    const flex_t height = pIndy->position.z;
    sithPhysics_UpdateThing(pIndy, seconds);
    if (ojIndyPlayer_water != OJ_INDY_DRY)
    {
        rise = ojIndyPlayer_Float(pWish, seconds);
        if (ojIndyPlayer_climb.pKey)
            return;
    }
    sithThing_UpdateMove(pIndy, seconds);
    if (rise > 0.0 && stdMath_Fabs(pIndy->position.z - height) < 0.1 * rise)
        ojIndyPlayer_SetWater(OJ_INDY_UNDER); // a ceiling or the ground is in his way

    const int bInWater = ojIndyPlayer_IsInWater();
    if (bInWater && ojIndyPlayer_water == OJ_INDY_DRY)
    {
        // The water stops his run.
        const flex_t speed = stdMath_Sqrt(pPhysics->vel.x * pPhysics->vel.x + pPhysics->vel.y * pPhysics->vel.y);
        const flex_t part = speed > OJ_INDY_SWIM ? OJ_INDY_SWIM / speed : 1.0;
        pPhysics->vel.x *= part;
        pPhysics->vel.y *= part;
        ojIndyPlayer_SetWater(OJ_INDY_RISING);
    }
    else if (!bInWater && ojIndyPlayer_water != OJ_INDY_DRY)
    {
        ojIndyPlayer_SetWater(OJ_INDY_DRY);
    }
    if (!bWasOnFloor && pIndy->attach_flags)
    {
        // He runs on from where he lands.
        rdVector3 velocity;
        rdMatrix_TransformVectorOrtho34(&velocity, &pPhysics->vel, &ahead);
        ojIndyPlayer_velocity[0] = (float)velocity.x;
        ojIndyPlayer_velocity[1] = (float)velocity.y;
    }
}

void ojIndyPlayer_Advance(const ojIndyWish* pWish, flex_t seconds)
{
    SithThing* pIndy = ojIndyPlayer_pThing;
    if (!pIndy || !pIndy->sector)
        return;

    // What the mouse turns takes the camera along at once. Everything else it follows at its own pace.
    rdVector3 from, to;
    ojIndyPlayer_CameraGoal(&from);
    ojIndyPlayer_yaw += pWish->turn;
    ojIndyPlayer_look = stdMath_Clamp(ojIndyPlayer_look + pWish->look, -60.0, 60.0);
    ojIndyPlayer_CameraGoal(&to);
    rdVector_Sub3Acc(&to, &from);
    rdVector_Add3Acc(&ojIndyPlayer_camera, &to);
    ojIndyPlayer_bJump |= pWish->bJump;
    if (seconds <= 0.0)
        return;

    flex_t turned = pWish->turn + pWish->turnSpeed * seconds;
    ojIndyPlayer_yaw = stdMath_NormalizeAngle(ojIndyPlayer_yaw + pWish->turnSpeed * seconds);
    if (ojIndyPlayer_climb.pKey)
    {
        ojIndyPlayer_bodyYaw = stdMath_NormalizeAngle(ojIndyPlayer_bodyYaw - turned); // he goes on facing the edge
        ojIndyPlayer_bJump = 0;
        ojIndyPlayer_speed = 0.0;
        ojIndyPlayer_Climb(seconds);
    }
    else
    {
        if ((pWish->way[0] != 0.0f || pWish->way[1] != 0.0f) && (pIndy->attach_flags || ojIndyPlayer_water != OJ_INDY_DRY))
        {
            ojIndyPlayer_bodyYaw = ojIndy_Turn((float)ojIndyPlayer_bodyYaw, ojIndy_Yaw(pWish->way[0], pWish->way[1]),
                                               (float)(OJ_INDY_BODY_TURN * seconds));
        }
        ojIndyPlayer_Ahead(&pIndy->orient, 0.0, ojIndyPlayer_yaw + ojIndyPlayer_bodyYaw);

        const rdVector3 before = pIndy->position;
        ojIndyWish wish = *pWish;
        flex_t stepped = 0.0;
        ojIndyPlayer_rest += seconds;
        for (; ojIndyPlayer_rest >= DELTA_PHYSTICK_FPS && !ojIndyPlayer_climb.pKey; ojIndyPlayer_rest -= DELTA_PHYSTICK_FPS)
        {
            wish.bJump = ojIndyPlayer_bJump;
            ojIndyPlayer_bJump = 0;
            ojIndyPlayer_Step(&wish, DELTA_PHYSTICK_FPS);
            stepped += DELTA_PHYSTICK_FPS;
        }
        ojIndyPlayer_Animate(&before, turned, seconds, stepped);
    }

    ojIndyPlayer_lookHeight += (pIndy->position.z + OJ_INDY_LOOK_ABOVE - ojIndyPlayer_lookHeight)
        * ojIndy_LookFollow((float)seconds);
    ojIndyPlayer_CameraGoal(&to);
    rdVector_Sub3Acc(&to, &ojIndyPlayer_camera);
    rdVector_ScaleAdd3Acc(&ojIndyPlayer_camera, &to, ojIndy_CameraFollow((float)seconds));
}

SithSector* ojIndyPlayer_GetCamera(rdVector3* pPos, rdVector3* pPYR)
{
    SithThing* pIndy = ojIndyPlayer_pThing;
    rdMatrix34 ahead;
    rdVector3 look, way;
    ojIndyPlayer_Ahead(&ahead, 0.0, ojIndyPlayer_yaw);
    rdVector_Copy3(&look, &pIndy->position);
    rdVector_ScaleAdd3Acc(&look, &ahead.lvec, OJ_INDY_LOOK_AHEAD);
    look.z = ojIndyPlayer_lookHeight;
    rdVector_Sub3(&way, &look, &ojIndyPlayer_camera);
    const float direction[3] = {(float)way.x, (float)way.y, (float)way.z};
    float pitch, yaw;
    ojIndy_Look(direction, &pitch, &yaw);
    rdVector_Set3(pPYR, pitch, yaw, 0.0);

    // Walls and objects between the two stop it. When it comes too close to him, one sees through him.
    *pPos = ojIndyPlayer_camera;
    SithSector* pSector = sithCollision_FindSectorInRadius(pIndy->sector, &pIndy->position, &look, 0.0);
    pSector = sithCamera_SearchSectorInRadius(pIndy, pSector ? pSector : pIndy->sector, &look, pPos, OJ_INDY_CAMERA_ROOM,
                                              RAYCAST_2000 | RAYCAST_200);
    rdVector_Sub3(&way, pPos, &pIndy->position);
    pIndy->fading = ojIndy_Fading((float)rdVector_Len3(&way));
    return pSector;
}
