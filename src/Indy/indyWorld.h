/*
 * OpenJedaii. Builds the engine's own world from an Infernal Machine level.
 */
#ifndef OPENJEDAII_INDY_WORLD_H
#define OPENJEDAII_INDY_WORLD_H

#include "types.h"
#include "Platform/std3D.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Rooms, faces, colored light, pictures, sky and fog. pShared is the world made
 * from jones3dstatic.cnd, whose pictures a level may use, or NULL. The bytes are
 * copied, so they can go afterwards. NULL on failure, with the reason in *ppError.
 * Free the result with sithWorld_FreeEntry. */
SithWorld* ojIndyWorld_New(const uint8_t* pData, size_t size, const SithWorld* pShared, const char** ppError);

/* A picture by its name, for rdMaterial_RegisterLoader too. The level that is loaded comes before the shared world.
 * NULL if there is none. */
rdMaterial* ojIndyWorld_FindMaterial(const char* pName, int unused, int unused2);

/* The fog of the level that was made last. The engine's worlds have no place for it. */
void ojIndyWorld_GetFog(std3DFogParams* pFog);

#ifdef __cplusplus
}
#endif
#endif
