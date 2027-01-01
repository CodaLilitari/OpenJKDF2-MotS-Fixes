/* SPDX-License-Identifier: AGPL-3.0-only
 * Optional J3EX records. All integers and binary32 values are little endian.
 * No engine pointers, enum widths, struct packing or local AI slot numbers.
 */
#ifndef OPENJEDAII_INDY_RESUME_H
#define OPENJEDAII_INDY_RESUME_H

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { OJ_CART_BYTES = 12, OJ_OWNER_BYTES = 16, OJ_FIRE_BYTES = 32, OJ_RECORD_HEADER = 8 };
enum { OJ_FIRE_DELAYED = 0x08, OJ_FIRE_MASK = 0x7ff };

typedef enum { OJ_ATTACK, OJ_CART, OJ_PROJECTILE } OjResumeKind;

typedef struct {
    int thing;
    uint32_t signature;
    OjResumeKind kind;
    int owner;
    uint32_t ownerSignature;
    float drag;
    uint32_t flags, weapon;
    float dot, minimum, maximum, error;
} OjResumeRecord;

static uint32_t ojResume_U32(const uint8_t *b)
{
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static float ojResume_Float(const uint8_t *b)
{
    uint32_t bits = ojResume_U32(b);
    float value;
    _Static_assert(sizeof(value) == sizeof(bits), "Jones saves require 32-bit floats");
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static void ojResume_Put(uint8_t *b, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) b[i] = (uint8_t)(value >> (8 * i));
}

static void ojResume_PutFloat(uint8_t *b, float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    ojResume_Put(b, bits);
}

static bool ojResume_Valid(const OjResumeRecord *r)
{
    if (r->thing < 0) return false;
    if (r->kind == OJ_PROJECTILE) return r->owner >= 0 && r->owner != r->thing;
    if (r->kind == OJ_CART) return r->drag >= 0 && r->drag <= 1000;
    if (r->kind != OJ_ATTACK) return false;
    return (r->flags & OJ_FIRE_DELAYED) && !(r->flags & ~(uint32_t)OJ_FIRE_MASK) &&
           r->weapon < 4 && r->dot >= -1 && r->dot <= 1 &&
           r->minimum >= 0 && r->minimum <= r->maximum && r->maximum <= 1000000 &&
           r->error >= -360 && r->error <= 360;
}

/* The outer reader already consumes the tag and length before dispatch. */
static unsigned ojResume_Size(const uint8_t *tag)
{
    if (!memcmp(tag, "OJWP", 4)) return OJ_OWNER_BYTES;
    if (!memcmp(tag, "OJMC", 4)) return OJ_CART_BYTES;
    if (!memcmp(tag, "OJAF", 4)) return OJ_FIRE_BYTES;
    return 0;
}

static size_t ojResume_Encode(const OjResumeRecord *r, uint8_t *out, size_t capacity)
{
    const char *tag = r->kind == OJ_CART ? "OJMC" : r->kind == OJ_PROJECTILE ? "OJWP" : "OJAF";
    const unsigned n = ojResume_Size((const uint8_t *)tag);
    if (capacity < OJ_RECORD_HEADER + n || !ojResume_Valid(r)) return 0;
    memcpy(out, tag, 4);
    ojResume_Put(out + 4, n);
    uint8_t *b = out + OJ_RECORD_HEADER;
    ojResume_Put(b, (uint32_t)r->thing);
    ojResume_Put(b + 4, r->signature);
    if (r->kind == OJ_PROJECTILE) {
        ojResume_Put(b + 8, (uint32_t)r->owner);
        ojResume_Put(b + 12, r->ownerSignature);
    } else if (r->kind == OJ_CART) {
        ojResume_PutFloat(b + 8, r->drag);
    } else {
        ojResume_Put(b + 8, r->flags);
        ojResume_Put(b + 12, r->weapon);
        ojResume_PutFloat(b + 16, r->dot);
        ojResume_PutFloat(b + 20, r->minimum);
        ojResume_PutFloat(b + 24, r->maximum);
        ojResume_PutFloat(b + 28, r->error);
    }
    return OJ_RECORD_HEADER + n;
}

static bool ojResume_Decode(const uint8_t *tag, const uint8_t *b, size_t n, OjResumeRecord *out)
{
    if (!n || n != ojResume_Size(tag) || ojResume_U32(b) > INT_MAX) return false;
    OjResumeRecord r = {0};
    r.thing = (int)ojResume_U32(b);
    r.signature = ojResume_U32(b + 4);
    r.kind = n == OJ_CART_BYTES ? OJ_CART : n == OJ_OWNER_BYTES ? OJ_PROJECTILE : OJ_ATTACK;
    /* Reject non-finite floats by bits even in builds with fast math. */
    for (size_t i = r.kind == OJ_CART ? 8 : 16; i < n; i += 4)
        if ((ojResume_U32(b + i) & 0x7f800000u) == 0x7f800000u) return false;
    if (r.kind == OJ_PROJECTILE) {
        if (ojResume_U32(b + 8) > INT_MAX) return false;
        r.owner = (int)ojResume_U32(b + 8);
        r.ownerSignature = ojResume_U32(b + 12);
    } else if (r.kind == OJ_CART) {
        r.drag = ojResume_Float(b + 8);
    } else {
        r.flags = ojResume_U32(b + 8);
        r.weapon = ojResume_U32(b + 12);
        r.dot = ojResume_Float(b + 16);
        r.minimum = ojResume_Float(b + 20);
        r.maximum = ojResume_Float(b + 24);
        r.error = ojResume_Float(b + 28);
    }
    if (!ojResume_Valid(&r)) return false;
    *out = r;
    return true;
}

#endif
