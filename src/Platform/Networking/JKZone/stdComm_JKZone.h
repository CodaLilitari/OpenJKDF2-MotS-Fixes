#ifndef _PLATFORM_NETWORKING_JKZONE_STDCOMM_JKZONE_H
#define _PLATFORM_NETWORKING_JKZONE_STDCOMM_JKZONE_H

// The JK Zone connection: rooms on jediknight.zone, the lobby of tristamus'
// jkdf2mp browser build, played from this desktop build next to the browser
// players there. It's the multiplayer menu's second connection, after Valve
// GNS (stdComm_GNS.cpp hands each call here while it's the picked one).
//
// The game side mirrors the browser build's (stdComm_WSRelay.c, 0BSD like
// OpenJKDF2): a star with the host as id 1 and joiners 2..64, each packet with
// an 8-byte idFrom/idTo header, as with GNS. The network side, the lobby's
// WebSocket and the WebRTC links, is jkzone_net.cpp and jkzone_rtc.cpp.

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef PLATFORM_JKZONE

// Where JK Zone is in jkGuiMultiplayer_aConnections.
#define STDCOMM_JKZONE_CONNECTION (1)

// The netcode this build speaks, which it tells the lobby (/relay?net=<n>):
// the lobby only lists, and lets us join, games whose host speaks the same.
// Kept equal to the browser build's STDCOMM_WSRELAY_NETCODE: 1, levels get
// shared starting places (sithThing_AddSharedStarts); 2, the host's playlist
// names the next level at a level's end (jkDSS_SendEndLevel).
#define STDCOMM_JKZONE_NETCODE (2)

// What stdComm_Open returns when the lobby turned the join down because the
// game's host speaks a newer or an older netcode, after too many wrong
// passwords, or when the host runs a mod or level this game doesn't have.
#define STDCOMM_JKZONE_NEWER (0x4A4B564E)
#define STDCOMM_JKZONE_OLDER (0x4A4B564F)
#define STDCOMM_JKZONE_PASSWORD_WAIT (0x4A4B5057)
#define STDCOMM_JKZONE_NEEDS_CONTENT (0x4A4B4E43)
// stdComm_Open: the engine restarts into the host's mod first (g_should_exit
// is set), then the player joins again.
#define STDCOMM_JKZONE_RESTART (0x4A4B5752)
// stdComm_Open rejects a room that changed modes or lacks compatible JKCP settings.
#define STDCOMM_JKZONE_COOP_VERSION (0x4A4B4356)

struct jkCoopSessionConfig;

extern int stdComm_JKZone_bActive;

void stdComm_JKZone_Startup();
void stdComm_JKZone_Shutdown();

#ifdef OPENJKDF2_AGENT_HOOKS
int stdComm_JKZone_RoomId(void);
int stdComm_JKZone_AgentReady(void);
#endif
int stdComm_JKZone_OpenConnection();
void stdComm_JKZone_CloseConnection();
int stdComm_JKZone_EnumSessions();
int stdComm_JKZone_EnumSessions2();
int stdComm_JKZone_Open(int idx, char16_t* pwPassword);
void stdComm_JKZone_Close();
int stdComm_JKZone_OpenHost(jkMultiEntry* pEntry);
int stdComm_JKZone_GetSession_passwordidk(jkMultiEntry* pEntry);
void stdComm_JKZone_SetSessionDesc(const char* pJklFname, DWORD maxPlayers);
BOOL stdComm_JKZone_SetSessionFlagidk(int bJoinable);
int stdComm_JKZone_Receive(int* pIdOut, int* pMsgIdOut, int* pLenOut);
BOOL stdComm_JKZone_Send(DPID idFrom, DPID idTo, void* lpData, DWORD dwDataSize);
int stdComm_JKZone_JoinerIntervalMs(int id);
DPID stdComm_JKZone_CreatePlayer(char16_t* pwName);
void stdComm_JKZone_EnumPlayers();
int stdComm_JKZone_IdkSessionDesc(jkMultiEntry* pEntry);
void stdComm_JKZone_ResetClients();

