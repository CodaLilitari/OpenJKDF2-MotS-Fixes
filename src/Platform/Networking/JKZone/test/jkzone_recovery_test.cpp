// Offline JK Zone drop recovery. No live peers or libdatachannel needed.
#include "../jkzone_recovery.h"

#include <cassert>
#include <cstdio>

namespace {
using namespace jkzone::rtc::recovery;
using std::string;
using Packets = std::vector<string>;

string Game(uint32_t from, uint32_t to, uint16_t type, uint16_t resend, uint32_t thing, size_t size = 24)
{
    string p(size, 0);
    std::memcpy(&p[0], &from, 4);
    std::memcpy(&p[4], &to, 4);
    std::memcpy(&p[8], &type, 2);
    std::memcpy(&p[10], &resend, 2);
    std::memcpy(&p[12], &thing, 4);
    return p;
}

const string picked = Game(1, 2, 22, 3, 1);
const string gate = Game(1, 2, 6, 4, 22);
const string after = Game(1, 2, 17, 5, 1);

void Record(History& h, const string& p, uint64_t when = 0)
{
    h.OnSend(p.data(), p.size(), when);
}

void Suffix()
{
    History h;
    Record(h, picked);
    h.OnSend(nullptr, 0, 0, true); // the fallback switch on the ordered channel
    for (size_t n : {64, 72, 76, 84})
    {
        auto pos = Game(1, 2, 1, 0, 12, n);
        assert(IsPlayerPosition(pos.data(), pos.size()));
        Record(h, pos);
    }
    Record(h, gate);
    assert(h.sent == 7 && h.kept.size() == 2);
    assert(h.bytes == picked.size() + gate.size());
    Wait w(std::move(h), 42, 100);
    assert(w.Due(100));
    w.reported = true;
    assert(!w.Due(101));
    assert(w.Hold(after.data(), after.size()));
    assert(!w.Accept(43, 1, 102) && !w.Accept(42, 8, 102));
    assert(w.Accept(42, 1, 103) && w.Due(103));
    assert(!w.Accept(42, 0, 104));
    assert((w.Drain() == Packets{gate, after}));
}

void Motion()
{
    History h;
    const auto old = Game(2, 3, 1, 0, 51);
    const auto other = Game(2, 4, 1, 0, 51);
    const auto numbered = Game(2, 3, 1, 45, 51, 64);
    auto newest = old;
    newest.back() = 3;
    Record(h, old);
    Record(h, other);
    Record(h, numbered);
    Record(h, gate);
    Wait w(std::move(h), 9, 100);
    assert(w.Hold(newest.data(), newest.size()));
    assert(w.Accept(9, 0, 101));
    assert((w.Drain() == Packets{other, numbered, gate, newest}));
}

void NoReport()
{
    History h;
    Record(h, picked);
    Wait w(std::move(h), 17, 100);
    assert(w.Hold(after.data(), after.size()));
    w.nextReport = 600;
    assert(!w.Due(599) && w.Due(600));
    w.reported = true;
    assert(!w.Due(99 + WaitMs) && w.Due(100 + WaitMs));
    assert(!w.Accept(17, 0, 100 + WaitMs));
    assert(w.Drain() == Packets{after}); // don't duplicate an unconfirmed pickup
}

void Roster()
{
    History h;
    const auto from3 = Game(3, 2, 17, 15, 3);
    const auto to3 = Game(2, 3, 17, 14, 3);
    Record(h, picked);
    Record(h, from3);
    Record(h, gate);
    h.Forget(3);
    assert(h.sent == 3 && h.kept.back().number == 3);
    Wait w(std::move(h), 9, 100);
    assert(w.Hold(to3.data(), to3.size()));
    assert(w.Hold(after.data(), after.size()));
    w.Forget(3);
    assert(w.bytes == after.size());
    assert(w.Accept(9, 2, 103));
    assert((w.Drain() == Packets{gate, after}));
}

void Limits()
{
    History h;
    for (size_t i = 0; i <= MaxEntries; ++i)
        Record(h, gate);
    assert(h.kept.size() == MaxEntries && h.kept.front().number == 2);
    Record(h, picked, HistoryMs + 1);
    assert(h.kept.size() == 1 && h.bytes == picked.size());
    const auto block = Game(1, 2, 7, 99, 23, 65536);
    for (size_t i = 0; i < MaxBytes / block.size(); ++i)
        Record(h, block, HistoryMs + 2);
    assert(h.bytes == MaxBytes);
    Wait w(std::move(h), 9, 2 * HistoryMs + 3);
    assert(w.prior.kept.empty());
    for (size_t i = 0; i < MaxBytes / block.size(); ++i)
        assert(w.Hold(block.data(), block.size()));
    assert(!w.Hold(gate.data(), gate.size()));
    w.Forget(2);
    assert(w.bytes == 0);
    for (size_t i = 0; i < MaxEntries; ++i)
        assert(w.Hold(picked.data(), picked.size()));
    assert(!w.Hold(gate.data(), gate.size()));
    assert(!IsPosition(nullptr, 0) && !IsPlayerPosition(nullptr, 0));
}
} // namespace

int main()
{
    Suffix();
    Motion();
    NoReport();
    Roster();
    Limits();
    std::puts("JK Zone ordered drop recovery, positions, timeout, departure and bounds passed.");
}
