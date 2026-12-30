/*
 * OpenJedaii. Infernal Machine levels in OpenJedaii's own engine.
 *
 * One flies through a level, or Indy walks through it. Its scripts run if the
 * engine knows all their commands, as in Canyonlands. The playable game is the
 * separate module that indyDesktop.c starts.
 */
#ifndef OPENJEDAII_INDY_GAME_H
#define OPENJEDAII_INDY_GAME_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

// The keys, by what they do. In the order of the names in indyDesktop.c.
enum
{
    OJ_INDY_KEY_FORWARD = 0x1,
    OJ_INDY_KEY_BACK = 0x2,
    OJ_INDY_KEY_LEFT = 0x4,
    OJ_INDY_KEY_RIGHT = 0x8,
    OJ_INDY_KEY_TURNLEFT = 0x10,
    OJ_INDY_KEY_TURNRIGHT = 0x20,
    OJ_INDY_KEY_LOOKUP = 0x40,
    OJ_INDY_KEY_LOOKDOWN = 0x80,
    OJ_INDY_KEY_UP = 0x100,     // Indy jumps
    OJ_INDY_KEY_DOWN = 0x200,
    OJ_INDY_KEY_SHIFT = 0x400,  // faster in flight, slower on foot
    OJ_INDY_KEY_FLY = 0x800,    // from one to the other
    OJ_INDY_KEY_USE = 0x1000,   // picks something up, or pulls a lever
};

typedef struct ojIndyPress
{
    uint16_t keys;      // held together
    uint16_t frames;    // for so many of 34 milliseconds
} ojIndyPress;
#define OJ_INDY_MAX_PRESSES 32

typedef struct ojIndyGameRequest
{
    uint8_t* pLevel;        // a whole level file. The game frees both.
    size_t levelSize;
    uint8_t* pShared;       // jones3dstatic.cnd, or NULL
    size_t sharedSize;
    char aArchives[3][1024]; // whole paths, the first one wins. Empty ones are skipped
    char folder[1024];      // the settings, where the program works
    int bWalk;              // Indy walks from where the level starts, otherwise one flies
    int bScene;             // a picture shows the level's opening scene. It has passed by otherwise
    int bHasView;           // otherwise a flight starts in the largest dry room that isn't mostly sky
    float view[5];          // where the camera or Indy starts: position, then pitch and yaw in degrees
    ojIndyPress aPresses[OJ_INDY_MAX_PRESSES]; // instead of the keyboard and the mouse, before the picture
    int numPresses;
    char shotPath[1024];    // save one picture and quit, unless empty
} ojIndyGameRequest;

// Hands over what to show. Main_bIndy is set from here on.
void ojIndyGame_Request(const ojIndyGameRequest* pRequest);

// The level's last scene is over, and the program ends. The next level isn't loaded yet.
void ojIndyGame_EndLevel(void);

int ojIndyGame_Startup(void);
void ojIndyGame_Advance(void);
void ojIndyGame_Shutdown(void);

// What the program returns in the end: 0, or 2 if the level didn't open or the picture wasn't saved.
// -1 if this mode was never asked for.
int ojIndyGame_ExitCode(void);

// Whether it only takes a picture. It then prints where everybody is, for whoever started it.
int ojIndyGame_IsPicture(void);

#ifdef __cplusplus
}
#endif
#endif
