// JK Zone Spectator Feed (jkzone_feed.h), matching tristamus' OpenJKDF2
// origin/web-mp kit 310 protocol (stdComm_WSRelay.c, maps.js, mods.js; 0BSD).

#include "jkzone_feed.h"
#include "jkzone_json.h"
#include "jkzone_util.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <cmath>

#ifndef JKZONE_FEED_CORE_ONLY
#include "jkzone_ws.h"
#include "jkzone_xfer.h"

#include <curl/curl.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

extern "C" void jkzone_LogLine(const char* pLine);
#endif

extern "C" void jkzone_EncodeMotionFeedTail(uint8_t pOut[8], double motionNow, uint32_t motionWarp)
{
    uint32_t t32 = (uint32_t)(int64_t)std::floor(motionNow + 0.5);
    uint16_t warp = (uint16_t)motionWarp;
    uint16_t mark = (uint16_t)STDCOMM_JKZONE_FEED_TIMED;
    pOut[0] = (uint8_t)(t32 & 0xFFu);
    pOut[1] = (uint8_t)((t32 >> 8) & 0xFFu);
    pOut[2] = (uint8_t)((t32 >> 16) & 0xFFu);
    pOut[3] = (uint8_t)((t32 >> 24) & 0xFFu);
    pOut[4] = (uint8_t)(warp & 0xFFu);
    pOut[5] = (uint8_t)((warp >> 8) & 0xFFu);
    pOut[6] = (uint8_t)(mark & 0xFFu);
    pOut[7] = (uint8_t)((mark >> 8) & 0xFFu);
}

