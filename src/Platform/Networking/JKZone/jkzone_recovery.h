#ifndef JKZONE_RECOVERY_H
#define JKZONE_RECOVERY_H

// The ordered "jk" channel is reliable only while the direct link survives.
// Match the optional x.got handshake in tristamus/OpenJKDF2#242. Each direction
// counts every ordered message, including a switch sent on the channel itself.
// Only the missing suffix can be replayed. Positions use a different policy.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace jkzone {
namespace rtc {
namespace recovery {

constexpr size_t MaxEntries = 8000;
constexpr size_t MaxBytes = 4 * 1024 * 1024;
constexpr uint64_t HistoryMs = 20000;
constexpr uint64_t WaitMs = 10000;

inline bool IsPosition(const void* bytes, size_t n)
{
    auto b = static_cast<const uint8_t*>(bytes);
    return n >= 16 && b[8] == 1 && !b[9] && !b[10] && !b[11];
}

inline bool IsPlayerPosition(const void* bytes, size_t n)
{
    // Eight bytes of envelope, four of DSS, then the position and head pitch,
    // with or without the time tail. A resend ID makes this an ordered event.
    return (n == 64 || n == 76 || n == 72 || n == 84) && IsPosition(bytes, n);
}

// A joiner's connection can carry traffic for other players. If one
// leaves, their old slot must not inherit either side of a forwarded event.
inline bool Mentions(const std::string& p, uint32_t id)
{
    if (p.size() < 8)
        return false;
    uint32_t from, to;
    std::memcpy(&from, p.data(), 4);
    std::memcpy(&to, p.data() + 4, 4);
    return from == id || to == id;
}

struct History
{
    struct Entry
    {
        uint32_t number;
        uint64_t at;
        std::string packet;
    };
    uint32_t sent = 0, received = 0;
    size_t bytes = 0;
    std::deque<Entry> kept;

    void Trim(uint64_t now)
    {
        while (!kept.empty() && (kept.size() > MaxEntries || bytes > MaxBytes || now - kept.front().at > HistoryMs))
        {
            bytes -= kept.front().packet.size();
            kept.pop_front();
        }
    }

    void Forget(uint32_t id)
    {
        kept.erase(std::remove_if(kept.begin(), kept.end(), [&](const Entry& e) {
            if (!Mentions(e.packet, id))
                return false;
            bytes -= e.packet.size();
            return true;
        }), kept.end());
    }

    void OnSend(const void* data, size_t len, uint64_t now, bool control = false)
    {
        ++sent;
        if (control || len > MaxBytes || IsPlayerPosition(data, len))
            return;
        kept.push_back({sent, now, std::string(static_cast<const char*>(data), len)});
        bytes += len;
        Trim(now);
    }
};

struct Wait
{
    History prior;
    uint32_t key;
    uint64_t started, nextReport;
    uint32_t remoteCount = 0;
    bool replied = false, reported = false;
    size_t bytes = 0;
    std::vector<std::string> waiting;

    Wait(History&& history, uint32_t linkKey, uint64_t now)
        : prior(std::move(history)), key(linkKey), started(now), nextReport(now)
    {
        prior.Trim(now);
    }

    bool Accept(uint32_t linkKey, uint32_t count, uint64_t now)
    {
        if (!key || linkKey != key || replied || count > prior.sent || now - started >= WaitMs)
            return false;
        replied = true;
        remoteCount = count;
        return true;
    }

    bool Hold(const void* data, size_t len)
    {
        if (waiting.size() >= MaxEntries || len > MaxBytes - bytes)
            return false;
        waiting.emplace_back(static_cast<const char*>(data), len);
        bytes += len;
        return true;
    }

    void Forget(uint32_t id)
    {
        prior.Forget(id);
        waiting.erase(std::remove_if(waiting.begin(), waiting.end(), [&](const std::string& p) {
            if (!Mentions(p, id))
                return false;
            bytes -= p.size();
            return true;
        }), waiting.end());
    }

    bool Due(uint64_t now) const
    {
        return (reported && replied) || now - started >= WaitMs || (!reported && now >= nextReport);
    }

    // Never guess what was lost. With no count by the deadline, release only
    // the new traffic. With a count, keep normal events in their original order
    // and the newest unnumbered position per (recipient, thing) across both lists.
    std::vector<std::string> Drain()
    {
        std::vector<std::string> out;
        out.reserve(waiting.size() + prior.kept.size());
        if (replied)
            for (auto& e : prior.kept)
                if (e.number > remoteCount)
                    out.emplace_back(std::move(e.packet));
        for (auto& p : waiting)
            out.emplace_back(std::move(p));

        std::set<std::pair<uint32_t, uint32_t>> seen;
        for (auto it = out.rbegin(); it != out.rend(); ++it)
        {
            if (!IsPosition(it->data(), it->size()))
                continue;
            uint32_t to, thing;
            std::memcpy(&to, it->data() + 4, 4);
            std::memcpy(&thing, it->data() + 12, 4);
            if (!seen.emplace(to, thing).second)
                it->clear();
        }
        out.erase(std::remove_if(out.begin(), out.end(), [](const std::string& p) { return p.empty(); }), out.end());
        return out;
    }
};

} // namespace recovery
} // namespace rtc
} // namespace jkzone

#endif
