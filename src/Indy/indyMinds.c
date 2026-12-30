/*
 * OpenJedaii. What goes on in the heads of Infernal Machine's people and animals.
 *
 * Their files name the same instincts as Jedi Knight's, and say in their remarks what every number is for. Where that
 * is something else than in Jedi Knight, the instinct is here.
 */
#include "Indy/indyMinds.h"
#include "Indy/indyMotion.h"
#include "Indy/indyThings.h"

#include "AI/sithAI.h"
#include "AI/sithAICmd.h"
#include "Gameplay/sithTime.h"
#include "Primitives/rdVector.h"
#include "jk.h"

#define OJ_INDY_NEVER_STILL (0x20000)
#define OJ_INDY_GLIDE       (0.5)  // of its full push
#define OJ_INDY_GLIDE_TURN  (40.0) // degrees per second, so that it circles and doesn't get lost
#define OJ_INDY_BEHIND_WALL (2)    // the engine sees the target, but only through something

static struct { ojIndyRef thing; int bits; } ojIndyMinds_aSubmodes[SITHAI_MAX_ACTORS];

// ---- instincts ----

static SithAIInstinct ojIndyMinds_Shift(const SithAIInstinct* pInstinct)
{
    SithAIInstinct shifted = *pInstinct;
    for (int i = 0; i + 1 < (int)(sizeof(shifted.fltArg) / sizeof(shifted.fltArg[0])); i++)
    {
        shifted.fltArg[i] = pInstinct->fltArg[i + 1];
        shifted.intArg[i] = pInstinct->intArg[i + 1];
    }
    return shifted;
}

// Jedi Knight's Follow, but the first number says how often.
static int ojIndyMinds_BasicFollow(SithAIControlBlock* pMind, SithAIInstinct* pInstinct, SithAIInstinctState* pState, int event, intptr_t object)
{
    SithAIInstinct follow = ojIndyMinds_Shift(pInstinct);
    int result = 0;
    if (!event && (pMind->flags & SITHAI_MODE_NOCHASING))
    {
        // It doesn't go to look for him where it saw him last.
        sithAI_sub_4EAF40(pMind);
        if (pMind->field_238 && pMind->field_238 != OJ_INDY_BEHIND_WALL)
        {
            pState->nextUpdate = sithTime_g_msecGameTime + 1000;
            return 0;
        }
    }
    result = sithAICmd_Follow(pMind, &follow, pState, event, object);
    if (!event && pInstinct->intArg[0] > 0)
        pState->nextUpdate = sithTime_g_msecGameTime + pInstinct->intArg[0];
    return result;
}

// How often comes first here too, and third in Jedi Knight.
static int ojIndyMinds_Retreat(SithAIControlBlock* pMind, SithAIInstinct* pInstinct, SithAIInstinctState* pState, int event, intptr_t object)
{
    SithAIInstinct retreat = ojIndyMinds_Shift(pInstinct);
    retreat.fltArg[2] = pInstinct->fltArg[0];
    retreat.intArg[2] = pInstinct->intArg[0];
    retreat.fltArg[3] = pInstinct->fltArg[3];
    return sithAICmd_Retreat(pMind, &retreat, pState, event, (SithThing*)object);
}

// Seconds instead of milliseconds.
static int ojIndyMinds_Talk(SithAIControlBlock* pMind, SithAIInstinct* pInstinct, SithAIInstinctState* pState, int event, intptr_t object)
{
    SithAIInstinct talk = *pInstinct;
    talk.intArg[0] = (int32_t)(pInstinct->fltArg[0] * 1000.0);
    return sithAICmd_Talk(pMind, &talk, pState, event, (void*)object);
}

void ojIndyMinds_Register(void)
{
    sithAI_RegisterInstinct("basicfollow", ojIndyMinds_BasicFollow, SITHAI_MODE_ATTACKING, SITHAI_MODE_FLEEING,
                            SITHAI_EVENT_GOAL_REACHED | SITHAI_EVENTHITCLIFF | SITHAI_EVENTHITWALL);
    sithAI_RegisterInstinct("retreat", ojIndyMinds_Retreat, SITHAI_MODE_ATTACKING, SITHAI_MODE_FLEEING, 0);
    sithAI_RegisterInstinct("talk", ojIndyMinds_Talk, 0xFFFF, 0, 0);
}

// ---- animals that are never still ----

void ojIndyMinds_SetSubmode(const SithThing* pThing, int bits, int bOn)
{
    if (!pThing->actor)
        return;
    const int place = (int)(pThing->actor - sithAI_actors);
    if (ojIndyThings_Recall(ojIndyMinds_aSubmodes[place].thing) != pThing)
    {
        ojIndyMinds_aSubmodes[place].thing = ojIndyThings_Remember(pThing);
        ojIndyMinds_aSubmodes[place].bits = 0;
    }
    if (bOn)
        ojIndyMinds_aSubmodes[place].bits |= bits;
    else
        ojIndyMinds_aSubmodes[place].bits &= ~bits;
}

static int ojIndyMinds_IsNeverStill(const SithAIControlBlock* pMind)
{
    const int place = (int)(pMind - sithAI_actors);
    return (ojIndyMinds_aSubmodes[place].bits & OJ_INDY_NEVER_STILL) && ojIndyThings_Recall(ojIndyMinds_aSubmodes[place].thing) == pMind->thing;
}

int ojIndyMinds_Turn(SithAIControlBlock* pMind, rdVector3* pPush)
{
    if (!ojIndyMinds_IsNeverStill(pMind))
        return 0;
    const flex_t up = pPush->z;
    sithAI_SetLookFrame(pMind, &pMind->movePos);
    pPush->z = 0.0;
    const flex_t ahead = rdVector_Dot3(pPush, &pMind->thing->orient.lvec); // little of it while the goal is still behind
    rdVector_Scale3(pPush, &pMind->thing->orient.lvec, ahead > 0.0 ? ahead : 0.0);
    pPush->z = up;
    return 1;
}

void ojIndyMinds_Glide(SithAIControlBlock* pMind, flex_t seconds)
{
    SithThing* pThing = pMind->thing;
    if (!(pThing->physicsParams.flags & SITH_PF_FLY) || (pMind->flags & (SITHAI_MODE_SLEEPING | SITHAI_MODE_DISABLED | SITHAI_MODE_TURNING))
        || !ojIndyMinds_IsNeverStill(pMind))
        return;
    ojIndyMotion_Swing(pThing, (pThing->idx & 1 ? OJ_INDY_GLIDE_TURN : -OJ_INDY_GLIDE_TURN) * seconds);
    rdVector_ScaleAdd3Acc(&pThing->physicsParams.vel, &pThing->orient.lvec, OJ_INDY_GLIDE * pThing->actorParams.maxThrust * pMind->moveSpeed * seconds);
}

void ojIndyMinds_Close(void)
{
    _memset(ojIndyMinds_aSubmodes, 0, sizeof(ojIndyMinds_aSubmodes));
}
