/* SPDX-License-Identifier: AGPL-3.0-only
 * Included after the private free-index stack in sithThing.c.
 */
#include "ojIndyDynamics.h"

_Static_assert(SITHTHING_MAXTHINGS == OJ_SLOT_LIMIT, "Indy thing capacity changed");
static OjSlotTimers ojSlotTimers;

bool ojIndy_CaptureSlots(OjSlots *out)
{
    const SithWorld *w = sithWorld_g_pCurrentWorld;
    if (!w || !w->aThings || w->numThings > OJ_SLOT_LIMIT ||
        sithThing_numFreeThings > w->numThings) return false;
    out->worldSize = w->numThings;
    out->count = 0;

    /* A second save may arrive before the old effects have expired.
     * Keep those slots in order, then account for any new effects. */
    size_t held = 0;
    while (held < sithThing_numFreeThings) {
        size_t id = sithThing_aFreeThingIdxs[held];
        if (id >= w->numThings) return false;
        if (!ojSlotTimers.wait[id]) break;
        out->stack[held] = (OjSlot){(uint16_t)id, ojSlotTimers.wait[id]};
        ++held;
    }
    out->count = held;
    for (size_t i = 0; i < w->numThings; ++i) {
        const SithThing *p = &w->aThings[i];
        if (!p->msecLifeLeft || (p->type != SITH_THING_PARTICLE && p->type != SITH_THING_DEBRIS) ||
            (p->flags & SITH_TF_NOSYNC)) continue;
        if (p->msecLifeLeft >= OJ_MAX_WAIT || out->count >= w->numThings) return false;
        const uint16_t wait = (p->flags & SITH_TF_DESTROYED) ? 1 : (uint16_t)(p->msecLifeLeft + 1);
        out->stack[out->count++] = (OjSlot){(uint16_t)i, wait};
    }
    for (size_t i = held; i < sithThing_numFreeThings; ++i) {
        size_t id = sithThing_aFreeThingIdxs[i];
        if (id >= w->numThings || w->aThings[id].type != SITH_THING_FREE ||
            ojSlotTimers.wait[id] || out->count >= w->numThings) return false;
        out->stack[out->count++] = (OjSlot){(uint16_t)id, 0};
    }
    return ojSlots_Valid(out);
}

bool ojIndy_RestoreSlots(const OjSlots *slots)
{
    const SithWorld *w = sithWorld_g_pCurrentWorld;
    return w && ojSlots_Apply(slots, w->numThings, sithThing_aFreeThingIdxs,
                              sithThing_numFreeThings, &ojSlotTimers);
}

static void ojIndy_TickSlot(size_t id, uint32_t elapsed)
{
    ojSlots_Tick(&ojSlotTimers, id, elapsed, sithThing_aFreeThingIdxs, sithThing_numFreeThings);
}
