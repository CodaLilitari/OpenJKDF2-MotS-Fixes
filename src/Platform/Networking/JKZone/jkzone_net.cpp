#include "jkzone_net.h"
#include "../../../Gameplay/jkCoopProtocol.h"
#include "jkzone_feed.h"
#include "jkzone_lobbywatch.h"
#include "jkzone_rtc.h"
#include "jkzone_recovery.h"
#include "jkzone_util.h"
#include "jkzone_ws.h"
#include "jkzone_xfer.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <thread>

// The engine's log, when built into it; stderr for the probe tool.
extern "C" void jkzone_LogLine(const char* pLine);

namespace jkzone {

static const int kConnectMs = 5000;
static const uint64_t kPingMs = 25000;
static const uint64_t kRelayPosMs = 200;

struct Seat
{
    int room = 0;
    uint32_t id = 0;
    std::string key;
};

struct Link
{
    // Only the network thread replaces or closes it.
    std::unique_ptr<WsClient> ws{new WsClient()};
    bool want = false;          // keep it open
    int state = NET_CLOSED;
    uint64_t retryAt = 0;
    uint64_t retryMs = 0;
    uint64_t lastPingMs = 0;
    std::string lastError;
};

struct Net::Impl
{
    std::mutex lock;
    // Held across a packet's route and send, and a link's switch and the
    // move to it, so nothing goes out of the order it was sent.
    std::mutex sendLock;
    std::thread thread;
    std::atomic<bool> quit{false};
    bool started = false;

    // settings
    std::string url = "wss://jediknight.zone/relay";
    int netcode = 2;
    bool coopChannel = false;
    std::string userAgent = "OpenJKDF2-MotS-Fixes (JK Zone)";
    std::string caBundle;
    bool verbose = false;
    bool presenceMots = false;
    std::string presenceName;
    std::string helloSent;
    bool directLinks = true;

    // the game's socket
    Link game;
    LobbyWatch watch;
    std::atomic<bool> pingNow{false};
    std::vector<std::string> lobbyCan;
    bool listPw = false;
    std::deque<InItem> inbound;

    // session
    bool session = false;
    bool isHost = false;
    Seat seat;
    std::string hostEntry;
    uint64_t rejoinMs = 1000;

    // ICE: the servers every page gets on connect, and TURN credentials a
    // game in a room asks for (they last `turnEnds`).
    std::string iceJson = "[]";
    std::string turnJson;
    uint64_t turnEnds = 0;
    uint64_t iceUntil = 0;
    uint64_t iceAskedAt = 0;

    // the relay's position throttle: (to, guid) -> when the last went
    std::map<uint64_t, uint64_t> relayPosAt;

    NetStats stats;

