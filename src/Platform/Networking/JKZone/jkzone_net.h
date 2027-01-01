#ifndef _PLATFORM_NETWORKING_JKZONE_NET_H
#define _PLATFORM_NETWORKING_JKZONE_NET_H

// The network side of the JK Zone connection: what the browser build's page
// does in JavaScript (tristamus/OpenJKDF2, stdComm_WSRelay.c's
// wsrelay_js_connect), here on a thread of its own so the lobby keeps hearing
// from us while a level loads.
//
//   - The game's WebSocket to the lobby (wss://jediknight.zone/relay?net=<n>&pw=1),
//     opened again if it drops: soon in a game, then taking our seat back
//     with rejoin/rehost; a while later outside one, so the player stays
//     counted.
//   - "hello <jk1|mots> <name>", the landing page's live counts and room
//     lists: who's online, and in which game.
//   - "ping" every 25 s (the lobby drops a socket that's quiet for 2 minutes).
//   - Game packets: u32 idFrom, u32 idTo, then the game's message. Over the
//     direct WebRTC link once it's up (jkzone_rtc.cpp), else through the
//     lobby, where a player's own position goes to each player at most every
//     200 ms, as the browser build sends it (the lobby's daily limit).
//   - The lobby's lines the engine doesn't need (ice, lobby, signal, seat,
//     pong) are taken here; the rest, and the packets, go to the engine in the
//     order they came (PopInbound).
//   - A second WebSocket, only while the in-game lobby screen is up, that
//     watches the lobby (the status: who's online, the rooms with their
//     players) and carries the room chat, as the site's room windows do. It
//     doesn't say hello, so it isn't counted as a second player.
//
// Thread-safe: every public call may come from the game's thread.

#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

namespace jkzone {

enum
{
    NET_CONNECTING = 0,
    NET_OPEN = 1,
    NET_CLOSED = 2,
};

// How a packet came.
enum
{
    VIA_RELAY = 0,
    VIA_DIRECT = 1,
};

struct InItem
{
    bool isText = false;
    std::string text;    // a lobby line
    std::string packet;  // a game packet, with its 8-byte header
    int via = VIA_RELAY;
    bool hasSeq = false; // came on the fast lane with this number
    uint32_t seq = 0;
};

struct NetStats
{
    uint64_t relaySent = 0, relayRecv = 0, relaySkipped = 0;
    uint64_t directSent = 0, directRecv = 0;
    uint64_t fastSent = 0, fastRecv = 0, fastOld = 0;
};

class Net
{
public:
    static Net& Get();

    // --- Settings (take effect on the next connect).
    void SetUrl(const std::string& lobbyUrl);  // wss://host/relay, ws://..., or a bare host
    std::string Url();
    void SetNetcode(int netcode);
    void SetCoopChannel(bool on);
    bool CoopChannel();
    void SetUserAgent(const std::string& ua);
    std::string UserAgent();
    void SetCaBundle(const std::string& pem);  // empty: the system's
    std::string CaBundle();
    void SetVerbose(bool on);
    bool Verbose();
    // The player's game and name for hello. Sent at once when connected and
    // whenever it changes.
    void SetPresence(bool mots, const std::string& nameUtf8);
    // WebRTC links on (when this build has them) or off: everything through
    // the lobby.
    void SetDirectLinks(bool on);
    bool DirectLinksBuilt();
    bool DirectLinksWanted();

    // --- The game's socket.
    // Opens it if it isn't open or opening (returns at once).
    void Connect();
    int State();
    // The game's socket is open (what the relay path needs).
    bool RelayOpen();
    // Waits up to ms for it to open. true once open.
    bool WaitOpen(int ms);
    // Closes it for good (until the next Connect).
    void Disconnect();
    // The reason the last connect failed, for the log.
    std::string LastError();

    bool SendText(const std::string& line);

    // A game in a room: host (id 1) or joiner. The seat comes with "seat";
    // a dropped socket then reconnects soon and takes it back.
    void BeginSession(bool isHost);
    void EndSession();
    bool InSession();
    bool IsHost();
    // Our id in the room: 1 as host, the seat's as joiner, 0 before.
    uint32_t MyId();
    int SeatRoom();
    // The entry a host gives rehost (hex, with its mod tail).
    void SetHostEntry(const std::string& entryHex);
    // What the lobby said it can do on connect ("links", "pw", "turn", "chat", ...).
    bool LobbyCan(const std::string& what);
    // Whether the lobby that sent the latest list checks passwords.
    bool ListCheckedPasswords();

    // A game packet (8-byte header included) for player `to` (1: the host).
    // ownPos: this player's own position update, which the lobby route
    // thins out and a link sends on its fast lane, numbered (seq, when the
    // host passes another player's on with its own number). Returns false if
    // it couldn't go anywhere.
    bool SendPacket(const void* pBytes, size_t len, uint32_t to, bool ownPos, bool hasSeq = false, uint32_t seq = 0);

    // When this player's own position update numbered seq went to player
    // `to` on a fast lane, on NowMsPrecise's clock, or -1 if it isn't one of
    // the last 256 (Hit what you see checks a claim that names it from then).
    double SeqSentAt(uint32_t to, uint32_t seq);

    // A frame as it is (8-byte header included) through the lobby, at most
    // 64 KiB: level and mod transfer frames.
    bool SendRelayRaw(const void* pBytes, size_t len);

    // The next lobby line or packet for the engine, in arrival order.
    bool PopInbound(InItem& out);
    void ClearInbound();

    // Whether the direct link to player id is up (always false without
    // WebRTC).
    bool DirectOpen(uint32_t id);
    // The host side of a joiner leaving: its links go.
    void ClosePeer(uint32_t id);

    NetStats Stats();

    // --- The watching socket (the in-game lobby screen).
    void PageOpen();
    void PageClose();
    bool PageIsOpen();
    bool PageSend(const std::string& line);
    // The next line from it.
    bool PagePop(std::string& line);

    // --- From the RTC side (jkzone_rtc.cpp).
    // A game packet (8-byte header, idFrom stamped) that came over a link.
    void RtcInbound(uint32_t fromPeer, const std::string& packet, bool fastLane, uint32_t seq);
    // A level or mod transfer frame over a link's "jk-map" channel.
    void RtcMapInbound(uint32_t fromPeer, const std::string& frame);
    void RtcSignal(uint32_t to, const std::string& jsonUtf8);
    void RtcLinkChanged(uint32_t peer, bool up);
    // The direct link to the host has dropped, so the lobby had better be there:
    // asks it now instead of at the next keepalive.
    void CheckLobby();
    // The link to `peer` (generation gen) came up: its switch goes through
    // the lobby after everything sent that way, then packets take the link.
    void RtcLinkUp(uint32_t peer, uint32_t gen);
    void RtcResume(uint32_t peer);
    std::string IceServersJson();
    // TURN credentials that haven't run out.
    bool HaveTurn();
    // Ask the lobby for TURN credentials (a game in a room).
    void AskIce();
    // Ask the lobby for this room's spectator feed token (when lobbyCan has "feed").
    void AskFeed();

    // Shut everything down (the game is exiting).
    void Shutdown();

    // The state behind it (jkzone_net.cpp).
    struct Impl;

private:
    bool SendPacketLocked(const void* pBytes, size_t len, uint32_t to, bool ownPos, bool hasSeq, uint32_t seq);
    Net();
    ~Net();
    Impl* m;
};

} // namespace jkzone

#endif // _PLATFORM_NETWORKING_JKZONE_NET_H
