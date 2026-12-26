#ifndef _GAMEPLAY_JKCOOPSHOW_H
#define _GAMEPLAY_JKCOOPSHOW_H

#include "types.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// What a campaign's level scripts play and show.
//
// They run in the host's game alone, and were written for one player. Nearly
// all that Kyle and Mara say, the alarms, the music, a quake or a flash of
// lightning only reached whoever sat in front of that game. These are the
// script verbs that never went to the other games (DSS_COOP_SHOW), and the
// sounds and music that are on when somebody comes in.

// Message sub-ops.
enum JK_COOP_SHOW_OP
{
    JK_COOP_SHOW_SONG         = 1,
    JK_COOP_SHOW_MUSIC_VOL    = 2,
    JK_COOP_SHOW_SOUND_VOL    = 3,
    JK_COOP_SHOW_SOUND_PITCH  = 4,
    JK_COOP_SHOW_SECTOR_SOUND = 5,
    JK_COOP_SHOW_LOOPS        = 6, // the looping sounds that are on: 1 = here they come, 0 = that was all
    JK_COOP_SHOW_SHAKE        = 7,
    JK_COOP_SHOW_FLASH        = 8,
    JK_COOP_SHOW_TINT         = 9,
    JK_COOP_SHOW_ADD          = 10,
    JK_COOP_SHOW_EFFECT       = 11,
    JK_COOP_SHOW_EFFECT_END   = 12,
    JK_COOP_SHOW_GUST         = 13, // of one of the level's pipes: it begins
};

void jkCoopShow_Reset(void); // a level begins, or the game is over

// The verbs, once they've done their part here. In any game but a campaign's
// host's they do nothing.
int jkCoopShow_IsForAll(const sithCog* pCog); // what pCog plays is for every player
void jkCoopShow_Song(const sithCog* pCog, int trackFrom, int trackTo, int trackNum);
void jkCoopShow_MusicVol(const sithCog* pCog, flex_t volume);
void jkCoopShow_SoundVol(const sithCog* pCog, const sithPlayingSound* pPlaying, flex_t volume, flex_t secs);
void jkCoopShow_SoundPitch(const sithCog* pCog, const sithPlayingSound* pPlaying, flex_t pitch, flex_t secs);
void jkCoopShow_SectorSound(const sithCog* pCog, const SithSector* pSector, const sithSound* pSound, flex_t volume);
void jkCoopShow_Shake(const sithCog* pCog, const rdVector3* pPos, const rdVector3* pAngle, flex_t posDelta, flex_t angleDelta);
void jkCoopShow_Flash(const sithCog* pCog, flex_t light, flex_t fade);
void jkCoopShow_Tint(const sithCog* pCog, const SithThing* pPlayer, flex_t r, flex_t g, flex_t b);
void jkCoopShow_Add(const sithCog* pCog, const SithThing* pPlayer, int r, int g, int b);

// pCog has started pPlaying: a loop is remembered (this one in every game of a
// campaign: jkCoopShow_TakeLoop).
void jkCoopShow_Loop(const sithCog* pCog, const sithPlayingSound* pPlaying);

// Colour effects. A boss blinds one player: jkCoopShow_NewElsewhere gives the
// handle of an effect that isn't for this screen, or -1 when it is.
int jkCoopShow_NewElsewhere(const sithCog* pCog);
int jkCoopShow_IsElsewhere(int handle);
void jkCoopShow_Effect(const sithCog* pCog, int handle, const stdPalEffect* pEffect); // new, or changed
void jkCoopShow_EffectEnd(const sithCog* pCog, int handle);

// pCog's pulse goes on or off. The gusts from the pipes of Jedi Knight's 18th
// mission are run by a start script, in every game, since each throws its own
// player about; but the energy that shows them comes from the host's alone, and
// a little later each time. So they begin when the host's do: 1 once this
// game's script has stopped to wait for that.
int jkCoopShow_Gust(sithCog* pCog, int bBegins);

// The host, to who comes in: the music and the sounds that are on.
void jkCoopShow_SyncTo(int idTo);

// The other games.
int jkCoopShow_IsLasting(const SithMessage* pMsg); // still matters once the level is loaded
int jkCoopShow_Process(SithMessage* pMsg);

// The sound that pThing makes on the move is on.
int jkCoopShow_IsHumming(const SithThing* pThing);

// A looping sound the host's game plays is on here already: 1.
int jkCoopShow_TakeLoop(const sithSound* pSound, const SithThing* pThing, const rdVector3* pPos, int flags, int refid);

#ifdef __cplusplus
}
#endif

#endif // _GAMEPLAY_JKCOOPSHOW_H
