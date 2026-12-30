/*
 * OpenJedaii. The sounds in an Infernal Machine level, which come packed.
 * Portable C, reads only, no engine globals.
 */
#ifndef OPENJEDAII_INDY_SOUNDS_H
#define OPENJEDAII_INDY_SOUNDS_H

#include "indyLevel.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ojIndySounds {
    const uint8_t *rows, *data;
    uint32_t count, bytes;
} ojIndySounds;

typedef struct ojIndySound {
    const char *name; /* without a folder */
    uint32_t rate, channels;
    uint32_t samples; /* 16 bits each, of all channels together */
    const uint8_t *packed;
    uint32_t packedBytes;
} ojIndySound;

/* NULL on success. The bytes are those of a level, from its start, and need to
 * stay. ojIndy_BankSize says how many of them the sounds take, or 0. */
size_t ojIndy_BankSize(const uint8_t *data, size_t size);
const char *ojIndy_OpenSounds(const uint8_t *data, size_t size, ojIndySounds *out);
void ojIndy_GetSound(const ojIndySounds *sounds, uint32_t index, ojIndySound *out);

/* Fills out with sound->samples numbers, for two channels in turns. If the
 * packed bytes are damaged, the rest is silence and the result is 0. */
int ojIndy_UnpackSound(const ojIndySound *sound, int16_t *out);

#ifdef __cplusplus
}
#endif
#endif
