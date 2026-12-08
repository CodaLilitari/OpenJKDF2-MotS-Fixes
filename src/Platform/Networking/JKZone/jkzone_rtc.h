#ifndef _PLATFORM_NETWORKING_JKZONE_RTC_H
#define _PLATFORM_NETWORKING_JKZONE_RTC_H

// Direct WebRTC links for the JK Zone connection, as the browser build makes
// them (stdComm_WSRelay.c's net.peer): a joiner offers the host a peer
// connection with two pre-agreed data channels, "jk" (id 0, reliable and
// ordered) for game packets and "jk-map" (id 1) for map and mod downloads,
// and with the fast lane "jk-pos" (id 3, unordered, never resent) for
// position updates once both ends have said they have it ({"x": {"pos": 1}}).
// Offers, answers and ICE candidates go through the lobby as signal lines,
// base64 JSON: {"d": {"type", "sdp"}, "x": {...}} or {"c": {"candidate",
// "sdpMid", ...}}.
//
// Built with libdatachannel (PLATFORM_JKZONE_RTC). Without it every call
// here does nothing and packets go through the lobby.

#include <stddef.h>
#include <stdint.h>
#include <string>

namespace jkzone {
namespace rtc {

bool Built();

// A session starts or ends (hosting, or joining a host).
void Begin(bool isHost, uint32_t myId);
void End();

// Our id, once the seat says it.
void SetMyId(uint32_t myId);

// A joiner offers its host a link (now, or once the ICE servers it waits
// for have come).
void OfferHost();

// A signal line's JSON from player `from`.
void OnSignal(uint32_t from, const std::string& json);

// Sends a game packet (8-byte header included) over the link to `peer`.
// fast: over the fast lane with this sequence number when it's open.
// false if the link isn't up (the caller sends it through the lobby).
bool Send(uint32_t peer, const void* pData, size_t len, bool fast, uint32_t seq);

// A map/mod transfer frame over the "jk-map" channel.
bool SendMap(uint32_t peer, const void* pData, size_t len);
size_t MapBacklog(uint32_t peer);

bool Open(uint32_t peer);
bool FastOpen(uint32_t peer);
void Close(uint32_t peer);

// A line for the network log: each link's state.
std::string Describe();

} // namespace rtc
} // namespace jkzone

#endif // _PLATFORM_NETWORKING_JKZONE_RTC_H
