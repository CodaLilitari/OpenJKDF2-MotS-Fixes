#ifndef _PLATFORM_NETWORKING_JKZONE_UTIL_H
#define _PLATFORM_NETWORKING_JKZONE_UTIL_H

// Small helpers for the JK Zone connection (jediknight.zone, the lobby of the
// jkdf2mp browser build): hex, base64, SHA-1 (the WebSocket handshake),
// SHA-256 (map and mod fingerprints), UTF-8/UTF-16 and a millisecond clock.
// Written for this fork; no engine headers, so the probe tool and the tests
// build them on their own.

#include <stddef.h>
#include <stdint.h>
#include <string>

namespace jkzone {

uint64_t NowMs();
// The same steady clock in ms with its fraction, counted from the first time
// it's asked (as a browser's performance.now() counts from its page's start):
// the clock Hit what you see's times are on (stdComm_JKZone_Now).
double NowMsPrecise();

std::string ToHex(const void* pData, size_t len);
// Decodes exactly len bytes from the start of pHex. false on a bad digit or
// a string that's too short.
bool FromHex(const char* pHex, void* pOut, size_t len);
int HexNibble(char c);
bool IsHex(const std::string& s);

std::string Base64Encode(const void* pData, size_t len);
// false on characters outside the alphabet; padding is optional.
bool Base64Decode(const std::string& in, std::string& out);

void Sha1(const void* pData, size_t len, uint8_t out[20]);

struct Sha256
{
    uint32_t h[8];
    uint64_t total;
    uint8_t buf[64];
    size_t bufLen;

    Sha256();
    void Update(const void* pData, size_t len);
    void Final(uint8_t out[32]);
    static void Hash(const void* pData, size_t len, uint8_t out[32]);
};

// UTF-16 code units (char16_t, NUL-terminated or up to maxUnits) <-> UTF-8.
std::string Utf16ToUtf8(const uint16_t* pIn, size_t maxUnits);
// At most maxUnits-1 units and a NUL.
void Utf8ToUtf16(const std::string& in, uint16_t* pOut, size_t maxUnits);

// Random bytes for keys and ids (not for secrets that matter: the lobby
// hands out the seat keys that do).
void RandomBytes(void* pOut, size_t len);

} // namespace jkzone

#endif // _PLATFORM_NETWORKING_JKZONE_UTIL_H