    // the watching socket
    Link page;
    std::deque<std::string> pageInbound;
};

static void Log(const char* fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    jkzone_LogLine(buf);
}

Net& Net::Get()
{
    static Net s;
    return s;
}

Net::Net() : m(new Impl())
{
    feed::SetAskCallback([]() { Net::Get().AskFeed(); });
}

Net::~Net()
{
    Shutdown();
    delete m;
}

// ---------------------------------------------------------------------------
// Settings

void Net::SetUrl(const std::string& lobbyUrl)
{
    std::lock_guard<std::mutex> g(m->lock);
    if (m->url != lobbyUrl)
        m->watch = LobbyWatch();
    m->url = lobbyUrl;
}

std::string Net::Url()
{
    std::lock_guard<std::mutex> g(m->lock);
    return m->url;
}

void Net::SetNetcode(int netcode)
{
    std::lock_guard<std::mutex> g(m->lock);
    m->netcode = netcode;
}

void Net::SetCoopChannel(bool on)
{
    std::lock_guard<std::mutex> g(m->lock);
    m->coopChannel = on;
}

bool Net::CoopChannel()
{
    std::lock_guard<std::mutex> g(m->lock);
    return m->coopChannel;
}

void Net::SetUserAgent(const std::string& ua)
{
    std::lock_guard<std::mutex> g(m->lock);
    m->userAgent = ua;
}

std::string Net::UserAgent()
{
    std::lock_guard<std::mutex> g(m->lock);
    return m->userAgent;
}

void Net::SetCaBundle(const std::string& pem)
{
    std::lock_guard<std::mutex> g(m->lock);
    m->caBundle = pem;
}

std::string Net::CaBundle()
{
    std::lock_guard<std::mutex> g(m->lock);
    return m->caBundle;
}

void Net::SetVerbose(bool on)
{
    std::lock_guard<std::mutex> g(m->lock);
    m->verbose = on;
}

void Net::SetDirectLinks(bool on)
{
    std::lock_guard<std::mutex> g(m->lock);
    m->directLinks = on;
}

bool Net::DirectLinksWanted()
{
    std::lock_guard<std::mutex> g(m->lock);
    return m->directLinks;
}

bool Net::Verbose()
{
    std::lock_guard<std::mutex> g(m->lock);
    return m->verbose;
}

bool Net::RelayOpen()
{
    std::lock_guard<std::mutex> g(m->lock);
    return m->game.state == NET_OPEN;
}

bool Net::HaveTurn()
{
    std::lock_guard<std::mutex> g(m->lock);
    return !m->turnJson.empty() && NowMs() < m->turnEnds;
}

bool Net::DirectLinksBuilt()
{
    return rtc::Built();
}

// The landing page's live counts: "hello <jk1|mots> <base64 UTF-8 name>",
// again whenever it changes. Called with the lock held.
static void SayHello(Net::Impl* m)
{
    if (m->game.state != NET_OPEN || m->presenceName.empty())
        return;
    std::string line = std::string("hello ") + (m->presenceMots ? "mots" : "jk1") + " " +
                       Base64Encode(m->presenceName.data(), m->presenceName.size());
    if (line == m->helloSent)
        return;
    m->helloSent = line;
    m->game.ws->SendText(line);
}

void Net::SetPresence(bool mots, const std::string& nameUtf8)
{
    feed::SetMots(mots);
    std::lock_guard<std::mutex> g(m->lock);
    m->presenceMots = mots;
    // The lobby shows 15 characters of a name (MAX_NAME); the game sends
    // the others 15 too.
    m->presenceName = nameUtf8;
    SayHello(m);
}

// ---------------------------------------------------------------------------
// The thread

static void ThreadMain(Net::Impl* m);

static void EnsureThread(Net::Impl* m)
{
    if (m->started)
        return;
    m->started = true;
    m->quit = false;
    m->thread = std::thread(ThreadMain, m);
}

void Net::Connect()
{
    std::lock_guard<std::mutex> g(m->lock);
    EnsureThread(m);
    if (!m->game.want)
    {
        m->game.want = true;
        m->game.retryAt = 0;
        m->game.retryMs = 2000 + (NowMs() % 4000);
    }
    if (m->game.state == NET_CLOSED)
        m->game.retryAt = 0;
}

int Net::State()
{
    std::lock_guard<std::mutex> g(m->lock);
    return m->game.state;
}

bool Net::WaitOpen(int ms)
{
    uint64_t until = NowMs() + (uint64_t)ms;
    for (;;)
    {
        {
            std::lock_guard<std::mutex> g(m->lock);
            if (m->game.state == NET_OPEN)
                return true;
            // A connect that failed outright, with nothing more coming soon.
            if (m->game.state == NET_CLOSED && !m->game.want)
                return false;
        }
        if (NowMs() >= until)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

void Net::Disconnect()
{
    {
        std::lock_guard<std::mutex> g(m->lock);
        m->game.want = false;
        feed::Stop("disconnected", true);
    }
}

std::string Net::LastError()
{
    std::lock_guard<std::mutex> g(m->lock);
    return m->game.lastError;
}

bool Net::SendText(const std::string& line)
{
    std::lock_guard<std::mutex> g(m->lock);
    if (m->game.state != NET_OPEN)
        return false;
    if (m->verbose)
    {
        // Passwords go with join: the log never shows them.
        if (line.compare(0, 5, "join ") == 0 && line.find(' ', 5) != std::string::npos)
            Log("JKZone << %s <password>", line.substr(0, line.find(' ', 5)).c_str());
        else
            Log("JKZone << %.120s", line.c_str());
    }
    return m->game.ws->SendText(line);
}

// ---------------------------------------------------------------------------
// Session

void Net::BeginSession(bool isHost)
{
    std::lock_guard<std::mutex> g(m->lock);
    m->session = true;
    m->isHost = isHost;
    m->seat = Seat();
    m->hostEntry.clear();
    m->rejoinMs = 1000;
    m->relayPosAt.clear();
}

void Net::EndSession()
{
    {
        std::lock_guard<std::mutex> g(m->lock);
        m->session = false;
        m->isHost = false;
        m->seat = Seat();
        m->hostEntry.clear();
        feed::Stop("left the room", true);
    }
    rtc::End();
}

bool Net::InSession()
{
    std::lock_guard<std::mutex> g(m->lock);
    return m->session;
}

bool Net::IsHost()
{
    std::lock_guard<std::mutex> g(m->lock);
    return m->isHost;
}

uint32_t Net::MyId()
{
    std::lock_guard<std::mutex> g(m->lock);
    if (m->isHost)
        return 1;
    return m->seat.id;
}

int Net::SeatRoom()
{
    std::lock_guard<std::mutex> g(m->lock);
    return m->seat.room;
}

void Net::SetHostEntry(const std::string& entryHex)
{
    std::lock_guard<std::mutex> g(m->lock);
    m->hostEntry = entryHex;
}

bool Net::LobbyCan(const std::string& what)
{
    std::lock_guard<std::mutex> g(m->lock);
    for (auto& w : m->lobbyCan)
        if (w == what)
            return true;
    return false;
}

bool Net::ListCheckedPasswords()
{
    std::lock_guard<std::mutex> g(m->lock);
    return m->listPw;
}

// ---------------------------------------------------------------------------
// Packets

// Below a 100 ms tick every player sends its position each physics step it's
// due, about 50 a second. Through the lobby each one counts against its
// daily limit, so as the browser build does (net.skipRelayedPos), a player's
// position goes through it to each player at most every 200 ms and the rest
// are skipped; the next is never more than a tick away. Only DSS_THINGPOS (1)
// without a resend id, whose body is 52 or 64 bytes (a player's, with the
// head pitch), or 60 or 72 with its time (Hit what you see's motion).
static bool SkipRelayedPos(Net::Impl* m, const uint8_t* p, size_t n)
{
    if (!rtc::recovery::IsPlayerPosition(p, n))
        return false;
    uint32_t to = (uint32_t)p[4] | ((uint32_t)p[5] << 8) | ((uint32_t)p[6] << 16) | ((uint32_t)p[7] << 24);
    uint32_t guid = (uint32_t)p[12] | ((uint32_t)p[13] << 8) | ((uint32_t)p[14] << 16) | ((uint32_t)p[15] << 24);
    uint64_t key = ((uint64_t)to << 32) | guid;
    uint64_t now = NowMs();
    auto it = m->relayPosAt.find(key);
    if (it != m->relayPosAt.end() && now - it->second < kRelayPosMs)
        return true;
    m->relayPosAt[key] = now;
    return false;
}

// The fast lane's numbers, for each player they go to, from a random start
// so the receiver can tell a sender that started over, and when each of the
// last 256 went (SeqSentAt), as the browser build's net.nextSeq keeps them.
// By the player they're for, not the link they take: a joiner's go through
// the host, which passes them on with the number they came with.
namespace {
struct SeqTo
{
    uint32_t last = 0;
    uint32_t seqs[256] = {0};
    double at[256] = {0};
};
std::mutex s_seqLock;
std::map<uint32_t, SeqTo> s_seqTo;
}

static uint32_t NextSeq(uint32_t to)
{
    std::lock_guard<std::mutex> g(s_seqLock);
    auto it = s_seqTo.find(to);
    if (it == s_seqTo.end())
    {
        SeqTo st;
        RandomBytes(&st.last, sizeof(st.last));
        it = s_seqTo.emplace(to, st).first;
    }
    uint32_t seq = ++it->second.last;
    it->second.seqs[seq & 255] = seq;
    it->second.at[seq & 255] = NowMsPrecise();
    return seq;
}

double Net::SeqSentAt(uint32_t to, uint32_t seq)
{
    std::lock_guard<std::mutex> g(s_seqLock);
    auto it = s_seqTo.find(to);
    if (it == s_seqTo.end() || it->second.seqs[seq & 255] != seq || !it->second.at[seq & 255])
        return -1.0;
    return it->second.at[seq & 255];
}

bool Net::SendPacket(const void* pBytes, size_t len, uint32_t to, bool ownPos, bool hasSeq, uint32_t seqIn)
{
    std::lock_guard<std::mutex> sendGuard(m->sendLock);
    return SendPacketLocked(pBytes, len, to, ownPos, hasSeq, seqIn);
}

void Net::RtcResume(uint32_t peer)
{
    // No new packet may overtake the suffix between draining and sending it.
    std::lock_guard<std::mutex> sendGuard(m->sendLock);
    size_t failed = 0;
    for (const auto& packet : rtc::Resume(peer))
    {
        if (packet.size() < 8)
            continue;
        uint32_t to;
        memcpy(&to, packet.data() + 4, 4);
        if (!SendPacketLocked(packet.data(), packet.size(), to, false, false, 0))
            ++failed;
    }
    if (failed)
        Log("JKZone: could not send %zu queued messages to player %u after a direct link drop", failed, peer);
}

bool Net::SendPacketLocked(const void* pBytes, size_t len, uint32_t to, bool ownPos, bool hasSeq, uint32_t seqIn)
{
    const uint8_t* p = (const uint8_t*)pBytes;
    bool host;
    {
        std::lock_guard<std::mutex> g(m->lock);
        host = m->isHost;
    }
    // A joiner's packets all go to the host, which passes them on.
    uint32_t route = host ? to : 1;

    bool fast = ownPos && rtc::FastOpen(route);
    uint32_t seq = fast ? (hasSeq ? seqIn : NextSeq(to)) : 0;
    // Checking for an open channel and for a pending recovery is one decision.
    // A closed link can still have a queue.
    auto result = rtc::Send(route, p, len, fast, seq);
    if (result == rtc::SendResult::Queued)
        return true;
    if (result == rtc::SendResult::Full)
        return false;
    if (result == rtc::SendResult::Direct)
    {
        std::lock_guard<std::mutex> g(m->lock);
        if (fast)
            m->stats.fastSent++;
        else
            m->stats.directSent++;
        return true;
    }

    std::lock_guard<std::mutex> g(m->lock);
    if (m->game.state != NET_OPEN)
        return false;
    if (SkipRelayedPos(m, p, len))
    {
        m->stats.relaySkipped++;
        return true;
    }
    m->stats.relaySent++;
    return m->game.ws->SendBinary(p, len);
}

bool Net::SendRelayRaw(const void* pBytes, size_t len)
{
    if (len > 65536)
        return false;
    std::lock_guard<std::mutex> g(m->lock);
    if (m->game.state != NET_OPEN)
        return false;
    m->stats.relaySent++;
    return m->game.ws->SendBinary(pBytes, len);
}

bool Net::PopInbound(InItem& out)
{
    std::lock_guard<std::mutex> g(m->lock);
    if (m->inbound.empty())
        return false;
    out = std::move(m->inbound.front());
    m->inbound.pop_front();
    return true;
}

void Net::ClearInbound()
{
    std::lock_guard<std::mutex> g(m->lock);
    m->inbound.clear();
}

bool Net::DirectOpen(uint32_t id)
{
    return rtc::Open(id);
}

void Net::ClosePeer(uint32_t id)
{
    rtc::Close(id);
}

NetStats Net::Stats()
{
    std::lock_guard<std::mutex> g(m->lock);
    return m->stats;
}

// ---------------------------------------------------------------------------
// From the RTC side

void Net::RtcInbound(uint32_t fromPeer, const std::string& packet, bool fastLane, uint32_t seq)
{
    if (packet.size() < 8)
        return;
    bool host;
    {
        std::lock_guard<std::mutex> g(m->lock);
        host = m->isHost;
    }
    // The host passes on what's meant for another joiner (as GNSServer does,
    // and the browser build's net.takePeerPacket): fast lane updates on their
    // fast lane, with the sender's own number.
    uint32_t to;
    memcpy(&to, packet.data() + 4, 4);
    if (host && to > 1)
    {
        SendPacket(packet.data(), packet.size(), to, fastLane, fastLane, seq);
        return;
    }
    // The links' own frames that came this way (a hello from another joiner
    // passed on by the host): not the engine's. Transfer frames on the game
    // channel are the transfer side's.
    if (rtc::IsLinkFrame(packet.data(), packet.size()))
        return;
    if (xfer::IsFrame(packet.data(), packet.size()))
    {
        xfer::OnFrame(fromPeer, packet.data(), packet.size(), true);
        return;
    }

    std::lock_guard<std::mutex> g(m->lock);
    if (fastLane)
        m->stats.fastRecv++;
    else
        m->stats.directRecv++;
    InItem item;
    item.packet = packet;
    item.via = VIA_DIRECT;
    item.hasSeq = fastLane;
    item.seq = seq;
    m->inbound.push_back(std::move(item));
}

void Net::RtcMapInbound(uint32_t fromPeer, const std::string& frame)
{
    // Level and mod transfer frames go to the transfer side, whatever the
    // engine is doing.
    xfer::OnFrame(fromPeer, frame.data(), frame.size(), true);
}

void Net::RtcLinkUp(uint32_t peer, uint32_t gen)
{
    bool sw = false;
    uint32_t key = rtc::PeerSwitchKey(peer, gen, &sw);
    std::lock_guard<std::mutex> sendGuard(m->sendLock);
    if (sw)
    {
        // The switch: idFrom, idTo, 4A 4C 00 00, type 2, version 1, 0, 0, key.
        uint8_t frame[20] = {0};
        uint32_t me = rtc::MyId();
        memcpy(frame, &me, 4);
        memcpy(frame + 4, &peer, 4);
        frame[8] = 0x4A;
        frame[9] = 0x4C;
        frame[12] = 2;
        frame[13] = 1;
        memcpy(frame + 16, &key, 4);
        bool sent = false;
        {
            std::lock_guard<std::mutex> g(m->lock);
            if (m->game.state == NET_OPEN)
                sent = m->game.ws->SendBinary(frame, sizeof(frame));
        }
        if (!sent)
            rtc::SendRaw(peer, frame, sizeof(frame));
    }
    rtc::MarkUsable(peer, gen);
}

void Net::RtcSignal(uint32_t to, const std::string& jsonUtf8)
{
    std::lock_guard<std::mutex> g(m->lock);
    if (m->game.state != NET_OPEN)
        return;
    m->game.ws->SendText("signal " + std::to_string(to) + " " + Base64Encode(jsonUtf8.data(), jsonUtf8.size()));
}

void Net::RtcLinkChanged(uint32_t peer, bool up)
{
    Log("JKZone: direct WebRTC link to player %u is %s", peer, up ? "up" : "down, using the lobby");
}

// The rtc side calls this with its own lock held, so it only leaves word.
void Net::CheckLobby()
{
    m->pingNow = true;
}

std::string Net::IceServersJson()
{
    std::lock_guard<std::mutex> g(m->lock);
    if (!m->turnJson.empty() && NowMs() < m->turnEnds)
        return m->turnJson;
    return m->iceJson;
}

static bool LobbyCanLocked(Net::Impl* m, const char* what)
{
    for (auto& w : m->lobbyCan)
        if (w == what)
            return true;
    return false;
}

// Called with the lock held.
static void AskIceLocked(Net::Impl* m)
{
    uint64_t now = NowMs();
    if (!LobbyCanLocked(m, "turn") || now < m->iceUntil || m->game.state != NET_OPEN)
        return;
    if (!m->iceAskedAt || now - m->iceAskedAt > 10000)
    {
        m->iceAskedAt = now;
        m->game.ws->SendText("turn");
    }
}

void Net::AskIce()
{
    std::lock_guard<std::mutex> g(m->lock);
    AskIceLocked(m);
}

// Called with the lock held.
static void AskFeedLocked(Net::Impl* m)
{
    if (m->game.state == NET_OPEN && m->session && m->seat.room > 0 && LobbyCanLocked(m, "feed"))
        m->game.ws->SendText("feed");
}

void Net::AskFeed()
{
    std::lock_guard<std::mutex> g(m->lock);
    AskFeedLocked(m);
}

// ---------------------------------------------------------------------------
// The watching socket

void Net::PageOpen()
{
    std::lock_guard<std::mutex> g(m->lock);
    EnsureThread(m);
    if (!m->page.want)
    {
        m->page.want = true;
        m->page.retryAt = 0;
        m->page.retryMs = 2000;
        m->pageInbound.clear();
    }
}

void Net::PageClose()
{
    std::lock_guard<std::mutex> g(m->lock);
    m->page.want = false;
}

bool Net::PageIsOpen()
{
    std::lock_guard<std::mutex> g(m->lock);
    return m->page.state == NET_OPEN;
}

bool Net::PageSend(const std::string& line)
{
    std::lock_guard<std::mutex> g(m->lock);
    if (m->page.state != NET_OPEN)
        return false;
    return m->page.ws->SendText(line);
}

bool Net::PagePop(std::string& line)
{
    std::lock_guard<std::mutex> g(m->lock);
    if (m->pageInbound.empty())
        return false;
    line = std::move(m->pageInbound.front());
    m->pageInbound.pop_front();
    return true;
}

// ---------------------------------------------------------------------------
// The lobby's lines the network side takes itself. Called with the lock held.
// Returns true if the engine doesn't get it.

static bool HandleText(Net::Impl* m, const std::string& text,
                       std::vector<std::pair<uint32_t, std::string>>& signals,
                       std::vector<std::string>& feedLines)
{
    size_t sp = text.find(' ');
    std::string op = sp == std::string::npos ? text : text.substr(0, sp);
    std::string rest = sp == std::string::npos ? "" : text.substr(sp + 1);

    if (op == "ice")
    {
        // ice <base64 JSON> [<seconds>]
        size_t sp2 = rest.find(' ');
        std::string b64 = rest.substr(0, sp2);
        int seconds = sp2 == std::string::npos ? 0 : atoi(rest.c_str() + sp2 + 1);
        std::string json;
        if (Base64Decode(b64, json) && !json.empty() && json[0] == '[')
        {
            uint64_t now = NowMs();
            if (seconds > 0)
            {
                m->turnJson = json;
                m->turnEnds = now + (uint64_t)seconds * 1000;
                m->iceUntil = now + (uint64_t)seconds * 500;
            }
            else
            {
                m->iceJson = json;
                if (m->iceAskedAt)
                    m->iceUntil = now + 60000;
            }
        }
        m->iceAskedAt = 0;
        return true;
    }
    if (op == "pong")
    {
        m->watch.answers = true;
        return true;
    }
    if (op == "feed")
    {
        feedLines.push_back(rest);
        return true;
    }
    if (op == "matched" || op == "watching")
        return true;
    if (op == "lobby")
    {
        m->lobbyCan.clear();
        size_t at = 0;
        while (at < rest.size())
        {
            size_t next = rest.find(' ', at);
            std::string w = rest.substr(at, next == std::string::npos ? std::string::npos : next - at);
            if (!w.empty())
                m->lobbyCan.push_back(w);
            if (next == std::string::npos)
                break;
            at = next + 1;
        }
        AskFeedLocked(m);
        return true;
    }
    if (op == "signal")
    {
        // signal <id> <base64 JSON>
        size_t sp2 = rest.find(' ');
        if (sp2 != std::string::npos)
        {
            uint32_t from = (uint32_t)atoi(rest.substr(0, sp2).c_str());
            std::string json;
            if (Base64Decode(rest.substr(sp2 + 1), json))
                signals.emplace_back(from, json);
        }
        return true;
    }
    if (op == "seat")
    {
        // seat <room> <id> <key>: the seat to take back if the socket drops.
        Seat s;
        s.room = atoi(rest.c_str());
        size_t sp2 = rest.find(' ');
        if (sp2 != std::string::npos)
        {
            s.id = (uint32_t)atoi(rest.c_str() + sp2 + 1);
            size_t sp3 = rest.find(' ', sp2 + 1);
            if (sp3 != std::string::npos)
                s.key = rest.substr(sp3 + 1);
        }
        m->seat = s;
        if (s.id > 1)
        {
            rtc::SetMyId(s.id);
            AskIceLocked(m);
        }
        AskFeedLocked(m);
        return true;
    }
    if (op == "rejoined" || op == "rehosted")
        AskFeedLocked(m);
    if (op == "list")
        m->listPw = LobbyCanLocked(m, "pw");
    // The host's TURN credentials for the link the new player offers.
    if (op == "peer-joined")
        AskIceLocked(m);
    return false;
}

// ---------------------------------------------------------------------------
// Opening and keeping the sockets

static std::string GameUrl(Net::Impl* m)
{
    std::string url = m->url;
    // A bare host means its /relay over TLS (ParseWsUrl takes it as wss://).
    WsUrl u;
    if (ParseWsUrl(url, u) && (u.pathAndQuery == "/" || u.pathAndQuery.empty()) && url.find("://") == std::string::npos)
        url += "/relay";
    // The netcode this build speaks, and that it sends the password typed
    // with join (pw=1), as the browser build's address says.
    url += (url.find('?') == std::string::npos ? "?" : "&");
    url += "net=" + std::to_string(m->netcode) + "&pw=1";
    url += "&coop=" + std::to_string(JK_COOP_PROTOCOL_VERSION);
    return url;
}

static std::string PageUrl(Net::Impl* m)
{
    std::string url = m->url;
    WsUrl u;
    if (ParseWsUrl(url, u) && (u.pathAndQuery == "/" || u.pathAndQuery.empty()) && url.find("://") == std::string::npos)
        url += "/relay";
    // A page connects with the same netcode, so its lists are ours.
    url += (url.find('?') == std::string::npos ? "?" : "&");
    url += "net=" + std::to_string(m->netcode);
    url += "&coop=" + std::to_string(JK_COOP_PROTOCOL_VERSION);
    return url;
}

// Connects link l (game or page). Called without the lock; takes it to swap
// the new socket in.
static void OpenLink(Net::Impl* m, Link& l, bool isGame)
{
    std::string url, ua, ca;
    {
        std::lock_guard<std::mutex> g(m->lock);
        url = isGame ? GameUrl(m) : PageUrl(m);
        ua = m->userAgent;
        ca = m->caBundle;
        l.state = NET_CONNECTING;
    }

    std::unique_ptr<WsClient> ws(new WsClient());
    std::string err;
    bool ok = ws->Open(url, kConnectMs, ca.empty() ? nullptr : ca.c_str(), ua.c_str(), err);

    std::lock_guard<std::mutex> g(m->lock);
    if (!ok)
    {
        l.state = NET_CLOSED;
        l.lastError = err;
        Log("JKZone: %s %s: %s", isGame ? "lobby" : "lobby (watching)", url.c_str(), err.c_str());
        return;
    }
    // Swap the open socket in.
    l.ws.swap(ws);
    l.state = NET_OPEN;
    l.lastError.clear();
    l.lastPingMs = NowMs();
    if (isGame)
    {
        Log("JKZone: connected to the lobby at %s", url.c_str());
        m->lobbyCan.clear();
        m->helloSent.clear();
        m->watch.Heard();
        l.retryMs = 2000 + (NowMs() % 4000);
        m->rejoinMs = 1000;
        SayHello(m);
        if (m->session && m->seat.room && !m->seat.key.empty())
        {
            if (m->seat.id == 1)
                l.ws->SendText("rehost " + std::to_string(m->seat.room) + " " + m->seat.key +
                              (m->hostEntry.empty() ? "" : " " + m->hostEntry));
            else
                l.ws->SendText("rejoin " + std::to_string(m->seat.room) + " " + std::to_string(m->seat.id) + " " + m->seat.key);
            Log("JKZone: the lobby is back, taking back seat %u in room %d", m->seat.id, m->seat.room);
        }
        else if (m->session)
        {
            Log("JKZone: the lobby is back, but it never gave this game a seat to take back");
        }
    }
    else
    {
        l.retryMs = 2000;
        l.ws->SendText("watch");
    }
}

static void ThreadMain(Net::Impl* m)
{
    std::deque<WsFrame> frames;
    std::vector<std::pair<uint32_t, std::string>> signals;
    std::vector<std::string> feedLines;
    std::vector<std::pair<uint32_t, std::string>> linkFrames;
    std::vector<std::pair<uint32_t, std::string>> xferFrames;

    while (!m->quit)
    {
        uint64_t now = NowMs();
        bool openGame = false, openPage = false;
        {
            std::lock_guard<std::mutex> g(m->lock);

            // Close what's no longer wanted.
            if (!m->game.want && m->game.state == NET_OPEN)
            {
                m->game.ws->Close(1000);
                m->game.state = NET_CLOSED;
            }
            if (!m->page.want && m->page.state == NET_OPEN)
            {
                m->page.ws->Close(1000);
                m->page.state = NET_CLOSED;
            }

            if (m->game.want && m->game.state == NET_CLOSED && now >= m->game.retryAt)
                openGame = true;
            if (m->page.want && m->page.state == NET_CLOSED && now >= m->page.retryAt)
                openPage = true;
        }

        if (openGame)
        {
            OpenLink(m, m->game, true);
            std::lock_guard<std::mutex> g(m->lock);
            if (m->game.state != NET_OPEN)
            {
                // In a game, soon (1, 2, 4, then every 5 s), to take the seat
                // back; outside one, after a while, so the player stays
                // counted without hammering a lobby that's down.
                if (m->session)
                {
                    m->game.retryAt = NowMs() + m->rejoinMs;
                    m->rejoinMs = m->rejoinMs * 2 > 5000 ? 5000 : m->rejoinMs * 2;
                }
                else
                {
                    m->game.retryAt = NowMs() + m->game.retryMs;
                    m->game.retryMs = m->game.retryMs * 2 > 120000 ? 120000 : m->game.retryMs * 2;
                }
            }
        }
        if (openPage)
        {
            OpenLink(m, m->page, false);
            std::lock_guard<std::mutex> g(m->lock);
            if (m->page.state != NET_OPEN)
            {
                m->page.retryAt = NowMs() + m->page.retryMs;
                m->page.retryMs = m->page.retryMs * 2 > 30000 ? 30000 : m->page.retryMs * 2;
            }
        }

        // Read what came.
        intptr_t waitSock = -1;
        {
            std::lock_guard<std::mutex> g(m->lock);
            now = NowMs();
            if (m->game.state == NET_OPEN)
            {
                std::string err;
                frames.clear();
                bool alive = m->game.ws->Pump(frames, err);
                for (auto& f : frames)
                {
                    if (f.opcode == WS_TEXT)
                    {
                        // Log only the command. Seat keys, feed tokens and ICE
                        // credentials are carried in the arguments.
                        if (m->verbose)
                            Log("JKZone >> %.32s", f.data.substr(0, f.data.find(' ')).c_str());
                        if (HandleText(m, f.data, signals, feedLines))
                            continue;
                        InItem item;
                        item.isText = true;
                        item.text.swap(f.data);
                        m->inbound.push_back(std::move(item));
                    }
                    else
                    {
                        if (f.data.size() < 8)
                            continue;
                        // Level and mod transfer frames: the transfer side's.
                        if (xfer::IsFrame(f.data.data(), f.data.size()))
                        {
                            uint32_t from;
                            memcpy(&from, f.data.data(), 4);
                            xferFrames.emplace_back(from, std::move(f.data));
                            continue;
                        }
                        // A link's switch (or a hello from another joiner):
                        // the RTC side's, not the engine's.
                        if (rtc::IsLinkFrame(f.data.data(), f.data.size()))
                        {
                            uint32_t from;
                            memcpy(&from, f.data.data(), 4);
                            linkFrames.emplace_back(from, std::move(f.data));
                            continue;
                        }
                        m->stats.relayRecv++;
                        InItem item;
                        item.packet.swap(f.data);
                        item.via = VIA_RELAY;
                        m->inbound.push_back(std::move(item));
                    }
                }
                // Dispatch in the same critical section as the seat update
                // and session teardown. OnLobbyFeed only updates worker state.
                // The worker releases its lock before asking Net for a new feed.
                if (alive && m->game.want && m->session)
                {
                    for (const auto& fl : feedLines)
                        feed::OnLobbyFeed(fl, m->seat.room, m->isHost, m->url, m->caBundle, m->userAgent);
                }
                feedLines.clear();
                if (!frames.empty())
                    m->watch.Heard();
                if (alive)
                {
                    // Proxies and the lobby drop quiet sockets; with game
                    // packets on WebRTC this one can sit idle a whole match.
                    // In a match the ping is also how a dead one shows.
                    LobbyWatch::Verdict v = m->watch.Look(now, m->game.ws->Pending(), m->session);
                    bool hurry = m->pingNow.exchange(false) && m->session;
                    if (v == LobbyWatch::Dead)
                    {
                        alive = false;
                        err = "no answer for " + std::to_string(LobbyWatch::DeadMs / 1000) + " s";
                    }
                    else if (v == LobbyWatch::AskAgain || hurry || now - m->game.lastPingMs >= kPingMs)
                    {
                        m->game.lastPingMs = now;
                        m->game.ws->SendText("ping");
                        m->watch.Pinged(now, m->game.ws->Pending());
                    }
                    waitSock = 1;
                }
                if (!alive)
                {
                    int code = m->game.ws->CloseCode();
                    m->game.ws->Close();
                    m->game.state = NET_CLOSED;
                    m->game.lastError = err;
                    Log("JKZone: lost the lobby (%s, code %d)%s", err.c_str(), code,
                        m->session ? ", taking our seat back once it's back" : "");
                    if (m->session)
                    {
                        m->game.retryAt = NowMs() + m->rejoinMs;
                        m->rejoinMs = m->rejoinMs * 2 > 5000 ? 5000 : m->rejoinMs * 2;
                    }
                    else
                    {
                        m->game.retryAt = NowMs() + m->game.retryMs;
                        m->game.retryMs = m->game.retryMs * 2 > 120000 ? 120000 : m->game.retryMs * 2;
                    }
                }
            }

            if (m->page.state == NET_OPEN)
            {
                std::string err;
                frames.clear();
                bool alive = m->page.ws->Pump(frames, err);
                for (auto& f : frames)
                    if (f.opcode == WS_TEXT)
                        m->pageInbound.push_back(std::move(f.data));
                // A screen that went away keeps at most a few hundred lines.
                while (m->pageInbound.size() > 2000)
                    m->pageInbound.pop_front();
                if (!alive)
                {
                    m->page.ws->Close();
                    m->page.state = NET_CLOSED;
                    m->page.retryAt = NowMs() + m->page.retryMs;
                    m->pageInbound.push_back("jkzone-page-lost");
                }
                else if (now - m->page.lastPingMs >= kPingMs)
                {
                    m->page.lastPingMs = now;
                    m->page.ws->SendText("ping");
                }
            }
        }

        // RTC signals may call back into the network layer.
        for (auto& s : signals)
            rtc::OnSignal(s.first, s.second);
        signals.clear();
        for (auto& lf : linkFrames)
            rtc::OnRelayLinkFrame(lf.first, lf.second.data(), lf.second.size());
        linkFrames.clear();
        for (auto& xf : xferFrames)
            xfer::OnFrame(xf.first, xf.second.data(), xf.second.size(), false);
        xferFrames.clear();

        // Wait for the game socket to have something, a little at a time so
        // sends from the game's thread and the watching socket are served too.
        // Only this thread closes or replaces the socket, so waiting on its
        // descriptor unlocked is safe.
        bool waited = false;
        if (waitSock >= 0)
        {
            intptr_t sock = -1;
            bool pending = false;
            {
                std::lock_guard<std::mutex> g(m->lock);
                if (m->game.state == NET_OPEN)
                {
                    sock = m->game.ws->Socket();
                    pending = m->game.ws->Pending() > 0;
                }
            }
            if (sock >= 0)
            {
                WaitSocketReadable(sock, pending, 4);
                waited = true;
            }
        }
        if (!waited)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    std::lock_guard<std::mutex> g(m->lock);
    if (m->game.state == NET_OPEN)
        m->game.ws->Close(1000);
    m->game.state = NET_CLOSED;
    if (m->page.state == NET_OPEN)
        m->page.ws->Close(1000);
    m->page.state = NET_CLOSED;
}

void Net::Shutdown()
{
    {
        std::lock_guard<std::mutex> g(m->lock);
        if (!m->started)
            return;
        m->started = false;
        m->quit = true;
    }
    feed::Stop(nullptr, true);
    xfer::Shutdown();
    rtc::Shutdown();
    if (m->thread.joinable())
        m->thread.join();
    feed::Shutdown();
}

} // namespace jkzone
