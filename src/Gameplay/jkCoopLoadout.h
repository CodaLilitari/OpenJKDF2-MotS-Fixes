#ifndef _GAMEPLAY_JKCOOPLOADOUT_H
#define _GAMEPLAY_JKCOOPLOADOUT_H

#include "types.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// What a player of a campaign has: weapons, ammunition, shields, stars and
// Force powers. Everyone has their own, as in singleplayer. It comes along from
// mission to mission, a mission's own scripts add to it and take from it, and
// whoever dies comes back with what they had. Whoever begins with a later
// mission, as the host or by joining, has what a player has by then; whoever
// joins also gets the weapons that only the host has.

void jkCoopLoadout_ResetSession(void);
void jkCoopLoadout_ResetLevel(void); // a level begins, or the session ends

// ---- Between missions

void jkCoopLoadout_Keep(void);           // what this game's player has now, for the next one
void jkCoopLoadout_GiveSidesPower(void); // the party has picked its side of the story
int  jkCoopLoadout_WasInLastMission(void);

// ---- A mission begins, by its row in the episode

// Before the session's first one: gives what a player has by then, and shows
// the game's Force screen, with the mission's name on it, to spend the stars
// on. 0: the player went back.
int jkCoopLoadout_Choose(const jkEpisodeLoad* pEpisode, const jkEpisodeEntry* pRow, char16_t* pName);
// Before the level loads. The party may have gone on to another one meanwhile.
void jkCoopLoadout_Load(const jkEpisodeLoad* pEpisode, const jkEpisodeEntry* pRow);
// The player has a place in the level, and its start scripts haven't run yet.
void jkCoopLoadout_Bring(SithThing* pPlayer);

// ---- In the level

void jkCoopLoadout_Tick(void); // every frame of a campaign

// Around the message NEWPLAYER, which makes a new player of whoever comes in:
// they keep what they have, and what they last held is in their hands.
void jkCoopLoadout_BeginNewPlayer(SithThing* pPlayer);
void jkCoopLoadout_EndNewPlayer(SithThing* pPlayer);

void jkCoopLoadout_SendWeapons(int idTo); // the host's
int  jkCoopLoadout_ProcessWeapons(SithMessage* pMsg);

#ifdef __cplusplus
}
#endif

#endif // _GAMEPLAY_JKCOOPLOADOUT_H
