#ifndef _GAMEPLAY_JKCOOPVERBS_H
#define _GAMEPLAY_JKCOOPVERBS_H

#include "types.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// What a campaign's level scripts do to "the player", and ask about them.
//
// jkCoopActor.h finds out who that is. The scripts run in the host's game, but
// what a player carries, how they are and where they go, their own game alone
// decides. So a call of one of these verbs about somebody else is sent to their
// game and made there (DSS_COOP_PLAYER_VERB). One that means the whole party (a
// scene, a goal, a thing that all of them hear) goes to everyone.
//
// Of what the scripts ask, the host is told by the players' games as it changes
// (DSS_COOP_HOLDS): the weapon they hold and whether the next one comes to hand
// by itself, the powers they have on, and on which side the enemies take them to
// be.
//
// The other way round it's the enemies: they live in the host's game, and the
// scripts of a player's Force powers and weapons run in the player's own. What
// those do to an enemy is sent to the host (DSS_COOP_SKILL_TARGET for the power
// itself, DSS_COOP_PLAYER_VERB for the rest), and a teammate is out of their
// reach while friendly fire is off.

void jkCoopVerbs_Reset(void); // a level begins, or the game is over

// sithCogExec: pCog calls the verb with this number, and the arguments are on
// its stack. 0 when the verb is to run as in any game.
int jkCoopVerbs_Takes(sithCog* pCog, int32_t symbolId);
void jkCoopVerbs_Begins(sithCog* pCog); // a run of pCog's: before its first word

// A verb that sends a trigger to every player: whether the others get it.
int jkCoopVerbs_TellsTrigger(const sithCog* pCog, int number, flex_t param0, flex_t param1, flex_t param2, flex_t param3);
// Such a trigger is here, from the host: for the scripts that each game runs for
// its own player. 0 when it's one like any other.
int jkCoopVerbs_TakeTrigger(int senderType, int senderIdx, int srcType, int number, flex_t param0, flex_t param1, flex_t param2, flex_t param3);

void jkCoopVerbs_ShareOut(void); // before the start scripts: which scripts each game runs itself

// On which side the enemies take this player to be: above 0 on Kyle's and Mara's
// (sithAI_FLOAT_005a79d8, in their own game). A disguise changes it.
flex_t jkCoopVerbs_SideOf(const SithThing* pPlayer);

void jkCoopVerbs_Tick(void);
void jkCoopVerbs_SyncTo(int idTo); // the host, to who comes in
int jkCoopVerbs_Process(SithMessage* pMsg);

#ifdef __cplusplus
}
#endif

#endif // _GAMEPLAY_JKCOOPVERBS_H
