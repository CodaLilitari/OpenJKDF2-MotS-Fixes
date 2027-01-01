#ifndef _GAMEPLAY_JKCOOPSTART_H
#define _GAMEPLAY_JKCOOPSTART_H

#include "types.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// How a mission begins in the games of a campaign.
//
// A level's start scripts run in every game. In one that joins a campaign, or
// watches it, they run after the host has told it how the level stands by now,
// and undid part of that: a force field that was off was on again, a crate back
// where it began, every surface moved twice. So such a game keeps what the host
// says about the level until its start scripts have run, and takes it then.
//
// Some of Jedi Knight's missions open with a scene: a start script holds the
// player still and looks through a camera of the level. The host's game says
// when it's over, for everyone.

void jkCoopStart_Reset(void); // a game begins to take the level from the host, or is over

// sithMessage_ProcessMessages: whether the message waits for the start scripts.
int jkCoopStart_Hold(const SithMessage* pMsg);

// sithOpenPostProcess, in this order: before the start scripts, after them, and
// after the things' own.
void jkCoopStart_Begin(void);
void jkCoopStart_ScriptsRan(void);
void jkCoopStart_End(void);

// The level begins in a game that isn't the host's: its scripts say nothing to
// the others, and make nothing that the host's game has made (it says so).
int jkCoopStart_GoesOnFromStart(const sithCog* cog);
int jkCoopStart_IsRunning(void);

// jkCoopStart_End takes what waited: what has happened in the level by now, all
// in one go.
int jkCoopStart_IsCatchingUp(void);

// A start script goes no further in this game.
void jkCoopStart_StopScript(sithCog* pCog);

// The opening scene. pThing's lock flags are set or cleared by pCog.
void jkCoopStart_NoteLock(const sithCog* pCog, const SithThing* pThing, int bClear);
int jkCoopStart_IsScene(void);
void jkCoopStart_SceneOver(void);       // the host says so
void jkCoopStart_TellScene(int idTo);   // the host, to who comes in: over, if it is

#ifdef __cplusplus
}
#endif

#endif // _GAMEPLAY_JKCOOPSTART_H
