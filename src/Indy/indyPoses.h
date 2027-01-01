/*
 * OpenJedaii. What somebody in an Infernal Machine level can do, by the numbers that its scripts use. The engine moves
 * people by itself from a list with Jedi Knight's names. This one is whole.
 */
#ifndef OPENJEDAII_INDY_POSES_H
#define OPENJEDAII_INDY_POSES_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

enum
{
    OJ_INDY_POSE_WALK = 2,
    OJ_INDY_POSE_SLIDE_AHEAD = 12,
    OJ_INDY_POSE_SLIDE_BACK = 13,
    OJ_INDY_POSE_PICKUP = 24,
    OJ_INDY_POSES = 84,
};

// Reads the list of an animation class, whose animations are there already. pClass is the engine's own one.
void ojIndyPoses_Add(const SithPuppetClass* pClass, const char* pName);
void ojIndyPoses_Close(void);

// What somebody holds: 0 is nothing, up to 7. His poses go with it.
void ojIndyPoses_SetHands(const SithThing* pThing, int hands);

// Returns its track, or -1 if he has no such pose.
int ojIndyPoses_Play(SithThing* pThing, int pose);
void ojIndyPoses_Stop(SithThing* pThing, int pose, flex_t fade);
int ojIndyPoses_IsPlaying(const SithThing* pThing, int pose);
uint32_t ojIndyPoses_GetLength(const SithThing* pThing, int pose); // milliseconds
void ojIndyPoses_SetSpeed(const SithThing* pThing, int hands, int pose, flex_t fps);

#ifdef __cplusplus
}
#endif
#endif
