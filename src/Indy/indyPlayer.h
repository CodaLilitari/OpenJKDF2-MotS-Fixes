/*
 * OpenJedaii. Indy himself in the engine's own Infernal Machine mode: he walks, runs, jumps and swims through a level,
 * with the camera behind him.
 */
#ifndef OPENJEDAII_INDY_PLAYER_H
#define OPENJEDAII_INDY_PLAYER_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

// What the player wants in this frame.
typedef struct ojIndyWish
{
    float way[2];       // to the right and forward. Only the direction counts
    float up;           // in the water, -1 to 1
    flex_t turn;        // degrees to the left, at once
    flex_t turnSpeed;   // degrees to the left in a second
    flex_t look;        // degrees up
    int bSlowly;
    int bJump;
    int bUse;           // picks something up, or pulls a lever
} ojIndyWish;

// Whether the level has a place where Indy starts. After sithWorld_LoadPostProcess.
int ojIndyPlayer_Open(void);
void ojIndyPlayer_Close(void);

// Puts him on the floor below this point and lets him look along yaw. 0 if there is no room for him.
int ojIndyPlayer_Place(const rdVector3* pPos, SithSector* pSector, flex_t yaw);

// A frame has three parts, so that the engine's own steps can go in between.
void ojIndyPlayer_Steer(const ojIndyWish* pWish, flex_t seconds); // before them
void ojIndyPlayer_Step(flex_t seconds);
void ojIndyPlayer_Finish(flex_t seconds);                         // his pose and the camera

SithThing* ojIndyPlayer_GetThing(void);
int ojIndyPlayer_IsStill(void);       // stands or floats
void ojIndyPlayer_Stop(void);
int ojIndyPlayer_GetMoveStatus(void); // what he does, as the scripts count it
int ojIndyPlayer_GetTreasure(void);   // what all that he has found is worth

// An animation of his has come to something that others need to know. Returns whether that was all about it.
int ojIndyPlayer_HandleMark(uint32_t mark);

// ---- the camera behind him ----

SithSector* ojIndyPlayer_GetCamera(rdVector3* pPos, rdVector3* pPYR);
void ojIndyPlayer_SetCamera(const rdVector3* pPos); // it comes back to him from there

// Where it belongs and where it looks: to the right, ahead and up from him. NULL is its own place.
void ojIndyPlayer_SetCameraOffset(const rdVector3* pOffset);
void ojIndyPlayer_SetCameraLook(const rdVector3* pOffset);
void ojIndyPlayer_ResetCameraOffset(void);
void ojIndyPlayer_GetOffsetOf(const rdVector3* pPos, rdVector3* pOffset); // of a place, as it is now

#ifdef __cplusplus
}
#endif
#endif
