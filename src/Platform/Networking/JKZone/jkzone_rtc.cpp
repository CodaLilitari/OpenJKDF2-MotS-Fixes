// Direct WebRTC links for the JK Zone connection (jkzone_rtc.h).

#include "jkzone_rtc.h"
#include "jkzone_recovery.h"
#include "jkzone_json.h"
#include "jkzone_net.h"
#include "jkzone_util.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <string>
#include <vector>

extern "C" void jkzone_LogLine(const char* pLine);

namespace jkzone {
namespace rtc {

// The links' own frames (jkzone_rtc.h): message id 0x4C4A, then type and
// version, two zero bytes, the key.
bool IsLinkFrame(const void* pData, size_t len)
{
    const uint8_t* b = (const uint8_t*)pData;
    return len >= 20 && b[8] == 0x4A && b[9] == 0x4C && b[10] == 0 && b[11] == 0;
}

} // namespace rtc
} // namespace jkzone

#ifndef PLATFORM_JKZONE_RTC

namespace jkzone {
namespace rtc {

bool Built() { return false; }
bool Available() { return false; }
std::string LoadError() { return "not in this build"; }
void Begin(bool, uint32_t) {}
void End() {}
void SetMyId(uint32_t) {}
void OfferHost() {}
void OnSignal(uint32_t, const std::string&) {}
void OnRelayLinkFrame(uint32_t, const void*, size_t) {}
SendResult Send(uint32_t, const void*, size_t, bool, uint32_t) { return SendResult::Relay; }
std::vector<std::string> Resume(uint32_t) { return {}; }
bool SendMap(uint32_t, const void*, size_t) { return false; }
size_t MapBacklog(uint32_t) { return 0; }
size_t Backlog(uint32_t) { return 0; }
bool Open(uint32_t) { return false; }
bool FastOpen(uint32_t) { return false; }
void Close(uint32_t) {}
void Tick() {}
void MarkUsable(uint32_t, uint32_t) {}
bool SendRaw(uint32_t, const void*, size_t) { return false; }
std::string Describe() { return "direct links: not in this build"; }
uint32_t PeerSwitchKey(uint32_t, uint32_t, bool* pSw) { *pSw = false; return 0; }
uint32_t MyId() { return 0; }
void Shutdown() {}

} // namespace rtc
} // namespace jkzone

#else // PLATFORM_JKZONE_RTC

// Only the declarations: the library is loaded at runtime.
#define RTC_STATIC
#include <rtc/rtc.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <limits.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

