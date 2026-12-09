#ifndef _SITHKEYRETARGET_H
#define _SITHKEYRETARGET_H

#include "types.h"

// Added: keys a mod has swapped for others as they load, as JKWeb does.
//
// JKWeb (tristamus' browser build) reads misc\keyretarget.dat from a mod: a
// recipe that makes keys from another skeleton's animations at load, and an
// optional "own" section of keys made for the player's skeleton already,
// which JKWeb plays as they are:
//
//   section: own
//   keys 1
//   sbx_twin.key      sbx_twin0.key
//   end
//
// This fork makes no animation at load. It reads the recipe the way JKWeb
// does, so a file JKWeb would reject is rejected here too, and honours only
// the own section's plain entries (no speed, "upper" or "legs" options): the
// key named first is loaded from the file named second, and keeps its own
// name. Every other key loads from its own file, which is also what JKWeb
// does with a listed key it can't make.
//
// SBX Special Edition uses exactly this as a marker. Its scripts measure
// sbx_twin.key (0.01 s) and offer the twin-saber stances only where it comes
// out one second long, i.e. on an engine that also draws a second saber in
// the left hand (jkPlayer_HasSecondHilt).

typedef struct rdKeyframe rdKeyframe;

// Forgets the recipe read for the last world, so the next world reads the
// current mod's.
void sithKeyRetarget_Reset();

// Loads the key pName from pPath (3do\key\<pName>), or from the file the
// mod's own section swaps in for it. Returns 0 on failure.
int sithKeyRetarget_LoadEntry(const char* pName, char* pPath, rdKeyframe* pKeyframe);

// For tests: the file the current recipe swaps in for pName, or NULL.
const char* sithKeyRetarget_FindSwap(const char* pName);

#endif // _SITHKEYRETARGET_H
