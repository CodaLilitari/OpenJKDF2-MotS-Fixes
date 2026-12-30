/*
 * OpenJedaii. Little-endian numbers and counted tables in a file that nobody
 * vouches for. Only for the readers in this folder.
 */
#ifndef OPENJEDAII_INDY_BYTES_H
#define OPENJEDAII_INDY_BYTES_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static inline uint32_t u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline float f32(const uint8_t *p)
{
    uint32_t n = u32(p);
    float v;
    memcpy(&v, &n, sizeof(v));
    return v;
}

static inline void floats(const uint8_t *p, float *out, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) out[i] = f32(p + 4*i);
}

/* Check IEEE exponent bits even in engine builds with fast math enabled. */
static inline int finiteFloats(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; ++i)
        if ((u32(p + i*4) & 0x7f800000u) == 0x7f800000u) return 0;
    return 1;
}

typedef struct {
    const uint8_t *p;
    size_t left;
} Cursor;

/* The next count rows of unit bytes, or NULL if the file ends before. */
static inline const uint8_t *take(Cursor *c, uint32_t count, size_t unit)
{
    if (count > c->left / unit) return NULL;
    const uint8_t *result = c->p;
    c->p += count * unit;
    c->left -= count * unit;
    return result;
}

#endif
