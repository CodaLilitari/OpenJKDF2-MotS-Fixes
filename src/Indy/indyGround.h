/*
 * OpenJedaii. The ground of an Infernal Machine level. Nobody can stand on a floor that is too steep: people slide down
 * there, and walk up to its foot at most.
 */
#ifndef OPENJEDAII_INDY_GROUND_H
#define OPENJEDAII_INDY_GROUND_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

// Goes straight on through the rooms, until something solid. Returns how far that is, where it ends and what is there.
flex_t ojIndyGround_Reach(SithThing* pThing, SithSector** ppSector, rdVector3* pPos, const rdVector3* pDir, flex_t distance,
                          flex_t radius, const SithSurface** ppHit);

// Whether somebody stands on a steep floor, and which way it goes down.
int ojIndyGround_IsSteep(const SithThing* pThing, rdVector3* pDown);

// Whether his next step into this direction would take him up on one.
int ojIndyGround_IsSteepAhead(SithThing* pThing, const rdVector3* pWay);

// Takes him down, wherever he wants to go. Between sithPhysics_UpdateThing and sithThing_UpdateMove. Only people have a
// pose for that. Animals go on.
void ojIndyGround_Slide(SithThing* pThing, flex_t seconds);

#ifdef __cplusplus
}
#endif
#endif
