/* SPDX-License-Identifier: AGPL-3.0-only
 * OJAI stores the simulation frame, a gameplay random stream, a 500 ms sound poll's phase,
 * sight states, idle animation clocks and queued stimuli. No native structures on disk.
 */
#ifndef OPENJEDAII_INDY_AWARENESS_H
#define OPENJEDAII_INDY_AWARENESS_H

#include "ojIndyResume.h"

enum {
    OJ_MAX_ACTORS = 257, /* AI control blocks and the player */
    OJ_MAX_SOUNDS = 32, OJ_SOUND_INTERVAL = 500,
    OJ_AWARE_BASE = 20, OJ_ACTOR_BYTES = 20, OJ_SOUND_BYTES = 32,
    OJ_AWARE_BYTES = OJ_AWARE_BASE + OJ_ACTOR_BYTES * OJ_MAX_ACTORS + OJ_SOUND_BYTES * OJ_MAX_SOUNDS
};

typedef struct {
    uint32_t thing, signature, time, sight, goalSight;
} OjActorState;

typedef struct {
    uint32_t sector, source, signature, type;
    float pos[3], level;
} OjNoise;

typedef struct {
    uint32_t random, elapsed, actors, sounds, frame;
    OjActorState actor[OJ_MAX_ACTORS];
    OjNoise sound[OJ_MAX_SOUNDS];
} OjAwareness;

static inline size_t ojAware_Length(const OjAwareness *a)
{
    if (a->actors > OJ_MAX_ACTORS || a->sounds > OJ_MAX_SOUNDS || a->elapsed > OJ_SOUND_INTERVAL)
        return 0;
    return OJ_AWARE_BASE + a->actors * OJ_ACTOR_BYTES + a->sounds * OJ_SOUND_BYTES;
}

static inline bool ojAware_Finite(float f)
{
    uint32_t bits;
    memcpy(&bits, &f, sizeof(bits));
    return (bits & 0x7f800000u) != 0x7f800000u;
}

static inline bool ojAware_SoundValid(const OjNoise *e)
{
    if (e->sector > INT_MAX || e->type >= 4 ||
        (e->source > INT_MAX && (e->source != UINT32_MAX || e->signature))) return false;
    for (int k = 0; k < 3; ++k)
        if (!ojAware_Finite(e->pos[k]) || e->pos[k] < -1000000 || e->pos[k] > 1000000) return false;
    return ojAware_Finite(e->level) && e->level > 0 && e->level <= 64;
}

static inline bool ojAware_Valid(const OjAwareness *a)
{
    if (!ojAware_Length(a)) return false;
    /* Increasing world indices also exclude duplicate clocks. */
    for (uint32_t i = 0; i < a->actors; ++i) {
        const OjActorState *actor = &a->actor[i];
        if (actor->thing > INT_MAX || actor->sight > 3 || actor->goalSight > 3 ||
            (i && actor->thing <= a->actor[i-1].thing)) return false;
    }
    for (uint32_t i = 0; i < a->sounds; ++i)
        if (!ojAware_SoundValid(&a->sound[i])) return false;
    return true;
}

static inline size_t ojAware_Encode(const OjAwareness *a, uint8_t *out, size_t capacity)
{
    const size_t size = ojAware_Length(a);
    if (size + OJ_RECORD_HEADER > capacity || !ojAware_Valid(a)) return 0;
    memcpy(out, "OJAI", 4);
    ojResume_Put(out + 4, (uint32_t)size);
    uint8_t *b = out + OJ_RECORD_HEADER;
    ojResume_Put(b, a->random);
    ojResume_Put(b + 4, a->elapsed);
    ojResume_Put(b + 8, a->actors);
    ojResume_Put(b + 12, a->sounds);
    ojResume_Put(b + 16, a->frame);
    b += OJ_AWARE_BASE;
    for (uint32_t i = 0; i < a->actors; ++i, b += OJ_ACTOR_BYTES) {
        const OjActorState *t = &a->actor[i];
        ojResume_Put(b, t->thing);
        ojResume_Put(b + 4, t->signature);
        ojResume_Put(b + 8, t->time);
        ojResume_Put(b + 12, t->sight);
        ojResume_Put(b + 16, t->goalSight);
    }
    for (uint32_t i = 0; i < a->sounds; ++i, b += OJ_SOUND_BYTES) {
        const OjNoise *e = &a->sound[i];
        ojResume_Put(b, e->sector);
        ojResume_Put(b + 4, e->source);
        ojResume_Put(b + 8, e->signature);
        ojResume_Put(b + 12, e->type);
        for (int k = 0; k < 3; ++k) ojResume_PutFloat(b + 16 + 4*k, e->pos[k]);
        ojResume_PutFloat(b + 28, e->level);
    }
    return size + OJ_RECORD_HEADER;
}

static inline bool ojAware_Decode(const uint8_t *b, size_t size, OjAwareness *out)
{
    if (size < OJ_AWARE_BASE || size > OJ_AWARE_BYTES) return false;
    OjAwareness a = {
        .random = ojResume_U32(b), .elapsed = ojResume_U32(b + 4),
        .actors = ojResume_U32(b + 8), .sounds = ojResume_U32(b + 12), .frame = ojResume_U32(b + 16)
    };
    if (ojAware_Length(&a) != size) return false;
    b += OJ_AWARE_BASE;
    for (uint32_t i = 0; i < a.actors; ++i, b += OJ_ACTOR_BYTES) {
        a.actor[i] = (OjActorState){
            ojResume_U32(b), ojResume_U32(b + 4), ojResume_U32(b + 8),
            ojResume_U32(b + 12), ojResume_U32(b + 16)
        };
    }
    for (uint32_t i = 0; i < a.sounds; ++i, b += OJ_SOUND_BYTES) {
        OjNoise *e = &a.sound[i];
        e->sector = ojResume_U32(b);
        e->source = ojResume_U32(b + 4);
        e->signature = ojResume_U32(b + 8);
        e->type = ojResume_U32(b + 12);
        for (int k = 0; k < 3; ++k) e->pos[k] = ojResume_Float(b + 16 + 4*k);
        e->level = ojResume_Float(b + 28);
    }
    if (!ojAware_Valid(&a)) return false;
    *out = a;
    return true;
}
#endif
