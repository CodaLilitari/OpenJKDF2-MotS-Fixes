/*
 * OpenJedaii. Puts what stands in an Infernal Machine level into the engine's own world.
 */
#ifndef OPENJEDAII_INDY_THINGS_H
#define OPENJEDAII_INDY_THINGS_H

#include "types.h"
#include "Indy/indyObjects.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Models, sprites, animations, templates and the placed objects. pWorld has its rooms and pictures already. It
 * becomes the world that the engine's loaders fill, and the current one if there are objects to place. Models and
 * the like come from the game's archives, see ojIndyGame_Startup. NULL on success, otherwise the reason. */
const char* ojIndyThings_Add(SithWorld* pWorld, const ojIndyObjects* pObjects);

/* Puts the only mesh of another model in the place of this mesh, as the game's scripts hang things on Indy's belt. */
void ojIndyThings_Wear(SithThing* pThing, const char* pMesh, const char* pModel);

/* People and animals of the current world breathe and look about, all but pBut. */
void ojIndyThings_Advance(flex_t seconds, const SithThing* pBut);

#ifdef __cplusplus
}
#endif
#endif
