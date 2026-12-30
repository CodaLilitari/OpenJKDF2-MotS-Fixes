/* SPDX-License-Identifier: AGPL-3.0-only
 * State shared by the Indy save, world allocator and puppet adapters.
 * No engine addresses or native struct layouts enter the save.
 */
#ifndef OPENJEDAII_INDY_DYNAMICS_H
#define OPENJEDAII_INDY_DYNAMICS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum { OJ_SLOT_LIMIT = 16384, OJ_MAX_WAIT = 60001, OJ_EFFECT_LIMIT = 512, OJ_RATE_LIMIT = 256 };

typedef struct {
    uint16_t index;
    uint16_t wait; /* 0 available, 1 destroyed, otherwise remaining milliseconds + 1 */
} OjSlot;

typedef struct {
    size_t worldSize, count;
    OjSlot stack[OJ_SLOT_LIMIT]; /* next allocation at the end */
} OjSlots;

typedef struct {
    size_t end;
    uint16_t wait[OJ_SLOT_LIMIT];
} OjSlotTimers;

typedef struct {
    uint32_t index;
    float initial, fps;
    char name[64];
} OjRate;

typedef struct {
    size_t count;
    OjRate keys[OJ_RATE_LIMIT];
} OjRates;

bool ojIndy_CaptureSlots(OjSlots *out);
bool ojIndy_RestoreSlots(const OjSlots *slots);
bool ojIndy_CaptureRates(OjRates *out);
bool ojIndy_RestoreRates(const OjRates *rates);

/* Weapons emit sound on (frame + index) % 8. Rebuilding the free stack
 * in index order therefore changes the next AI decision. Keep the slots
 * of omitted short-lived effects at the bottom until they would be freed.
 * They remain available to the allocator if the world runs out of space. */
static inline bool ojSlots_Valid(const OjSlots *s)
{
    if (!s->worldSize || s->worldSize > OJ_SLOT_LIMIT || s->count > s->worldSize) return false;
    bool seen[OJ_SLOT_LIMIT] = {0};
    for (size_t i = 0; i < s->count; ++i) {
        const OjSlot a = s->stack[i];
        if (a.index >= s->worldSize || seen[a.index] || a.wait > OJ_MAX_WAIT ||
            (a.wait && (i >= OJ_EFFECT_LIMIT || (i && !s->stack[i - 1].wait)))) return false;
        seen[a.index] = true;
    }
    return true;
}

/* The base loader owns membership. Accept only an exact permutation of
 * the freshly reconstructed free slots, before changing any live entry. */
static inline bool ojSlots_Apply(const OjSlots *s, size_t worldSize,
                                 size_t *freeIDs, size_t count, OjSlotTimers *timers)
{
    if (s->worldSize != worldSize || s->count != count || !ojSlots_Valid(s)) return false;
    bool available[OJ_SLOT_LIMIT] = {0};
    for (size_t i = 0; i < count; ++i) {
        if (freeIDs[i] >= worldSize) return false;
        available[freeIDs[i]] = true;
    }
    for (size_t i = 0; i < count; ++i)
        if (!available[s->stack[i].index]) return false;

    memset(timers, 0, sizeof(*timers));
    for (size_t i = 0; i < count; ++i) {
        const OjSlot a = s->stack[i];
        freeIDs[i] = a.index;
        timers->wait[a.index] = a.wait;
        if (a.wait && a.index >= timers->end) timers->end = (size_t)a.index + 1;
    }
    return true;
}

static inline void ojSlots_Forget(OjSlotTimers *timers, size_t id)
{
    timers->wait[id] = 0;
    while (timers->end && !timers->wait[timers->end - 1]) --timers->end;
}

/* Run in thing-index order. Expiry marks a thing destroyed this tick.
 * The following tick makes its index the next one to allocate. */
static inline void ojSlots_Tick(OjSlotTimers *timers, size_t id, uint32_t ms,
                                size_t *freeIDs, size_t count)
{
    if (id >= timers->end || !timers->wait[id]) return;
    uint32_t wait = timers->wait[id];
    if (wait > 1) {
        timers->wait[id] = ms >= wait - 1 ? 1 : (uint16_t)(wait - ms);
        return;
    }
    ojSlots_Forget(timers, id);
    for (size_t i = 0; i < count; ++i) {
        if (freeIDs[i] != id) continue;
        memmove(freeIDs + i, freeIDs + i + 1, (count - i - 1) * sizeof(*freeIDs));
        freeIDs[count - 1] = id;
        break;
    }
}

#endif
