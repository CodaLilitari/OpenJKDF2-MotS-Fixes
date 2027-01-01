#ifndef _GAMEPLAY_JKCOOPFOES_H
#define _GAMEPLAY_JKCOOPFOES_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

// What a campaign's host tells the others about the enemies, and about what
// lies about.
//
// They live in the host's game, and everybody else knows of them only what is
// said here. With 16 players the host says each thing 15 times, so:
// - what the others know already isn't said again, apart from a reminder now
//   and then, in case their copy was pushed about in their own game;
// - where the enemies are is said for all of them at once, ten times a second,
//   in one message (DSS_COOP_FOES) instead of one for each.

void jkCoopFoes_Reset(void); // a level begins, or the game is over

// sithAI_Process, in the host's game: Begin each frame, then Look at each
// enemy. bThought: its mind ran in this frame. What is news about it goes to
// sithThing_SyncThing, as what scripts say does.
void jkCoopFoes_Begin(void);
void jkCoopFoes_Look(SithAIControlBlock* pActor, int bThought);

// sithThing_SyncThings: tells everyone how pThing is, and where. The places
// wait for Send, which comes after the last one.
void jkCoopFoes_TellState(SithThing* pThing);
void jkCoopFoes_TellPos(SithThing* pThing);
void jkCoopFoes_Send(void);

// Bodies, from the moment somebody dies, and items: only the game's physics
// move them, in each game by itself, and they came to rest somewhere else in
// each. LookAtWhatFalls (each frame, in the host's game) tells where they are on
// their way, and where they have come to rest.
int jkCoopFoes_IsLeftToFall(const SithThing* pThing);
void jkCoopFoes_LookAtWhatFalls(void);

// The others' side: each place counts as if it had come by itself.
int jkCoopFoes_Process(SithMessage* pMsg);

#ifdef __cplusplus
}
#endif

#endif // _GAMEPLAY_JKCOOPFOES_H
