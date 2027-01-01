/*
 * OpenJedaii. The scripts of an Infernal Machine level: loads them, places them and gives them what the level says.
 */
#ifndef OPENJEDAII_INDY_SCRIPTS_H
#define OPENJEDAII_INDY_SCRIPTS_H

#include "types.h"
#include "Indy/indyObjects.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The scripts of a world, one instance for every place. Before its templates, which can have scripts of their own.
 * NULL on success. If one can't be read, nobody knows which of the level's values belong to the ones after it. Then
 * the level has none. */
const char* ojIndyScripts_Add(SithWorld* pWorld, const ojIndyObjects* pObjects);

/* An instance for a template that names a script, or NULL. */
sithCog* ojIndyScripts_ForTemplate(const char* pName);

/* Between a level's templates and its objects: finds out whether its scripts can run, together with those of the shared
 * world. They can't yet if they use a command that the engine doesn't know. Half a scene would leave the player in it.
 * Then all of them go. */
void ojIndyScripts_Check(void);
int ojIndyScripts_AreReady(void);

/* Once the objects stand: gives every instance its values and links it to objects, rooms and surfaces. For the current
 * world and the shared one. pObjects are those of the current world, as for ojIndyScripts_Add. */
void ojIndyScripts_Link(const ojIndyObjects* pObjects);

/* Starts all of them, after sithOpen. */
void ojIndyScripts_Start(void);

/* An animation of an object has come to one of its marks. Returns whether that was all about it. */
int ojIndyScripts_HandleMark(SithThing* pThing, uint32_t mark);

/* Forgets about the level, before it goes. */
void ojIndyScripts_Close(void);

#ifdef __cplusplus
}
#endif
#endif