namespace jkzone {
namespace feed {

// ---------------------------------------------------------------------------
// Pure protocol helpers

static bool IsLowerHex(const std::string& s, size_t exactLen)
{
    if (s.size() != exactLen)
        return false;
    for (char c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return false;
    return true;
}

bool IsValidToken(const std::string& token)
{
    return IsLowerHex(token, 32);
}

bool IsValidSha256(const std::string& sha)
{
    return IsLowerHex(sha, 64);
}

std::string StripQuery(const std::string& url)
{
    size_t q = url.find('?');
    return q == std::string::npos ? url : url.substr(0, q);
}

std::string BuildFeedWsUrl(const std::string& lobbyUrl, int room, const std::string& token)
{
    if (room <= 0 || !IsValidToken(token) || lobbyUrl.empty())
        return "";

    std::string base = lobbyUrl;
    while (!base.empty() && base.front() == ' ')
        base.erase(0, 1);
    while (!base.empty() && base.back() == ' ')
        base.pop_back();
    if (base.empty())
        return "";

    if (base.compare(0, 6, "wss://") == 0 || base.compare(0, 5, "ws://") == 0)
    {
        // keep scheme
    }
    else if (base.compare(0, 8, "https://") == 0)
    {
        base = "wss://" + base.substr(8);
    }
    else if (base.compare(0, 7, "http://") == 0)
    {
        base = "ws://" + base.substr(7);
    }
    else if (base.find("://") != std::string::npos)
    {
        return "";
    }
    else
    {
        base = "wss://" + base;
    }

    size_t schemeEnd = base.find("://");
    size_t authorityStart = schemeEnd + 3;
    if (authorityStart >= base.size())
        return "";

    // Strip any query string from the lobby URL before deriving /feed/<room>.
    size_t q = base.find('?', authorityStart);
    if (q != std::string::npos)
        base.resize(q);

    // Must have a non-empty host authority.
    size_t firstSlash = base.find('/', authorityStart);
    std::string authority = firstSlash == std::string::npos
                                ? base.substr(authorityStart)
                                : base.substr(authorityStart, firstSlash - authorityStart);
    if (authority.empty())
        return "";

    // Match stdComm_WSRelay.c: cut at last "/relay" in path, else trim trailing '/'.
    if (firstSlash != std::string::npos)
    {
        size_t cut = base.rfind("/relay");
        if (cut != std::string::npos && cut >= firstSlash)
            base.resize(cut);
        else
            while (base.size() > firstSlash && base.back() == '/')
                base.pop_back();
    }

    return base + "/feed/" + std::to_string(room) + "?up=" + token;
}

std::string FeedWsUrlToHttp(const std::string& feedWsUrl)
{
    if (feedWsUrl.compare(0, 6, "wss://") == 0)
        return "https://" + feedWsUrl.substr(6);
    if (feedWsUrl.compare(0, 5, "ws://") == 0)
        return "http://" + feedWsUrl.substr(5);
    return feedWsUrl;
}

std::string MakeKeyHeaderPacket(const KeyHeaderInfo& info)
{
    std::string out = "JKF1{\"v\":1,\"game\":";
    out += info.mots ? "\"mots\"" : "\"jk1\"";
    out += ",\"episode\":" + json::Quote(info.episode);
    out += ",\"map\":" + json::Quote(info.map);
    out += ",\"t\":" + std::to_string((unsigned long long)info.gameMs);
    out += ",\"mode\":" + std::to_string(info.modeFlags);
    out += ",\"sum\":" + std::to_string((unsigned long long)info.checksum);
    out += ",\"tail\":" + json::Quote(info.tail);
    if (!info.sha.empty())
        out += ",\"sha\":" + json::Quote(info.sha);
    if (!info.lib.empty())
        out += ",\"lib\":" + json::Quote(info.lib);
    out += "}";
    return out;
}

std::string MakeKeyEndPacket()
{
    return "JKF1{\"v\":1,\"end\":true}";
}

static bool IsPrintableAscii(const std::string& s)
{
    for (unsigned char c : s)
        if (c < 0x20 || c > 0x7e)
            return false;
    return true;
}

ControlMsg ParseFeedControl(const std::string& text)
{
    ControlMsg m;
    if (text == "key")
    {
        m.kind = CTRL_KEY;
        return m;
    }
    if (text.compare(0, 4, "say ") == 0)
    {
        std::string payload = text.substr(4);
        if (!payload.empty() && payload.size() <= 126 && IsPrintableAscii(payload))
        {
            m.kind = CTRL_SAY;
            m.text = std::move(payload);
        }
        return m;
    }
    if (text.compare(0, 4, "mod ") == 0)
    {
        std::string fp = text.substr(4);
        if (IsValidSha256(fp))
        {
            m.kind = CTRL_UPLOAD_MOD;
            m.fp = std::move(fp);
        }
        return m;
    }
    if (text.compare(0, 4, "map ") == 0)
    {
        size_t sp = text.find(' ', 4);
        if (sp != std::string::npos && sp > 4)
        {
            std::string name = text.substr(4, sp - 4);
            std::string fp = text.substr(sp + 1);
            if (name.size() <= 63 && IsPrintableAscii(name) && IsValidSha256(fp))
            {
                m.kind = CTRL_UPLOAD_MAP;
                m.name = std::move(name);
                m.fp = std::move(fp);
            }
        }
        return m;
    }
    return m;
}

LobbyFeedCmd ParseLobbyFeedLine(const std::string& rest)
{
    LobbyFeedCmd cmd;
    if (rest.empty())
        return cmd;

    size_t sp = rest.find(' ');
    std::string tok1 = sp == std::string::npos ? rest : rest.substr(0, sp);
    if (tok1 == "off")
    {
        cmd.kind = LOBBY_FEED_OFF;
        return cmd;
    }
    if (sp == std::string::npos)
        return cmd;

    // Parse positive decimal room number.
    if (tok1.empty() || tok1.size() > 9)
        return cmd;
    int room = 0;
    for (char c : tok1)
    {
        if (c < '0' || c > '9')
            return cmd;
        room = room * 10 + (c - '0');
    }
    if (room <= 0)
        return cmd;

    size_t tok2Start = sp + 1;
    size_t sp2 = rest.find(' ', tok2Start);
    std::string tok2 = sp2 == std::string::npos ? rest.substr(tok2Start) : rest.substr(tok2Start, sp2 - tok2Start);
    if (!IsValidToken(tok2))
        return cmd;

    cmd.kind = LOBBY_FEED_START;
    cmd.room = room;
    cmd.token = std::move(tok2);
    return cmd;
}

std::string MakeUploadInfoJson(const UploadOfferMeta& meta, uint32_t& outParts)
{
    outParts = 0;
    if (meta.status != "ok" || meta.streamSize == 0)
    {
        std::string st = meta.status == "ok" || meta.status.empty() ? "error" : meta.status;
        std::string j = "{\"status\":" + json::Quote(st);
        if (!meta.name.empty())
            j += ",\"name\":" + json::Quote(meta.name);
        if (!meta.ext.empty())
            j += ",\"ext\":" + json::Quote(meta.ext);
        return j + "}";
    }

    uint64_t parts64 = (meta.streamSize + kUploadBlockBytes - 1) / kUploadBlockBytes;
    outParts = (uint32_t)parts64;
    std::string j = "{\"status\":\"ok\"";
    if (!meta.name.empty())
        j += ",\"name\":" + json::Quote(meta.name);
    if (!meta.ext.empty())
        j += ",\"ext\":" + json::Quote(meta.ext);
    j += ",\"size\":" + std::to_string((unsigned long long)meta.size);
    j += ",\"sha256\":" + json::Quote(meta.sha256);
    j += ",\"streamSize\":" + std::to_string((unsigned long long)meta.streamSize);
    j += ",\"refsBytes\":" + std::to_string((unsigned long long)meta.refsBytes);
    if (!meta.streamSha256.empty())
        j += ",\"streamSha256\":" + json::Quote(meta.streamSha256);
    j += ",\"z\":" + std::to_string((unsigned long long)kUploadBlockBytes);
    j += ",\"parts\":" + std::to_string((unsigned long long)outParts);
    j += "}";
    return j;
}

std::string EncodeUploadBlock(const uint8_t* pData, size_t len)
{
    // CODEC_STORED = 0: accepted by maps.js feedGet and feed.js without requiring zlib.
    std::string body;
    body.resize(1 + len);
    body[0] = 0;
    if (len && pData)
        memcpy(&body[1], pData, len);
    return body;
}

// ---------------------------------------------------------------------------
// Batcher

Batcher::Batcher() = default;

void Batcher::Reset(uint64_t nowMs)
{
    m_open = false;
    m_openAt = 0;
    m_sinceMs = nowMs;
    m_parts.clear();
    m_partsSize = 0;
    m_out.clear();
    m_chunksSent = 0;
    m_bytesSent = 0;
    m_packetsQueued = 0;
    m_keysSent = 0;
    m_keyActive = false;
    m_keyKind = CHUNK_KEY_START;
    m_keyParts.clear();
    m_keySize = 0;
    m_keyChunks.clear();
    m_keyBytes = 0;
    m_keyPackets = 0;
    m_keyFailed.clear();
    m_keyWant = true;
    m_keyAt = 0;
    m_hasKeyAt = false;
    m_keyAskAt = 0;
    m_hasKeyAsk = false;
    m_said.clear();
}

void Batcher::OnSocketOpen(uint64_t nowMs)
{
    m_open = true;
    m_openAt = nowMs;
    m_keyWant = true;
}

void Batcher::OnSocketClosed()
{
    m_open = false;
    m_parts.clear();
    m_partsSize = 0;
    m_out.clear();
    m_keyActive = false;
    m_keyParts.clear();
    m_keySize = 0;
    m_keyChunks.clear();
    m_keyBytes = 0;
    m_keyPackets = 0;
    m_keyFailed.clear();
    m_keyWant = true;
}

std::string Batcher::BuildRecord(const void* pData, size_t len)
{
    std::string rec;
    rec.resize(2 + len);
    rec[0] = (char)(len & 0xFFu);
    rec[1] = (char)((len >> 8) & 0xFFu);
    if (len && pData)
        memcpy(&rec[2], pData, len);
    return rec;
}

std::string Batcher::BuildChunk(uint8_t kind, const std::vector<std::string>& parts, size_t bodySize)
{
    std::string out;
    out.resize(1 + bodySize);
    out[0] = (char)kind;
    size_t at = 1;
    for (const std::string& p : parts)
    {
        if (!p.empty())
        {
            memcpy(&out[at], p.data(), p.size());
            at += p.size();
        }
    }
    return out;
}

void Batcher::CloseLiveChunk()
{
    if (!m_partsSize)
        return;
    m_out.push_back(BuildChunk(CHUNK_LIVE, m_parts, m_partsSize));
    m_parts.clear();
    m_partsSize = 0;
}

bool Batcher::CopyPacket(const void* pData, size_t len)
{
    if (!m_open || len > 0xFFFFu)
        return false;
    if (m_partsSize > 0 && m_partsSize + 2 + len > kMaxChunkBytes)
        CloseLiveChunk();
    std::string rec = BuildRecord(pData, len);
    m_partsSize += rec.size();
    m_parts.push_back(std::move(rec));
    m_packetsQueued++;
    return true;
}

bool Batcher::KeyWanted(bool isHost, bool newLevel, uint64_t nowMs)
{
    if (!m_open || !isHost || m_keyActive || m_out.size() > 8)
        return false;
    if (!newLevel && !m_keyWant && m_hasKeyAt && (nowMs < m_keyAt || nowMs - m_keyAt < kKeyMs))
        return false;
    m_keyWant = false;
    m_keyAt = nowMs;
    m_hasKeyAt = true;
    return true;
}

void Batcher::KeyBegin(const std::string& headPacket)
{
    CloseLiveChunk();
    m_keyActive = true;
    m_keyKind = CHUNK_KEY_START;
    m_keyParts.clear();
    m_keySize = 0;
    m_keyChunks.clear();
    m_keyBytes = 0;
    m_keyPackets = 0;
    m_keyFailed.clear();
    KeyAdd(headPacket.data(), headPacket.size());
}

void Batcher::KeyAdd(const void* pData, size_t len)
{
    if (!m_keyActive || !m_keyFailed.empty())
        return;
    if (len > 0xFFFFu)
    {
        m_keyFailed = "a message of " + std::to_string(len) + " bytes";
        return;
    }
    if (m_keySize > 0 && m_keySize + 2 + len > kMaxChunkBytes)
    {
        m_keyChunks.push_back(BuildChunk(m_keyKind, m_keyParts, m_keySize));
        m_keyParts.clear();
        m_keySize = 0;
        m_keyKind = CHUNK_KEY_CONT;
    }
    std::string rec = BuildRecord(pData, len);
    m_keySize += rec.size();
    m_keyBytes += rec.size();
    m_keyPackets++;
    m_keyParts.push_back(std::move(rec));
    if (m_keyBytes > kKeyMaxBytes)
        m_keyFailed = "over " + std::to_string(kKeyMaxBytes / (1024 * 1024)) + " MiB";
}

bool Batcher::KeyEnd(std::string* pNoteOut)
{
    if (!m_keyActive)
        return false;
    std::string endPkt = MakeKeyEndPacket();
    KeyAdd(endPkt.data(), endPkt.size());
    m_keyActive = false;

    if (!m_keyFailed.empty())
    {
        if (pNoteOut)
            *pNoteOut = "JKZone: feed: keyframe not sent, " + m_keyFailed;
        m_keyParts.clear();
        m_keySize = 0;
        m_keyChunks.clear();
        return false;
    }
    if (m_keySize > 0)
    {
        m_keyChunks.push_back(BuildChunk(m_keyKind, m_keyParts, m_keySize));
        m_keyParts.clear();
        m_keySize = 0;
    }
    size_t chunkCount = m_keyChunks.size();
    for (std::string& c : m_keyChunks)
        m_out.push_back(std::move(c));
    m_keyChunks.clear();
    m_keysSent++;
    if (pNoteOut)
    {
        char buf[160];
        snprintf(buf, sizeof(buf), "JKZone: feed: keyframe, %zu packets in %zu chunks, %.1f KiB",
                 m_keyPackets, chunkCount, (double)m_keyBytes / 1024.0);
        *pNoteOut = buf;
    }
    return true;
}

void Batcher::OnControl(const ControlMsg& msg, bool isHost, uint64_t nowMs)
{
    if (msg.kind == CTRL_KEY)
    {
        if (!m_hasKeyAsk || (nowMs >= m_keyAskAt && nowMs - m_keyAskAt >= kKeyAskMs))
        {
            m_keyAskAt = nowMs;
            m_hasKeyAsk = true;
            m_keyWant = true;
        }
    }
    else if (msg.kind == CTRL_SAY)
    {
        if (isHost && m_said.size() < kSaidMax)
            m_said.push_back(msg.text);
    }
}

bool Batcher::TakeSay(std::string& out)
{
    if (m_said.empty())
        return false;
    out = std::move(m_said.front());
    m_said.pop_front();
    return true;
}

void Batcher::ClearSaid()
{
    m_said.clear();
}

std::vector<std::string> Batcher::FlushTick(uint64_t nowMs, std::string* pLogLineOut)
{
    std::vector<std::string> sendNow;
    if (m_open)
    {
        CloseLiveChunk();
        for (size_t n = 0; n < kSendsPerTick && !m_out.empty(); n++)
        {
            std::string chunk = std::move(m_out.front());
            m_out.pop_front();
            m_chunksSent++;
            m_bytesSent += chunk.size();
            sendNow.push_back(std::move(chunk));
        }
        if (m_out.size() > kQueueMax)
        {
            m_out.clear();
            m_keyWant = true;
            if (pLogLineOut && pLogLineOut->empty())
                *pLogLineOut = "JKZone: feed: too far behind, starting again from a keyframe";
        }
    }
    else
    {
        m_parts.clear();
        m_partsSize = 0;
        m_out.clear();
        m_keyWant = true;
    }

    if (nowMs >= m_sinceMs && nowMs - m_sinceMs >= kLogMs)
    {
        double secs = (double)(nowMs - m_sinceMs) / 1000.0;
        if (secs < 0.001)
            secs = 0.001;
        if (pLogLineOut)
        {
            char buf[256];
            snprintf(buf, sizeof(buf),
                     "JKZone: feed: %llu packets in %llu chunks, %.1f KiB in %llu s (%.2f KiB/s)%s",
                     (unsigned long long)m_packetsQueued,
                     (unsigned long long)m_chunksSent,
                     (double)m_bytesSent / 1024.0,
                     (unsigned long long)llround(secs),
                     ((double)m_bytesSent / 1024.0) / secs,
                     m_keysSent == 0 ? "" : (m_keysSent > 1 ? ", multiple keyframes" : ", 1 keyframe"));
            if (m_keysSent > 1)
            {
                snprintf(buf, sizeof(buf),
                         "JKZone: feed: %llu packets in %llu chunks, %.1f KiB in %llu s (%.2f KiB/s), %llu keyframes",
                         (unsigned long long)m_packetsQueued,
                         (unsigned long long)m_chunksSent,
                         (double)m_bytesSent / 1024.0,
                         (unsigned long long)llround(secs),
                         ((double)m_bytesSent / 1024.0) / secs,
                         (unsigned long long)m_keysSent);
            }
            *pLogLineOut = buf;
        }
        m_packetsQueued = 0;
        m_chunksSent = 0;
        m_bytesSent = 0;
        m_keysSent = 0;
        m_sinceMs = nowMs;
    }
    return sendNow;
}

// ---------------------------------------------------------------------------
// Live feed transport & HTTP PUT uploader

#ifndef JKZONE_FEED_CORE_ONLY

namespace {

static const int kFeedConnectMs = 5000;

struct UploadRecord
{
    bool running = false;
    bool ok = false;
    uint64_t atMs = 0;
};

struct UploadJob
{
    uint64_t generation = 0;
    std::string feedHttpUrl;
    std::string fp;
    std::string mapNameHint;
    bool preferMap = false;
    bool mots = false;
    std::string caBundle;
    std::string userAgent;
};

struct Runtime
{
    std::mutex lock;
    std::condition_variable cv;
    std::thread worker;
    bool workerStarted = false;
    bool quit = false;

    std::atomic<bool> openFast{false};
    std::atomic<bool> mots{false};

    // Active feed target
    bool wantOpen = false;
    uint64_t generation = 0;
    std::string url;
    int room = 0;
    bool isHost = false;
    std::string caBundle;
    std::string userAgent;

    // Socket + reconnect state (owned exclusively by worker thread)
    std::unique_ptr<WsClient> ws{new WsClient()};
    bool wsOpen = false;
    uint64_t wsGen = 0;
    int tries = 0;
    uint64_t retryAt = 0;
    uint64_t lastFlushAt = 0;

    // Lobby re-ask backoff
    bool reaskPending = false;
    uint64_t reaskAt = 0;
    uint64_t reaskMs = 0;
    std::function<void()> askCb;

    Batcher batcher;

    // Serial upload worker (joined on Shutdown)
    std::mutex upLock;
    std::condition_variable upCv;
    std::thread upWorker;
    bool upStarted = false;
    std::deque<UploadJob> upQueue;
    std::map<std::string, UploadRecord> upHistory;
} R;

static void Log(const char* fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    jkzone_LogLine(buf);
}

static size_t DiscardWriteCb(void*, size_t size, size_t nmemb, void*)
{
    return size * nmemb;
}

static bool IsAliveGen(uint64_t gen)
{
    std::lock_guard<std::mutex> g(R.lock);
    return !R.quit && R.wantOpen && R.generation == gen;
}

static void SleepInterruptible(uint64_t ms, uint64_t gen)
{
    uint64_t until = NowMs() + ms;
    while (NowMs() < until)
    {
        if (!IsAliveGen(gen))
            return;
        uint64_t left = until - NowMs();
        std::this_thread::sleep_for(std::chrono::milliseconds(left < 50 ? left : 50));
    }
}

static long HttpPutOnce(const std::string& url, const void* pBody, size_t bodyLen,
                        const std::string& caBundle, const std::string& userAgent)
{
    CURL* curl = curl_easy_init();
    if (!curl)
        return 0;

    struct curl_slist* hdrs = nullptr;
    hdrs = curl_slist_append(hdrs, "Content-Type: application/octet-stream");
    hdrs = curl_slist_append(hdrs, "Expect:");

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PUT");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, pBody ? pBody : "");
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)bodyLen);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, DiscardWriteCb);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 10000L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 20000L);
    if (!userAgent.empty())
        curl_easy_setopt(curl, CURLOPT_USERAGENT, userAgent.c_str());

