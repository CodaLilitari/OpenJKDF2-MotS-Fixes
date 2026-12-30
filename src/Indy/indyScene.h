/*
 * OpenJedaii. The scenes of an Infernal Machine level: when the player can't move Indy, what the camera shows then, and
 * what a script waits for.
 */
#ifndef OPENJEDAII_INDY_SCENE_H
#define OPENJEDAII_INDY_SCENE_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

void ojIndyScene_Open(void);  // once the level's objects stand
void ojIndyScene_Close(void);

// One step of the engine, before its scripts go on.
void ojIndyScene_Advance(flex_t seconds);

// ---- the scene itself ----

void ojIndyScene_Start(int kind); // 0 if he only picks something up
void ojIndyScene_End(void);
int ojIndyScene_GetKind(void);    // -1 if there is none
int ojIndyScene_IsLocked(void);   // whether the player's keys do nothing

// A scene that nobody wants to see runs through without pictures or sounds. Then sounds aren't played at all.
void ojIndyScene_SetSilent(int bSilent);
int ojIndyScene_IsSilent(void);

// ---- the camera ----

// Their numbers are those of the scripts.
typedef enum ojIndyCameraKind
{
    OJ_INDY_CAMERA_EYES = 0,   // looks along with an object, from its place
    OJ_INDY_CAMERA_BEHIND = 1, // behind Indy, see indyPlayer.h
    OJ_INDY_CAMERA_SCENE = 2,  // from one object to another one
    OJ_INDY_CAMERAS
} ojIndyCameraKind;

int ojIndyScene_GetCurrentCamera(void);
void ojIndyScene_SetCurrentCamera(int camera);
void ojIndyScene_SetFocus(int camera, SithThing* pThing);
void ojIndyScene_SetSecondaryFocus(int camera, SithThing* pThing);
// Whether a new focus takes the camera there at an even speed or at once. For its place, and for what it looks at.
void ojIndyScene_SetPosInterp(int camera, int bOn);
void ojIndyScene_SetLookInterp(int camera, int bOn);
void ojIndyScene_SetInterpSpeed(int camera, flex_t seconds);

// How far the current camera sees to both sides, as the scripts count it. 90 is what the player sees otherwise. Every
// camera keeps its own.
void ojIndyScene_SetFov(flex_t fov, flex_t seconds);
flex_t ojIndyScene_GetFov(void);

// Where the camera is, and the room around it or near it. NULL if it is the one behind Indy.
SithSector* ojIndyScene_GetCamera(rdVector3* pPos, rdVector3* pPYR);

// ---- waiting ----

// The script goes on after so many milliseconds, once somebody has arrived, or once Indy stands still.
void ojIndyScene_WaitFor(sithCog* pCog, uint32_t msec);
void ojIndyScene_WaitForStop(sithCog* pCog, const SithThing* pThing);
void ojIndyScene_WaitForPlayer(sithCog* pCog);

// ---- sounds ----

// Notes a sound that a script has started, so that others can wait for its end, with or without a loudspeaker.
// Returns the number that the script gets.
int ojIndyScene_NoteSound(const sithSound* pSound, const sithPlayingSound* pPlaying);
uint32_t ojIndyScene_GetSoundRest(int number); // milliseconds up to its end

// Somebody says something, and his mouth moves to it if he has faces for that.
int ojIndyScene_Say(SithThing* pThing, sithSound* pSound, flex_t volume);

#ifdef __cplusplus
}
#endif
#endif