// Spectator feed (jkzone_feed.cpp): synthetic destination id used while
// sithMulti_FeedKeyframe emits a world snapshot into the room's feed (never
// sent over the network), broadcast packet copy hook, per-frame host pump,
// and first-person POV state/animation packets ('J' 'P' = 0x504A, matching
// tristamus' OpenJKDF2 web-mp stdComm_WSRelay_FeedPov*).
#define JKZONE_FEED_KEY_ID (0x7FFF4B46)
#define STDCOMM_JKZONE_POV_MSG (0x504A)
void stdComm_JKZone_FeedCopy(const void* pData, uint32_t size);
void stdComm_JKZone_FeedFrame();
void stdComm_JKZone_FeedPovFrame();
void stdComm_JKZone_FeedPovKey(int track, rdKeyframe* pKeyframe, int lowPri, int flags);
void stdComm_JKZone_FeedPovStop(int track, flex_t fadeSecs);

// The lobby's address: what the address box holds while JK Zone is picked
// (jkGuiMultiplayer_ipText), saved as "jkzoneLobby" in registry.json.
// "jediknight.zone" by default; OPENJKDF2_JKZONE overrides it.
void stdComm_JKZone_SetLobby(const char16_t* pwUrl);
void stdComm_JKZone_GetLobby(char16_t* pwOut, int maxChars);

// 0 browses the shared Multiplayer list. 1 selects the Co-op shortcut,
// including its private lobby setting and a campaign-only list. Keep this
// choice fixed during a join. The selected room determines the game mode.
// OPENJKDF2_COOP_RELAY overrides jkzoneCoopLobby in registry.json.
void stdComm_JKZone_SetCoopMode(int bCoop);
int stdComm_JKZone_IsCoopMode(void);
void stdComm_JKZone_SetCoopLobby(const char16_t* pwUrl);
void stdComm_JKZone_GetCoopLobby(char16_t* pwOut, int maxChars);
// Both browsers use the provider index in jkGuiMultiplayer_aEntries.
int stdComm_JKZone_IsCampaign(int idx);
int stdComm_JKZone_GetEntryCoopMeta(int idx, struct jkCoopSessionConfig* pOut);
int stdComm_JKZone_GetJoinedCoopMeta(struct jkCoopSessionConfig* pOut);

// Whether the lobby checks the password of listed game idx when we join it:
// its list then carries no password to check the one typed against, and
// stdComm_Open sends the one typed.
int stdComm_JKZone_LobbyChecksPassword(int idx);

// A line about listed game idx for the join screen: its mod and hit rules,
// empty if there's nothing to say.
void stdComm_JKZone_DescribeEntry(int idx, char16_t* pOut, int maxChars);

// Why the last join failed, for the join screen's dialog (1), or 0 to show the
// usual text.
int stdComm_JKZone_JoinErrorText(char16_t* pOut, int maxChars);

// The join screen asks the lobby for its games and puts them up when they
// come: 1 once a list it asked for is in jkGuiMultiplayer_aEntries.
int stdComm_JKZone_ListReady();

// For the console's "jkzone" command and the log: the connection in words,
// and its direct links and transfers.
void stdComm_JKZone_Describe(char* pOut, int maxLen);
void stdComm_JKZone_DescribeLine(char* pOut, int maxLen);

// Netcode 2: the next level the host named at a level's end (jkDSS), whose
// GOB starts coming now if this game may not have the host's copy; and,
// before it loads (jkMain), waiting for that: 0 with why in pErr.
void stdComm_JKZone_HostNextLevel(const char* pGob);
void stdComm_JKZone_NextLevelNamed(const char* pGob);
int stdComm_JKZone_NextLevelReady(const char* pGob, char16_t* pErr, int maxChars);

// Demo mode (-jkzoneDemo or OPENJKDF2_JKZONE_DEMO=1): in JK1 mode, filter
// the lobby list to ONLY Demo rooms. When unset on retail JK1, list both
// retail and [Demo] rooms. Always 0 in MotS mode.
int stdComm_JKZone_IsDemoMode(void);
void stdComm_JKZone_SetDemoMode(int bDemo);

// Called while menus are up, so the lobby hears from us and our presence
// follows the player's name and game.
void stdComm_JKZone_Idle();

#endif // PLATFORM_JKZONE

#ifdef __cplusplus
}
#endif

#endif // _PLATFORM_NETWORKING_JKZONE_STDCOMM_JKZONE_H
