/*
 * OpenJedaii. What somebody in an Infernal Machine level wears or holds: a mesh of another model in the place of one of
 * his own. Many objects share one model, so this is kept for every object by itself.
 */
#ifndef OPENJEDAII_INDY_MESHES_H
#define OPENJEDAII_INDY_MESHES_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OJ_INDY_ALL_MESHES (-99) // scripts say this too

void ojIndyMeshes_Close(void);

// The number of a mesh or of a joint, by its name. -1 if there is none.
int ojIndyMeshes_Find(const SithThing* pThing, const char* pName);
int ojIndyMeshes_FindJoint(const SithThing* pThing, const char* pName);

int ojIndyMeshes_GetJointOf(const SithThing* pThing, int mesh); // the joint that moves this mesh, or -1

// Where a joint is in the world and how it is turned, in the pose of this moment. 0 if there is none.
int ojIndyMeshes_GetJoint(SithThing* pThing, int joint, rdMatrix34* pOut);

// Puts mesh part of pModel in the place of pThing's own one. Whatever comes last is seen. Returns a number for taking it
// off again, or -1.
int ojIndyMeshes_Wear(SithThing* pThing, int mesh, rdModel3* pModel, int part);
void ojIndyMeshes_TakeOff(SithThing* pThing, int number);

// Things on somebody's belt or back, each in a place of its own.
typedef enum ojIndyHolster
{
    OJ_INDY_HOLSTER_WHIP = 1,
    OJ_INDY_HOLSTER_PISTOL = 2,
    OJ_INDY_HOLSTER_RIFLE = 3,
    OJ_INDY_HOLSTERS = 8
} ojIndyHolster;
void ojIndyMeshes_SetHolster(SithThing* pThing, int holster, int mesh, rdModel3* pModel); // no model: empty
void ojIndyMeshes_CopyHolsters(const SithThing* pFrom, SithThing* pTo);

// Somebody's faces while he talks: from a closed mouth to a wide one. NULL is his own face.
void ojIndyMeshes_SetFaces(SithThing* pThing, int mesh, rdModel3* const apFaces[4]);
void ojIndyMeshes_SetFace(SithThing* pThing, int face); // 0 to 3, or -1 if he doesn't talk

#ifdef __cplusplus
}
#endif
#endif
