#ifndef _GAMEPLAY_JKCOOPLOOK_H
#define _GAMEPLAY_JKCOOPLOOK_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

// Who a player of a campaign plays as: a character and a saber. Everyone picks
// theirs before they go in (jkGuiBuildMulti_ShowCampaignCharacter) and keeps
// them for the whole story, and the game remembers them for the next time.
// Whoever leaves the first choice is the story's own hero, with the saber the
// story gives them, which both change with the missions.
typedef struct jkCoopLook
{
    char aModel[32];      // "": the story's hero
    char aSoundClass[32];
    char aSideMat[32];    // "": the story's saber
    char aTipMat[32];
} jkCoopLook;

int jkCoopLook_IsMara(const char* pMap); // whether the story's hero is Mara Jade in this mission, not Kyle Katarn
void jkCoopLook_GetStory(const char* pMap, jkCoopLook* pOut); // the story's, in this mission
void jkCoopLook_GetFor(const char* pMap, jkCoopLook* pOut);   // this game's player, in this mission

void jkCoopLook_SetOwn(const jkCoopLook* pLook);

// A character from a player's own mod goes by a name that only says which one
// it is (x0123456789abcdef.3do). Desktop falls back to a story hero.
int jkCoopLook_IsFromMod(const char* pModel);

// The model of the look a player asked for: in place of one that isn't here,
// the hero's, whose names then stand in pModel and pSoundClass (32 bytes).
// Of a player in a disguise only the sounds can be missing.
rdModel3* jkCoopLook_Load(SithThing* pPlayerThing, char* pModel, char* pSoundClass);
// The model a script put a thing in, as another game tells it.
rdModel3* jkCoopLook_LoadChange(SithThing* pThing, const char* pModel);
// What a thing looks like, for the other games: not the stand-in of this one.
const char* jkCoopLook_GetModelToTell(const SithThing* pThing);
const char* jkCoopLook_GetSoundClassToTell(const SithThing* pThing);

void jkCoopLook_ResetLevel(void);

#ifdef __cplusplus
}
#endif

#endif // _GAMEPLAY_JKCOOPLOOK_H
