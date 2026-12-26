#ifndef _GAMEPLAY_JKCOOPREACHED_H
#define _GAMEPLAY_JKCOOPREACHED_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

// The mission of the campaign that a player has reached, kept between visits:
// whoever hosts again goes on from there, and doesn't look for it in the list
// (jkGuiCoop_ShowHostScreen). Everybody in the party keeps it, as any of them
// may host the next time.
void jkCoopReached_Begin(const jkEpisodeLoad* pEpisode); // the episode's current mission has begun
void jkCoopReached_Done(const jkEpisodeLoad* pEpisode, int bIsAPath); // and is over: on to the next one
// Its line in the episode's list. 0: none yet, or the story has been played to its end.
int jkCoopReached_GetLine(const jkEpisodeLoad* pEpisode);

#ifdef __cplusplus
}
#endif

#endif // _GAMEPLAY_JKCOOPREACHED_H
