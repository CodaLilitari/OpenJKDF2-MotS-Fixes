/*
 * OpenJedaii. The scenes of an Infernal Machine level.
 */
#include "Indy/indyScene.h"
#include "Indy/indyAudio.h"
#include "Indy/indyMeshes.h"
#include "Indy/indyMotion.h"
#include "Indy/indyPlayer.h"
#include "Indy/indyThings.h"
#include "Indy/indyWalk.h"

#include "Devices/sithSoundMixer.h"
#include "Gameplay/sithTime.h"
#include "General/stdMath.h"
#include "Primitives/rdMatrix.h"
#include "Primitives/rdVector.h"
#include "World/sithWorld.h"
#include "jk.h"

// ---- the scene itself ----

static int ojIndyScene_kind = -1;
static int ojIndyScene_bSilent;

void ojIndyScene_Start(int kind)
{
    ojIndyScene_kind = kind;
}

void ojIndyScene_End(void)
{
    ojIndyScene_kind = -1;
    ojIndyPlayer_ResetCameraOffset();
}

int ojIndyScene_GetKind(void)
{
    return ojIndyScene_kind;
}

int ojIndyScene_IsLocked(void)
{
    const SithThing* pIndy = ojIndyPlayer_GetThing();
    return ojIndyScene_kind >= 0 || (pIndy && (pIndy->actorParams.flags & SITH_AF_CONTROLSDISABLED));
}

// Everything that isn't meant to go on for ever ends now.
static void ojIndyScene_Hush(void)
{
    for (int i = 0; i < SITH_MIXER_NUMPLAYINGSOUNDS; i++)
    {
        sithPlayingSound* pPlaying = sithSoundMixer_GetSoundFromIdx(i);
        if (pPlaying && pPlaying->sound && !(pPlaying->flags & SITHSOUNDFLAG_LOOP))
            sithSoundMixer_StopSound(pPlaying);
    }
}

void ojIndyScene_SetSilent(int bSilent)
{
    ojIndyScene_Hush(); // what was heard before it, and what somebody's steps have left in it
    ojIndyScene_bSilent = bSilent;
}

int ojIndyScene_IsSilent(void)
{
    return ojIndyScene_bSilent;
}

// ---- the camera ----

// One end of a camera's line of sight. It is where an object is, or on its way there.
typedef struct ojIndyFocus
{
    ojIndyRef thing;
    SithSector* pSector; // where that is
    int bGlides;
    rdVector3 place;
    rdVector3 from;
    flex_t passed;
} ojIndyFocus;

typedef struct ojIndyZoom
{
    flex_t fov, from, to;
    flex_t passed, seconds;
} ojIndyZoom;

typedef struct ojIndySceneCamera
{
    ojIndyFocus eye, target;
    flex_t seconds; // for a glide
    ojIndyZoom zoom;
} ojIndySceneCamera;

static ojIndySceneCamera ojIndyScene_aCameras[OJ_INDY_CAMERAS];
static int ojIndyScene_camera = OJ_INDY_CAMERA_BEHIND;

static ojIndySceneCamera* ojIndyScene_FindCamera(int camera)
{
    return camera >= 0 && camera < OJ_INDY_CAMERAS ? &ojIndyScene_aCameras[camera] : NULL;
}

int ojIndyScene_GetCurrentCamera(void)
{
    return ojIndyScene_camera;
}

void ojIndyScene_SetCurrentCamera(int camera)
{
    if (ojIndyScene_FindCamera(camera))
        ojIndyScene_camera = camera;
}

static void ojIndyScene_Aim(ojIndyFocus* pFocus, const SithThing* pThing, flex_t seconds)
{
    if (!pThing)
        return;
    const int bFirst = !pFocus->thing.place;
    pFocus->from = pFocus->place;
    pFocus->thing = ojIndyThings_Remember(pThing);
    pFocus->pSector = pThing->sector;
    pFocus->passed = 0.0;
    if (bFirst || !pFocus->bGlides || seconds <= 0.0)
    {
        pFocus->place = pThing->position;
        pFocus->passed = seconds;
    }
}

void ojIndyScene_SetFocus(int camera, SithThing* pThing)
{
    ojIndySceneCamera* pCamera = ojIndyScene_FindCamera(camera);
    if (pCamera)
        ojIndyScene_Aim(&pCamera->eye, pThing, pCamera->seconds);
}

void ojIndyScene_SetSecondaryFocus(int camera, SithThing* pThing)
{
    ojIndySceneCamera* pCamera = ojIndyScene_FindCamera(camera);
    if (pCamera)
        ojIndyScene_Aim(&pCamera->target, pThing, pCamera->seconds);
}