    if (url.compare(0, 8, "https://") == 0)
    {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
        curl_easy_setopt(curl, CURLOPT_SSLVERSION, (long)CURL_SSLVERSION_TLSv1_2);
        if (!caBundle.empty())
        {
            struct curl_blob blob;
            blob.data = (void*)caBundle.data();
            blob.len = caBundle.size();
            blob.flags = CURL_BLOB_COPY;
            curl_easy_setopt(curl, CURLOPT_CAINFO, NULL);
            curl_easy_setopt(curl, CURLOPT_CAPATH, NULL);
            curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &blob);
            curl_easy_setopt(curl, CURLOPT_SSLCERTTYPE, "PEM");
        }
    }

    CURLcode res = curl_easy_perform(curl);
    long status = 0;
    if (res == CURLE_OK)
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);

    curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);
    return status;
}

static bool PutWithRetries(const std::string& base, const std::string& query, const std::string& part,
                           const void* pBody, size_t bodyLen, const UploadJob& job, std::string& why)
{
    std::string target = base + part + query;
    for (int t = 0; t < kUploadTries; t++)
    {
        if (!IsAliveGen(job.generation))
        {
            why = "gone";
            return false;
        }
        long status = HttpPutOnce(target, pBody, bodyLen, job.caBundle, job.userAgent);
        if (status >= 200 && status < 300)
            return true;
        if (status == 400 || status == 403 || status == 404 || status == 413)
        {
            why = "refused (" + std::to_string(status) + ")";
            return false;
        }
        if (t + 1 >= kUploadTries || !IsAliveGen(job.generation))
        {
            why = status ? ("failed (" + std::to_string(status) + ")") : "failed";
            return false;
        }
        uint64_t backoffMs = 2000ull << t;
        SleepInterruptible(backoffMs, job.generation);
    }
    why = "failed";
    return false;
}

