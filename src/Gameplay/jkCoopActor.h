#ifndef _GAMEPLAY_JKCOOPACTOR_H
#define _GAMEPLAY_JKCOOPACTOR_H

#include "types.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Whom a campaign's level scripts mean by "the player".
//
// They were written for one player, and run in the host's game. Here each run
// of one is about one of the players: whoever pressed the switch, walked in or
// fired the shot, or was picked by a boss. A timer has nobody: then it's who
// stands in the script's place, or nearest to it.
//
// A script asks for the player once, as the level begins, and keeps the answer
// in a variable. That variable is set anew for each run. The start scripts, and
// what a script does as the level ends, run in every game, for its own player.
//
// jkCoopVerbs.h: what a script then does to that player.

void jkCoopActor_Reset(void); // a level begins, or the game is over

// sithDSSCog_ProcessMessage: a script's message comes from this player's game
// (the slot), or -1 when that's done.
void jkCoopActor_SetSender(int slot);

// sithCog_SendMessage(Ex): pCog is about to run for this. 0 when it shall not:
// someone has left a place of its where another player still is.
int jkCoopActor_Allows(sithCog* pCog, int message, int senderType, int senderIdx, int srcType, int srcIdx);

// sithCogExec: a run begins. Another run, or a part of this one, comes first
// (the call stack is one deeper by now), and is done (one less).
void jkCoopActor_Begin(sithCog* pCog);
void jkCoopActor_Pushed(const sithCog* pCog);
void jkCoopActor_Popped(sithCog* pCog);

// Whether what pCog does now is about one of the players, in the host's game.
int jkCoopActor_IsRun(const sithCog* pCog);

// That player. NULL when it isn't such a run.
SithThing* jkCoopActor_Get(const sithCog* pCog);

// The same, as a slot, for a script that's about to do something to them. They
// may have left while it slept: then it goes on with the host, who is always
// there, because a scene has to let go of everyone, whoever set it off.
int jkCoopActor_Current(sithCog* pCog);

// The slot of the player who is this thing, or -1.
int jkCoopActor_SlotOf(const SithThing* pThing);

// In the game, alive, and not waiting to come back.
int jkCoopActor_IsLiving(int slot);

// Whether the player is in one of the script's first numSectors sectors, or on
// something it watches for who steps onto it.
#define JK_COOP_ALL_SECTORS 0x7FFF
int jkCoopActor_IsInside(const sithCog* pCog, int slot, int numSectors);

// In the middle of the Valley's core (21_core.cog).
int jkCoopActor_IsInCore(const sithCog* pCog, int slot);

// A variable of the script by its name (in small letters), or NULL.
SithCogSymbol* jkCoopActor_FindVariable(const sithCog* pCog, const char* pName);

// Whether pCog is one of these scripts of the game ("name.cog", in small letters).
int jkCoopActor_IsScript(const sithCog* pCog, const char* const* aNames, size_t num);
#define JK_COOP_IS_SCRIPT(pCog, aNames) jkCoopActor_IsScript(pCog, aNames, sizeof(aNames) / sizeof((aNames)[0]))

#ifdef __cplusplus
}
#endif

#endif // _GAMEPLAY_JKCOOPACTOR_H
