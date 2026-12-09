#ifndef _PLATFORM_NETWORKING_JKZONE_GUI_H
#define _PLATFORM_NETWORKING_JKZONE_GUI_H

// The in-game JK Zone lobby screen (jkzone_gui.c): who's online, the games
// being played and the room chat. Shown from the join screen.

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef PLATFORM_JKZONE

// What the join screen's "Lobby and chat" button returns.
#define JKZONEGUI_LOBBY_BUTTON (0x4A5A)

// Shows the screen until the player goes back.
void jkGuiJKZone_ShowLobby(void);

#endif // PLATFORM_JKZONE

#ifdef __cplusplus
}
#endif

#endif // _PLATFORM_NETWORKING_JKZONE_GUI_H
