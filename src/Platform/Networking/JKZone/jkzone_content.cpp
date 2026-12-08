// What a JK Zone game needs besides its packets (jkzone_content.h): the
// host's mod and level, the next level its playlist names, and the rules its
// hits play by. The transfers themselves are jkzone_xfer.cpp.

#include "jkzone_content.h"
#include "jkzone_util.h"
#include "jkzone_xfer.h"

#ifdef PLATFORM_JKZONE

#include "Main/Main.h"
#include "General/stdString.h"
#include "stdPlatform.h"
#include "jk.h"

#include <string.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

extern "C" void jkzone_LogLine(const char* pLine);

namespace jkzone {
namespace content {

namespace {

int s_joinedHits = -1;
ProgressUiFn s_progress = nullptr;
PumpUiFn s_pump = nullptr;

// Our mod's fingerprint, worked out once on a thread of its own (a big mod
// takes a few seconds to read).
struct ModFp
{
    std::mutex lock;
    std::condition_variable cv;
    std::string path;     // the mod it's for
    std::string fp;       // hex, "" for none (or not yet)
    std::string err;
    bool running = false, done = false;
} M;

void Log(const std::string& s)
{
    jkzone_LogLine(s.c_str());
}

std::string GameExt()
{
    return Main_bMotsCompat ? "goo" : "gob";
}

std::string CurrentModPath()
{
    return Main_path[0] ? std::string(Main_path) : std::string();
}

void StartModFingerprint()
{
    std::string path = CurrentModPath();
    std::lock_guard<std::mutex> g(M.lock);
    if (M.path == path && (M.running || M.done))
        return;
    M.path = path;
    M.fp.clear();
    M.err.clear();
    M.done = path.empty();
    if (M.done)
        return;
    M.running = true;
    std::thread([path]() {
        std::string err;
        std::string fp = xfer::ModFingerprint(path, err);
        std::lock_guard<std::mutex> g(M.lock);
        if (M.path != path)
            return;
        M.fp = fp;
        M.err = err;
        M.running = false;
        M.done = true;
        M.cv.notify_all();
        if (!fp.empty())
            Log("JKZone: this game's mod " + path + " is " + fp.substr(0, 16));
        else
            Log("JKZone: couldn't fingerprint the mod " + path + ": " + err);
    }).detach();
}

// Our mod's fingerprint ("" with no mod, or one that couldn't be read).
std::string ModFingerprint()
{
    StartModFingerprint();
    std::unique_lock<std::mutex> g(M.lock);
    M.cv.wait_for(g, std::chrono::seconds(60), [] { return M.done; });
    return M.fp;
}

std::string ModName()
{
    std::string path = CurrentModPath();
    while (!path.empty() && (path.back() == '/' || path.back() == '\\'))
        path.pop_back();
    size_t slash = path.find_last_of("/\\");
    std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    if (name.size() > 63)
        name.resize(63);
    for (char& c : name)
        if ((unsigned char)c < 0x20 || (unsigned char)c > 0x7e)
            c = '_';
    return name;
}

struct Tail
{
    bool valid = false;
    int flags = 0;
    uint8_t modFp[32] = {0};
    uint8_t packFp[16] = {0};
    std::string name;
};

// "JKMD" <version 2> <flags> <name length> [<mod fp 32>] [<pack fp 16>] <name>
Tail ParseTail(const std::string& hex)
{
    Tail t;
    if (hex.size() < 14 || hex.size() % 2)
        return t;
    std::string bytes(hex.size() / 2, '\0');
    if (!FromHex(hex.c_str(), &bytes[0], bytes.size()))
        return t;
    const uint8_t* p = (const uint8_t*)bytes.data();
    size_t n = bytes.size();
    if (n < 7 || memcmp(p, "JKMD", 4) != 0 || p[4] != 2)
        return t;
    t.flags = p[5];
    size_t nameLen = p[6];
    size_t at = 7;
    if (t.flags & 1)
    {
        if (n < at + 32)
            return t;
        memcpy(t.modFp, p + at, 32);
        at += 32;
    }
    if (t.flags & 2)
    {
        if (n < at + 16)
            return t;
        memcpy(t.packFp, p + at, 16);
        at += 16;
    }
    if (n < at + nameLen)
        return t;
    t.name.assign((const char*)p + at, nameLen);
    t.valid = true;
    return t;
}

// A download's progress on the loading screen, and the window kept alive.
xfer::ProgressFn ProgressFor(const std::string& what)
{
    return [what](uint64_t done, uint64_t total) {
        if (s_progress)
            s_progress(what.c_str(), done, total);
    };
}

std::function<bool()> PumpFn()
{
    return []() { return s_pump ? s_pump() : true; };
}

// Where a mod from a host goes, by its fingerprint.
std::string NetModDir(const std::string& fpHex)
{
#ifdef _WIN32
    return std::string("jkzone_mods\\") + fpHex.substr(0, 16);
#else
    return std::string("jkzone_mods/") + fpHex.substr(0, 16);
#endif
}

// Restarts the engine into a mod folder ("" for none); the player joins
// again from the join screen, where the game is selected.
void RestartInto(const std::string& path)
{
    if (path.empty())
    {
        Main_path[0] = 0;
        openjkdf2_restartMode = Main_bMotsCompat ? OPENJKDF2_RESTART_MOTS : OPENJKDF2_RESTART_DF2;
    }
    else
    {
        stdString_SafeStrCopy(openjkdf2_aRestartPath, path.c_str(), sizeof(openjkdf2_aRestartPath));
        openjkdf2_restartMode = OPENJKDF2_RESTART_PATH;
    }
    g_should_exit = 1;
    Log("JKZone: restarting into " + (path.empty() ? std::string("the game without a mod") : "the mod " + path) +
        ", then join the game again");
}

} // namespace

void SetUi(ProgressUiFn progress, PumpUiFn pump)
{
    s_progress = progress;
    s_pump = pump;
}

void Startup()
{
    xfer::SetGameRoot("");
    StartModFingerprint();
}

void Shutdown()
{
    xfer::CancelAll();
    xfer::Unhost();
}

void ResetSession()
{
    s_joinedHits = -1;
    xfer::CancelAll();
}

bool IsDemoEpisode(const char* pGobName)
{
    if (!pGobName)
        return false;
    return !__strnicmp(pGobName, "jk1mpdem", 8) && (!pGobName[8] || !__strcmpi(pGobName + 8, ".gob"));
}

std::string HostModTail()
{
    if (CurrentModPath().empty())
        return "";
    std::string fp = ModFingerprint();
    if (fp.empty())
    {
        // Joiners couldn't get onto it, so the game goes up as plain as the
        // engine runs it; the log says why.
        return "";
    }
    std::string name = ModName();
    std::string bytes = "JKMD";
    bytes += (char)2;
    bytes += (char)1;
    bytes += (char)name.size();
    uint8_t raw[32];
    FromHex(fp.c_str(), raw, 32);
    bytes.append((const char*)raw, 32);
    bytes += name;
    return ToHex(bytes.data(), bytes.size());
}

std::string DescribeTail(const std::string& tailHex)
{
    if (tailHex.empty())
        return "";
    Tail t = ParseTail(tailHex);
    if (!t.valid)
        return "an unknown mod";
    std::string out;
    if (t.flags & 1)
        out = "mod: " + (t.name.empty() ? std::string("unnamed") : t.name);
    if (t.flags & 2)
        out += std::string(out.empty() ? "" : ", ") + "the MotS Remastered pack";
    return out;
}

int JoinReady(const jkMultiEntry& entry, const std::string& tailHex, int room, std::string& errText)
{
    // The host's mod first: on another one the engine restarts before any
    // level matters.
    Tail t;
    if (!tailHex.empty())
    {
        t = ParseTail(tailHex);
        if (!t.valid)
        {
            errText = "The host runs a mod this game can't read the description of.";
            return CONTENT_FAILED;
        }
        if (t.flags & 2)
        {
            errText = "The host runs the MotS Remastered pack, which this build doesn't play with yet.";
            return CONTENT_FAILED;
        }
    }
    std::string hostFp = (t.flags & 1) ? ToHex(t.modFp, 32) : "";
    std::string ourFp = CurrentModPath().empty() ? "" : ModFingerprint();
    if (hostFp != ourFp)
    {
        if (hostFp.empty())
        {
            RestartInto("");
            return CONTENT_RESTART;
        }
        std::string dir = NetModDir(hostFp);
        std::string have = xfer::FindPath(dir);
        if (have.empty())
        {
            std::vector<uint8_t> pack;
            int st = xfer::FetchMod(hostFp, GameExt(), pack, errText, ProgressFor("the host's mod"), PumpFn());
            if (st != xfer::STATE_READY)
                return CONTENT_FAILED;
            std::string err;
            if (!xfer::UnpackMod(pack, dir, err))
            {
                errText = "The host's mod couldn't be saved: " + err;
                return CONTENT_FAILED;
            }
            Log("JKZone: saved the host's mod " + t.name + " in " + dir);
        }
        RestartInto(dir);
        return CONTENT_RESTART;
    }

    // Then its level.
    std::string gob = entry.episodeGobName;
    size_t dot = gob.rfind('.');
    if (dot != std::string::npos)
        gob = gob.substr(0, dot);
    int st = xfer::FetchMap(gob, GameExt(), errText, ProgressFor(gob + "." + GameExt()), PumpFn());
    return st == xfer::STATE_READY ? CONTENT_READY : CONTENT_FAILED;
}

void BeginHosting(const char* pEpisodeGob)
{
    std::string gob = pEpisodeGob ? pEpisodeGob : "";
    size_t dot = gob.rfind('.');
    if (dot != std::string::npos)
        gob = gob.substr(0, dot);
    if (!gob.empty())
        xfer::HostMap(gob, GameExt());
    if (!CurrentModPath().empty() && !ModFingerprint().empty())
        xfer::HostMod(CurrentModPath());
}

void EndHosting()
{
    xfer::Unhost();
}

void HostFrame()
{
}

void PeerLeft(int id)
{
    xfer::PeerLeft((uint32_t)id);
}

void NextNamed(const char* pGob)
{
    if (!pGob || !pGob[0])
        return;
    std::string gob = pGob;
    size_t dot = gob.rfind('.');
    if (dot != std::string::npos)
        gob = gob.substr(0, dot);
    // Asks the host either way: this game's copy may be another version.
    xfer::FetchNext(gob, GameExt());
}

bool NextReady(const char* pGob, std::string& errText)
{
    std::string gob = pGob ? pGob : "";
    size_t dot = gob.rfind('.');
    if (dot != std::string::npos)
        gob = gob.substr(0, dot);
    std::string what = gob + "." + GameExt();
    for (;;)
    {
        float progress = -1;
        int st = xfer::NextState(&errText, &progress);
        if (st == xfer::STATE_NONE)
            return true; // nothing was fetched: the episode's own, or retail
        if (st == xfer::STATE_READY)
            return true;
        if (st == xfer::STATE_FAILED)
        {
            // An older host never answers; this game's own copy then.
            if (!xfer::FindPath("episode/" + what).empty() && errText.find("didn't answer") != std::string::npos)
                return true;
            return false;
        }
        if (s_progress)
            s_progress(what.c_str(), progress >= 0 ? (uint64_t)(progress * 1000) : 0, progress >= 0 ? 1000 : 0);
        if (s_pump && !s_pump())
        {
            xfer::CancelAll();
            errText = "The download was cancelled.";
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

bool OnPacket(const InItem& item)
{
    // Transfer frames go to the transfer side before the engine's queue
    // (Net); any that get here are dropped.
    const std::string& b = item.packet;
    return b.size() >= 12 && !memcmp(b.data() + 8, "JKMT", 4);
}

void NoteReceived(const InItem& item)
{
}

int HostHitRules()
{
    // Classic: each player's game decides the hits on its own player. Games
    // that play Hit what you see with each other only do once each has said
    // hello, which this build doesn't, so with it hits stay Classic both ways.
    return 0 | (300 << 8);
}

void SetJoinedHitRules(int rules)
{
    s_joinedHits = rules;
}

} // namespace content
} // namespace jkzone

#endif // PLATFORM_JKZONE
