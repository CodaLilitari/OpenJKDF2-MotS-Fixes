/* SPDX-License-Identifier: AGPL-3.0-only
 * Included in sithPuppet.c. Record asset defaults when local and static
 * keys enter the cache, before a COG can call SetPuppetModeFPS. A playing
 * track has its own rate. It is never a substitute for the next track.
 */
#include "ojIndyDynamics.h"

_Static_assert(SITH_STATICRESOURCE_INDEXMASK == 0x8000, "Keyframe index encoding changed");
_Static_assert(sizeof(((rdKeyframe *)0)->aName) == sizeof(((OjRate *)0)->name), "Key name changed");
static float ojKeyDefaults[UINT16_MAX + 1u];

static void ojIndy_KeyLoaded(const rdKeyframe *key)
{
    if ((unsigned)key->idx <= UINT16_MAX) ojKeyDefaults[key->idx] = key->fps;
}

static bool ojRate_WorldValid(const SithWorld *w, unsigned base)
{
    if (!w) return true;
    if (w->numKeyframes > SITH_STATICRESOURCE_INDEXMASK || (w->numKeyframes && !w->aKeyframes))
        return false;
    for (size_t i = 0; i < w->numKeyframes; ++i)
        if ((size_t)w->aKeyframes[i].idx != base + i) return false;
    return true;
}

bool ojIndy_CaptureRates(OjRates *out)
{
    const SithWorld *worlds[] = {sithWorld_g_pCurrentWorld, sithWorld_g_pStaticWorld};
    out->count = 0;
    for (unsigned j = 0; j < 2; ++j) {
        const SithWorld *w = worlds[j];
        if (!ojRate_WorldValid(w, j * SITH_STATICRESOURCE_INDEXMASK)) return false;
        if (!w) continue;
        for (size_t i = 0; i < w->numKeyframes; ++i) {
            const rdKeyframe *key = &w->aKeyframes[i];
            const float original = ojKeyDefaults[key->idx];
            if (original == key->fps) continue;
            if (out->count >= OJ_RATE_LIMIT || !(original >= 0 && original <= 1000 &&
                key->fps > 0 && key->fps <= 1000) || !key->aName[0] ||
                !memchr(key->aName, 0, sizeof(key->aName))) return false;
            OjRate *r = &out->keys[out->count++];
            r->index = (uint32_t)key->idx;
            r->initial = original;
            r->fps = key->fps;
            memcpy(r->name, key->aName, sizeof(r->name));
        }
    }
    return true;
}

bool ojIndy_RestoreRates(const OjRates *rates)
{
    SithWorld *worlds[] = {sithWorld_g_pCurrentWorld, sithWorld_g_pStaticWorld};
    if (!ojRate_WorldValid(worlds[0], 0) ||
        !ojRate_WorldValid(worlds[1], SITH_STATICRESOURCE_INDEXMASK)) return false;

    /* Reject the whole set on resource drift. For a same-world load also
     * undo any rate changes made after the save, including an empty set. */
    for (size_t i = 0; i < rates->count; ++i) {
        const OjRate *r = &rates->keys[i];
        const SithWorld *w = worlds[SITHWORLD_IS_STATICINDEX(r->index)];
        const size_t id = SITHWORLD_FROM_STATICINDEX(r->index);
        if (!w || id >= w->numKeyframes || ojKeyDefaults[r->index] != r->initial ||
            strncmp(w->aKeyframes[id].aName, r->name, sizeof(r->name))) return false;
    }
    for (unsigned j = 0; j < 2; ++j) {
        SithWorld *w = worlds[j];
        if (!w) continue;
        for (size_t i = 0; i < w->numKeyframes; ++i) {
            rdKeyframe *key = &w->aKeyframes[i];
            key->fps = ojKeyDefaults[key->idx];
        }
    }
    for (size_t i = 0; i < rates->count; ++i) {
        const OjRate *r = &rates->keys[i];
        sithPuppet_GetKeyframeByIndex((int)r->index)->fps = r->fps;
    }
    return true;
}