static bool ResolveOfferForUpload(const UploadJob& job, int& outKind, xfer::HostedOfferInfo& outOffer)
{
    uint64_t waited = 0;
    const int order[2] = { job.preferMap ? xfer::KIND_MAP : xfer::KIND_MAP,
                           job.preferMap ? xfer::KIND_MOD : xfer::KIND_MOD };
    (void)order;
    while (IsAliveGen(job.generation))
    {
        xfer::HostedOfferInfo mapInfo, modInfo;
        bool hasMap = xfer::GetHostedOfferInfo(xfer::KIND_MAP, mapInfo);
        bool hasMod = xfer::GetHostedOfferInfo(xfer::KIND_MOD, modInfo);

        if (hasMap && mapInfo.ready && mapInfo.status == "ok" && mapInfo.sha256 == job.fp)
        {
            outKind = xfer::KIND_MAP;
            outOffer = mapInfo;
            return true;
        }
        if (hasMod && modInfo.ready && modInfo.status == "ok" && modInfo.sha256 == job.fp)
        {
            outKind = xfer::KIND_MOD;
            outOffer = modInfo;
            return true;
        }

        // Keep waiting if an offer is still being hashed/planned on xfer's thread.
        bool anyPending = (hasMap && !mapInfo.ready) || (hasMod && !modInfo.ready);
        if (!anyPending || waited >= kUploadReadyMs)
            return false;

        SleepInterruptible(250, job.generation);
        waited += 250;
    }
    return false;
}