namespace jkzone {
namespace rtc {

static void Log(const char* fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    jkzone_LogLine(buf);
}

// ---------------------------------------------------------------------------
// The library

static struct Api
{
    bool tried = false, loaded = false;
    std::string error;
    decltype(&rtcInitLogger) fInitLogger = nullptr;
    decltype(&rtcCreatePeerConnection) fCreatePeerConnection = nullptr;
    decltype(&rtcClosePeerConnection) fClosePeerConnection = nullptr;
    decltype(&rtcDeletePeerConnection) fDeletePeerConnection = nullptr;
    decltype(&rtcDeleteDataChannel) fDeleteDataChannel = nullptr;
    decltype(&rtcSetUserPointer) fSetUserPointer = nullptr;
    decltype(&rtcSetLocalDescriptionCallback) fSetLocalDescriptionCallback = nullptr;
    decltype(&rtcSetLocalCandidateCallback) fSetLocalCandidateCallback = nullptr;
    decltype(&rtcSetStateChangeCallback) fSetStateChangeCallback = nullptr;
    decltype(&rtcSetLocalDescription) fSetLocalDescription = nullptr;
    decltype(&rtcSetRemoteDescription) fSetRemoteDescription = nullptr;
    decltype(&rtcAddRemoteCandidate) fAddRemoteCandidate = nullptr;
    decltype(&rtcCreateDataChannelEx) fCreateDataChannelEx = nullptr;
    decltype(&rtcSetOpenCallback) fSetOpenCallback = nullptr;
    decltype(&rtcSetClosedCallback) fSetClosedCallback = nullptr;
    decltype(&rtcSetMessageCallback) fSetMessageCallback = nullptr;
    decltype(&rtcSendMessage) fSendMessage = nullptr;
    decltype(&rtcGetBufferedAmount) fGetBufferedAmount = nullptr;
    decltype(&rtcGetSelectedCandidatePair) fGetSelectedCandidatePair = nullptr;
} A;

static void RTC_API LogCallback(rtcLogLevel level, const char* message)
{
    Log("JKZone: WebRTC: %s", message ? message : "");
}

#ifdef _WIN32
typedef HMODULE LibHandle;
static void* Sym(LibHandle h, const char* name) { return (void*)GetProcAddress(h, name); }
#else
typedef void* LibHandle;
static void* Sym(LibHandle h, const char* name) { return dlsym(h, name); }
#endif

// The folder the game (or the probe) runs from, with a separator at the end.
static std::string ExeDir()
{
    std::string path;
#ifdef _WIN32
    char buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameA(NULL, buf, sizeof(buf));
    if (n > 0 && n < sizeof(buf))
        path.assign(buf, n);
    size_t slash = path.find_last_of("\\/");
#elif defined(__APPLE__)
    char buf[PATH_MAX];
    uint32_t size = sizeof(buf);
    if (_NSGetExecutablePath(buf, &size) == 0)
        path = buf;
    size_t slash = path.find_last_of('/');
#else
    char buf[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0)
        path.assign(buf, (size_t)n);
    size_t slash = path.find_last_of('/');
#endif
    if (slash == std::string::npos)
        return "";
    return path.substr(0, slash + 1);
}

static bool Load()
{
    if (A.tried)
        return A.loaded;
    A.tried = true;

#ifdef _WIN32
    const char* names[] = {"libdatachannel.dll", "datachannel.dll"};
#elif defined(__APPLE__)
    const char* names[] = {"libdatachannel.dylib", "libdatachannel.0.dylib"};
#else
    const char* names[] = {"libdatachannel.so", "libdatachannel.so.0.24"};
#endif
    LibHandle h = NULL;
    std::string dir = ExeDir();
    for (const char* n : names)
    {
        std::string full = dir + n;
#ifdef _WIN32
        h = LoadLibraryA(full.c_str());
        if (!h)
            h = LoadLibraryA(n);
#else
        h = dlopen(full.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!h)
            h = dlopen(n, RTLD_NOW | RTLD_LOCAL);
#endif
        if (h)
            break;
    }
    if (!h)
    {
        A.error = std::string("no ") + names[0] + " next to the game";
        return false;
    }

    bool ok = true;
#define JKZ_SYM(field, name) \
    do { A.field = (decltype(A.field))Sym(h, name); if (!A.field) { ok = false; A.error = std::string("it has no ") + name; } } while (0)
    JKZ_SYM(fInitLogger, "rtcInitLogger");
    JKZ_SYM(fCreatePeerConnection, "rtcCreatePeerConnection");
    JKZ_SYM(fClosePeerConnection, "rtcClosePeerConnection");
    JKZ_SYM(fDeletePeerConnection, "rtcDeletePeerConnection");
    JKZ_SYM(fDeleteDataChannel, "rtcDeleteDataChannel");
    JKZ_SYM(fSetUserPointer, "rtcSetUserPointer");
    JKZ_SYM(fSetLocalDescriptionCallback, "rtcSetLocalDescriptionCallback");
    JKZ_SYM(fSetLocalCandidateCallback, "rtcSetLocalCandidateCallback");
    JKZ_SYM(fSetStateChangeCallback, "rtcSetStateChangeCallback");
    JKZ_SYM(fSetLocalDescription, "rtcSetLocalDescription");
    JKZ_SYM(fSetRemoteDescription, "rtcSetRemoteDescription");
    JKZ_SYM(fAddRemoteCandidate, "rtcAddRemoteCandidate");
    JKZ_SYM(fCreateDataChannelEx, "rtcCreateDataChannelEx");
    JKZ_SYM(fSetOpenCallback, "rtcSetOpenCallback");
    JKZ_SYM(fSetClosedCallback, "rtcSetClosedCallback");
    JKZ_SYM(fSetMessageCallback, "rtcSetMessageCallback");
    JKZ_SYM(fSendMessage, "rtcSendMessage");
    JKZ_SYM(fGetBufferedAmount, "rtcGetBufferedAmount");
    JKZ_SYM(fGetSelectedCandidatePair, "rtcGetSelectedCandidatePair");
#undef JKZ_SYM
    if (!ok)
        return false;

    A.fInitLogger(Net::Get().Verbose() ? RTC_LOG_INFO : RTC_LOG_WARNING, LogCallback);
    A.loaded = true;
    Log("JKZone: WebRTC library loaded; direct links on");
    return true;
}

bool Built() { return true; }

bool Available()
{
    return Load();
}

std::string LoadError()
{
    Load();
    return A.loaded ? "" : A.error;
}

// ---------------------------------------------------------------------------
// The links

namespace {

const uint8_t kLinkSwitch = 2;
const uint8_t kLinkGot = 3;
const uint64_t kHoldMs = 3000;
const uint64_t kUpWithinMs = 15000;
const uint64_t kTurnWaitMs = 2000;
const uint64_t kHostRetryMs[] = {1000, 3000, 9000, 27000, 60000};
// A fast lane update behind this much unsent data would be stale on arrival.
const int kFastBacklog = 4096;

struct Peer
{
    uint32_t id = 0;
    uint32_t gen = 0;
    int pc = -1, dc = -1, mc = -1, pos = -1;
    int pcState = RTC_NEW;
    bool dcOpen = false, dcClosed = false;
    bool open = false, wasUp = false;
    bool usable = false;          // open, and switched to where both switch
    bool sw = false, gotSwitch = false;
    bool posOpen = false;
    uint32_t key = 0;
    std::string extras;           // our "x" for the offer or answer
    std::deque<std::string> held; // over the link before the other's switch
    uint64_t holdSince = 0;
    uint64_t offeredAt = 0;
    bool offerer = false;
    bool counts = false;
    bool failedSend = false;
    recovery::History history;

    bool CanRecover() const { return counts && sw && key && wasUp; }
};

// What libdatachannel's callbacks hand the worker (they only queue: the
// library may call one back from inside a call made with our lock held).
enum
{
    EV_DESCRIPTION = 1,
    EV_CANDIDATE,
    EV_STATE,
    EV_DC_OPEN,
    EV_DC_CLOSED,
    EV_DC_MESSAGE,
    EV_MAP_MESSAGE,
    EV_POS_OPEN,
    EV_POS_MESSAGE,
    EV_SIGNAL,          // from the lobby (Net's thread)
    EV_RELAY_LINK,      // a link frame through the lobby
};

struct Ev
{
    int kind = 0;
    void* token = nullptr;
    int id = -1;          // the pc or channel
    int state = 0;
    uint32_t from = 0;
    std::string a, b;
};

// libdatachannel tracks channel handles separately from their peer. Forget
// both kinds on every reconnect, including a failed, partially opened link.
struct Retired
{
    int pc, dc, mc, pos;

    void Dispose() const
    {
        A.fClosePeerConnection(pc);
        for (int ch : {dc, mc, pos})
            if (ch >= 0)
                A.fDeleteDataChannel(ch);
        A.fDeletePeerConnection(pc);
    }
};

struct State
{
    std::mutex lock;      // the state below; never held while calling Net
    std::mutex deliver;   // the worker's: what goes to Net goes in order

    std::mutex qlock;     // the queue; held only to push or take
    std::condition_variable qcv;
    std::deque<Ev> q;
    std::thread worker;
    bool workerQuit = false;
    bool session = false, isHost = false;
    std::atomic<uint32_t> myId{0};
    uint32_t nextGen = 1;
    std::map<uint32_t, std::unique_ptr<Peer>> peers;
    std::vector<Retired> toDelete;
    std::map<uint32_t, recovery::Wait> waiting;

    bool wantHostOffer = false;
    uint64_t hostOfferAskedAt = 0;
    uint64_t hostRetryAt = 0;
    int hostTries = 0;

