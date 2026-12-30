/*
 * OpenJedaii. What a script of an Infernal Machine level lets an object do for a while.
 */
#include "Indy/indyMotion.h"
#include "Indy/indyMeshes.h"
#include "Indy/indyThings.h"
#include "Indy/indyWalk.h"

#include "Engine/sithCollision.h"
#include "General/stdMath.h"
#include "Primitives/rdMatrix.h"
#include "Primitives/rdVector.h"
#include "World/sithThing.h"
#include "World/sithWorld.h"
#include "jk.h"

#include <math.h>

#define OJ_INDY_HEAD_SPEED (180.0) // degrees per second
#define OJ_INDY_HEAD_YAW   (70.0)  // the farthest that somebody turns it
#define OJ_INDY_HEAD_PITCH (40.0)

typedef enum ojIndyWatchKind
{
    OJ_INDY_WATCH_HEAD,
    OJ_INDY_WATCH_BODY,
    OJ_INDY_WATCH_TURN, // once, to a direction
    OJ_INDY_WATCH_HANG,
} ojIndyWatchKind;

typedef struct ojIndyMotion
{
    int bOn;
    ojIndyRef thing;
    ojIndyMotionKind kind;
    rdVector3 from, to;
    rdMatrix34 before; // how it was turned at first
    flex_t passed, seconds;
} ojIndyMotion;

typedef struct ojIndyWatch
{
    int bOn;
    ojIndyRef thing, target;
    ojIndyWatchKind kind;
    flex_t pitch, yaw; // of the head, or the yaw to turn to
    int mesh;
} ojIndyWatch;

#define OJ_INDY_MAX_MOTIONS (512)
static ojIndyMotion ojIndyMotion_aMotions[OJ_INDY_MAX_MOTIONS];
static ojIndyWatch ojIndyMotion_aWatches[OJ_INDY_MAX_MOTIONS];

static int ojIndyMotion_IsSame(ojIndyRef one, ojIndyRef other)
{
    return one.place == other.place && one.signature == other.signature;
}

// ---- from one state to another ----

static void ojIndyMotion_Go(SithThing* pThing, const rdVector3* pTo)
{
    rdVector3 from = pThing->position;
    rdVector3 to = *pTo;
    SithSector* pSector = pThing->sector ? sithCollision_FindSectorInRadius(pThing->sector, &from, &to, 0.0) : NULL;
    if (pThing->attach_flags)
        sithThing_DetachThing(pThing);
    pThing->position = to;
    if (pThing->moveType == SITH_MT_PATH)
        pThing->trackParams.curOrient.scale = to;
    if (pSector && pSector != pThing->sector)
        sithThing_SetSector(pThing, pSector, 1);
}

static void ojIndyMotion_Set(SithThing* pThing, ojIndyMotionKind kind, const rdVector3* pValue, const rdMatrix34* pBefore)
{
    switch (kind)
    {
    case OJ_INDY_MOTION_FADE:
        pThing->fading = 1.0 - stdMath_Clamp(pValue->x, 0.0, 1.0);
        break;
    case OJ_INDY_MOTION_SIZE:
        pThing->spriteSize = *pValue;
        break;
    case OJ_INDY_MOTION_LIGHT:
        pThing->ownLight = *pValue;
        break;
    case OJ_INDY_MOTION_PLACE:
        ojIndyMotion_Go(pThing, pValue);
        break;
    case OJ_INDY_MOTION_TURN:
        pThing->orient = *pBefore; // many small turns would add up to another one
        rdMatrix_PreRotate34(&pThing->orient, pValue);
        break;
    }
}

static ojIndyMotion* ojIndyMotion_Find(ojIndyRef thing, ojIndyMotionKind kind)
{
    for (int i = 0; i < OJ_INDY_MAX_MOTIONS; i++)
    {
        ojIndyMotion* pMotion = &ojIndyMotion_aMotions[i];
        if (pMotion->bOn && pMotion->kind == kind && ojIndyMotion_IsSame(pMotion->thing, thing))
            return pMotion;
    }
    return NULL;
}