static bool RunUploadJob(const UploadJob& job)
{
    size_t q = job.feedHttpUrl.find('?');
    if (q == std::string::npos || !IsValidSha256(job.fp))
        return false;

    int kind = xfer::KIND_MAP;
    xfer::HostedOfferInfo offer;
    if (!ResolveOfferForUpload(job, kind, offer))
        return false;

    UploadOfferMeta meta;
    meta.status = offer.status;
    meta.name = offer.name;
    meta.ext = offer.ext.empty() ? (job.mots ? "goo" : "gob") : offer.ext;
    meta.size = offer.size;
    meta.sha256 = offer.sha256;
    meta.streamSize = offer.streamSize;
    meta.refsBytes = offer.refsBytes;
    meta.streamSha256 = offer.streamSha256;

    uint32_t parts = 0;
    std::string infoJson = MakeUploadInfoJson(meta, parts);
    std::string base = job.feedHttpUrl.substr(0, q) + "/mod/" + job.fp + "/";
    std::string query = job.feedHttpUrl.substr(q);

    uint64_t began = NowMs();
    uint64_t sentBytes = 0;
    std::string why;

    if (!PutWithRetries(base, query, "info", infoJson.data(), infoJson.size(), job, why))
    {
        Log("JKZone: feed: did not send %s to the match's feed: %s",
            kind == xfer::KIND_MOD ? "the mod" : "the map", why.c_str());
        return false;
    }
    sentBytes += infoJson.size();

    std::vector<uint8_t> raw;
    for (uint32_t b = 0; b < parts; b++)
    {
        if (!IsAliveGen(job.generation))
        {
            Log("JKZone: feed: stopped uploading %s: gone",
                kind == xfer::KIND_MOD ? "the mod" : "the map");
            return false;
        }
        uint64_t offset = (uint64_t)b * kUploadBlockBytes;
        size_t count = (size_t)std::min<uint64_t>(kUploadBlockBytes, offer.streamSize - offset);
        if (!xfer::ReadHostedOfferRange(kind, job.fp, offset, count, raw) || raw.size() != count)
        {
            Log("JKZone: feed: did not send %s to the match's feed: offer gone",
                kind == xfer::KIND_MOD ? "the mod" : "the map");
            return false;
        }
        std::string body = EncodeUploadBlock(raw.data(), raw.size());
        uint64_t t0 = NowMs();
        if (!PutWithRetries(base, query, std::to_string(b), body.data(), body.size(), job, why))
        {
            Log("JKZone: feed: did not send %s to the match's feed: %s",
                kind == xfer::KIND_MOD ? "the mod" : "the map", why.c_str());
            return false;
        }
        uint64_t took = NowMs() - t0;
        uint64_t budget = (uint64_t)body.size() * 1000ull / kUploadRateBps;
        sentBytes += body.size();
        uint64_t pauseMs = took > budget ? (took / 2) : (budget - took);
        if (pauseMs > 0 && b + 1 < parts)
            SleepInterruptible(pauseMs, job.generation);
    }

    uint64_t elapsedMs = NowMs() - began;
    Log("JKZone: feed: sent %s %s to the match's feed (%u blocks, %llu KiB in %llu s)",
        kind == xfer::KIND_MOD ? "mod" : "map",
        meta.name.c_str(),
        (unsigned)parts,
        (unsigned long long)((sentBytes + 512) / 1024),
        (unsigned long long)((elapsedMs + 500) / 1000));
    return true;
}

