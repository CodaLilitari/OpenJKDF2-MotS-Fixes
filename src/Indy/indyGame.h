/*
 * OpenJedaii. Infernal Machine levels in OpenJedaii's own engine.
 *
 * So far one flies through a level. The playable game is the separate module
 * that indyDesktop.c starts.
 */
#ifndef OPENJEDAII_INDY_GAME_H
#define OPENJEDAII_INDY_GAME_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ojIndyGameRequest
{
    uint8_t* pLevel;        // a whole level file. The game frees both.
    size_t levelSize;
    uint8_t* pShared;       // jones3dstatic.cnd, or NULL
    size_t sharedSize;
    int bHasView;           // otherwise the camera starts in the largest dry room that isn't mostly sky
    float view[5];          // position, then pitch and yaw in degrees
    char shotPath[1024];    // save one picture and quit, unless empty
} ojIndyGameRequest;

// Hands over what to show. Main_bIndy is set from here on.
void ojIndyGame_Request(const ojIndyGameRequest* pRequest);

int ojIndyGame_Startup(void);
void ojIndyGame_Advance(void);
void ojIndyGame_Shutdown(void);

// What the program returns in the end: 0, or 2 if the level didn't open or the picture wasn't saved.
// -1 if this mode was never asked for.
int ojIndyGame_ExitCode(void);

#ifdef __cplusplus
}
#endif
#endif