int ojIndyMotion_IsOn(const SithThing* pThing, ojIndyMotionKind kind)
{
    return ojIndyMotion_Find(ojIndyThings_Remember(pThing), kind) != NULL;
}

void ojIndyMotion_Stop(SithThing* pThing, ojIndyMotionKind kind)
{
    ojIndyMotion* pMotion = ojIndyMotion_Find(ojIndyThings_Remember(pThing), kind);
    if (pMotion)
        pMotion->bOn = 0;
}

void ojIndyMotion_Start(SithThing* pThing, ojIndyMotionKind kind, const rdVector3* pFrom, const rdVector3* pTo, flex_t seconds)
{
    const rdMatrix34 before = pThing->orient;
    ojIndyMotion_Stop(pThing, kind);
    if (seconds <= 0.0)
    {
        ojIndyMotion_Set(pThing, kind, pTo, &before);
        return;
    }
    ojIndyMotion_Set(pThing, kind, pFrom, &before);
    int place = 0;
    while (place < OJ_INDY_MAX_MOTIONS - 1 && ojIndyMotion_aMotions[place].bOn)
        place++;
    ojIndyMotion* pMotion = &ojIndyMotion_aMotions[place];
    pMotion->bOn = 1;
    pMotion->thing = ojIndyThings_Remember(pThing);
    pMotion->kind = kind;
    pMotion->from = *pFrom;
    pMotion->to = *pTo;
    pMotion->before = before;
    pMotion->passed = 0.0;
    pMotion->seconds = seconds;
}

static void ojIndyMotion_AdvanceOne(ojIndyMotion* pMotion, flex_t seconds)
{
    SithThing* pThing = ojIndyThings_Recall(pMotion->thing);
    if (!pThing || (pThing->flags & SITH_TF_DESTROYED))
    {
        pMotion->bOn = 0;
        return;
    }
    rdVector3 way, value = pMotion->from;
    rdVector_Sub3(&way, &pMotion->to, &pMotion->from);
    pMotion->passed = stdMath_Min(pMotion->passed + seconds, pMotion->seconds);
    rdVector_ScaleAdd3Acc(&value, &way, pMotion->passed / pMotion->seconds);
    ojIndyMotion_Set(pThing, pMotion->kind, &value, &pMotion->before);
    if (pMotion->passed >= pMotion->seconds)
        pMotion->bOn = 0;
}

// ---- looking and hanging on ----

static ojIndyWatch* ojIndyMotion_FindWatch(ojIndyRef thing, ojIndyWatchKind kind)
{
    for (int i = 0; i < OJ_INDY_MAX_MOTIONS; i++)
    {
        ojIndyWatch* pWatch = &ojIndyMotion_aWatches[i];
        if (pWatch->bOn && pWatch->kind == kind && ojIndyMotion_IsSame(pWatch->thing, thing))
            return pWatch;
    }
    return NULL;
}

static ojIndyWatch* ojIndyMotion_Watch(SithThing* pThing, ojIndyWatchKind kind, const SithThing* pTarget)
{
    ojIndyWatch* pWatch = ojIndyMotion_FindWatch(ojIndyThings_Remember(pThing), kind);
    if (!pWatch)
    {
        int place = 0;
        while (place < OJ_INDY_MAX_MOTIONS - 1 && ojIndyMotion_aWatches[place].bOn)
            place++;
        pWatch = &ojIndyMotion_aWatches[place];
        _memset(pWatch, 0, sizeof(*pWatch));
        pWatch->bOn = 1;
        pWatch->thing = ojIndyThings_Remember(pThing);
        pWatch->kind = kind;
    }
    pWatch->target = ojIndyThings_Remember(pTarget);
    return pWatch;
}

static void ojIndyMotion_StopWatch(SithThing* pThing, ojIndyWatchKind kind)
{
    ojIndyWatch* pWatch = ojIndyMotion_FindWatch(ojIndyThings_Remember(pThing), kind);
    if (pWatch)
        pWatch->bOn = 0;
}