static void UploadWorkerMain()
{
    for (;;)
    {
        UploadJob job;
        std::string histKey;
        {
            std::unique_lock<std::mutex> g(R.upLock);
            R.upCv.wait(g, [] {
                std::lock_guard<std::mutex> g2(R.lock);
                return R.quit || !R.upQueue.empty();
            });
            {
                std::lock_guard<std::mutex> g2(R.lock);
                if (R.quit)
                    break;
            }
            if (R.upQueue.empty())
                continue;
            job = std::move(R.upQueue.front());
            R.upQueue.pop_front();
            histKey = job.feedHttpUrl + " " + job.fp;
        }

        bool ok = RunUploadJob(job);

        std::lock_guard<std::mutex> g(R.upLock);
        auto it = R.upHistory.find(histKey);
        if (it != R.upHistory.end())
        {
            it->second.running = false;
            it->second.ok = ok;
            it->second.atMs = NowMs();
        }
    }
}

static void QueueUpload(uint64_t gen, const std::string& feedWsUrl, const std::string& fp,
                        const std::string& mapNameHint, bool preferMap,
                        const std::string& caBundle, const std::string& userAgent)
{
    std::string httpUrl = FeedWsUrlToHttp(feedWsUrl);
    if (httpUrl.find('?') == std::string::npos || !IsValidSha256(fp))
        return;

    std::string key = httpUrl + " " + fp;
    uint64_t now = NowMs();

    std::lock_guard<std::mutex> g(R.upLock);
    auto it = R.upHistory.find(key);
    if (it != R.upHistory.end())
    {
        if (it->second.running)
            return;
        if (it->second.ok && now >= it->second.atMs && now - it->second.atMs < kUploadAgainMs)
            return;
    }
    if (R.upHistory.size() > 16)
        R.upHistory.clear();
    UploadRecord rec;
    rec.running = true;
    rec.ok = false;
    rec.atMs = now;
    R.upHistory[key] = rec;

    UploadJob job;
    job.generation = gen;
    job.feedHttpUrl = std::move(httpUrl);
    job.fp = fp;
    job.mapNameHint = mapNameHint;
    job.preferMap = preferMap;
    job.mots = R.mots.load();
    job.caBundle = caBundle;
    job.userAgent = userAgent;

    if (!R.upStarted)
    {
        R.upStarted = true;
        R.upWorker = std::thread(UploadWorkerMain);
    }
    R.upQueue.push_back(std::move(job));
    R.upCv.notify_one();
}

// Called with R.lock held.
static void ScheduleReaskLocked(uint64_t now)
{
    if (R.reaskPending)
        return;
    R.reaskMs = R.reaskMs ? std::min<uint64_t>(R.reaskMs * 2, kAskMaxMs) : kAskMs;
    R.reaskAt = now + R.reaskMs;
    R.reaskPending = true;
    Log("JKZone: feed: asking for it again in %llu s", (unsigned long long)((R.reaskMs + 500) / 1000));
}