    // fast lane: (from << 32 | to) -> last number taken and when
    std::map<uint64_t, std::pair<uint32_t, uint64_t>> seqFrom;
} S;

// What a callback found to do once the lock is let go.
struct Out
{
    std::vector<std::pair<uint32_t, std::string>> signals;
    struct Delivery
    {
        uint32_t from;
        std::string data;
        bool fast;
        uint32_t seq;
        bool map;
    };
    std::vector<Delivery> deliveries;
    std::vector<std::pair<uint32_t, uint32_t>> linkUps;   // (peer, gen) to switch to
    std::vector<std::pair<uint32_t, bool>> events;        // (peer, up) for the log
    std::vector<std::string> notes;
    std::vector<uint32_t> resume;
};

void* Token(uint32_t id, uint32_t gen)
{
    return (void*)(uintptr_t)(((uint64_t)gen << 16) | (id & 0xFFFF));
}

Peer* FromToken(void* ptr)
{
    uint64_t t = (uint64_t)(uintptr_t)ptr;
    uint32_t id = (uint32_t)(t & 0xFFFF), gen = (uint32_t)(t >> 16);
    auto it = S.peers.find(id);
    if (it == S.peers.end() || it->second->gen != gen)
        return nullptr;
    return it->second.get();
}

std::string Pct(const std::string& s)
{
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s)
    {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
            out += (char)c;
        else
        {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

// The lobby's iceServers list as libdatachannel's URLs: STUN, and TURN over
// UDP (libjuice has no TCP or TLS relays), not on port 53.
std::vector<std::string> IceUrls()
{
    std::vector<std::string> out;
    json::Value v;
    if (!json::Parse(Net::Get().IceServersJson(), v) || !v.IsArr())
        return out;
    for (size_t i = 0; i < v.Size(); i++)
    {
        const json::Value& s = v[i];
        std::vector<std::string> urls;
        if (s["urls"].IsStr())
            urls.push_back(s["urls"].Str());
        for (size_t j = 0; j < s["urls"].Size(); j++)
            urls.push_back(s["urls"][j].Str());
        if (s["url"].IsStr())
            urls.push_back(s["url"].Str());
        std::string user = s["username"].Str(), cred = s["credential"].Str();
        for (const std::string& u : urls)
        {
            size_t colon = u.find(':');
            if (colon == std::string::npos)
                continue;
            std::string scheme = u.substr(0, colon), rest = u.substr(colon + 1);
            if (rest.find(":53?") != std::string::npos || (rest.size() > 3 && rest.compare(rest.size() - 3, 3, ":53") == 0))
                continue;
            if (scheme == "stun")
                out.push_back(u);
            else if (scheme == "turn" && rest.find("transport=tcp") == std::string::npos)
                out.push_back("turn:" + Pct(user) + ":" + Pct(cred) + "@" + rest);
        }
    }
    return out;
}

// Does what the worker found to do, with only the delivery lock held, so
// what goes to Net goes in order.
void Flush(Out& out)
{
    for (auto& n : out.notes)
        jkzone_LogLine(n.c_str());
    for (auto& e : out.events)
        Net::Get().RtcLinkChanged(e.first, e.second);
    for (auto& sg : out.signals)
        Net::Get().RtcSignal(sg.first, sg.second);
    for (auto peer : out.resume)
        Net::Get().RtcResume(peer);
    for (auto& l : out.linkUps)
        Net::Get().RtcLinkUp(l.first, l.second);
    for (auto& d : out.deliveries)
    {
        if (d.map)
            Net::Get().RtcMapInbound(d.from, d.data);
        else
            Net::Get().RtcInbound(d.from, d.data, d.fast, d.seq);
    }
}

// ---------------------------------------------------------------------------
// libdatachannel's callbacks: they only queue for the worker.

void Push(Ev&& ev)
{
    {
        std::lock_guard<std::mutex> g(S.qlock);
        if (S.workerQuit)
            return;
        S.q.push_back(std::move(ev));
    }
    S.qcv.notify_one();
}

void RTC_API CbDescription(int pc, const char* sdp, const char* type, void* ptr)
{
    Ev e;
    e.kind = EV_DESCRIPTION;
    e.token = ptr;
    e.id = pc;
    e.a = sdp ? sdp : "";
    e.b = type ? type : "";
    Push(std::move(e));
}

void RTC_API CbCandidate(int pc, const char* cand, const char* mid, void* ptr)
{
    Ev e;
    e.kind = EV_CANDIDATE;
    e.token = ptr;
    e.id = pc;
    e.a = cand ? cand : "";
    e.b = mid ? mid : "";
    Push(std::move(e));
}

void RTC_API CbState(int pc, rtcState state, void* ptr)
{
    Ev e;
    e.kind = EV_STATE;
    e.token = ptr;
    e.id = pc;
    e.state = (int)state;
    Push(std::move(e));
}

void RTC_API CbDcOpen(int id, void* ptr)
{
    Ev e;
    e.kind = EV_DC_OPEN;
    e.token = ptr;
    e.id = id;
    Push(std::move(e));
}

void RTC_API CbDcClosed(int id, void* ptr)
{
    Ev e;
    e.kind = EV_DC_CLOSED;
    e.token = ptr;
    e.id = id;
    Push(std::move(e));
}

void RTC_API CbDcMessage(int id, const char* message, int size, void* ptr)
{
    if (size < 8 || !message)
        return; // text (size < 0) or too short for a packet
    Ev e;
    e.kind = EV_DC_MESSAGE;
    e.token = ptr;
    e.id = id;
    e.a.assign(message, (size_t)size);
    Push(std::move(e));
}

void RTC_API CbMapMessage(int id, const char* message, int size, void* ptr)
{
    if (size < 8 || !message)
        return;
    Ev e;
    e.kind = EV_MAP_MESSAGE;
    e.token = ptr;
    e.id = id;
    e.a.assign(message, (size_t)size);
    Push(std::move(e));
}

void RTC_API CbPosOpen(int id, void* ptr)
{
    Ev e;
    e.kind = EV_POS_OPEN;
    e.token = ptr;
    e.id = id;
    Push(std::move(e));
}

void RTC_API CbPosMessage(int id, const char* message, int size, void* ptr)
{
    if (size < 12 || !message)
        return;
    Ev e;
    e.kind = EV_POS_MESSAGE;
    e.token = ptr;
    e.id = id;
    e.a.assign(message, (size_t)size);
    Push(std::move(e));
}

// ---------------------------------------------------------------------------
// The worker's side, with S.lock held.

int NewChannel(Peer* p, const char* label, uint16_t stream, bool fast)
{
    rtcDataChannelInit init;
    memset(&init, 0, sizeof(init));
    init.negotiated = true;
    init.manualStream = true;
    init.stream = stream;
    if (fast)
    {
        init.reliability.unordered = true;
        init.reliability.unreliable = true;
        init.reliability.maxRetransmits = 0;
    }
    int ch = A.fCreateDataChannelEx(p->pc, label, &init);
    if (ch < 0)
        return -1;
    A.fSetUserPointer(ch, Token(p->id, p->gen));
    return ch;
}

void BeginRecovery(Peer* p)
{
    if (p->CanRecover() && !S.waiting.count(p->id))
        S.waiting.emplace(p->id, recovery::Wait(std::move(p->history), p->key, NowMs()));
}

void ClosePeerLocked(uint32_t id, Out& out, const char* why, bool dropped = false)
{
    auto it = S.peers.find(id);
    if (it == S.peers.end())
        return;
    Peer* p = it->second.get();
    if (dropped)
        BeginRecovery(p);
    // What came over it and waited for its switch is taken now.
    for (std::string& d : p->held)
        out.deliveries.push_back({id, std::move(d), false, 0, false});
    p->held.clear();
    if (p->pc >= 0)
        S.toDelete.push_back({p->pc, p->dc, p->mc, p->pos});
    if (p->wasUp && why)
        out.notes.push_back("JKZone: direct link to player " + std::to_string(id) + " is down (" + why + "), using the lobby");
    S.peers.erase(it);
}

Peer* NewPeer(uint32_t id, Out& out)
{
    ClosePeerLocked(id, out, nullptr, true);

    std::vector<std::string> urls = IceUrls();
    std::vector<const char*> ptrs;
    for (auto& u : urls)
        ptrs.push_back(u.c_str());
    rtcConfiguration config;
    memset(&config, 0, sizeof(config));
    config.iceServers = ptrs.empty() ? NULL : ptrs.data();
    config.iceServersCount = (int)ptrs.size();
    config.disableAutoNegotiation = true;
    int pc = A.fCreatePeerConnection(&config);
    if (pc < 0)
    {
        out.notes.push_back("JKZone: WebRTC couldn't make a link to player " + std::to_string(id));
        return nullptr;
    }

    std::unique_ptr<Peer> up(new Peer());
    Peer* p = up.get();
    p->id = id;
    // The low 16 bits of Token are the player ID. Do not OR the low
    // generation bit with 1: that assigned the same tag to adjacent links.
    constexpr uint32_t mask = sizeof(uintptr_t) > 4 ? 0xFFFFFFu : 0xFFFFu;
    do
        p->gen = S.nextGen++ & mask;
    while (!p->gen);
    p->pc = pc;
    S.peers[id] = std::move(up);

    A.fSetUserPointer(pc, Token(id, p->gen));
    A.fSetLocalDescriptionCallback(pc, CbDescription);
    A.fSetLocalCandidateCallback(pc, CbCandidate);
    A.fSetStateChangeCallback(pc, CbState);

    p->dc = NewChannel(p, "jk", 0, false);
    p->mc = NewChannel(p, "jk-map", 1, false);
    if (p->dc >= 0)
    {
        A.fSetOpenCallback(p->dc, CbDcOpen);
        A.fSetClosedCallback(p->dc, CbDcClosed);
        A.fSetMessageCallback(p->dc, CbDcMessage);
    }
    if (p->mc >= 0)
        A.fSetMessageCallback(p->mc, CbMapMessage);
    if (p->dc < 0 || p->mc < 0)
    {
        ClosePeerLocked(id, out, nullptr);
        out.notes.push_back("JKZone: WebRTC couldn't make the data channels to player " + std::to_string(id));
        return nullptr;
    }
    return p;
}

// What this game adds to its offer or answer (net.extras): the fast lane
// the switch and the ordered receive count on loss.
std::string Extras(uint32_t key)
{
    std::string x = "{\"pos\":1,\"sw\":1,\"got\":1";
    if (key)
        x += ",\"k\":" + std::to_string(key);
    return x + "}";
}

// The other end said what it has (net.extraChannels).
void ExtraChannels(Peer* p, const json::Value& x)
{
    if (x["pos"].Bool() && p->pos < 0)
    {
        p->pos = NewChannel(p, "jk-pos", 3, true);
        if (p->pos >= 0)
        {
            A.fSetOpenCallback(p->pos, CbPosOpen);
            A.fSetMessageCallback(p->pos, CbPosMessage);
        }
    }
    p->counts = x["got"].Bool();
    if (x["sw"].Bool())
        p->sw = true;
}

void Offer(uint32_t id, Out& out)
{
    Peer* p = NewPeer(id, out);
    if (!p)
        return;
    p->offerer = true;
    uint32_t key = 0;
    while (!key)
        RandomBytes(&key, sizeof(key));
    p->key = key;
    p->extras = Extras(key);
    p->offeredAt = NowMs();
    if (A.fSetLocalDescription(p->pc, "offer") < 0)
        out.notes.push_back("JKZone: WebRTC offer to player " + std::to_string(id) + " failed, using the lobby");
    else
        out.notes.push_back("JKZone: offering player " + std::to_string(id) + " a direct link");
}

// A joiner's link to the host went down or never came up: closed, and
// offered again after a while (net.hostLinkDown).
void HostLinkDownLocked(const char* why, Out& out)
{
    ClosePeerLocked(1, out, why, true);
    Net::Get().CheckLobby();
    int n = S.hostTries < 4 ? S.hostTries : 4;
    uint64_t wait = kHostRetryMs[n];
    S.hostTries++;
    S.hostRetryAt = NowMs() + wait;
    out.notes.push_back(std::string("JKZone: direct link to the host isn't up (") + why + "); using the lobby, offering a new one in " +
                        std::to_string(wait / 1000) + " s");
}

// Whether what came over the link before the other's switch may still be
// on its way the other way, through the lobby (net.otherWayUp).
bool OtherWayUp()
{
    return Net::Get().RelayOpen();
}

// The state of link p after any change (net.peer's update).
void Update(Peer* p, Out& out)
{
    bool was = p->open;
    bool pcBad = p->pcState == RTC_DISCONNECTED || p->pcState == RTC_FAILED || p->pcState == RTC_CLOSED;
    p->open = p->dcOpen && !pcBad;
    bool gone = p->pcState == RTC_FAILED || p->pcState == RTC_CLOSED || p->dcClosed;

    if (p->open && !was)
    {
        p->wasUp = true;
        if (p->id == 1)
            S.hostTries = 0;
        out.events.emplace_back(p->id, true);
        // Net sends the switch through the lobby, after what went that way,
        // then lets packets onto the link (MarkUsable).
        out.linkUps.emplace_back(p->id, p->gen);
    }
    else if (!p->open && (p->sw ? (was || gone) : (gone && !p->wasUp)))
    {
        // Where both ends switch, a link that drops is closed at once, so
        // nothing on it comes in after what then goes through the lobby. One
        // that never came up carried nothing.
        const char* why = gone ? "it failed" : "it dropped";
        if (!S.isHost && p->id == 1)
            HostLinkDownLocked(why, out);
        else
            ClosePeerLocked(p->id, out, why, true);
    }
    else if (!p->open && was)
    {
        p->usable = false;
        out.events.emplace_back(p->id, false);
    }
}

void Release(Peer* p, Out& out)
{
    if (p->gotSwitch)
        return;
    p->gotSwitch = true;
    for (std::string& d : p->held)
        out.deliveries.push_back({p->id, std::move(d), false, 0, false});
    p->held.clear();
}

// A packet over link p (net.takePeerPacket), before it goes to Net.
void TakeLinkPacket(Peer* p, std::string data, bool fast, uint32_t seq, Out& out)
{
    if (!fast && p->sw && !p->gotSwitch)
    {
        // Its own switch, sent over the link because the lobby was down.
        if (IsLinkFrame(data.data(), data.size()))
        {
            const uint8_t* b = (const uint8_t*)data.data();
            uint32_t to, key;
            memcpy(&to, b + 4, 4);
            memcpy(&key, b + 16, 4);
            if (b[12] == kLinkSwitch && b[13] == 1 && to == S.myId && p->key && key == p->key)
            {
                Release(p, out);
                return;
            }
        }
        if (OtherWayUp())
        {
            if (p->held.empty())
                p->holdSince = NowMs();
            p->held.push_back(std::move(data));
            return;
        }
        // Nothing can come the other way now.
        p->gotSwitch = true;
    }
    out.deliveries.push_back({p->id, std::move(data), fast, seq, false});
}

// Whether a fast lane update from `from` to `to` is newer than the last one
// taken (net.freshPos). A number far behind, or one after a second of
// nothing, means the sender started over.
bool FreshPos(uint32_t from, uint32_t to, uint32_t seq)
{
    uint64_t key = ((uint64_t)from << 32) | to;
    uint64_t now = NowMs();
    auto it = S.seqFrom.find(key);
    if (it != S.seqFrom.end() && now - it->second.second < 1000)
    {
        int32_t ahead = (int32_t)(seq - it->second.first);
        if (ahead <= 0 && ahead > -1000)
            return false;
    }
    S.seqFrom[key] = std::make_pair(seq, now);
    return true;
}

// A game packet that came over link p: the host knows who is on the other
// end, so it stamps idFrom; a joiner's only link is to its host, which
// stamped what it passes on.
void Stamp(uint32_t id, std::string& data)
{
    if (S.isHost || id != 1)
        memcpy(&data[0], &id, 4);
}

void HandleSignal(uint32_t from, const std::string& text, Out& out)
{
    json::Value v;
    if (!json::Parse(text, v) || !v.IsObj() || !S.session)
        return;
    // Extra links for big transfers: not taken here (we never say "bulk").
    if (v.Has("b"))
        return;
    const json::Value& desc = v["d"];
    if (desc.IsObj() && desc["type"].Str() == "offer")
    {
        // A host answers its joiners. (A joiner takes no offers: links
        // between joiners aren't made here.)
        if (!S.isHost || from < 2)
            return;
        Peer* p = NewPeer(from, out);
        if (!p)
            return;
        p->key = (uint32_t)v["x"]["k"].Num(0);
        ExtraChannels(p, v["x"]);
        p->extras = Extras(0);
        if (A.fSetRemoteDescription(p->pc, desc["sdp"].Str().c_str(), "offer") < 0 ||
            A.fSetLocalDescription(p->pc, "answer") < 0)
            out.notes.push_back("JKZone: WebRTC answer to player " + std::to_string(from) + " failed, using the lobby");
        else
            out.notes.push_back("JKZone: answering player " + std::to_string(from) + "'s offer of a direct link");
    }
    else if (desc.IsObj())
    {
        auto it = S.peers.find(from);
        if (it == S.peers.end())
            return;
        Peer* p = it->second.get();
        ExtraChannels(p, v["x"]);
        if (A.fSetRemoteDescription(p->pc, desc["sdp"].Str().c_str(), desc["type"].Str().c_str()) < 0)
            out.notes.push_back("JKZone: WebRTC answer from player " + std::to_string(from) + " rejected");
    }
    else if (v["c"].IsObj())
    {
        auto it = S.peers.find(from);
        std::string cand = v["c"]["candidate"].Str();
        if (it != S.peers.end() && !cand.empty())
            A.fAddRemoteCandidate(it->second->pc, cand.c_str(), v["c"]["sdpMid"].Str("0").c_str());
    }
}

void HandleEvent(Ev& e, Out& out)
{
    if (e.kind == EV_SIGNAL)
    {
        HandleSignal(e.from, e.a, out);
        return;
    }
    if (e.kind == EV_RELAY_LINK)
    {
        // The relay supplies the sender. Only the negotiated link key can
        // switch or finish a pending handover for that sender.
        const uint8_t* b = (const uint8_t*)e.a.data();
        uint32_t key;
        memcpy(&key, b + 16, 4);
        if (b[13] != 1 || !key || !S.session)
            return;
        auto it = S.peers.find(e.from);
        if (b[12] == kLinkGot && e.a.size() == 24)
        {
            uint32_t to, count;
            memcpy(&to, b + 4, 4);
            memcpy(&count, b + 20, 4);
            if (to != S.myId || e.from == S.myId)
                return;
            // The other end may have noticed the loss first. A late report
            // for the old key must never tear down a replacement link.
            if (it != S.peers.end() && it->second->key == key && it->second->CanRecover()
                && !it->second->failedSend && count <= it->second->history.sent)
            {
                const char* reason = "dropped at the other end";
                if (!S.isHost && e.from == 1)
                    HostLinkDownLocked(reason, out);
                else
                    ClosePeerLocked(e.from, out, reason, true);
            }
            auto w = S.waiting.find(e.from);
            if (w != S.waiting.end())
                w->second.Accept(key, count, NowMs());
            return;
        }
        if (b[12] != kLinkSwitch)
            return;
        if (it != S.peers.end() && it->second->sw && it->second->key == key)
            Release(it->second.get(), out);
        return;
    }

    Peer* p = FromToken(e.token);
    if (!p)
        return;
    switch (e.kind)
    {
        case EV_DESCRIPTION:
        {
            if (p->pc != e.id)
                return;
            std::string body = "{\"d\":{\"type\":" + json::Quote(e.b) + ",\"sdp\":" + json::Quote(e.a) + "}";
            if (!p->extras.empty())
                body += ",\"x\":" + p->extras;
            body += "}";
            out.signals.emplace_back(p->id, body);
            break;
        }
        case EV_CANDIDATE:
        {
            if (p->pc != e.id)
                return;
            std::string c = e.a;
            if (c.compare(0, 2, "a=") == 0)
                c = c.substr(2);
            if (c.empty())
                return;
            out.signals.emplace_back(p->id, "{\"c\":{\"candidate\":" + json::Quote(c) + ",\"sdpMid\":" +
                                                json::Quote(e.b.empty() ? "0" : e.b) + ",\"sdpMLineIndex\":0}}");
            break;
        }
        case EV_STATE:
            if (p->pc != e.id)
                return;
            p->pcState = e.state;
            Update(p, out);
            break;
        case EV_DC_OPEN:
            if (p->dc != e.id)
                return;
            p->dcOpen = true;
            Update(p, out);
            break;
        case EV_DC_CLOSED:
            if (p->dc != e.id)
                return;
            p->dcOpen = false;
            p->dcClosed = true;
            Update(p, out);
            break;
        case EV_DC_MESSAGE:
            if (p->dc != e.id || p->failedSend)
                return;
            ++p->history.received;
            Stamp(p->id, e.a);
            TakeLinkPacket(p, std::move(e.a), false, 0, out);
            break;
        case EV_MAP_MESSAGE:
            if (p->mc != e.id)
                return;
            Stamp(p->id, e.a);
            out.deliveries.push_back({p->id, std::move(e.a), false, 0, true});
            break;
        case EV_POS_OPEN:
            if (p->pos == e.id)
                p->posOpen = true;
            break;
        case EV_POS_MESSAGE:
        {
            if (p->pos != e.id)
                return;
            // A sequence number, then the packet as the reliable channel has it.
            uint32_t seq;
            memcpy(&seq, e.a.data(), 4);
            std::string data = e.a.substr(4);
            Stamp(p->id, data);
            uint32_t from, to;
            memcpy(&from, data.data(), 4);
            memcpy(&to, data.data() + 4, 4);
            if (FreshPos(from, to, seq))
                TakeLinkPacket(p, std::move(data), true, seq, out);
            break;
        }
    }
}

// Timers: the joiner's offer and its retries, and holds that waited long
// enough.
void Timers(Out& out)
{
    uint64_t now = NowMs();
    for (const auto& kv : S.waiting)
        if (kv.second.Due(now))
            out.resume.push_back(kv.first);
    if (S.session && !S.isHost && !S.waiting.count(1))
    {
        if (S.wantHostOffer && !S.peers.count(1))
        {
            bool turnDue = Net::Get().LobbyCan("turn") && !Net::Get().HaveTurn();
            if (!turnDue || (now >= S.hostOfferAskedAt && now - S.hostOfferAskedAt >= kTurnWaitMs))
            {
                S.wantHostOffer = false;
                Offer(1, out);
                now = NowMs();
            }
        }
        auto it = S.peers.find(1);
        if (it != S.peers.end() && !it->second->wasUp && it->second->offeredAt &&
            now > it->second->offeredAt && now - it->second->offeredAt > kUpWithinMs)
            HostLinkDownLocked("not up after 15 s", out);
        if (S.hostRetryAt && now >= S.hostRetryAt && !S.peers.count(1))
        {
            S.hostRetryAt = 0;
            S.wantHostOffer = true;
            S.hostOfferAskedAt = now;
        }
    }

    bool otherWay = OtherWayUp();
    for (auto& kv : S.peers)
    {
        Peer* p = kv.second.get();
        if (!p->sw || p->gotSwitch)
            continue;
        if (!otherWay)
            Release(p, out);
        else if (!p->held.empty() && now > p->holdSince && now - p->holdSince > kHoldMs)
        {
            out.notes.push_back("JKZone: no switch from player " + std::to_string(p->id) + " after 3 s, taking what came over the link");
            Release(p, out);
        }
    }
}

void WorkerMain()
{
    for (;;)
    {
        std::deque<Ev> evs;
        {
            std::unique_lock<std::mutex> g(S.qlock);
            S.qcv.wait_for(g, std::chrono::milliseconds(50), [] { return S.workerQuit || !S.q.empty(); });
            if (S.workerQuit)
                break;
            evs.swap(S.q);
        }

        std::vector<Retired> dead;
        {
            Out out;
            std::lock_guard<std::mutex> d(S.deliver);
            {
                std::lock_guard<std::mutex> g(S.lock);
                for (Ev& e : evs)
                    HandleEvent(e, out);
                Timers(out);
                dead.swap(S.toDelete);
            }
            Flush(out);
        }
        // Closing can call the channels back. Hold neither lock here.
        for (const auto& link : dead)
            link.Dispose();
    }
}

void EnsureWorker()
{
    std::lock_guard<std::mutex> g(S.qlock);
    if (!S.worker.joinable())
    {
        S.workerQuit = false;
        S.worker = std::thread(WorkerMain);
    }
}

} // namespace

// ---------------------------------------------------------------------------

void Begin(bool isHost, uint32_t myId)
{
    bool wanted = Net::Get().DirectLinksWanted();
    if (wanted && !Load())
        Log("JKZone: direct links off (%s); packets go through the lobby", A.error.c_str());
    if (!A.loaded)
        return;
    EnsureWorker();
    Out out;
    std::lock_guard<std::mutex> d(S.deliver);
    {
        std::lock_guard<std::mutex> g(S.lock);
        std::vector<uint32_t> ids;
        for (auto& kv : S.peers)
            ids.push_back(kv.first);
        for (uint32_t id : ids)
            ClosePeerLocked(id, out, nullptr);
        out.deliveries.clear();
        S.session = wanted;
        S.isHost = isHost;
        S.myId = myId;
        S.wantHostOffer = false;
        S.hostRetryAt = 0;
        S.hostTries = 0;
        S.seqFrom.clear();
        S.waiting.clear();
    }
    Flush(out);
    S.qcv.notify_one();
}

void End()
{
    if (!A.loaded)
        return;
    Out out;
    {
        std::lock_guard<std::mutex> d(S.deliver);
        {
            std::lock_guard<std::mutex> g(S.lock);
            std::vector<uint32_t> ids;
            for (auto& kv : S.peers)
                ids.push_back(kv.first);
            for (uint32_t id : ids)
                ClosePeerLocked(id, out, nullptr);
            out.deliveries.clear(); // the session's over: nothing to take
            S.session = false;
            S.waiting.clear();
            S.wantHostOffer = false;
            S.hostRetryAt = 0;
        }
        Flush(out);
    }
    S.qcv.notify_one();
}

void SetMyId(uint32_t myId)
{
    // A seat arrives with the network lock held. The RTC worker can read
    // Net while holding S.lock, so never acquire S.lock in the reverse order.
    S.myId = myId;
}

void OfferHost()
{
    if (!A.loaded)
        return;
    {
        std::lock_guard<std::mutex> g(S.lock);
        if (!S.session || S.isHost)
            return;
        S.wantHostOffer = true;
        S.hostOfferAskedAt = NowMs();
    }
    Net::Get().AskIce();
    S.qcv.notify_one();
}

void OnSignal(uint32_t from, const std::string& json)
{
    if (!A.loaded)
        return;
    Ev e;
    e.kind = EV_SIGNAL;
    e.from = from;
    e.a = json;
    Push(std::move(e));
}

void OnRelayLinkFrame(uint32_t from, const void* pData, size_t len)
{
    if (!A.loaded || !IsLinkFrame(pData, len))
        return;
    Ev e;
    e.kind = EV_RELAY_LINK;
    e.from = from;
    e.a.assign((const char*)pData, len);
    Push(std::move(e));
}

SendResult Send(uint32_t peer, const void* pData, size_t len, bool fast, uint32_t seq)
{
    if (!A.loaded)
        return SendResult::Relay;
    std::lock_guard<std::mutex> g(S.lock);
    auto w = S.waiting.find(peer);
    if (w != S.waiting.end() && !recovery::IsPlayerPosition(pData, len))
        return w->second.Hold(pData, len) ? SendResult::Queued : SendResult::Full;
    auto it = S.peers.find(peer);
    if (it == S.peers.end() || !it->second->usable)
        return SendResult::Relay;
    Peer* p = it->second.get();
    if (fast && p->pos >= 0 && p->posOpen)
    {
        // Behind a backlog it'd be out of date by the time it got there; the
        // next one will do.
        if (A.fGetBufferedAmount(p->pos) > kFastBacklog)
            return SendResult::Direct;
        std::string framed(4 + len, '\0');
        memcpy(&framed[0], &seq, 4);
        memcpy(&framed[4], pData, len);
        if (A.fSendMessage(p->pos, framed.data(), (int)framed.size()) >= 0)
            return SendResult::Direct;
    }
    if (A.fSendMessage(p->dc, (const char*)pData, (int)len) >= 0)
    {
        if (p->CanRecover())
            p->history.OnSend(pData, len, NowMs());
        return SendResult::Direct;
    }
    if (!p->CanRecover())
        return SendResult::Relay;
    // A failed write may precede the close callback. Stop taking messages
    // from this generation at the count we are about to report.
    p->usable = false;
    p->failedSend = true;
    BeginRecovery(p);
    CbDcClosed(p->dc, Token(peer, p->gen));
    if (recovery::IsPlayerPosition(pData, len))
        return SendResult::Relay;
    return S.waiting.at(peer).Hold(pData, len) ? SendResult::Queued : SendResult::Full;
}

std::vector<std::string> Resume(uint32_t peer)
{
    // The worker holds S.deliver, Net holds sendLock. Drop S.lock for the
    // socket write. S.deliver excludes concurrent replacement and teardown.
    std::unique_lock<std::mutex> g(S.lock);
    auto it = S.waiting.find(peer);
    if (it == S.waiting.end())
        return {};
    auto& w = it->second;
    uint64_t now = NowMs();
    if (!w.reported && now >= w.nextReport && now - w.started < recovery::WaitMs)
    {
        uint8_t frame[24] = {};
        uint32_t me = S.myId;
        memcpy(frame, &me, 4);
        memcpy(frame + 4, &peer, 4);
        frame[8] = 0x4A;
        frame[9] = 0x4C;
        frame[12] = kLinkGot;
        frame[13] = 1;
        memcpy(frame + 16, &w.key, 4);
        memcpy(frame + 20, &w.prior.received, 4);
        g.unlock();
        bool sent = Net::Get().SendRelayRaw(frame, sizeof(frame));
        g.lock();
        w.reported = sent;
        w.nextReport = now + 500;
    }
    if ((!w.reported || !w.replied) && now - w.started < recovery::WaitMs)
        return {};
    // If both transports went away just after we sent our count, allow
    // the lobby a chance to reconnect before releasing the queued events.
    if (now - w.started < recovery::WaitMs)
    {
        auto p = S.peers.find(peer);
        if (p == S.peers.end() || !p->second->usable)
        {
            g.unlock();
            if (!Net::Get().RelayOpen())
                return {};
            g.lock();
        }
    }
    auto batch = w.Drain();
    S.waiting.erase(it);
    return batch;
}

bool SendMap(uint32_t peer, const void* pData, size_t len)
{
    if (!A.loaded)
        return false;
    std::lock_guard<std::mutex> g(S.lock);
    auto it = S.peers.find(peer);
    if (it == S.peers.end() || !it->second->usable)
        return false;
    return A.fSendMessage(it->second->mc, (const char*)pData, (int)len) >= 0;
}

size_t MapBacklog(uint32_t peer)
{
    if (!A.loaded)
        return 0;
    std::lock_guard<std::mutex> g(S.lock);
    auto it = S.peers.find(peer);
    if (it == S.peers.end() || it->second->mc < 0)
        return 0;
    int n = A.fGetBufferedAmount(it->second->mc);
    return n > 0 ? (size_t)n : 0;
}

size_t Backlog(uint32_t peer)
{
    if (!A.loaded)
        return 0;
    std::lock_guard<std::mutex> g(S.lock);
    auto it = S.peers.find(peer);
    if (it == S.peers.end() || it->second->dc < 0)
        return 0;
    int n = A.fGetBufferedAmount(it->second->dc);
    return n > 0 ? (size_t)n : 0;
}

bool Open(uint32_t peer)
{
    if (!A.loaded)
        return false;
    std::lock_guard<std::mutex> g(S.lock);
    auto it = S.peers.find(peer);
    return it != S.peers.end() && it->second->usable;
}

bool FastOpen(uint32_t peer)
{
    if (!A.loaded)
        return false;
    std::lock_guard<std::mutex> g(S.lock);
    auto it = S.peers.find(peer);
    return it != S.peers.end() && it->second->usable && it->second->posOpen;
}

void Close(uint32_t peer)
{
    if (!A.loaded)
        return;
    Out out;
    {
        std::lock_guard<std::mutex> d(S.deliver);
        {
            std::lock_guard<std::mutex> g(S.lock);
            ClosePeerLocked(peer, out, "the player left");
            S.waiting.erase(peer);
            for (auto& kv : S.peers)
                kv.second->history.Forget(peer);
            for (auto& kv : S.waiting)
                kv.second.Forget(peer);
            out.deliveries.clear();
        }
        Flush(out);
    }
    S.qcv.notify_one();
}

void Tick()
{
    // The worker keeps its own time.
}

void MarkUsable(uint32_t peer, uint32_t gen)
{
    std::lock_guard<std::mutex> g(S.lock);
    auto it = S.peers.find(peer);
    if (it == S.peers.end() || it->second->gen != gen || !it->second->open)
        return;
    it->second->usable = true;
}

bool SendRaw(uint32_t peer, const void* pData, size_t len)
{
    if (!A.loaded)
        return false;
    std::lock_guard<std::mutex> g(S.lock);
    auto it = S.peers.find(peer);
    if (it == S.peers.end() || it->second->dc < 0)
        return false;
    if (A.fSendMessage(it->second->dc, (const char*)pData, (int)len) < 0)
        return false;
    if (it->second->CanRecover())
        it->second->history.OnSend(pData, len, NowMs(), true);
    return true;
}

uint32_t PeerSwitchKey(uint32_t peer, uint32_t gen, bool* pSw)
{
    std::lock_guard<std::mutex> g(S.lock);
    auto it = S.peers.find(peer);
    if (it == S.peers.end() || it->second->gen != gen)
    {
        *pSw = false;
        return 0;
    }
    *pSw = it->second->sw;
    return it->second->key;
}

uint32_t MyId()
{
    return S.myId;
}

std::string Describe()
{
    if (!Load())
        return "direct links off: " + A.error;
    std::lock_guard<std::mutex> g(S.lock);
    if (S.peers.empty())
        return "no direct links";
    std::string out;
    for (auto& kv : S.peers)
    {
        Peer* p = kv.second.get();
        if (!out.empty())
            out += "; ";
        out += "player " + std::to_string(p->id) + ": ";
        out += p->usable ? "up" : p->open ? "switching" : p->wasUp ? "down" : "connecting";
        if (p->posOpen)
            out += ", fast lane";
        if (p->usable)
        {
            char local[256] = {0}, remote[256] = {0};
            if (A.fGetSelectedCandidatePair(p->pc, local, sizeof(local), remote, sizeof(remote)) > 0)
                out += strstr(remote, " relay") || strstr(local, " relay") ? ", through TURN" : ", direct";
        }
    }
    return out;
}

void Shutdown()
{
    End();
    {
        std::lock_guard<std::mutex> g(S.qlock);
        S.workerQuit = true;
        S.q.clear();
    }
    S.qcv.notify_one();
    if (S.worker.joinable())
        S.worker.join();

    // End() retires the live links. The worker can see the quit flag before
    // its next timer pass. Do not leave these for static destruction in the
    // library after this module's callback state has gone away.
    std::vector<Retired> dead;
    {
        std::lock_guard<std::mutex> g(S.lock);
        dead.swap(S.toDelete);
    }
    for (const auto& link : dead)
        link.Dispose();
}

} // namespace rtc
} // namespace jkzone

#endif // PLATFORM_JKZONE_RTC
