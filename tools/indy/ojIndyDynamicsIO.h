/* SPDX-License-Identifier: AGPL-3.0-only
 * Two optional, little-endian J3EX blocks. The outer reader validates
 * lengths and owns file traversal. These helpers decode into staging only.
 */
#ifndef OPENJEDAII_INDY_DYNAMICS_IO_H
#define OPENJEDAII_INDY_DYNAMICS_IO_H

#include "ojIndyDynamics.h"
#include "ojIndyResume.h"

enum {
    OJ_SLOTS_BYTES = 4 + OJ_SLOT_LIMIT * 4,
    OJ_RATE_BYTES = 12 + sizeof(((OjRate *)0)->name),
    OJ_RATES_BYTES = 4 + OJ_RATE_LIMIT * OJ_RATE_BYTES
};

static size_t ojSlots_Encode(const OjSlots *s, uint8_t *bytes, size_t capacity)
{
    if (!ojSlots_Valid(s)) return 0;
    const size_t n = 4 + 4 * s->count;
    if (capacity < OJ_RECORD_HEADER + n) return 0;
    memcpy(bytes, "OJSL", 4);
    ojResume_Put(bytes + 4, (uint32_t)n);
    ojResume_Put(bytes + 8, (uint32_t)s->worldSize);
    for (size_t i = 0; i < s->count; ++i) {
        const OjSlot a = s->stack[i];
        ojResume_Put(bytes + 12 + 4 * i, a.index | ((uint32_t)a.wait << 16));
    }
    return OJ_RECORD_HEADER + n;
}

static bool ojSlots_Decode(const uint8_t *body, size_t n, OjSlots *out)
{
    if (n < 4 || n > OJ_SLOTS_BYTES || n % 4) return false;
    out->worldSize = ojResume_U32(body);
    out->count = (n - 4) / 4;
    for (size_t i = 0; i < out->count; ++i) {
        uint32_t word = ojResume_U32(body + 4 + 4 * i);
        out->stack[i] = (OjSlot){(uint16_t)word, (uint16_t)(word >> 16)};
    }
    return ojSlots_Valid(out);
}

static bool ojRates_Valid(const OjRates *r)
{
    if (r->count > OJ_RATE_LIMIT) return false;
    for (size_t i = 0; i < r->count; ++i) {
        const OjRate *key = &r->keys[i];
        if (key->index > UINT16_MAX || (i && key->index <= r->keys[i - 1].index) ||
            !(key->initial >= 0 && key->initial <= 1000 && key->fps > 0 && key->fps <= 1000) ||
            !key->name[0] || !memchr(key->name, 0, sizeof(key->name))) return false;
    }
    return true;
}

/* An empty OJKF explicitly returns previously modified keys to their
 * original rates when loading another save in the same process. */
static size_t ojRates_Encode(const OjRates *r, uint8_t *bytes, size_t capacity)
{
    if (!ojRates_Valid(r)) return 0;
    const size_t n = 4 + OJ_RATE_BYTES * r->count;
    if (capacity < OJ_RECORD_HEADER + n) return 0;
    memcpy(bytes, "OJKF", 4);
    ojResume_Put(bytes + 4, (uint32_t)n);
    ojResume_Put(bytes + 8, (uint32_t)r->count);
    for (size_t i = 0; i < r->count; ++i) {
        const OjRate *key = &r->keys[i];
        uint8_t *p = bytes + 12 + OJ_RATE_BYTES * i;
        ojResume_Put(p, key->index);
        ojResume_PutFloat(p + 4, key->initial);
        ojResume_PutFloat(p + 8, key->fps);
        memset(p + 12, 0, sizeof(key->name));
        memcpy(p + 12, key->name, strlen(key->name));
    }
    return OJ_RECORD_HEADER + n;
}

static bool ojRates_Decode(const uint8_t *body, size_t n, OjRates *out)
{
    if (n < 4 || n > OJ_RATES_BYTES) return false;
    out->count = ojResume_U32(body);
    if (out->count > OJ_RATE_LIMIT || n != 4 + out->count * OJ_RATE_BYTES) return false;
    for (size_t i = 0; i < out->count; ++i) {
        const uint8_t *p = body + 4 + OJ_RATE_BYTES * i;
        OjRate *key = &out->keys[i];
        key->index = ojResume_U32(p);
        key->initial = ojResume_Float(p + 4);
        key->fps = ojResume_Float(p + 8);
        memcpy(key->name, p + 12, sizeof(key->name));
    }
    return ojRates_Valid(out);
}

#endif
