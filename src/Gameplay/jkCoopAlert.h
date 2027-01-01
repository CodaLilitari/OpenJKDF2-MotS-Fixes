#ifndef _GAMEPLAY_JKCOOPALERT_H
#define _GAMEPLAY_JKCOOPALERT_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

// What a campaign's enemies notice of the players who joined.
//
// An enemy sleeps until it's in view for the first time, or hears something: a
// shot, footsteps, a door. Enemies live in the host's game, where both were
// about the host's own player, so a joiner who went ahead walked among enemies
// who stood still. Now whoever sees an enemy first wakes it, and what's heard
// is what's near enough to any of the players.

void jkCoopAlert_Reset(void); // a level begins, or the game is over

// sithRender_RenderThing: pThing is in view for the first time in this game. A
// joiner's game tells the host's, which then does what the first sight of it
// does there (sithRender_FirstSight): once, whoever sees it first.
void jkCoopAlert_Saw(SithThing* pThing);
void jkCoopAlert_Tick(void);
int  jkCoopAlert_Process(SithMessage* pMsg);

// sithDSSThing_ProcessFire: another player's shot, which only sithWeapon_WeaponFire
// makes heard, in the game it's fired in.
void jkCoopAlert_Shot(SithThing* pShooter);

// sithSoundMixer_PlaySoundThing: a sound that's too far away to play for the
// host's player.
void jkCoopAlert_FarSound(SithThing* pThing, flex_t radius);

#ifdef __cplusplus
}
#endif

#endif // _GAMEPLAY_JKCOOPALERT_H
