/*
 * OpenJedaii. The sounds of an Infernal Machine level in the engine's own world.
 */
#ifndef OPENJEDAII_INDY_AUDIO_H
#define OPENJEDAII_INDY_AUDIO_H

#include "types.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Gives pWorld the sounds of this level file. What is needed of the bytes is copied, and unpacked once a sound is
 * played. They stay until ojIndyAudio_Close, which comes after the worlds are gone. NULL on success. */
const char* ojIndyAudio_Add(SithWorld* pWorld, const uint8_t* pData, size_t size);
void ojIndyAudio_Close(void);

/* By its file name: the level that is loaded comes before the shared world. NULL if there is none. */
sithSound* ojIndyAudio_Find(const char* pName);

/* How wide somebody opens his mouth for it, from 0 to 3, for every msec of it. free() the result. NULL if there is
 * nothing to hear. */
uint8_t* ojIndyAudio_GetLoudness(const sithSound* pSound, int msec, int* pCount);

/* The sound itself, for sithSound_LoadFileData. */
int ojIndyAudio_Unpack(const sithSound* pSound, void* pOut, int32_t size);

#ifdef __cplusplus
}
#endif
#endif
