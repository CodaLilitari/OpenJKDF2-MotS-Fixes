/*
 * OpenJedaii. What goes on in the heads of Infernal Machine's people and animals.
 */
#ifndef OPENJEDAII_INDY_MINDS_H
#define OPENJEDAII_INDY_MINDS_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The instincts that differ from Jedi Knight's. Before the engine's own, because the first of a name counts. */
void ojIndyMinds_Register(void);

/* Finer points of how somebody moves, which only his script sets. Switches the ones in bits on or off. */
void ojIndyMinds_SetSubmode(const SithThing* pThing, int bits, int bOn);

/* Some animals are never still. They go where they look, and turn while they go. pPush is what the engine would add to
 * their speed on the straight way to their goal. Returns whether this is one of them. */
int ojIndyMinds_Turn(SithAIControlBlock* pMind, rdVector3* pPush);

/* The same animals glide on through the air while they have nowhere to go. */
void ojIndyMinds_Glide(SithAIControlBlock* pMind, flex_t seconds);

/* Forgets about the level, before it goes. */
void ojIndyMinds_Close(void);

#ifdef __cplusplus
}
#endif
#endif
