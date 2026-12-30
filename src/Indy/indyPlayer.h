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
    float way[2];       // to the right and forward, -1 to 1
    float up;           // the same in the water
    flex_t turn;        // degrees to the left, at once
    flex_t turnSpeed;   // degrees to the left in a second
    flex_t look;        // degrees up
    int bSlowly;
    int bJump;
} ojIndyWish;

// Whether the level has a place where Indy starts. After sithWorld_LoadPostProcess.
int ojIndyPlayer_Open(void);
void ojIndyPlayer_Close(void);

// Puts him on the floor below this point and lets him look along yaw. 0 if there is no room for him.
int ojIndyPlayer_Place(const rdVector3* pPos, SithSector* pSector, flex_t yaw);

void ojIndyPlayer_Advance(const ojIndyWish* pWish, flex_t seconds);

// Where the camera is after that.
SithSector* ojIndyPlayer_GetCamera(rdVector3* pPos, rdVector3* pPYR);

SithThing* ojIndyPlayer_GetThing(void);

#ifdef __cplusplus
}
#endif
#endif