void ojIndyMotion_LookAt(SithThing* pThing, SithThing* pTarget)
{
    // Without a target his head goes back first, see ojIndyMotion_TurnHead.
    if (pTarget || ojIndyMotion_FindWatch(ojIndyThings_Remember(pThing), OJ_INDY_WATCH_HEAD))
        ojIndyMotion_Watch(pThing, OJ_INDY_WATCH_HEAD, pTarget);
}

void ojIndyMotion_Face(SithThing* pThing, SithThing* pTarget)
{
    ojIndyMotion_StopWatch(pThing, OJ_INDY_WATCH_TURN);
    if (pTarget)
        ojIndyMotion_Watch(pThing, OJ_INDY_WATCH_BODY, pTarget);
    else
        ojIndyMotion_StopWatch(pThing, OJ_INDY_WATCH_BODY);
}

void ojIndyMotion_Hang(SithThing* pThing, SithThing* pOwner, int mesh)
{
    if (pOwner && mesh >= 0)
        ojIndyMotion_Watch(pThing, OJ_INDY_WATCH_HANG, pOwner)->mesh = mesh;
    else
        ojIndyMotion_StopWatch(pThing, OJ_INDY_WATCH_HANG);
}

static flex_t ojIndyMotion_YawTo(const SithThing* pThing, const rdVector3* pPos)
{
    return ojIndy_Yaw((float)(pPos->x - pThing->position.x), (float)(pPos->y - pThing->position.y));
}

void ojIndyMotion_TurnTo(SithThing* pThing, const rdVector3* pPos)
{
    ojIndyMotion_StopWatch(pThing, OJ_INDY_WATCH_BODY);
    ojIndyMotion_Watch(pThing, OJ_INDY_WATCH_TURN, NULL)->yaw = ojIndyMotion_YawTo(pThing, pPos);
}

void ojIndyMotion_Swing(SithThing* pThing, flex_t degrees)
{
    // The engine's own ways to take angles apart and to put them together are quick and not exact. An actor who turns
    // for a whole scene would lean over in the end.
    const float angle = (float)degrees * 3.14159265f / 180.0f;
    const float along = cosf(angle), across = sinf(angle);
    rdVector3* const aAxes[] = {&pThing->orient.rvec, &pThing->orient.lvec, &pThing->orient.uvec};
    for (int i = 0; i < 3; i++)
    {
        const rdVector3 axis = *aAxes[i];
        aAxes[i]->x = axis.x * along - axis.y * across;
        aAxes[i]->y = axis.x * across + axis.y * along;
    }
    rdMatrix_Normalize34(&pThing->orient);
}

// Returns whether he faces it.
static int ojIndyMotion_TurnBody(SithThing* pThing, flex_t yaw, flex_t seconds)
{
    const float now = ojIndy_Yaw((float)pThing->orient.lvec.x, (float)pThing->orient.lvec.y);
    const float speed = pThing->moveType == SITH_MT_PHYSICS ? (float)pThing->physicsParams.maxRotationVelocity : 100.0f;
    const float turned = ojIndy_Turn(now, (float)yaw, speed * (float)seconds);
    ojIndyMotion_Swing(pThing, turned - now);
    return fabsf(ojIndy_Turn(turned, (float)yaw, 360.0f) - turned) < 0.01f;
}

