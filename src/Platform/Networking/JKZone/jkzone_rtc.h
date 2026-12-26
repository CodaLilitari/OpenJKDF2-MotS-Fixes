#ifndef _PLATFORM_NETWORKING_JKZONE_RTC_H
#define _PLATFORM_NETWORKING_JKZONE_RTC_H

// Direct WebRTC links for the JK Zone connection, as the jkdf2mp browser build
// makes them (tristamus' OpenJKDF2 fork, src/Platform/Networking/WSRelay/
// stdComm_WSRelay.c, net.peer and what follows it; 0BSD):
//
//   - A joiner offers its host a peer connection with two pre-agreed data
//     channels, "jk" (id 0, reliable and ordered) for game packets and
//     "jk-map" (id 1) for level and mod downloads. Offers, answers and ICE
//     candidates go through the lobby as signal lines, base64 JSON:
//     {"d": {"type", "sdp"}, "x": {...}} or {"c": {"candidate", "sdpMid"}}.
//   - x says what each end has: "pos", the fast lane for position updates
//     (id 3, unordered, never resent; each update starts with a u32 sequence
//     number, and one older than the last taken from its sender is dropped),
//     and "sw", the switch: once the link is up, each end sends a switch frame
//     through the lobby after everything it sent that way, and everything
//     after over the link, and each holds what comes over the link until the
//     other's switch is in (3 s at most), so nothing arrives out of the order
//     it was sent. "k" is the link's key, which the switch carries.
//   - A switch frame is a game packet the engine never sees: idFrom, idTo,
//     then 4A 4C 00 00 (message id 0x4C4A, past DSS_MAX, no resend id), type
//     2, version 1, two zero bytes, the key (u32).
//   - With "got" and "sw" on both ends, type 3 carries the link key and a
//     u32 count of ordered packets received. This lets a survivor resend the
//     missing events over the lobby before sending new ones on that route.
//   - The host stamps idFrom on what comes over a link (it knows who's on the
//     other end) and passes on what's meant for another joiner, fast lane
//     updates with their own numbers.
//   - A joiner's link to its host is offered once it has TURN credentials
//     (2 s at most), and again after 1, 3, 9, 27 s, then every minute, if it
//     isn't up 15 s after an offer or drops.
//
//   - Both ends advertising "got" with "sw" exchange a type 3 receive count
//     on a dropped link. Missing ordered events go before new reliable traffic.
//     Player positions, the fast lane and map transfers are never replayed.
//
// Not here (the browser build has them, and only uses them with an end that
// says so): links between joiners, the measurements' channel ("ns") and the
// extra links for big transfers ("bulk").
//
// Built on libdatachannel's C API (lib/libdatachannel), which the game loads
// at runtime: without the library, or with PLATFORM_JKZONE_RTC off, every
// call here does nothing and packets go through the lobby.

#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

namespace jkzone {
namespace rtc {

// Compiled in (PLATFORM_JKZONE_RTC).
bool Built();
// The library loaded (tries once).
bool Available();
// Why it didn't, for the log.
std::string LoadError();

// A session starts or ends (hosting, or joining a host).
void Begin(bool isHost, uint32_t myId);
void End();

// Our id, once the seat says it.
void SetMyId(uint32_t myId);

// A joiner offers its host a link (once the TURN credentials it waits for
// have come, 2 s at most).
void OfferHost();

// A signal line's JSON from player `from`.
void OnSignal(uint32_t from, const std::string& json);

// A link frame that came through the lobby from a player (a switch or a receive count).
void OnRelayLinkFrame(uint32_t from, const void* pData, size_t len);

// Whether a packet (8-byte header included) is one of the links' own frames.
bool IsLinkFrame(const void* pData, size_t len);

// Sends a game packet (8-byte header included) over the link to `peer`.
// fast: on the fast lane with this sequence number, if it's open.
// If a link just dropped, new reliable packets may have to wait for its count.
enum class SendResult { Relay, Direct, Queued, Full };
SendResult Send(uint32_t peer, const void* pData, size_t len, bool fast, uint32_t seq);

// Called by Net with the send lock held, on the worker thread.
std::vector<std::string> Resume(uint32_t peer);

// A level or mod transfer frame over the "jk-map" channel.
bool SendMap(uint32_t peer, const void* pData, size_t len);
size_t MapBacklog(uint32_t peer);

// What waits to go over the link to `peer`, in bytes.
size_t Backlog(uint32_t peer);

// The link to `peer` is up and switched to: packets for it go over it.
bool Open(uint32_t peer);
bool FastOpen(uint32_t peer);
void Close(uint32_t peer);

// From the network thread, often: timers (offers, holds), and closing what
// went down.
void Tick();

// For Net::RtcLinkUp: the link to `peer` may carry packets now (called with
// Net's send lock held, after its switch went).
void MarkUsable(uint32_t peer, uint32_t gen);
// And a switch over the link itself, when the lobby is down.
bool SendRaw(uint32_t peer, const void* pData, size_t len);

// A line for the network log: each link's state.
std::string Describe();

// For Net::RtcLinkUp: whether the link (of generation gen) switches, and its
// key.
uint32_t PeerSwitchKey(uint32_t peer, uint32_t gen, bool* pSw);
// Our id in the room, as the session or the seat says it.
uint32_t MyId();

// The game is exiting: links closed, the worker stopped.
void Shutdown();

} // namespace rtc
} // namespace jkzone

#endif // _PLATFORM_NETWORKING_JKZONE_RTC_H