// Called with R.lock held.
static void StopLocked(const char* pWhy, bool cancelReask)
{
    bool wasActive = R.wantOpen;
    R.wantOpen = false;
    R.generation++;
    R.openFast.store(false);
    R.batcher.OnSocketClosed();
    R.batcher.ClearSaid();
    if (cancelReask)
    {
        R.reaskPending = false;
        R.reaskMs = 0;
    }
    if (wasActive && pWhy && pWhy[0])
        Log("JKZone: feed: stopped, %s", pWhy);
}

static void WorkerMain()
{
    std::deque<WsFrame> frames;
    for (;;)
    {
        uint64_t now = NowMs();
        bool doOpen = false;
        bool doReask = false;
        std::string openUrl, openCa, openUa;
        uint64_t openGen = 0;
        std::function<void()> askCb;

        {
            std::lock_guard<std::mutex> g(R.lock);
            if (R.quit)
                break;

            if (R.wsOpen && (!R.wantOpen || R.wsGen != R.generation))
            {
                R.ws->Close(1000);
                R.wsOpen = false;
                R.wsGen = 0;
                R.openFast.store(false);
            }

            if (R.wantOpen && !R.wsOpen && now >= R.retryAt)
            {
                doOpen = true;
                openUrl = R.url;
                openCa = R.caBundle;
                openUa = R.userAgent;
                openGen = R.generation;
            }
            else if (!R.wantOpen && R.reaskPending && now >= R.reaskAt)
            {
                R.reaskPending = false;
                doReask = true;
                askCb = R.askCb;
            }
        }

        if (doReask && askCb)
            askCb();

        if (doOpen)
        {
            std::unique_ptr<WsClient> ws(new WsClient());
            std::string err;
            bool ok = ws->Open(openUrl, kFeedConnectMs,
                               openCa.empty() ? nullptr : openCa.c_str(),
                               openUa.empty() ? nullptr : openUa.c_str(), err);

            std::lock_guard<std::mutex> g(R.lock);
            if (R.quit || !R.wantOpen || R.generation != openGen)
            {
                if (ok)
                    ws->Close(1000);
                continue;
            }
            now = NowMs();
            if (!ok)
            {
                Log("JKZone: feed: %s", err.c_str());
                StopLocked("not opened", false);
                ScheduleReaskLocked(now);
            }
            else
            {
                R.ws.swap(ws);
                R.wsOpen = true;
                R.wsGen = openGen;
                R.tries = 0;
                R.lastFlushAt = now;
                R.batcher.OnSocketOpen(now);
                R.openFast.store(true);
                Log("JKZone: feed: sending to %s", StripQuery(openUrl).c_str());
            }
        }

        // Pump open socket, handle inbound controls, flush 250 ms batches.
        std::vector<UploadJob> pendingUploads;
        intptr_t sock = -1;
        bool pendingTx = false;
        {
            std::lock_guard<std::mutex> g(R.lock);
            if (R.quit)
                break;
            now = NowMs();

            if (R.wsOpen)
            {
                std::string err;
                frames.clear();
                bool alive = R.ws->Pump(frames, err);
                for (auto& f : frames)
                {
                    if (f.opcode != WS_TEXT)
                        continue;
                    ControlMsg ctrl = ParseFeedControl(f.data);
                    if (ctrl.kind == CTRL_KEY || ctrl.kind == CTRL_SAY)
                    {
                        R.batcher.OnControl(ctrl, R.isHost, now);
                    }
                    else if ((ctrl.kind == CTRL_UPLOAD_MOD || ctrl.kind == CTRL_UPLOAD_MAP) && R.isHost)
                    {
                        UploadJob uj;
                        uj.generation = R.generation;
                        uj.feedHttpUrl = R.url;
                        uj.fp = ctrl.fp;
                        uj.mapNameHint = ctrl.name;
                        uj.preferMap = (ctrl.kind == CTRL_UPLOAD_MAP);
                        uj.caBundle = R.caBundle;
                        uj.userAgent = R.userAgent;
                        pendingUploads.push_back(std::move(uj));
                    }
                }

                if (!alive)
                {
                    int code = R.ws->CloseCode();
                    R.ws->Close();
                    R.wsOpen = false;
                    R.openFast.store(false);
                    uint64_t openAt = R.batcher.OpenAt();
                    R.batcher.OnSocketClosed();

                    if (code == 4002)
                    {
                        StopLocked("closed (4002)", true);
                    }
                    else if (code == 1000 || code == 1003 || code == 1008 || code == 4001 || R.tries >= kRetries)
                    {
                        if (openAt && now >= openAt && now - openAt >= kAskResetMs)
                            R.reaskMs = 0;
                        char why[64];
                        snprintf(why, sizeof(why), "closed (%d)", code);
                        StopLocked(why, false);
                        ScheduleReaskLocked(now);
                    }
                    else
                    {
                        R.tries++;
                        uint64_t delayMs = std::min<uint64_t>(1000ull << (R.tries - 1), kRetryMaxMs);
                        R.retryAt = now + delayMs;
                    }
                }
                else
                {
                    if (now >= R.lastFlushAt && now - R.lastFlushAt >= kBatchMs)
                    {
                        R.lastFlushAt = now;
                        std::string logLine;
                        std::vector<std::string> chunks = R.batcher.FlushTick(now, &logLine);
                        for (const std::string& ch : chunks)
                            R.ws->SendBinary(ch.data(), ch.size());
                        if (!logLine.empty())
                            jkzone_LogLine(logLine.c_str());
                    }
                    sock = R.ws->Socket();
                    pendingTx = R.ws->Pending() > 0;
                }
            }
        }

        for (auto& uj : pendingUploads)
            QueueUpload(uj.generation, uj.feedHttpUrl, uj.fp, uj.mapNameHint, uj.preferMap, uj.caBundle, uj.userAgent);

        if (sock >= 0)
        {
            WaitSocketReadable(sock, pendingTx, 20);
        }
        else
        {
            std::unique_lock<std::mutex> g(R.lock);
            R.cv.wait_for(g, std::chrono::milliseconds(50), [] {
                return R.quit || (R.wantOpen && !R.wsOpen && NowMs() >= R.retryAt);
            });
        }
    }

    std::lock_guard<std::mutex> g(R.lock);
    if (R.wsOpen)
        R.ws->Close(1000);
    R.wsOpen = false;
    R.openFast.store(false);
}

