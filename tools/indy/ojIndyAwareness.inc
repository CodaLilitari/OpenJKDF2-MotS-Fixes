/* SPDX-License-Identifier: AGPL-3.0-only
 * Included at the end of sithAIAwareness.c. Capture the private queue
 * without giving other modules access to live event or actor pointers.
 */
#ifdef J3D_QOL_IMPROVEMENTS
#include "ojIndyAwareness.h"
#include <sith/Gameplay/sithTime.h>
#include <sith/World/sithThing.h>

_Static_assert(OJ_MAX_SOUNDS == SITHAIAWARENESS_MAXEVENTS, "Awareness capacity changed");
_Static_assert(SITHAIAWARENESS_NUMTYPES == 4, "Awareness types changed");
_Static_assert(OJ_MAX_ACTORS == STD_ARRAYLEN(sithAI_g_aControlBlocks) + 1, "Actor limit changed");

extern SithEventTask *ojIndy_SoundTask(void);

_Static_assert(SITHAI_SIGHT_VISIBLE == 0 && SITHAI_SIGHT_HIDDEN == 3, "Sight states changed");

static SithAIControlBlock *ojAware_AI(const SithThing *p)
{
    if (!p || p->type != SITH_THING_ACTOR || p->controlType != SITH_CT_AI) return NULL;
    SithAIControlBlock *ai = p->controlInfo.aiControl.pLocal;
    return ai && ai->pClass && ai->pOwner == p ? ai : NULL;
}

static bool ojAware_HasClock(const SithThing *thing)
{
    return thing && (thing->type == SITH_THING_ACTOR || thing->type == SITH_THING_PLAYER) &&
           thing->pPuppetState && thing->moveType == SITH_MT_PHYSICS;
}

bool ojIndy_CaptureAwareness(OjAwareness *a)
{
    const SithWorld *w = sithWorld_g_pCurrentWorld;
    const SithEventTask *task = ojIndy_SoundTask();
    if (!bOpened || !w || !task || task->pfProcess != sithAIAwareness_Update) return false;
    a->random = ojIndy_RandomState();
    a->frame = (uint32_t)sithMain_g_frameNumber;
    a->elapsed = sithTime_g_msecGameTime - task->msecLastIntervalTime;
    if (a->elapsed > OJ_SOUND_INTERVAL) a->elapsed = OJ_SOUND_INTERVAL;
    for (size_t i = 0; i < w->numThings && a->actors < OJ_MAX_ACTORS; ++i) {
        const SithThing *p = &w->aThings[i];
        if (!sithThing_CanSyncThing(p)) continue;
        const SithAIControlBlock *ai = ojAware_AI(p);
        OjActorState actor = {
            (uint32_t)i, p->signature,
            ojAware_HasClock(p) ? p->pPuppetState->msecLastFidgetStillMoveTime : 0u,
            ai ? (uint32_t)ai->targetSightState : 0u, ai ? (uint32_t)ai->targetSightState2 : 0u
        };
        if (actor.time || actor.sight || actor.goalSight) a->actor[a->actors++] = actor;
    }
    for (size_t i = 0; i < numEvents; ++i) {
        const SithAIAwarenessEvent *event = &aEvents[i];
        if (!event->pSector) continue;
        int sector = sithSector_GetSectorIndexEx(w, event->pSector);
        if (sector < 0 || (size_t)sector >= w->numSectors) continue;
        int idx = sithThing_GetThingIndex(event->pThing);
        if (event->pThing && (idx < 0 || !sithThing_CanSyncThing(event->pThing))) continue;
        OjNoise e = {
            (uint32_t)sector, (uint32_t)idx, event->pThing ? event->pThing->signature : 0u,
            (uint32_t)event->type, {event->pos.x, event->pos.y, event->pos.z},
            event->levelAtTransmittingPos
        };
        if (ojAware_SoundValid(&e)) a->sound[a->sounds++] = e;
    }
    return true;
}

void ojIndy_ResetAwareness(void)
{
    SithEventTask *task = ojIndy_SoundTask();
    if (!bOpened || !task || task->pfProcess != sithAIAwareness_Update) return;
    numEvents = 0;
    task->msecLastIntervalTime = sithTime_g_msecGameTime;
}

bool ojIndy_RestoreAwareness(const OjAwareness *a, unsigned *actors, unsigned *sounds)
{
    SithWorld *w = sithWorld_g_pCurrentWorld;
    SithEventTask *task = ojIndy_SoundTask();
    if (!bOpened || !w || !task || task->pfProcess != sithAIAwareness_Update) return false;
    /* Replaying DSS can emit fresh sound-class events. Those come from
     * rebuilding the world and must not wake actors after the restore. */
    numEvents = 0;
    task->msecLastIntervalTime = sithTime_g_msecGameTime - a->elapsed;
    for (uint32_t i = 0; i < a->sounds; ++i) {
        const OjNoise *e = &a->sound[i];
        if (e->sector >= w->numSectors) continue;
        SithThing *source = NULL;
        if (e->source != UINT32_MAX) {
            source = sithThing_GetThingByIndex((int)e->source);
            if (!source || source->signature != e->signature || !sithThing_CanSyncThing(source)) continue;
        }
        rdVector3 pos = {e->pos[0], e->pos[1], e->pos[2]};
        sithAIAwareness_CreateEvent(&w->aSectors[e->sector], &pos, (int)e->type, e->level, source);
    }
    for (uint32_t i = 0; i < a->actors; ++i) {
        const OjActorState *t = &a->actor[i];
        SithThing *p = sithThing_GetThingByIndex((int)t->thing);
        if (!p || p->signature != t->signature || !sithThing_CanSyncThing(p)) continue;
        bool clock = ojAware_HasClock(p) && t->time <= sithTime_g_msecGameTime;
        if (clock) p->pPuppetState->msecLastFidgetStillMoveTime = t->time;
        SithAIControlBlock *ai = ojAware_AI(p);
        if (ai) {
            /* Reacquiring a previously hidden target must still roll for detection. */
            ai->targetSightState = (SithAISightState)t->sight;
            ai->targetSightState2 = (SithAISightState)t->goalSight;
        }
        if (clock || ai) ++*actors;
    }
    sithMain_g_frameNumber = a->frame;
    ojIndy_Seed(a->random);
    *sounds = (unsigned)numEvents;
    return true;
}
#endif
