#include "jkzone_rtc.h"

#ifndef PLATFORM_JKZONE_RTC

// Built without WebRTC: every packet goes through the lobby.

namespace jkzone {
namespace rtc {

bool Built() { return false; }
void Begin(bool, uint32_t) {}
void End() {}
void SetMyId(uint32_t) {}
void OfferHost() {}
void OnSignal(uint32_t, const std::string&) {}
bool Send(uint32_t, const void*, size_t, bool, uint32_t) { return false; }
bool SendMap(uint32_t, const void*, size_t) { return false; }
size_t MapBacklog(uint32_t) { return 0; }
bool Open(uint32_t) { return false; }
bool FastOpen(uint32_t) { return false; }
void Close(uint32_t) {}
std::string Describe() { return "direct links: not in this build"; }

} // namespace rtc
} // namespace jkzone

#endif // !PLATFORM_JKZONE_RTC