static void EnsureWorkerLocked()
{
    if (!R.workerStarted)
    {
        R.workerStarted = true;
        R.quit = false;
        R.worker = std::thread(WorkerMain);
    }
}

} // namespace

void SetAskCallback(std::function<void()> cb)
{
    std::lock_guard<std::mutex> g(R.lock);
    R.askCb = std::move(cb);
}

void SetMots(bool mots)
{
    R.mots.store(mots);
}

void OnLobbyFeed(const std::string& rest, int seatRoom, bool isHost,
                 const std::string& lobbyUrl, const std::string& caBundle,
                 const std::string& userAgent)
{
    LobbyFeedCmd cmd = ParseLobbyFeedLine(rest);
    if (cmd.kind == LOBBY_FEED_OFF)
    {
        std::lock_guard<std::mutex> g(R.lock);
        StopLocked("the lobby stopped it", true);
        R.cv.notify_all();
        return;
    }
    if (cmd.kind != LOBBY_FEED_START)
        return;
    if (seatRoom <= 0 || cmd.room != seatRoom)
        return;

    std::string feedUrl = BuildFeedWsUrl(lobbyUrl, cmd.room, cmd.token);
    if (feedUrl.empty())
        return;

    std::lock_guard<std::mutex> g(R.lock);
    if (R.wantOpen && R.url == feedUrl)
        return;

    // WorkerMain owns R.ws and closes any prior generation on its next turn.
    uint64_t now = NowMs();
    R.generation++;
    R.openFast.store(false);
    R.wantOpen = true;
    R.url = feedUrl;
    R.room = cmd.room;
    R.isHost = isHost;
    R.caBundle = caBundle;
    R.userAgent = userAgent;
    R.tries = 0;
    R.retryAt = 0;
    R.lastFlushAt = now;
    R.reaskPending = false;
    R.batcher.Reset(now);
    EnsureWorkerLocked();
    R.cv.notify_all();
}

void Stop(const char* pWhy, bool cancelReask)
{
    std::lock_guard<std::mutex> g(R.lock);
    StopLocked(pWhy, cancelReask);
    R.cv.notify_all();
}

bool IsOpen()
{
    return R.openFast.load();
}

void CopyPacket(const void* pData, size_t len)
{
    if (!R.openFast.load() || !pData)
        return;
    std::lock_guard<std::mutex> g(R.lock);
    R.batcher.CopyPacket(pData, len);
}

bool TakeSay(std::string& out)
{
    if (!R.openFast.load())
        return false;
    std::lock_guard<std::mutex> g(R.lock);
    return R.batcher.TakeSay(out);
}

bool KeyWanted(bool newLevel)
{
    if (!R.openFast.load())
        return false;
    std::lock_guard<std::mutex> g(R.lock);
    return R.batcher.KeyWanted(R.isHost, newLevel, NowMs());
}

void KeyBegin(const KeyHeaderInfo& info)
{
    std::string head = MakeKeyHeaderPacket(info);
    std::lock_guard<std::mutex> g(R.lock);
    if (!R.wsOpen)
        return;
    R.batcher.KeyBegin(head);
}

void KeyPacket(const void* pData, size_t len)
{
    if (!pData)
        return;
    std::lock_guard<std::mutex> g(R.lock);
    R.batcher.KeyAdd(pData, len);
}

void KeyEnd()
{
    std::string note;
    {
        std::lock_guard<std::mutex> g(R.lock);
        if (!R.batcher.InKeyframe())
            return;
        R.batcher.KeyEnd(&note);
    }
    if (!note.empty())
        jkzone_LogLine(note.c_str());
}

void Shutdown()
{
    {
        std::lock_guard<std::mutex> g(R.lock);
        R.quit = true;
        StopLocked(nullptr, true);
    }
    R.cv.notify_all();
    {
        std::lock_guard<std::mutex> g(R.upLock);
        R.upQueue.clear();
    }
    R.upCv.notify_all();
    if (R.worker.joinable())
        R.worker.join();
    if (R.upWorker.joinable())
        R.upWorker.join();
    {
        std::lock_guard<std::mutex> g(R.lock);
        R.workerStarted = false;
    }
    {
        std::lock_guard<std::mutex> g(R.upLock);
        R.upStarted = false;
        R.upHistory.clear();
    }
}

#endif // JKZONE_FEED_CORE_ONLY

} // namespace feed
} // namespace jkzone