void ojIndyScene_SetPosInterp(int camera, int bOn)
{
    ojIndySceneCamera* pCamera = ojIndyScene_FindCamera(camera);
    if (pCamera)
        pCamera->eye.bGlides = bOn;
}

void ojIndyScene_SetLookInterp(int camera, int bOn)
{
    ojIndySceneCamera* pCamera = ojIndyScene_FindCamera(camera);
    if (pCamera)
        pCamera->target.bGlides = bOn;
}

void ojIndyScene_SetInterpSpeed(int camera, flex_t seconds)
{
    ojIndySceneCamera* pCamera = ojIndyScene_FindCamera(camera);
    if (!pCamera)
        return;
    // What has arrived stays there.
    if (pCamera->eye.passed >= pCamera->seconds)
        pCamera->eye.passed = seconds;
    if (pCamera->target.passed >= pCamera->seconds)
        pCamera->target.passed = seconds;
    pCamera->seconds = seconds;
}

static void ojIndyScene_AdvanceFocus(ojIndyFocus* pFocus, flex_t whole, flex_t seconds)
{
    const SithThing* pThing = ojIndyThings_Recall(pFocus->thing);
    if (!pThing)
        return; // it stays where that was
    pFocus->pSector = pThing->sector;
    pFocus->passed = stdMath_Min(pFocus->passed + seconds, whole);
    if (!pFocus->bGlides || pFocus->passed >= whole)
    {
        pFocus->passed = whole;
        pFocus->place = pThing->position;
        return;
    }
    rdVector3 way;
    rdVector_Sub3(&way, &pThing->position, &pFocus->from);
    pFocus->place = pFocus->from;
    rdVector_ScaleAdd3Acc(&pFocus->place, &way, pFocus->passed / whole);
}

void ojIndyScene_SetFov(flex_t fov, flex_t seconds)
{
    ojIndyZoom* pZoom = &ojIndyScene_aCameras[ojIndyScene_camera].zoom;
    pZoom->from = seconds > 0.0 ? pZoom->fov : fov;
    pZoom->to = fov;
    pZoom->passed = 0.0;
    pZoom->seconds = seconds;
    if (seconds <= 0.0)
        pZoom->fov = fov;
}

flex_t ojIndyScene_GetFov(void)
{
    return ojIndyScene_aCameras[ojIndyScene_camera].zoom.fov;
}

SithSector* ojIndyScene_GetCamera(rdVector3* pPos, rdVector3* pPYR)
{
    const ojIndySceneCamera* pCamera = &ojIndyScene_aCameras[ojIndyScene_camera];
    const SithThing* pEyes = ojIndyThings_Recall(pCamera->eye.thing);
    if (ojIndyScene_camera == OJ_INDY_CAMERA_BEHIND || !pCamera->eye.pSector)
        return NULL;
    *pPos = pCamera->eye.place;
    if (ojIndyScene_camera == OJ_INDY_CAMERA_EYES)
    {
        if (pEyes)
            rdMatrix_ExtractAngles34(&pEyes->orient, pPYR);
        return pCamera->eye.pSector;
    }
    rdVector3 way;
    rdVector_Sub3(&way, &pCamera->target.place, pPos);
    const float direction[3] = {(float)way.x, (float)way.y, (float)way.z};
    float pitch, yaw;
    ojIndy_Look(direction, &pitch, &yaw);
    rdVector_Set3(pPYR, pitch, yaw, 0.0);
    return pCamera->eye.pSector;
}

static void ojIndyScene_AdvanceCameras(flex_t seconds)
{
    for (int i = 0; i < OJ_INDY_CAMERAS; i++)
    {
        ojIndySceneCamera* pCamera = &ojIndyScene_aCameras[i];
        ojIndyZoom* pZoom = &pCamera->zoom;
        ojIndyScene_AdvanceFocus(&pCamera->eye, pCamera->seconds, seconds);
        ojIndyScene_AdvanceFocus(&pCamera->target, pCamera->seconds, seconds);
        if (pZoom->passed >= pZoom->seconds)
            continue;
        pZoom->passed = stdMath_Min(pZoom->passed + seconds, pZoom->seconds);
        pZoom->fov = pZoom->from + (pZoom->to - pZoom->from) * pZoom->passed / pZoom->seconds;
    }
}

// ---- waiting ----

// The engine lets a script sleep up to a time. Times that never come stand for something else that it waits for. It keeps
// them if a message comes in between, so they can't be mixed up.
#define OJ_INDY_NEVER (0xf0000000u)
#define OJ_INDY_MAX_WAITS (1024)

