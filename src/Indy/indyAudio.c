/*
 * OpenJedaii. The sounds of an Infernal Machine level in the engine's own world.
 *
 * The game keeps them in the level's file and not as files of their own. So the engine gets its list of sounds from
 * here, and asks here for a sound's data when it is played for the first time.
 */
#include "Indy/indyAudio.h"
#include "Indy/indySounds.h"

#include "Devices/sithSound.h"
#include "General/stdHashtbl.h"
#include "General/stdString.h"
#include "World/sithWorld.h"
#include "stdPlatform.h"
#include "jk.h"

typedef struct ojIndyBank
{
    uint8_t* pBytes;
    ojIndySounds sounds;
} ojIndyBank;

static ojIndyBank ojIndyAudio_aBanks[2]; // of a level and of the shared world

const char* ojIndyAudio_Add(SithWorld* pWorld, const uint8_t* pData, size_t size)
{
    ojIndyBank* pBank = &ojIndyAudio_aBanks[pWorld->level_type_maybe & 1 ? 1 : 0];
    const size_t bytes = ojIndy_BankSize(pData, size);
    free(pBank->pBytes);
    _memset(pBank, 0, sizeof(*pBank));
    pBank->pBytes = (uint8_t*)malloc(bytes ? bytes : 1);
    if (!pBank->pBytes)
        return "out of memory for the sounds";
    memcpy(pBank->pBytes, pData, bytes);
    const char* pError = ojIndy_OpenSounds(pBank->pBytes, bytes, &pBank->sounds);
    if (pError || !pBank->sounds.count)
        return pError;
    if (pBank->sounds.count > SITHSOUND_MAX_RECORDS || !sithSound_New(pWorld, (int)pBank->sounds.count))
        return "more sounds than this engine can hold";

    for (uint32_t i = 0; i < pBank->sounds.count; i++)
    {
        ojIndySound source;
        ojIndy_GetSound(&pBank->sounds, i, &source);
        sithSound* pSound = &pWorld->sounds[i];
        stdString_SafeStrCopy(pSound->sound_fname, source.name, sizeof(pSound->sound_fname));
        stdString_CStrToLower(pSound->sound_fname);
        pSound->id = (int32_t)i | (pWorld->level_type_maybe & 1 ? 0x8000 : 0);
        pSound->bufferBytes = source.samples * sizeof(int16_t);
        pSound->sampleRate = source.rate;
        pSound->bitsPerSample = 16;
        pSound->bStereo = source.channels == 2;
        pSound->sound_len = (uint32_t)((uint64_t)source.samples * 1000 / source.channels / source.rate);
        pSound->infoLoaded = 1;
        stdHashtbl_Add(sithSound_hashtable, pSound->sound_fname, pSound); // not there if this computer has no sound
        pWorld->numSoundsLoaded = (int)i + 1;
    }
    return NULL;
}

void ojIndyAudio_Close(void)
{
    for (int i = 0; i < 2; i++)
    {
        free(ojIndyAudio_aBanks[i].pBytes);
        _memset(&ojIndyAudio_aBanks[i], 0, sizeof(ojIndyAudio_aBanks[i]));
    }
}

sithSound* ojIndyAudio_Find(const char* pName)
{
    SithWorld* const apWorlds[] = {sithWorld_g_pLastLoadedWorld, sithWorld_g_pStaticWorld};
    for (int i = 0; i < 2; i++)
    {
        for (int k = 0; apWorlds[i] && k < (int)apWorlds[i]->numSoundsLoaded; k++)
        {
            if (!__strcmpi(apWorlds[i]->sounds[k].sound_fname, pName))
                return &apWorlds[i]->sounds[k];
        }
    }
    return NULL;
}

uint8_t* ojIndyAudio_GetLoudness(const sithSound* pSound, int msec, int* pCount)
{
    static const float aWide[] = {0.08f, 0.3f, 0.6f}; // of its loudest part
    const uint32_t samples = pSound->bufferBytes / sizeof(int16_t);
    const uint32_t window = (uint32_t)((uint64_t)pSound->sampleRate * msec / 1000) * (pSound->bStereo ? 2 : 1);
    const uint32_t count = window ? samples / window : 0;
    int16_t* pSamples = count ? (int16_t*)malloc(pSound->bufferBytes) : NULL;
    float* pLoudness = count ? (float*)calloc(count, sizeof(float)) : NULL;
    uint8_t* pFaces = count ? (uint8_t*)calloc(count, 1) : NULL;
    float most = 0.0f;
    if (!pSamples || !pLoudness || !pFaces || !ojIndyAudio_Unpack(pSound, pSamples, (int32_t)pSound->bufferBytes))
    {
        free(pFaces);
        pFaces = NULL;
    }
    for (uint32_t i = 0; pFaces && i < count; i++)
    {
        float sum = 0.0f;
        for (uint32_t k = 0; k < window; k++)
            sum += (float)abs(pSamples[i * window + k]);
        pLoudness[i] = sum / (float)window;
        most = pLoudness[i] > most ? pLoudness[i] : most;
    }
    for (uint32_t i = 0; pFaces && i < count; i++)
    {
        for (int k = 0; k < 3; k++)
            pFaces[i] += pLoudness[i] > aWide[k] * most;
    }
    free(pSamples);
    free(pLoudness);
    *pCount = pFaces ? (int)count : 0;
    return pFaces;
}

int ojIndyAudio_Unpack(const sithSound* pSound, void* pOut, int32_t size)
{
    const ojIndyBank* pBank = &ojIndyAudio_aBanks[pSound->id & 0x8000 ? 1 : 0];
    const uint32_t index = pSound->id & 0x7fff;
    ojIndySound source;
    if (index >= pBank->sounds.count)
        return 0;
    ojIndy_GetSound(&pBank->sounds, index, &source);
    if (size < 0 || (size_t)size < source.samples * sizeof(int16_t))
        return 0;
    ojIndy_UnpackSound(&source, (int16_t*)pOut);
    return 1;
}
