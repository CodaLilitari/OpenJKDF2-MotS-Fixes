// Levels and mods from a JK Zone game's host (jkzone_xfer.h), after the
// jkdf2mp browser build's packaging/wasm/maps.js and mods.js (tristamus'
// OpenJKDF2 fork, 0BSD).

#include "jkzone_xfer.h"
#include "jkzone_json.h"
#include "jkzone_net.h"
#include "jkzone_rtc.h"
#include "jkzone_util.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

extern "C" void jkzone_LogLine(const char* pLine);

namespace fs = std::filesystem;

namespace jkzone {
namespace xfer {

namespace {

const uint8_t kMagic[4] = {0x4A, 0x4B, 0x4D, 0x54}; // "JKMT"
const uint8_t kVersion = 1;
const size_t kHeader = 16;
enum
{
    T_INFO_REQ = 1,
    T_INFO = 2,
    T_CHUNK_REQ = 3,
    T_CHUNK = 4,
    T_BLOCK_REQ = 5,
    T_BLOCK = 6,
    T_STATUS = 7,
};

const uint64_t kMaxMapBytes = 1024ull * 1024 * 1024;
const uint64_t kMaxModBytes = 512ull * 1024 * 1024;
const uint32_t kMaxRefs = 65536;
const size_t kRefBytes = 40;
const uint32_t kChunkDirect = 16 * 1024;
const uint32_t kChunkRelay = 48 * 1024;
const uint64_t kWindowBytes = 1024 * 1024;
const uint32_t kMaxChunksPerReq = 128;
const uint64_t kInfoResendMs = 5000;
const uint64_t kInfoTimeoutMs = 20000;
const uint64_t kChunkResendMs = 5000;
const uint64_t kStallMs = 15000;
const uint64_t kStatusMs = 1000;
// A host sends no more than this through the lobby (about 1 MB/s per joiner),
// and keeps no more than this waiting on a link's map channel.
const uint64_t kRelayChunkGapMs = 50;
const size_t kDirectBacklog = 1024 * 1024;
const size_t kGobEntry = 136;

const char* kRetailEpisodes[] = {"jk1", "jk1ctf", "jk1mp", "jk1demo", "jk1mpdem", "jk1mpdemo",
                                 "jkm", "jkm_kfy", "jkm_mp", "jkm_saber"};
const char* kRetailGob[] = {"episode/JK1.gob", "episode/JK1CTF.gob", "episode/JK1MP.gob",
                            "episode/jk1demo.gob", "episode/jk1mpdem.gob", "episode/jk1mpdemo.gob",
                            "resource/Res1hi.gob", "resource/Res1low.gob", "resource/Res2.gob",
                            "resource/res1demo.gob"};
const char* kRetailGoo[] = {"episode/JKM.goo", "episode/JKM_KFY.goo", "episode/JKM_MP.goo", "episode/JKM_SABER.goo",
                            "resource/Jkmres.goo", "resource/JKMsndLO.goo"};

void Log(const char* fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    jkzone_LogLine(buf);
}

std::string Lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
    return s;
}

std::string HexSha(const uint8_t* p32)
{
    return ToHex(p32, 32);
}

std::string ShaOf(const uint8_t* p, size_t n)
{
    uint8_t out[32];
    Sha256::Hash(p, n, out);
    return HexSha(out);
}

uint32_t Rd32(const uint8_t* p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void Wr32(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

std::mutex g_rootLock;
std::string g_root;

fs::path Root()
{
    std::lock_guard<std::mutex> g(g_rootLock);
    return g_root.empty() ? fs::path(".") : fs::path(g_root);
}

// The bytes of [offset, offset + size) of a file.
bool ReadRange(const std::string& path, uint64_t offset, uint32_t size, std::vector<uint8_t>& out)
{
    out.resize(size);
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    bool ok = fseek(f, (long)offset, SEEK_SET) == 0 && fread(out.data(), 1, size, f) == size;
    fclose(f);
    return ok;
}

bool ReadFile(const std::string& path, std::vector<uint8_t>& out, uint64_t maxBytes)
{
    std::error_code ec;
    uint64_t size = fs::file_size(fs::path(path), ec);
    if (ec || size > maxBytes)
        return false;
    out.resize((size_t)size);
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    bool ok = size == 0 || fread(out.data(), 1, (size_t)size, f) == size;
    fclose(f);
    return ok;
}

// ---------------------------------------------------------------------------
// The retail GOBs: files found by content (maps.js contentIndex). Hashes are
// worked out per size, only when a file of that size is looked up.

struct Source
{
    std::string path;
    std::vector<GobEntry> entries;  // with the whole file last
    bool always = false;            // in resource/, which the engine always loads
};

class RetailIndex
{
public:
    explicit RetailIndex(const std::string& ext)
    {
        const char** list = ext == "goo" ? kRetailGoo : kRetailGob;
        size_t n = ext == "goo" ? sizeof(kRetailGoo) / sizeof(kRetailGoo[0]) : sizeof(kRetailGob) / sizeof(kRetailGob[0]);
        for (size_t i = 0; i < n; i++)
        {
            std::string path = FindPath(list[i]);
            if (path.empty())
                continue;
            Source s;
            s.path = path;
            uint64_t size = 0;
            if (!ParseGobFile(path, s.entries, &size))
                continue;
            GobEntry whole;
            whole.offset = 0;
            whole.size = (uint32_t)size;
            s.entries.push_back(whole);
            s.always = strncmp(list[i], "resource/", 9) == 0;
            sources.push_back(std::move(s));
        }
        for (size_t si = 0; si < sources.size(); si++)
            for (size_t ei = 0; ei < sources[si].entries.size(); ei++)
                if (sources[si].entries[ei].size > 0)
                    bySize[sources[si].entries[ei].size].push_back(std::make_pair(si, ei));
    }

    bool Empty() const { return sources.empty(); }
    bool HasSize(uint32_t size) const { return bySize.count(size) != 0; }

    // The source and entry of a file with this size and SHA-256, or false.
    bool Find(uint32_t size, const std::string& sha, size_t* pSrc, size_t* pEntry)
    {
        auto it = bySize.find(size);
        if (it == bySize.end())
            return false;
        auto& hashes = hashed[size];
        if (hashes.empty())
        {
            std::vector<uint8_t> bytes;
            for (auto& c : it->second)
            {
                const Source& s = sources[c.first];
                const GobEntry& e = s.entries[c.second];
                if (!ReadRange(s.path, e.offset, e.size, bytes))
                    continue;
                std::string h = ShaOf(bytes.data(), bytes.size());
                if (!hashes.count(h))
                    hashes[h] = c;
            }
            if (hashes.empty())
                hashes[""] = std::make_pair((size_t)-1, (size_t)-1);
        }
        auto f = hashes.find(sha);
        if (f == hashes.end() || f->second.first == (size_t)-1)
            return false;
        *pSrc = f->second.first;
        *pEntry = f->second.second;
        return true;
    }

    bool Read(size_t src, size_t entry, std::vector<uint8_t>& out)
    {
        const Source& s = sources[src];
        const GobEntry& e = s.entries[entry];
        return ReadRange(s.path, e.offset, e.size, out);
    }

private:
    std::vector<Source> sources;
    std::map<uint32_t, std::vector<std::pair<size_t, size_t>>> bySize;
    std::map<uint32_t, std::map<std::string, std::pair<size_t, size_t>>> hashed;
};

struct Ref
{
    uint32_t offset;
    uint32_t size;
    std::string sha;
};

std::vector<uint8_t> RefTable(const std::vector<Ref>& refs)
{
    std::vector<uint8_t> t(4 + refs.size() * kRefBytes, 0);
    Wr32(&t[0], (uint32_t)refs.size());
    for (size_t i = 0; i < refs.size(); i++)
    {
        uint8_t* p = &t[4 + i * kRefBytes];
        Wr32(p, refs[i].offset);
        Wr32(p + 4, refs[i].size);
        FromHex(refs[i].sha.c_str(), p + 8, 32);
    }
    return t;
}

struct Plan
{
    bool ok = false;
    std::string reason;
    std::vector<uint8_t> stream;
    uint32_t refsBytes = 0;
    size_t numRefs = 0;
};

// Splits bytes into what may be sent (maps.js planShareRanges): each range
// that is a copy of a retail file becomes a reference.
Plan PlanShare(const std::vector<uint8_t>& bytes, const std::vector<GobEntry>& ranges, RetailIndex& index)
{
    Plan p;
    std::vector<Ref> refs;
    size_t custom = 0;
    for (const GobEntry& e : ranges)
    {
        if (!e.size || (uint64_t)e.offset + e.size > bytes.size())
            continue;
        bool hit = false;
        std::string sha;
        if (index.HasSize(e.size))
        {
            sha = ShaOf(&bytes[e.offset], e.size);
            size_t s, en;
            hit = index.Find(e.size, sha, &s, &en);
        }
        if (hit)
            refs.push_back({e.offset, e.size, sha});
        else
            custom++;
    }
    if (!custom)
    {
        p.reason = "retail-only";
        return p;
    }
    std::sort(refs.begin(), refs.end(), [](const Ref& a, const Ref& b) {
        return a.offset != b.offset ? a.offset < b.offset : a.size > b.size;
    });
    std::vector<Ref> kept;
    uint64_t end = 0;
    for (const Ref& r : refs)
    {
        if (!kept.empty() && (uint64_t)r.offset + r.size <= end)
            continue;
        kept.push_back(r);
        end = std::max<uint64_t>(end, (uint64_t)r.offset + r.size);
    }
    if (kept.size() > kMaxRefs)
    {
        p.reason = "too-many-files";
        return p;
    }
    p.stream = RefTable(kept);
    p.refsBytes = (uint32_t)p.stream.size();
    uint64_t pos = 0;
    for (const Ref& r : kept)
    {
        if (r.offset > pos)
            p.stream.insert(p.stream.end(), bytes.begin() + (size_t)pos, bytes.begin() + r.offset);
        pos = std::max<uint64_t>(pos, (uint64_t)r.offset + r.size);
    }
    if (pos < bytes.size())
        p.stream.insert(p.stream.end(), bytes.begin() + (size_t)pos, bytes.end());
    p.numRefs = kept.size();
    p.ok = true;
    return p;
}

struct Info
{
    std::string status;
    std::string name, ext;
    uint64_t size = 0;
    std::string sha256;
    uint64_t streamSize = 0;
    uint32_t refsBytes = 0;
    std::string streamSha256;
    uint32_t z = 0;
};

bool ParseInfo(const std::string& text, Info& out)
{
    json::Value v;
    if (!json::Parse(text, v) || !v["status"].IsStr())
        return false;
    out.status = v["status"].Str();
    out.name = v["name"].Str();
    out.ext = v["ext"].Str();
    out.size = (uint64_t)v["size"].Num(0);
    out.sha256 = v["sha256"].Str();
    out.streamSize = (uint64_t)v["streamSize"].Num(0);
    out.refsBytes = (uint32_t)v["refsBytes"].Num(0);
    out.streamSha256 = v["streamSha256"].Str();
    out.z = (uint32_t)v["z"].Num(0);
    return true;
}

std::string InfoJson(const Info& i)
{
    std::string j = "{\"status\":" + json::Quote(i.status);
    if (!i.name.empty())
        j += ",\"name\":" + json::Quote(i.name);
    if (!i.ext.empty())
        j += ",\"ext\":" + json::Quote(i.ext);
    if (i.status == "ok")
    {
        j += ",\"size\":" + std::to_string(i.size) + ",\"sha256\":" + json::Quote(i.sha256) +
             ",\"streamSize\":" + std::to_string(i.streamSize) + ",\"refsBytes\":" + std::to_string(i.refsBytes);
        if (!i.streamSha256.empty())
            j += ",\"streamSha256\":" + json::Quote(i.streamSha256);
    }
    return j + "}";
}

bool IsHexSha(const std::string& s)
{
    return s.size() == 64 && IsHex(s) && Lower(s) == s;
}

// Puts a file back together from the stream and this game's retail GOBs,
// and checks it against the host's SHA-256 (maps.js rebuild).
bool Rebuild(const Info& info, const std::vector<uint8_t>& stream, RetailIndex& index, std::vector<uint8_t>& out, std::string& reason)
{
    if (stream.size() != info.streamSize || info.refsBytes < 4 || info.refsBytes > stream.size())
    {
        reason = "corrupt";
        return false;
    }
    uint32_t count = Rd32(&stream[0]);
    if (count > kMaxRefs || 4 + (uint64_t)count * kRefBytes != info.refsBytes)
    {
        reason = "corrupt";
        return false;
    }
    std::vector<Ref> refs;
    for (uint32_t i = 0; i < count; i++)
    {
        const uint8_t* p = &stream[4 + i * kRefBytes];
        Ref r{Rd32(p), Rd32(p + 4), HexSha(p + 8)};
        if (!r.size || (uint64_t)r.offset + r.size > info.size || (!refs.empty() && r.offset < refs.back().offset))
        {
            reason = "corrupt";
            return false;
        }
        refs.push_back(r);
    }
    out.assign((size_t)info.size, 0);
    size_t src = info.refsBytes;
    uint64_t pos = 0;
    for (const Ref& r : refs)
    {
        if (r.offset > pos)
        {
            size_t n = (size_t)(r.offset - pos);
            if (src + n > stream.size())
            {
                reason = "corrupt";
                return false;
            }
            memcpy(&out[(size_t)pos], &stream[src], n);
            src += n;
        }
        pos = std::max<uint64_t>(pos, (uint64_t)r.offset + r.size);
    }
    if (stream.size() - src != info.size - pos)
    {
        reason = "corrupt";
        return false;
    }
    if (stream.size() > src)
        memcpy(&out[(size_t)pos], &stream[src], stream.size() - src);

    std::vector<uint8_t> bytes;
    for (const Ref& r : refs)
    {
        size_t s, e;
        if (!index.Find(r.size, r.sha, &s, &e) || !index.Read(s, e, bytes) || bytes.size() != r.size)
        {
            reason = "missing-retail";
            return false;
        }
        memcpy(&out[r.offset], bytes.data(), r.size);
    }
    if (ShaOf(out.data(), out.size()) != info.sha256)
    {
        reason = "mismatch";
        return false;
    }
    return true;
}

std::string MessageFor(const std::string& reason, const std::string& name, const std::string& ext)
{
    std::string game = ext == "goo" ? "Mysteries of the Sith" : "Jedi Knight";
    std::string other = ext == "goo" ? "Jedi Knight" : "Mysteries of the Sith";
    if (reason == "retail" || reason == "retail-missing")
        return "This game runs an original " + game + " level that isn't in your game folder.";
    if (reason == "other-game")
        return "This game is for " + other + ", and this one runs " + game + ".";
    if (reason == "missing-retail")
        return "The host's level uses original " + game + " files that weren't found in your game folder.";
    if (reason == "mismatch" || reason == "corrupt")
        return "The host's level didn't arrive whole. Try joining again.";
    if (reason == "no-answer")
        return "The host didn't answer about its level, and your game folder doesn't have it.";
    if (reason == "stalled")
        return "The download from the host stalled. Try joining again.";
    if (reason == "too-big")
        return "The host's level is too big to send.";
    if (reason == "none")
        return "The host doesn't have its level to send (" + name + "." + ext + ").";
    if (reason == "retail-only")
        return "The host's level is made of original game files only, and your game folder doesn't have it.";
    if (reason == "install")
        return "The host's level couldn't be saved into your episode folder.";
    if (reason == "cancelled")
        return "The download was cancelled.";
    if (reason == "other-map")
        return "The host offered another level than the one it runs.";
    return "The host's level couldn't be sent (" + reason + ").";
}

bool Install(const std::string& name, const std::string& ext, const std::vector<uint8_t>& bytes)
{
    std::string ep = FindPath("episode");
    fs::path dir = ep.empty() ? Root() / "episode" : fs::path(ep);
    std::error_code ec;
    fs::create_directories(dir, ec);
    // Into the file of that name that's there, whatever its case.
    std::string existing = FindPath("episode/" + name + "." + ext);
    fs::path target = existing.empty() ? dir / (name + "." + ext) : fs::path(existing);
    fs::path tmp = target;
    tmp += ".jkzone-part";
    FILE* f = fopen(tmp.string().c_str(), "wb");
    if (!f)
        return false;
    bool ok = bytes.empty() || fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    ok = fclose(f) == 0 && ok;
    if (!ok)
    {
        fs::remove(tmp, ec);
        return false;
    }
#ifdef _WIN32
    fs::remove(target, ec);
#endif
    fs::rename(tmp, target, ec);
    if (ec)
    {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// The transfer thread

struct Offer
{
    int kind = 0;
    bool ready = false;
    Info info;
    std::vector<uint8_t> stream;
    uint8_t id[8] = {0};
    std::string name;
    std::vector<std::pair<uint32_t, bool>> waiting; // INFO_REQ before ready: (from, direct)
};

struct Upload
{
    uint32_t to = 0;
    int kind = 0;
    std::shared_ptr<Offer> offer;
    uint32_t chunk = 0;
    std::deque<uint32_t> parts;
    std::set<uint32_t> queued;
    bool direct = false;
    uint64_t lastSent = 0;
};

struct Job
{
    int kind = 0;
    std::string name, ext;     // a level
    std::string modFp;         // a mod
    int state = STATE_BUSY;
    std::string reason;
    bool cancelled = false;

    // asking
    uint64_t started = 0, lastAsk = 0;
    bool haveInfo = false;
    Info info;
    // downloading
    uint32_t chunk = 0;
    uint32_t numChunks = 0;
    std::vector<uint8_t> stream;
    std::vector<uint8_t> got;
    uint32_t received = 0, next = 0;
    uint64_t bytes = 0;
    std::map<uint32_t, uint64_t> asked;
    uint64_t lastProgress = 0;
    bool downloading = false;
    bool rebuilding = false;
    // the result (a mod's pack; a level is installed)
    std::vector<uint8_t> result;
    uint64_t lastStatus = 0;
};

struct Frame
{
    uint32_t from;
    std::string data;
    bool direct;
};

struct State
{
    std::mutex lock;
    std::condition_variable cv;
    std::thread worker;
    bool quit = false;
    std::deque<Frame> inbox;
    std::map<int, std::shared_ptr<Offer>> offers;
    std::map<std::string, std::shared_ptr<Upload>> uploads;
    std::map<int, std::shared_ptr<Job>> jobs;
    // work for the thread to do on an offer (prepare)
    std::deque<std::function<void()>> tasks;
} S;

void EnsureWorker();

std::string Frame_(uint8_t type, uint32_t to, int kind, const void* body, size_t bodyLen)
{
    std::string f(kHeader + bodyLen, '\0');
    uint8_t* b = (uint8_t*)&f[0];
    Wr32(b, to == 1 ? 0 : 1); // idFrom: the relay stamps a joiner's own
    Wr32(b + 4, to);
    memcpy(b + 8, kMagic, 4);
    b[12] = type;
    b[13] = kVersion;
    b[14] = (uint8_t)kind;
    if (bodyLen)
        memcpy(b + kHeader, body, bodyLen);
    return f;
}

// Over the link's map channel if it's up, else through the lobby.
bool Send(uint32_t to, const std::string& f, bool* pDirect = nullptr)
{
    uint32_t peer = to;
    if (rtc::Open(peer) && rtc::SendMap(peer, f.data(), f.size()))
    {
        if (pDirect)
            *pDirect = true;
        return true;
    }
    if (pDirect)
        *pDirect = false;
    if (f.size() > 65536)
        return false;
    return Net::Get().SendRelayRaw(f.data(), f.size());
}

// --- host side, with S.lock held

void SendInfoLocked(Offer& o, uint32_t to, std::vector<std::pair<uint32_t, std::string>>& out)
{
    std::string json = InfoJson(o.info);
    out.emplace_back(to, Frame_(T_INFO, to, o.kind, json.data(), json.size()));
}

std::shared_ptr<Offer> OfferFor(const uint8_t* id, int kind)
{
    auto it = S.offers.find(kind);
    if (it != S.offers.end() && it->second->ready && it->second->info.status == "ok" && !memcmp(it->second->id, id, 8))
        return it->second;
    for (auto& kv : S.offers)
        if (kv.second->ready && kv.second->info.status == "ok" && !memcmp(kv.second->id, id, 8))
            return kv.second;
    return nullptr;
}

void OnHostFrame(uint32_t from, uint8_t type, int kind, const std::string& data, bool direct,
                 std::vector<std::pair<uint32_t, std::string>>& out)
{
    if (from < 2)
        return;
    const uint8_t* b = (const uint8_t*)data.data();
    if (type == T_INFO_REQ)
    {
        auto it = S.offers.find(kind);
        if (it == S.offers.end())
            return;
        Offer& o = *it->second;
        if (o.ready)
            SendInfoLocked(o, from, out);
        else if (o.waiting.size() < 64)
            o.waiting.emplace_back(from, direct);
    }
    else if (type == T_CHUNK_REQ && data.size() >= kHeader + 20)
    {
        std::shared_ptr<Offer> o = OfferFor(b + kHeader, kind);
        if (!o)
            return;
        uint32_t size = Rd32(b + kHeader + 8);
        uint32_t first = Rd32(b + kHeader + 12);
        uint32_t count = std::min(Rd32(b + kHeader + 16), kMaxChunksPerReq);
        if (size != kChunkDirect && size != kChunkRelay)
            return;
        std::string key = std::to_string(from) + " " + std::to_string(o->kind) + " " + std::to_string(size);
        auto& up = S.uploads[key];
        if (!up || up->offer != o)
        {
            up = std::make_shared<Upload>();
            up->to = from;
            up->kind = kind;
            up->offer = o;
            up->chunk = size;
        }
        up->direct = direct;
        for (uint32_t i = first; i < first + count && (uint64_t)i * size < o->stream.size(); i++)
        {
            if (up->queued.insert(i).second)
                up->parts.push_back(i);
        }
    }
    else if (type == T_STATUS && kind == KIND_NEXT)
    {
        // How far along a joiner is with our next level: this build hosts no
        // playlist, so there's no score screen waiting on it.
    }
    // Blocks: this build never says z, so joiners ask it for chunks.
}

// What goes out to the joiners now: as much as a link's map channel takes,
// and about 1 MB/s through the lobby.
void PumpUploadsLocked(std::vector<std::pair<uint32_t, std::string>>& out)
{
    uint64_t now = NowMs();
    for (auto it = S.uploads.begin(); it != S.uploads.end();)
    {
        Upload& u = *it->second;
        if (u.parts.empty())
        {
            it = S.uploads.erase(it);
            continue;
        }
        bool direct = rtc::Open(u.to);
        int budget = 0;
        if (direct)
        {
            size_t backlog = rtc::MapBacklog(u.to);
            budget = backlog >= kDirectBacklog ? 0 : (int)((kDirectBacklog - backlog) / u.chunk) + 1;
        }
        else if (now - u.lastSent >= kRelayChunkGapMs)
            budget = 1;
        while (budget-- > 0 && !u.parts.empty())
        {
            uint32_t p = u.parts.front();
            u.parts.pop_front();
            u.queued.erase(p);
            uint64_t at = (uint64_t)p * u.chunk;
            size_t n = (size_t)std::min<uint64_t>(u.chunk, u.offer->stream.size() - at);
            std::string body(12 + n, '\0');
            memcpy(&body[0], u.offer->id, 8);
            Wr32((uint8_t*)&body[8], p);
            memcpy(&body[12], &u.offer->stream[(size_t)at], n);
            out.emplace_back(u.to, Frame_(T_CHUNK, u.to, u.kind, body.data(), body.size()));
            u.lastSent = now;
        }
        ++it;
    }
}

// --- joiner side, with S.lock held

void AskInfoLocked(Job& j, std::vector<std::pair<uint32_t, std::string>>& out)
{
    j.lastAsk = NowMs();
    out.emplace_back(1, Frame_(T_INFO_REQ, 1, j.kind, nullptr, 0));
}

void FailLocked(Job& j, const std::string& reason)
{
    if (j.state != STATE_BUSY)
        return;
    j.state = STATE_FAILED;
    j.reason = reason;
    Log("JKZone: %s download failed: %s", j.kind == KIND_MOD ? "mod" : "level", reason.c_str());
}

void AskChunksLocked(Job& j, uint32_t first, uint32_t count, std::vector<std::pair<uint32_t, std::string>>& out)
{
    uint8_t body[20];
    FromHex(j.info.sha256.c_str(), body, 8);
    Wr32(body + 8, j.chunk);
    Wr32(body + 12, first);
    Wr32(body + 16, count);
    out.emplace_back(1, Frame_(T_CHUNK_REQ, 1, j.kind, body, sizeof(body)));
    uint64_t now = NowMs();
    for (uint32_t i = first; i < first + count; i++)
        j.asked[i] = now;
}

void PumpDownloadLocked(Job& j, std::vector<std::pair<uint32_t, std::string>>& out)
{
    uint32_t window = std::max<uint32_t>(4, (uint32_t)(kWindowBytes / j.chunk));
    uint32_t batch = std::max<uint32_t>(1, window / 2);
    while (j.next < j.numChunks)
    {
        uint32_t room = window > j.asked.size() ? window - (uint32_t)j.asked.size() : 0;
        uint32_t count = std::min(std::min(j.numChunks - j.next, room), kMaxChunksPerReq);
        if (count < std::min(batch, j.numChunks - j.next))
            break;
        AskChunksLocked(j, j.next, count, out);
        j.next += count;
    }
}

void StartDownloadLocked(Job& j, std::vector<std::pair<uint32_t, std::string>>& out)
{
    j.downloading = true;
    j.chunk = rtc::Open(1) ? kChunkDirect : kChunkRelay;
    j.numChunks = (uint32_t)((j.info.streamSize + j.chunk - 1) / j.chunk);
    j.stream.assign((size_t)j.info.streamSize, 0);
    j.got.assign(j.numChunks, 0);
    j.lastProgress = NowMs();
    Log("JKZone: getting %s from the host: %llu bytes to send of %llu", j.kind == KIND_MOD ? "its mod" : (j.name + "." + j.ext).c_str(),
        (unsigned long long)j.info.streamSize, (unsigned long long)j.info.size);
    PumpDownloadLocked(j, out);
}

// The info is in: checks it, and uses this game's own copy if it's the same.
// Returns true when there's a download to start.
bool TakeInfoLocked(Job& j)
{
    const Info& i = j.info;
    if (i.status != "ok")
    {
        FailLocked(j, i.status);
        return false;
    }
    if (j.kind != KIND_MOD && Lower(i.name) != Lower(j.name))
    {
        FailLocked(j, "other-map");
        return false;
    }
    if (j.kind != KIND_MOD && i.ext != j.ext)
    {
        FailLocked(j, "other-game");
        return false;
    }
    if (j.kind == KIND_MOD && !i.ext.empty() && !j.ext.empty() && i.ext != j.ext)
    {
        FailLocked(j, "other-game");
        return false;
    }
    uint64_t maxBytes = j.kind == KIND_MOD ? kMaxModBytes + 16 + 50000ull * kGobEntry : kMaxMapBytes;
    if (!(i.size > 0 && i.size <= maxBytes))
    {
        FailLocked(j, "too-big");
        return false;
    }
    if (!(i.refsBytes >= 4 && i.streamSize >= i.refsBytes && i.streamSize <= i.size + 4 + (uint64_t)kMaxRefs * kRefBytes) || !IsHexSha(i.sha256))
    {
        FailLocked(j, "corrupt");
        return false;
    }
    if (j.kind == KIND_MOD && Lower(i.sha256) != Lower(j.modFp))
    {
        FailLocked(j, "other-mod");
        return false;
    }
    return true;
}

void OnJoinerFrame(uint8_t type, int kind, const std::string& data, std::vector<std::pair<uint32_t, std::string>>& out)
{
    auto it = S.jobs.find(kind);
    if (it == S.jobs.end())
        return;
    Job& j = *it->second;
    if (j.state != STATE_BUSY || j.cancelled)
        return;
    const uint8_t* b = (const uint8_t*)data.data();
    if (type == T_INFO && !j.haveInfo)
    {
        if (!ParseInfo(data.substr(kHeader), j.info))
            return;
        j.haveInfo = true;
        j.lastProgress = NowMs();
        // A level of ours that's the host's needs nothing (handled by the
        // thread: hashing takes a moment).
    }
    else if (type == T_CHUNK && j.downloading && data.size() >= kHeader + 12)
    {
        uint8_t id[8];
        FromHex(j.info.sha256.c_str(), id, 8);
        if (memcmp(b + kHeader, id, 8))
            return;
        uint32_t i = Rd32(b + kHeader + 8);
        if (i >= j.numChunks || j.got[i])
            return;
        uint64_t at = (uint64_t)i * j.chunk;
        size_t len = (size_t)std::min<uint64_t>(j.chunk, j.info.streamSize - at);
        if (data.size() != kHeader + 12 + len)
            return;
        memcpy(&j.stream[(size_t)at], b + kHeader + 12, len);
        j.got[i] = 1;
        j.asked.erase(i);
        j.received++;
        j.bytes += len;
        j.lastProgress = NowMs();
        PumpDownloadLocked(j, out);
    }
}

void WorkerMain();

void EnsureWorker()
{
    if (!S.worker.joinable())
    {
        S.quit = false;
        S.worker = std::thread(WorkerMain);
    }
}

// The work on a job that takes a while (hashing, rebuilding), without the
// lock.
void FinishJob(std::shared_ptr<Job> jp)
{
    Job& j = *jp;
    std::string ext = j.kind == KIND_MOD ? (j.ext.empty() ? "gob" : j.ext) : j.ext;
    RetailIndex index(ext);
    std::vector<uint8_t> out;
    std::string reason;
    bool ok = Rebuild(j.info, j.stream, index, out, reason);
    std::lock_guard<std::mutex> g(S.lock);
    j.rebuilding = false;
    j.stream.clear();
    j.stream.shrink_to_fit();
    if (j.cancelled)
    {
        FailLocked(j, "cancelled");
        return;
    }
    if (!ok)
    {
        FailLocked(j, reason);
        return;
    }
    if (j.kind == KIND_MOD)
    {
        j.result.swap(out);
        j.state = STATE_READY;
        Log("JKZone: got the host's mod (%llu bytes)", (unsigned long long)j.result.size());
        return;
    }
    if (!Install(j.name, j.ext, out))
    {
        FailLocked(j, "install");
        return;
    }
    j.state = STATE_READY;
    Log("JKZone: installed %s.%s from the host", j.name.c_str(), j.ext.c_str());
}

// A job whose info just came: this game's own copy may already be the host's.
void CheckLocalCopy(std::shared_ptr<Job> jp)
{
    Job& j = *jp;
    std::string local = j.kind == KIND_MOD ? "" : FindPath("episode/" + j.name + "." + j.ext);
    bool same = false;
    if (!local.empty())
    {
        std::error_code ec;
        uint64_t size = fs::file_size(fs::path(local), ec);
        same = !ec && size == j.info.size && FileSha256(local) == Lower(j.info.sha256);
    }
    std::vector<std::pair<uint32_t, std::string>> out;
    {
        std::lock_guard<std::mutex> g(S.lock);
        j.rebuilding = false;
        if (j.state != STATE_BUSY)
            return;
        if (same)
        {
            j.state = STATE_READY;
            Log("JKZone: this game's %s.%s is the host's", j.name.c_str(), j.ext.c_str());
            return;
        }
        if (!j.cancelled)
            StartDownloadLocked(j, out);
    }
    for (auto& f : out)
        Send(f.first, f.second);
}

void WorkerMain()
{
    std::vector<std::shared_ptr<Job>> infoChecks, finishes;
    for (;;)
    {
        std::deque<Frame> frames;
        std::deque<std::function<void()>> tasks;
        std::vector<std::pair<uint32_t, std::string>> out;
        {
            std::unique_lock<std::mutex> g(S.lock);
            S.cv.wait_for(g, std::chrono::milliseconds(10), [] { return S.quit || !S.inbox.empty() || !S.tasks.empty(); });
            if (S.quit)
                break;
            frames.swap(S.inbox);
            tasks.swap(S.tasks);

            for (Frame& f : frames)
            {
                const uint8_t* b = (const uint8_t*)f.data.data();
                uint8_t type = b[12];
                int kind = b[14];
                if (b[13] != kVersion || (kind != KIND_MAP && kind != KIND_MOD && kind != KIND_NEXT))
                    continue;
                if (type == T_INFO_REQ || type == T_CHUNK_REQ || type == T_BLOCK_REQ || type == T_STATUS)
                    OnHostFrame(f.from, type, kind, f.data, f.direct, out);
                else if (f.from == 1)
                    OnJoinerFrame(type, kind, f.data, out);
            }

            // Offers that got ready answer who asked meanwhile.
            for (auto& kv : S.offers)
            {
                Offer& o = *kv.second;
                if (o.ready && !o.waiting.empty())
                {
                    for (auto& w : o.waiting)
                        SendInfoLocked(o, w.first, out);
                    o.waiting.clear();
                }
            }
            PumpUploadsLocked(out);

            // Jobs: asking, resending, stalls, the next level's status.
            uint64_t now = NowMs();
            for (auto& kv : S.jobs)
            {
                std::shared_ptr<Job> jp = kv.second;
                Job& j = *jp;
                if (j.state != STATE_BUSY)
                    continue;
                if (j.cancelled)
                {
                    FailLocked(j, "cancelled");
                    continue;
                }
                if (!j.haveInfo)
                {
                    if (now - j.started > kInfoTimeoutMs)
                        FailLocked(j, "no-answer");
                    else if (now - j.lastAsk >= kInfoResendMs)
                        AskInfoLocked(j, out);
                }
                else if (!j.downloading && !j.rebuilding)
                {
                    if (TakeInfoLocked(j))
                    {
                        j.rebuilding = true; // hashing our copy, then maybe downloading
                        infoChecks.push_back(jp);
                    }
                }
                else if (j.downloading && !j.rebuilding)
                {
                    if (j.received == j.numChunks)
                    {
                        j.downloading = false;
                        j.rebuilding = true;
                        finishes.push_back(jp);
                    }
                    else if (now - j.lastProgress > kStallMs)
                        FailLocked(j, "stalled");
                    else
                    {
                        std::vector<uint32_t> late;
                        for (auto& a : j.asked)
                            if (now - a.second > kChunkResendMs)
                                late.push_back(a.first);
                        std::sort(late.begin(), late.end());
                        for (size_t k = 0; k < late.size();)
                        {
                            uint32_t first = late[k], count = 1;
                            while (k + count < late.size() && late[k + count] == first + count && count < kMaxChunksPerReq)
                                count++;
                            AskChunksLocked(j, first, count, out);
                            k += count;
                        }
                    }
                }
                if (j.kind == KIND_NEXT && now - j.lastStatus >= kStatusMs)
                {
                    j.lastStatus = now;
                    float p = j.downloading && j.info.streamSize ? (float)j.bytes / (float)j.info.streamSize : -1.0f;
                    char body[256];
                    snprintf(body, sizeof(body), "{\"n\":%s,\"s\":%d,\"p\":%.3f}", json::Quote(j.name).c_str(), j.state, p);
                    out.emplace_back(1, Frame_(T_STATUS, 1, KIND_NEXT, body, strlen(body)));
                }
            }
        }

        for (auto& f : out)
            Send(f.first, f.second);
        for (auto& t : tasks)
            t();
        for (auto& jp : infoChecks)
            CheckLocalCopy(jp);
        infoChecks.clear();
        for (auto& jp : finishes)
            FinishJob(jp);
        finishes.clear();
    }
}

std::shared_ptr<Job> StartJob(int kind, const std::string& name, const std::string& ext, const std::string& modFp)
{
    std::lock_guard<std::mutex> g(S.lock);
    EnsureWorker();
    auto jp = std::make_shared<Job>();
    jp->kind = kind;
    jp->name = name;
    jp->ext = ext;
    jp->modFp = modFp;
    jp->started = NowMs();
    jp->lastAsk = 0;
    S.jobs[kind] = jp;
    S.cv.notify_one();
    return jp;
}

int WaitJob(std::shared_ptr<Job> jp, std::string& err, const ProgressFn& progress, const std::function<bool()>& pump)
{
    for (;;)
    {
        int state;
        uint64_t done, total;
        {
            std::lock_guard<std::mutex> g(S.lock);
            state = jp->state;
            done = jp->bytes;
            total = jp->downloading ? jp->info.streamSize : 0;
        }
        if (state != STATE_BUSY)
            break;
        if (progress)
            progress(done, total);
        if (pump && !pump())
        {
            std::lock_guard<std::mutex> g(S.lock);
            jp->cancelled = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::lock_guard<std::mutex> g(S.lock);
    if (jp->state == STATE_FAILED)
        err = jp->kind == KIND_MOD ? "The host's mod couldn't be got (" + jp->reason + ")." : MessageFor(jp->reason, jp->name, jp->ext);
    return jp->state;
}

// Gets an offer ready on the transfer thread: work() returns the info and
// the stream.
void PrepareOffer(int kind, const std::string& name, std::function<void(Offer&)> work)
{
    auto o = std::make_shared<Offer>();
    o->kind = kind;
    o->name = name;
    {
        std::lock_guard<std::mutex> g(S.lock);
        EnsureWorker();
        S.offers[kind] = o;
        S.tasks.push_back([o, work]() {
            Offer done;
            done.kind = o->kind;
            done.name = o->name;
            work(done);
            std::lock_guard<std::mutex> g2(S.lock);
            o->info = done.info;
            o->stream.swap(done.stream);
            if (o->info.status == "ok")
                FromHex(o->info.sha256.c_str(), o->id, 8);
            o->ready = true;
        });
    }
    S.cv.notify_one();
}

} // namespace

// ---------------------------------------------------------------------------

void SetGameRoot(const std::string& root)
{
    std::lock_guard<std::mutex> g(g_rootLock);
    g_root = root;
}

std::string FindPath(const std::string& rel)
{
    fs::path cur = Root();
    size_t at = 0;
    std::error_code ec;
    while (at < rel.size())
    {
        size_t slash = rel.find_first_of("/\\", at);
        std::string part = rel.substr(at, slash == std::string::npos ? std::string::npos : slash - at);
        at = slash == std::string::npos ? rel.size() : slash + 1;
        if (part.empty())
            continue;
        fs::path exact = cur / part;
        if (fs::exists(exact, ec))
        {
            cur = exact;
            continue;
        }
        bool found = false;
        std::string want = Lower(part);
        for (auto it = fs::directory_iterator(cur, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
        {
            if (Lower(it->path().filename().string()) == want)
            {
                cur = it->path();
                found = true;
                break;
            }
        }
        if (!found)
            return "";
    }
    return cur.string();
}

bool IsRetailEpisode(const std::string& name)
{
    std::string n = Lower(name);
    size_t dot = n.rfind('.');
    if (dot != std::string::npos && (n.substr(dot) == ".gob" || n.substr(dot) == ".goo"))
        n = n.substr(0, dot);
    for (const char* r : kRetailEpisodes)
        if (n == r)
            return true;
    return false;
}

bool ValidEpisodeName(const std::string& name)
{
    if (name.empty() || name.size() > 31)
        return false;
    for (char c : name)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == ' ' || c == '.'))
            return false;
    return name[0] != '.';
}

bool ParseGob(const uint8_t* p, size_t n, std::vector<GobEntry>& out)
{
    out.clear();
    if (n < 16 || memcmp(p, "GOB ", 4) || Rd32(p + 4) != 20)
        return false;
    uint32_t tableOffs = Rd32(p + 8);
    if ((uint64_t)tableOffs + 4 > n)
        return false;
    uint32_t count = Rd32(p + tableOffs);
    if ((uint64_t)tableOffs + 4 + (uint64_t)count * kGobEntry > n)
        return false;
    for (uint32_t i = 0; i < count; i++)
    {
        const uint8_t* e = p + tableOffs + 4 + (size_t)i * kGobEntry;
        GobEntry g;
        g.offset = Rd32(e);
        int32_t size = (int32_t)Rd32(e + 4);
        if (size < 0 || (uint64_t)g.offset + (uint32_t)size > n)
            return false;
        g.size = (uint32_t)size;
        size_t len = 0;
        while (len < 128 && e[8 + len])
            len++;
        g.name.assign((const char*)e + 8, len);
        out.push_back(g);
    }
    return true;
}

bool ParseGobFile(const std::string& path, std::vector<GobEntry>& out, uint64_t* pSize)
{
    out.clear();
    std::error_code ec;
    uint64_t size = fs::file_size(fs::path(path), ec);
    if (ec || size < 16)
        return false;
    if (pSize)
        *pSize = size;
    std::vector<uint8_t> head;
    if (!ReadRange(path, 0, 12, head) || memcmp(head.data(), "GOB ", 4) || Rd32(&head[4]) != 20)
        return false;
    uint32_t tableOffs = Rd32(&head[8]);
    std::vector<uint8_t> countBytes;
    if ((uint64_t)tableOffs + 4 > size || !ReadRange(path, tableOffs, 4, countBytes))
        return false;
    uint32_t count = Rd32(countBytes.data());
    if ((uint64_t)tableOffs + 4 + (uint64_t)count * kGobEntry > size)
        return false;
    std::vector<uint8_t> table;
    if (!ReadRange(path, tableOffs + 4, (uint32_t)(count * kGobEntry), table))
        return false;
    for (uint32_t i = 0; i < count; i++)
    {
        const uint8_t* e = &table[(size_t)i * kGobEntry];
        GobEntry g;
        g.offset = Rd32(e);
        int32_t esize = (int32_t)Rd32(e + 4);
        if (esize < 0 || (uint64_t)g.offset + (uint32_t)esize > size)
            return false;
        g.size = (uint32_t)esize;
        size_t len = 0;
        while (len < 128 && e[8 + len])
            len++;
        g.name.assign((const char*)e + 8, len);
        out.push_back(g);
    }
    return true;
}

std::string FileSha256(const std::string& path)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return "";
    Sha256 h;
    std::vector<uint8_t> buf(1 << 20);
    size_t n;
    while ((n = fread(buf.data(), 1, buf.size(), f)) > 0)
        h.Update(buf.data(), n);
    fclose(f);
    uint8_t out[32];
    h.Final(out);
    return HexSha(out);
}

bool InstallEpisode(const std::string& name, const std::string& ext, const std::vector<uint8_t>& bytes)
{
    return Install(name, ext, bytes);
}

// --- Mods (mods.js)

namespace {

// Files that differ between copies of the same mod without mattering to the
// game (mods.js packable).
bool Packable(const std::string& rel)
{
    size_t at = 0;
    std::string base;
    while (at <= rel.size())
    {
        size_t slash = rel.find('/', at);
        std::string part = rel.substr(at, slash == std::string::npos ? std::string::npos : slash - at);
        if (!part.empty() && (part[0] == '.' || Lower(part) == "__macosx"))
            return false;
        base = part;
        if (slash == std::string::npos)
            break;
        at = slash + 1;
    }
    std::string b = Lower(base);
    if (b == "thumbs.db" || b == "desktop.ini")
        return false;
    static const char* skip[] = {".exe", ".dll", ".ico", ".ini", ".txt", ".url", ".pdf", ".htm", ".html", ".zip", ".rar", ".7z", ".bak", ".tmp"};
    for (const char* s : skip)
    {
        size_t n = strlen(s);
        if (b.size() >= n && b.compare(b.size() - n, n, s) == 0)
            return false;
    }
    return true;
}

// A path a pack may hold (mods.js validRel).
bool ValidRel(const std::string& rel)
{
    if (rel.empty() || rel.size() > 127)
        return false;
    for (char c : rel)
        if ((unsigned char)c < 0x20 || (unsigned char)c > 0x7e)
            return false;
    int depth = 0;
    size_t at = 0;
    while (at <= rel.size())
    {
        size_t slash = rel.find('/', at);
        std::string p = rel.substr(at, slash == std::string::npos ? std::string::npos : slash - at);
        if (p.empty() || p == "." || p == ".." || p.find_first_of("\\:*?\"<>|") != std::string::npos || p.back() == ' ' || p.back() == '.')
            return false;
        if (slash == std::string::npos)
            break;
        if (++depth > 8)
            return false;
        at = slash + 1;
    }
    return true;
}

void Walk(const fs::path& dir, const std::string& rel, int depth, std::vector<ModFile>& out)
{
    std::error_code ec;
    for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
    {
        std::string n = it->path().filename().string();
        std::string r = rel.empty() ? n : rel + "/" + n;
        std::error_code ec2;
        if (it->is_directory(ec2))
        {
            if (depth < 8 && Packable(r))
                Walk(it->path(), r, depth + 1, out);
        }
        else if (it->is_regular_file(ec2) && Packable(r))
        {
            if (ValidRel(r))
            {
                ModFile f;
                f.rel = r;
                f.path = it->path().string();
                f.size = it->file_size(ec2);
                out.push_back(f);
            }
            else
                Log("JKZone: left out of the mod (name not shareable): %s", r.c_str());
        }
    }
}

// The pack's bytes (mods.js packPieces), into out (sized to fit).
bool BuildPack(const std::vector<ModFile>& files, std::vector<uint8_t>& out, std::vector<GobEntry>& entries, std::string& err)
{
    uint64_t data = 0;
    for (auto& f : files)
        data += f.size;
    if (files.size() > 50000)
    {
        err = "too-many-files";
        return false;
    }
    if (data > kMaxModBytes)
    {
        err = "too-big";
        return false;
    }
    uint64_t tableOffs = 12 + data;
    out.assign((size_t)(tableOffs + 4 + files.size() * kGobEntry), 0);
    memcpy(&out[0], "GOB ", 4);
    Wr32(&out[4], 20);
    Wr32(&out[8], (uint32_t)tableOffs);
    Wr32(&out[(size_t)tableOffs], (uint32_t)files.size());
    uint64_t at = 12;
    entries.clear();
    std::vector<uint8_t> bytes;
    for (size_t i = 0; i < files.size(); i++)
    {
        if (!ReadFile(files[i].path, bytes, kMaxModBytes) || bytes.size() != files[i].size)
        {
            err = "changed";
            return false;
        }
        if (!bytes.empty())
            memcpy(&out[(size_t)at], bytes.data(), bytes.size());
        uint8_t* e = &out[(size_t)tableOffs + 4 + i * kGobEntry];
        Wr32(e, (uint32_t)at);
        Wr32(e + 4, (uint32_t)files[i].size);
        memcpy(e + 8, files[i].rel.data(), files[i].rel.size());
        GobEntry g;
        g.offset = (uint32_t)at;
        g.size = (uint32_t)files[i].size;
        g.name = files[i].rel;
        entries.push_back(g);
        at += files[i].size;
    }
    return true;
}

} // namespace

bool ListModFiles(const std::string& dir, std::vector<ModFile>& out, std::string& err)
{
    out.clear();
    std::error_code ec;
    if (!fs::is_directory(fs::path(dir), ec))
    {
        err = "no folder " + dir;
        return false;
    }
    Walk(fs::path(dir), "", 0, out);
    // As JavaScript sorts strings: by UTF-16 units, the same as bytes for the
    // printable ASCII a pack's names are.
    std::sort(out.begin(), out.end(), [](const ModFile& a, const ModFile& b) { return a.rel < b.rel; });
    return true;
}

std::string ModFingerprint(const std::string& dir, std::string& err)
{
    std::vector<ModFile> files;
    if (!ListModFiles(dir, files, err))
        return "";
    uint64_t data = 0;
    for (auto& f : files)
        data += f.size;
    if (files.size() > 50000)
    {
        err = "too many files";
        return "";
    }
    uint64_t tableOffs = 12 + data;
    if (tableOffs > 0xFFFFFFFFull)
    {
        err = "too big";
        return "";
    }
    Sha256 h;
    uint8_t head[12];
    memcpy(head, "GOB ", 4);
    Wr32(head + 4, 20);
    Wr32(head + 8, (uint32_t)tableOffs);
    h.Update(head, 12);
    std::vector<uint8_t> table(4 + files.size() * kGobEntry, 0);
    Wr32(&table[0], (uint32_t)files.size());
    uint64_t at = 12;
    std::vector<uint8_t> buf(1 << 20);
    for (size_t i = 0; i < files.size(); i++)
    {
        FILE* f = fopen(files[i].path.c_str(), "rb");
        if (!f)
        {
            err = "can't read " + files[i].rel;
            return "";
        }
        uint64_t left = files[i].size;
        size_t n;
        while (left > 0 && (n = fread(buf.data(), 1, (size_t)std::min<uint64_t>(buf.size(), left), f)) > 0)
        {
            h.Update(buf.data(), n);
            left -= n;
        }
        fclose(f);
        if (left)
        {
            err = files[i].rel + " changed while it was read";
            return "";
        }
        uint8_t* e = &table[4 + i * kGobEntry];
        Wr32(e, (uint32_t)at);
        Wr32(e + 4, (uint32_t)files[i].size);
        memcpy(e + 8, files[i].rel.data(), files[i].rel.size());
        at += files[i].size;
    }
    h.Update(table.data(), table.size());
    uint8_t out[32];
    h.Final(out);
    return HexSha(out);
}

bool UnpackMod(const std::vector<uint8_t>& pack, const std::string& dir, std::string& err)
{
    std::vector<GobEntry> entries;
    if (!ParseGob(pack.data(), pack.size(), entries))
    {
        err = "not a pack";
        return false;
    }
    for (auto& e : entries)
    {
        if (!ValidRel(e.name))
        {
            err = "a name that can't be a file: " + e.name;
            return false;
        }
    }
    std::error_code ec;
    fs::create_directories(fs::path(dir), ec);
    for (auto& e : entries)
    {
        fs::path p = fs::path(dir);
        size_t at = 0;
        while (at < e.name.size())
        {
            size_t slash = e.name.find('/', at);
            p /= e.name.substr(at, slash == std::string::npos ? std::string::npos : slash - at);
            at = slash == std::string::npos ? e.name.size() : slash + 1;
        }
        fs::create_directories(p.parent_path(), ec);
        FILE* f = fopen(p.string().c_str(), "wb");
        if (!f)
        {
            err = "can't write " + e.name;
            return false;
        }
        bool ok = !e.size || fwrite(&pack[e.offset], 1, e.size, f) == e.size;
        ok = fclose(f) == 0 && ok;
        if (!ok)
        {
            err = "can't write " + e.name;
            return false;
        }
    }
    return true;
}

// --- Frames

bool IsFrame(const void* pData, size_t len)
{
    const uint8_t* b = (const uint8_t*)pData;
    return len >= kHeader && !memcmp(b + 8, kMagic, 4);
}

void OnFrame(uint32_t from, const void* pData, size_t len, bool direct)
{
    if (!IsFrame(pData, len))
        return;
    {
        std::lock_guard<std::mutex> g(S.lock);
        if (!S.worker.joinable())
            return; // nothing offered or asked: nobody to take it
        if (S.inbox.size() > 4096)
            return;
        S.inbox.push_back(Frame{from, std::string((const char*)pData, len), direct});
    }
    S.cv.notify_one();
}

// --- Host

namespace {

void PrepareMapOffer(int kind, const std::string& name, const std::string& ext)
{
    PrepareOffer(kind, Lower(name), [name, ext](Offer& o) {
        Info& info = o.info;
        info.status = "none";
        info.name = name;
        info.ext = ext;
        std::string path = ValidEpisodeName(name) && (ext == "gob" || ext == "goo") ? FindPath("episode/" + name + "." + ext) : "";
        if (IsRetailEpisode(name))
        {
            info.status = "retail";
            return;
        }
        if (path.empty())
            return;
        std::vector<uint8_t> gob;
        if (!ReadFile(path, gob, kMaxMapBytes))
        {
            info.status = "too-big";
            return;
        }
        std::vector<GobEntry> entries;
        if (!ParseGob(gob.data(), gob.size(), entries))
        {
            info.status = "not-gob";
            return;
        }
        RetailIndex index(ext);
        Plan plan = PlanShare(gob, entries, index);
        if (!plan.ok)
        {
            info.status = plan.reason;
            return;
        }
        info.status = "ok";
        info.size = gob.size();
        info.sha256 = ShaOf(gob.data(), gob.size());
        info.streamSize = plan.stream.size();
        info.refsBytes = plan.refsBytes;
        if (plan.numRefs)
            info.streamSha256 = ShaOf(plan.stream.data(), plan.stream.size());
        o.stream.swap(plan.stream);
        Log("JKZone: ready to send %s.%s to joiners (%u original files left out, %llu of %llu bytes to send)",
            name.c_str(), ext.c_str(), (unsigned)plan.numRefs, (unsigned long long)info.streamSize, (unsigned long long)info.size);
    });
}

} // namespace

void HostMap(const std::string& name, const std::string& ext)
{
    {
        std::lock_guard<std::mutex> g(S.lock);
        auto it = S.offers.find(KIND_NEXT);
        if (it != S.offers.end() && it->second->ready && it->second->name == Lower(name) && it->second->info.ext == ext)
        {
            auto promoted = std::make_shared<Offer>(*it->second);
            promoted->kind = KIND_MAP;
            promoted->waiting.clear();
            S.offers[KIND_MAP] = promoted;
            Log("JKZone: promoted staged %s.%s to current map offer", name.c_str(), ext.c_str());
            return;
        }
    }
    PrepareMapOffer(KIND_MAP, name, ext);
}

void HostNext(const std::string& name, const std::string& ext)
{
    PrepareMapOffer(KIND_NEXT, name, ext);
}

void HostMod(const std::string& dir, const std::string& ext, const std::string& name)
{
    std::string normExt = Lower(ext) == "goo" ? "goo" : "gob";
    PrepareOffer(KIND_MOD, name, [dir, normExt, name](Offer& o) {
        Info& info = o.info;
        info.status = "none";
        info.name = name;
        info.ext = normExt;
        std::vector<ModFile> files;
        std::string err;
        if (!ListModFiles(dir, files, err))
            return;
        std::vector<uint8_t> pack;
        std::vector<GobEntry> entries;
        if (!BuildPack(files, pack, entries, err))
        {
            info.status = err;
            return;
        }
        // Each file, and each file inside a GOB the mod carries.
        std::vector<GobEntry> ranges = entries;
        for (auto& e : entries)
        {
            std::string n = Lower(e.name);
            if (n.size() < 4 || (n.compare(n.size() - 4, 4, ".gob") && n.compare(n.size() - 4, 4, ".goo")))
                continue;
            std::vector<GobEntry> inner;
            if (!ParseGob(&pack[e.offset], e.size, inner))
                continue;
            for (auto& ie : inner)
            {
                GobEntry r;
                r.offset = e.offset + ie.offset;
                r.size = ie.size;
                ranges.push_back(r);
            }
        }
        RetailIndex index(normExt);
        Plan plan = PlanShare(pack, ranges, index);
        if (!plan.ok)
        {
            info.status = plan.reason;
            return;
        }
        info.status = "ok";
        info.size = pack.size();
        info.sha256 = ShaOf(pack.data(), pack.size());
        info.streamSize = plan.stream.size();
        info.refsBytes = plan.refsBytes;
        if (plan.numRefs)
            info.streamSha256 = ShaOf(plan.stream.data(), plan.stream.size());
        o.stream.swap(plan.stream);
        Log("JKZone: ready to send the mod (%s, %s) to joiners (%llu of %llu bytes to send)",
            name.empty() ? "unnamed" : name.c_str(), normExt.c_str(),
            (unsigned long long)info.streamSize, (unsigned long long)info.size);
    });
}

void Unhost()
{
    std::lock_guard<std::mutex> g(S.lock);
    S.offers.clear();
    S.uploads.clear();
}

void PeerLeft(uint32_t id)
{
    std::lock_guard<std::mutex> g(S.lock);
    for (auto it = S.uploads.begin(); it != S.uploads.end();)
    {
        if (it->second->to == id)
            it = S.uploads.erase(it);
        else
            ++it;
    }
}

// --- Joiner

int FetchMap(const std::string& name, const std::string& ext, std::string& err, const ProgressFn& progress, const std::function<bool()>& pump)
{
    if (!ValidEpisodeName(name) || (ext != "gob" && ext != "goo"))
    {
        err = "The host's level has a name this game can't use (" + name + ").";
        return STATE_FAILED;
    }
    std::string local = FindPath("episode/" + name + "." + ext);
    if (IsRetailEpisode(name))
    {
        if (!local.empty())
            return STATE_READY;
        err = MessageFor("retail-missing", name, ext);
        return STATE_FAILED;
    }
    auto jp = StartJob(KIND_MAP, name, ext, "");
    int state = WaitJob(jp, err, progress, pump);
    // A host that never answers (an older build): this game's own copy, as
    // the browser build lets it be.
    if (state == STATE_FAILED && jp->reason == "no-answer" && !local.empty())
    {
        Log("JKZone: the host didn't answer about its level; using this game's own %s.%s", name.c_str(), ext.c_str());
        err.clear();
        return STATE_READY;
    }
    return state;
}

int FetchMod(const std::string& fpHex, const std::string& ext, std::vector<uint8_t>& out, std::string& err, const ProgressFn& progress, const std::function<bool()>& pump)
{
    auto jp = StartJob(KIND_MOD, "", ext, Lower(fpHex));
    int state = WaitJob(jp, err, progress, pump);
    if (state == STATE_READY)
    {
        std::lock_guard<std::mutex> g(S.lock);
        out.swap(jp->result);
    }
    return state;
}

void FetchNext(const std::string& name, const std::string& ext)
{
    if (!ValidEpisodeName(name) || IsRetailEpisode(name) || (ext != "gob" && ext != "goo"))
        return;
    StartJob(KIND_NEXT, name, ext, "");
}

int NextState(std::string* pErr, float* pProgress)
{
    std::lock_guard<std::mutex> g(S.lock);
    auto it = S.jobs.find(KIND_NEXT);
    if (it == S.jobs.end())
        return STATE_NONE;
    Job& j = *it->second;
    if (pErr)
        *pErr = j.state == STATE_FAILED ? MessageFor(j.reason, j.name, j.ext) : "";
    if (pProgress)
        *pProgress = j.state == STATE_READY ? 1.0f : j.downloading && j.info.streamSize ? (float)j.bytes / (float)j.info.streamSize : -1.0f;
    return j.state;
}

void CancelAll()
{
    std::lock_guard<std::mutex> g(S.lock);
    for (auto& kv : S.jobs)
        kv.second->cancelled = true;
    S.jobs.clear();
}

void Shutdown()
{
    {
        std::lock_guard<std::mutex> g(S.lock);
        S.quit = true;
        for (auto& kv : S.jobs)
            kv.second->cancelled = true;
    }
    S.cv.notify_all();
    if (S.worker.joinable())
        S.worker.join();
    std::lock_guard<std::mutex> g(S.lock);
    S.jobs.clear();
    S.offers.clear();
    S.uploads.clear();
    S.inbox.clear();
    S.tasks.clear();
}

std::string Describe()
{
    std::lock_guard<std::mutex> g(S.lock);
    std::string out;
    for (auto& kv : S.offers)
    {
        if (!out.empty())
            out += "; ";
        out += std::string(kv.first == KIND_MOD ? "offering the mod" : "offering ") + (kv.first == KIND_MOD ? "" : kv.second->name) +
               ": " + (kv.second->ready ? kv.second->info.status : "getting it ready");
    }
    for (auto& kv : S.jobs)
    {
        Job& j = *kv.second;
        if (!out.empty())
            out += "; ";
        out += "getting " + (j.kind == KIND_MOD ? std::string("the host's mod") : j.name + "." + j.ext) + ": " +
               (j.state == STATE_READY ? "done" : j.state == STATE_FAILED ? "failed (" + j.reason + ")" :
                j.downloading ? std::to_string(j.bytes) + "/" + std::to_string(j.info.streamSize) + " bytes" : "asking");
    }
    return out.empty() ? "no transfers" : out;
}

std::string HostedMapSha(const std::string& name, const std::string& ext)
{
    std::string wantName = Lower(name);
    size_t dot = wantName.rfind('.');
    if (dot != std::string::npos && (wantName.substr(dot) == ".gob" || wantName.substr(dot) == ".goo"))
        wantName = wantName.substr(0, dot);
    std::string wantExt = Lower(ext);

    std::lock_guard<std::mutex> g(S.lock);
    auto it = S.offers.find(KIND_MAP);
    if (it == S.offers.end())
        return "";
    const Offer& o = *it->second;
    if (!o.ready || o.info.status != "ok")
        return "";
    if (Lower(o.name) != wantName || Lower(o.info.ext) != wantExt)
        return "";
    return o.info.sha256;
}

bool GetHostedOfferInfo(int kind, HostedOfferInfo& out)
{
    out = HostedOfferInfo();
    std::lock_guard<std::mutex> g(S.lock);
    auto it = S.offers.find(kind);
    if (it == S.offers.end())
        return false;
    const Offer& o = *it->second;
    out.ready = o.ready;
    if (o.ready)
    {
        out.status = o.info.status;
        out.name = o.info.name;
        out.ext = o.info.ext;
        out.size = o.info.size;
        out.sha256 = o.info.sha256;
        out.streamSize = o.info.streamSize;
        out.refsBytes = o.info.refsBytes;
        out.streamSha256 = o.info.streamSha256;
    }
    return true;
}

bool ReadHostedOfferRange(int kind, const std::string& sha256, uint64_t offset, size_t len, std::vector<uint8_t>& out)
{
    out.clear();
    std::lock_guard<std::mutex> g(S.lock);
    auto it = S.offers.find(kind);
    if (it == S.offers.end())
        return false;
    const Offer& o = *it->second;
    if (!o.ready || o.info.status != "ok" || o.info.sha256 != sha256)
        return false;
    if (offset > o.stream.size() || len > o.stream.size() - offset)
        return false;
    out.assign(o.stream.begin() + (size_t)offset, o.stream.begin() + (size_t)(offset + len));
    return true;
}

} // namespace xfer
} // namespace jkzone