typedef struct ojIndyWait
{
    ojIndyRef thing;
    int bForPlayer;
} ojIndyWait;

static ojIndyWait ojIndyScene_aWaits[OJ_INDY_MAX_WAITS];
static uint32_t ojIndyScene_nextWait;

static void ojIndyScene_SleepUntil(sithCog* pCog, uint32_t msec)
{
    pCog->script_running = 2;
    pCog->msecTimerTimeout = msec;
}

void ojIndyScene_WaitFor(sithCog* pCog, uint32_t msec)
{
    if (msec)
        ojIndyScene_SleepUntil(pCog, sithTime_g_msecGameTime + msec);
}

static void ojIndyScene_Wait(sithCog* pCog, const SithThing* pThing, int bForPlayer)
{
    const uint32_t number = ojIndyScene_nextWait++ % OJ_INDY_MAX_WAITS;
    ojIndyScene_aWaits[number].thing = ojIndyThings_Remember(pThing);
    ojIndyScene_aWaits[number].bForPlayer = bForPlayer;
    ojIndyScene_SleepUntil(pCog, OJ_INDY_NEVER | number);
}

void ojIndyScene_WaitForStop(sithCog* pCog, const SithThing* pThing)
{
    ojIndyScene_Wait(pCog, pThing, 0);
}

void ojIndyScene_WaitForPlayer(sithCog* pCog)
{
    ojIndyScene_Wait(pCog, NULL, 1);
}

static int ojIndyScene_IsOver(const ojIndyWait* pWait)
{
    if (pWait->bForPlayer)
        return ojIndyPlayer_IsStill();
    const SithThing* pThing = ojIndyThings_Recall(pWait->thing);
    if (!pThing || pThing->controlType != SITH_CT_AI || !pThing->actor || (pThing->flags & SITH_TF_DISABLED))
        return 1;
    return !(pThing->actor->flags & SITHAI_MODE_MOVING);
}

static void ojIndyScene_CheckWaits(SithWorld* pWorld)
{
    for (int i = 0; pWorld && i < (int)pWorld->numCogs; i++)
    {
        sithCog* pCog = &pWorld->aCogs[i];
        if (pCog->script_running == 2 && pCog->msecTimerTimeout >= OJ_INDY_NEVER
            && ojIndyScene_IsOver(&ojIndyScene_aWaits[(pCog->msecTimerTimeout & ~OJ_INDY_NEVER) % OJ_INDY_MAX_WAITS]))
            pCog->msecTimerTimeout = 0;
    }
}

// ---- sounds ----

#define OJ_INDY_NOTED_SOUNDS (128)
#define OJ_INDY_UNHEARD (0x40000000) // numbers of sounds that there is no loudspeaker for

typedef struct ojIndyNotedSound
{
    int number;
    uint32_t end;
} ojIndyNotedSound;

static ojIndyNotedSound ojIndyScene_aSounds[OJ_INDY_NOTED_SOUNDS];
static int ojIndyScene_nextSound;

int ojIndyScene_NoteSound(const sithSound* pSound, const sithPlayingSound* pPlaying)
{
    ojIndyNotedSound* pNoted = &ojIndyScene_aSounds[ojIndyScene_nextSound % OJ_INDY_NOTED_SOUNDS];
    pNoted->number = pPlaying ? pPlaying->refid : OJ_INDY_UNHEARD + ojIndyScene_nextSound;
    pNoted->end = sithTime_g_msecGameTime + pSound->sound_len;
    ojIndyScene_nextSound++;
    return pNoted->number;
}

uint32_t ojIndyScene_GetSoundRest(int number)
{
    for (int i = 0; i < OJ_INDY_NOTED_SOUNDS; i++)
    {
        const ojIndyNotedSound* pNoted = &ojIndyScene_aSounds[i];
        if (pNoted->end > sithTime_g_msecGameTime && pNoted->number == number)
            return pNoted->end - sithTime_g_msecGameTime;
    }
    return 0;
}

// ---- voices ----

#define OJ_INDY_SPEAKERS (4)
#define OJ_INDY_SYLLABLE (80) // milliseconds. The mouth doesn't move faster than that

typedef struct ojIndySpeaker
{
    ojIndyRef thing;
    uint32_t begin;
    int count;
    uint8_t* pFaces; // one for every OJ_INDY_SYLLABLE
} ojIndySpeaker;

static ojIndySpeaker ojIndyScene_aSpeakers[OJ_INDY_SPEAKERS];

