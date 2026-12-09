#ifndef _PLATFORM_NETWORKING_JKZONE_LOBBY_H
#define _PLATFORM_NETWORKING_JKZONE_LOBBY_H

// The in-game JK Zone lobby screen's side of the network (jkzone_gui.c draws
// it): who's on jediknight.zone and the games they're in, from the lobby's
// status, and the room chat along the bottom of the site's room windows
// (Nar Shaddaa for Jedi Knight, Sith: Asteroid for Mysteries of the Sith,
// the Free Demo Room), as the site's page has them: tristamus'
// jkdf2mp-bb-server, cloudflare/src/chat.js, and its page, index.html.
//
// Both come over the second socket (Net::PageOpen), which watches the lobby
// and doesn't say hello, so this player is still counted once, by the game's
// own socket. The chat is there only where the lobby says it has one
// ("lobby ... chat" on connect).

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef PLATFORM_JKZONE

// What changed since the last jkZoneLobby_Poll.
#define JKZONELOBBY_STATUS (1)
#define JKZONELOBBY_CHAT   (2)
#define JKZONELOBBY_NOTICE (4)

// The screen opens: the watching socket connects and, once the lobby says it
// has a chat, this game's room chat is joined under the player's name.
void jkZoneLobby_Open(void);
// The screen closes: out of the chat, and the watching socket goes.
void jkZoneLobby_Close(void);

// Handles what came over the watching socket.
int jkZoneLobby_Poll(void);

// The line along the top: the lobby and its counts, or why it isn't there.
void jkZoneLobby_StatusText(char16_t* pOut, int maxChars);

// The list on the left: who's in this game's lobby, then the games being
// played, one line each, at most maxCols characters wide.
int jkZoneLobby_NumOnlineLines(void);
void jkZoneLobby_OnlineLine(int idx, char16_t* pOut, int maxChars);
void jkZoneLobby_SetOnlineWrap(int maxCols);

// The chat: whether it's there (the lobby has one and we're in it), its
// title ("Nar Shaddaa chat, 5 here"), and its lines wrapped at maxCols.
int jkZoneLobby_ChatOn(void);
void jkZoneLobby_ChatTitle(char16_t* pOut, int maxChars);
void jkZoneLobby_SetChatWrap(int maxCols);
// The screen's measure: text's width in its lists' font, in pixels, or -1
// when it can't tell. With one, both lists fit their lines to the widths
// given; the columns above are what's used without it.
typedef int (*jkZoneLobby_MeasureFn)(const char16_t* pText, int len);
void jkZoneLobby_SetMeasure(jkZoneLobby_MeasureFn measure, int onlineWidth, int chatWidth);
int jkZoneLobby_ChatNumLines(void);
void jkZoneLobby_ChatLine(int idx, char16_t* pOut, int maxChars);
// Whether line idx is one of this game's own notes (shown in another color).
int jkZoneLobby_ChatLineIsNote(int idx);

// Says a line in the room. 1 if it went to the lobby.
int jkZoneLobby_ChatSay(const char16_t* pText);
// The next of the three room chats.
void jkZoneLobby_ChatNextRoom(void);

#endif // PLATFORM_JKZONE

#ifdef __cplusplus
}
#endif

#endif // _PLATFORM_NETWORKING_JKZONE_LOBBY_H
