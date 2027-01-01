/*
 * OpenJedaii. What the scripts of an Infernal Machine level can say on top of Jedi Knight's.
 */
#ifndef OPENJEDAII_INDY_VERBS_H
#define OPENJEDAII_INDY_VERBS_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

// Adds these commands to the engine's own ones, or puts them in their places. After sithCog_Startup, before any script
// is read.
void ojIndyVerbs_Register(void);

// What Indy can carry, from the game's list. After the scripts of the shared world are there.
void ojIndyVerbs_AddItems(void);

void ojIndyVerbs_Close(void);

#ifdef __cplusplus
}
#endif
#endif