static void ojIndyScene_Silence(ojIndySpeaker* pSpeaker)
{
    SithThing* pThing = ojIndyThings_Recall(pSpeaker->thing);
    if (pSpeaker->pFaces && pThing)
        ojIndyMeshes_SetFace(pThing, -1);
    free(pSpeaker->pFaces);
    _memset(pSpeaker, 0, sizeof(*pSpeaker));
}

int ojIndyScene_Say(SithThing* pThing, sithSound* pSound, flex_t volume)
{
    sithPlayingSound* pPlaying = NULL;
    if (!ojIndyScene_bSilent)
        pPlaying = sithSoundMixer_PlaySound(pSound, stdMath_Clamp(volume, 0.0, 1.5), 0.0, 0);

    // Whoever talked is quiet now. Otherwise the one who began first is.
    ojIndySpeaker* pSpeaker = NULL;
    for (int i = 0; i < OJ_INDY_SPEAKERS; i++)
    {
        ojIndySpeaker* pOther = &ojIndyScene_aSpeakers[i];
        if (ojIndyThings_Recall(pOther->thing) == pThing)
        {
            pSpeaker = pOther;
            break;
        }
        if (!pSpeaker || pOther->begin < pSpeaker->begin)
            pSpeaker = pOther;
    }
    ojIndyScene_Silence(pSpeaker);
    pSpeaker->thing = ojIndyThings_Remember(pThing);
    pSpeaker->begin = sithTime_g_msecGameTime;
    pSpeaker->pFaces = ojIndyAudio_GetLoudness(pSound, OJ_INDY_SYLLABLE, &pSpeaker->count);
    return ojIndyScene_NoteSound(pSound, pPlaying);
}

static void ojIndyScene_AdvanceVoices(void)
{
    for (int i = 0; i < OJ_INDY_SPEAKERS; i++)
    {
        ojIndySpeaker* pSpeaker = &ojIndyScene_aSpeakers[i];
        SithThing* pThing = ojIndyThings_Recall(pSpeaker->thing);
        if (!pSpeaker->pFaces)
            continue;
        const int syllable = (int)((sithTime_g_msecGameTime - pSpeaker->begin) / OJ_INDY_SYLLABLE);
        if (!pThing || syllable >= pSpeaker->count)
            ojIndyScene_Silence(pSpeaker);
        else
            ojIndyMeshes_SetFace(pThing, pSpeaker->pFaces[syllable]);
    }
}

// ---- all of it ----

// Actors of a scene go where they are told, see OJ_INDY_ACTOR in indyVerbs.c. A mark can be higher or lower than they are.
static void ojIndyScene_LevelTheWay(SithWorld* pWorld)
{
    for (int i = 0; i <= pWorld->numThings; i++)
    {
        SithThing* pThing = &pWorld->aThings[i];
        if (pThing->type == SITH_THING_ACTOR && pThing->actor && (pThing->actor->flags & SITHAI_MODE_DISABLED)
            && !(pThing->physicsParams.flags & SITH_PF_FLY))
            pThing->actor->movePos.z = pThing->position.z;
    }
}

void ojIndyScene_Open(void)
{
    ojIndyScene_Close();
    for (int i = 0; i < OJ_INDY_CAMERAS; i++)
        ojIndyScene_aCameras[i].zoom.fov = 90.0;
}

void ojIndyScene_Close(void)
{
    for (int i = 0; i < OJ_INDY_SPEAKERS; i++)
        ojIndyScene_Silence(&ojIndyScene_aSpeakers[i]);
    ojIndyScene_kind = -1;
    ojIndyScene_bSilent = 0;
    _memset(ojIndyScene_aCameras, 0, sizeof(ojIndyScene_aCameras));
    ojIndyScene_camera = OJ_INDY_CAMERA_BEHIND;
    ojIndyScene_nextWait = 0;
    _memset(ojIndyScene_aSounds, 0, sizeof(ojIndyScene_aSounds));
    ojIndyScene_nextSound = 0;
    ojIndyMotion_Close();
    ojIndyMeshes_Close();
}

void ojIndyScene_Advance(flex_t seconds)
{
    ojIndyMotion_Advance(seconds);
    ojIndyScene_LevelTheWay(sithWorld_g_pCurrentWorld);
    ojIndyScene_AdvanceCameras(seconds);
    ojIndyScene_AdvanceVoices();
    ojIndyScene_CheckWaits(sithWorld_g_pCurrentWorld);
    ojIndyScene_CheckWaits(sithWorld_g_pStaticWorld);
}
