#ifndef _PLATFORM_NETWORKING_JKZONE_JKZONE_LEVEL_H
#define _PLATFORM_NETWORKING_JKZONE_JKZONE_LEVEL_H

// The next level of a JK Zone game, as its host names it when a level ends:
// netcode 2 (STDCOMM_JKZONE_NETCODE). A browser host hosting its playlist
// puts the next level, episode and all, after the episode's level number in
// its end-of-level message (DSS_ENDLEVEL), and every game goes on to that one
// instead of working the next level out from its own copy of the episode.
//
// The message's tail, as the jkdf2mp browser build sends it (tristamus'
// OpenJKDF2 fork, src/Dss/jkDSS.c, jkDSS_SendEndLevel; 0BSD):
//   u8 version (1), u8 bEnd, u8 idx, u8 count, u8 bLoop, u8 0,
//   char gob[32], char jkl[64], char16_t title[48]
// bEnd: the playlist is over and the game ends after the score screen.
//
// This desktop build follows a host that names levels; as a host it names
// none (it has no playlist), so its joiners go by the episode's own order,
// as games did before playlists.

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef PLATFORM_JKZONE

#define JKZONE_LEVEL_GOB_LEN (32)
#define JKZONE_LEVEL_JKL_LEN (64)
#define JKZONE_LEVEL_TITLE_LEN (48)

typedef struct jkZoneNextLevel
{
    int bNamed;     // named at this level's end, and not yet gone on to
    int bEnd;       // the playlist is over: the game ends after the score screen
    int idx;        // its place in the host's playlist, from 0
    int count;
    int bLoop;
    char gob[JKZONE_LEVEL_GOB_LEN];
    char jkl[JKZONE_LEVEL_JKL_LEN];
    char16_t title[JKZONE_LEVEL_TITLE_LEN];
} jkZoneNextLevel;

extern jkZoneNextLevel jkZoneLevel_next;

// A game is hosted or joined (jkMain_loadFile2): nothing is named yet.
void jkZoneLevel_GameStarted(void);

// The host, as its level ends: whether it names the next level
// (jkZoneLevel_next, for jkDSS_SendEndLevel's tail). This build names none.
int jkZoneLevel_HostPick(void);

// A joiner, from the tail of the host's end-of-level message
// (jkDSS_ProcessEndLevel): the level it named, or the end. The message comes
// three times; the first names it.
void jkZoneLevel_Named(const jkZoneNextLevel* pNext);

// A level begins (jkMain_GameplayShow): what was named is used.
void jkZoneLevel_LevelStarted(void);

// Why this game can't go on to the named level, for the error after the
// score screen; "" when it can.
const char16_t* jkZoneLevel_ErrorText(void);
void jkZoneLevel_SetError(const char16_t* pText);
void jkZoneLevel_ClearError(void);

#endif // PLATFORM_JKZONE

#ifdef __cplusplus
}
#endif

#endif // _PLATFORM_NETWORKING_JKZONE_JKZONE_LEVEL_H