// Half of it comes from the neck. Returns whether it is back in place.
static int ojIndyMotion_TurnHead(ojIndyWatch* pWatch, SithThing* pThing, const SithThing* pTarget, flex_t seconds)
{
    const SithPuppetClass* pClass = pThing->pPuppetClass;
    float pitch = 0.0f, yaw = 0.0f;
    if (!pClass || pThing->renderData.type != RD_THING_MODEL3 || !pThing->renderData.hierarchyNodes2)
        return 1;
    if (pTarget)
    {
        rdVector3 way;
        rdVector_Sub3(&way, &pTarget->position, &pThing->position);
        if (pThing->type == SITH_THING_ACTOR || pThing->type == SITH_THING_PLAYER)
            rdVector_Sub3Acc(&way, &pThing->actorParams.eyeOffset);
        if (pTarget->type == SITH_THING_ACTOR || pTarget->type == SITH_THING_PLAYER)
            rdVector_Add3Acc(&way, &pTarget->actorParams.eyeOffset);
        rdVector3 local;
        rdMatrix_TransformVectorOrtho34(&local, &way, &pThing->orient);
        const float direction[3] = {(float)local.x, (float)local.y, (float)local.z};
        ojIndy_Look(direction, &pitch, &yaw);
        pitch = (float)stdMath_Clamp(pitch, -OJ_INDY_HEAD_PITCH, OJ_INDY_HEAD_PITCH);
        yaw = (float)stdMath_Clamp(yaw, -OJ_INDY_HEAD_YAW, OJ_INDY_HEAD_YAW);
    }
    pWatch->pitch = ojIndy_Turn((float)pWatch->pitch, pitch, (float)(OJ_INDY_HEAD_SPEED * seconds));
    pWatch->yaw = ojIndy_Turn((float)pWatch->yaw, yaw, (float)(OJ_INDY_HEAD_SPEED * seconds));
    for (int i = JOINTTYPE_HEAD; i <= JOINTTYPE_NECK; i++)
    {
        const int joint = pClass->aJoints[i];
        if (joint >= 0 && joint < (int)pThing->renderData.model3->numHNodes)
            rdVector_Set3(&pThing->renderData.hierarchyNodes2[joint], pWatch->pitch * 0.5, pWatch->yaw * 0.5, 0.0);
    }
    return !pTarget && pWatch->pitch == 0.0 && pWatch->yaw == 0.0;
}

static void ojIndyMotion_HangOn(SithThing* pThing, SithThing* pOwner, int mesh)
{
    rdMatrix34 place;
    if (!ojIndyMeshes_GetJoint(pOwner, ojIndyMeshes_GetJointOf(pOwner, mesh), &place))
        return;
    pThing->position = place.scale;
    if (pOwner->sector && pOwner->sector != pThing->sector)
        sithThing_SetSector(pThing, pOwner->sector, 1);
}

static void ojIndyMotion_AdvanceWatch(ojIndyWatch* pWatch, flex_t seconds)
{
    SithThing* pThing = ojIndyThings_Recall(pWatch->thing);
    SithThing* pTarget = ojIndyThings_Recall(pWatch->target);
    if (!pThing || (pThing->flags & SITH_TF_DESTROYED))
    {
        pWatch->bOn = 0;
        return;
    }
    if (pThing->flags & SITH_TF_DISABLED)
        return;
    switch (pWatch->kind)
    {
    case OJ_INDY_WATCH_HEAD:
        pWatch->bOn = !ojIndyMotion_TurnHead(pWatch, pThing, pTarget, seconds);
        break;
    case OJ_INDY_WATCH_BODY:
        if (pTarget)
            ojIndyMotion_TurnBody(pThing, ojIndyMotion_YawTo(pThing, &pTarget->position), seconds);
        else
            pWatch->bOn = 0;
        break;
    case OJ_INDY_WATCH_TURN:
        pWatch->bOn = !ojIndyMotion_TurnBody(pThing, pWatch->yaw, seconds);
        break;
    case OJ_INDY_WATCH_HANG:
        if (pTarget)
            ojIndyMotion_HangOn(pThing, pTarget, pWatch->mesh);
        else
            pWatch->bOn = 0;
        break;
    }
}

void ojIndyMotion_Advance(flex_t seconds)
{
    for (int i = 0; i < OJ_INDY_MAX_MOTIONS; i++)
    {
        if (ojIndyMotion_aMotions[i].bOn)
            ojIndyMotion_AdvanceOne(&ojIndyMotion_aMotions[i], seconds);
        if (ojIndyMotion_aWatches[i].bOn)
            ojIndyMotion_AdvanceWatch(&ojIndyMotion_aWatches[i], seconds);
    }
}

void ojIndyMotion_Close(void)
{
    _memset(ojIndyMotion_aMotions, 0, sizeof(ojIndyMotion_aMotions));
    _memset(ojIndyMotion_aWatches, 0, sizeof(ojIndyMotion_aWatches));
}
