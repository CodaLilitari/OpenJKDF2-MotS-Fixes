#ifndef _GAMEPLAY_JKCOOPENTRY_H
#define _GAMEPLAY_JKCOOPENTRY_H

#include "types.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Where and when a player goes into a campaign that is already being played:
// one who joins, and one who comes back after dying. Always beside a teammate.
// While that teammate is in a fight the player waits, looking over their
// shoulder, until it's over, but for ten seconds at most. Fire goes in at once,
// the arrow keys pick another teammate (a tap and a swipe for who plays by
// touch). Whoever went in can't be hurt for a moment. What is going on, and
// what to press, stands on the screen meanwhile.

#define JK_COOP_ENTRY_LINES    (3)
#define JK_COOP_ENTRY_LINE_LEN (128)

void jkCoopEntry_Reset(void); // a level begins, or the session ends
void jkCoopEntry_Tick(void);  // every frame of a campaign

// sithPlayer_NewPlayer: whether the player has to wait first, and that they're in.
int jkCoopEntry_Hold(SithThing* pPlayer);
void jkCoopEntry_Entered(SithThing* pPlayer);

int jkCoopEntry_IsWaiting(void);
int jkCoopEntry_GetMate(void); // the teammate to go in beside, or -1: any
void jkCoopEntry_GoNow(void);
void jkCoopEntry_Controls(void); // the keys of a player who waits
int jkCoopEntry_PickWhileDead(void); // and of one who may come back
void jkCoopEntry_Swipe(int step); // a phone's swipe, as an arrow key: 1 for the next teammate, -1

// The living player nearest to pPlayer, or NULL. Whoever waits is kept beside
// the teammate they watch.
SithThing* jkCoopEntry_GetBodyNear(const SithThing* pPlayer);

int jkCoopEntry_IsProtected(const SithThing* pThing);
void jkCoopEntry_NoteHurt(SithThing* pPlayer, SithThing* pSource); // the host's game

int jkCoopEntry_IsInFight(int playerNum);
void jkCoopEntry_SendFights(int idTo);
void jkCoopEntry_SetFights(uint32_t mask); // as the host's game says

// What the player should know now, a line each. Returns how many.
int jkCoopEntry_GetLines(char16_t aLines[JK_COOP_ENTRY_LINES][JK_COOP_ENTRY_LINE_LEN]);

#ifdef __cplusplus
}
#endif

#endif // _GAMEPLAY_JKCOOPENTRY_H
