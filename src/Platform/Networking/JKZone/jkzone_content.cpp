// What a JK Zone game needs besides its packets (jkzone_content.h): the
// host's mod and level, and the next level its playlist names. The
// transfers themselves are jkzone_xfer.cpp.

#include "jkzone_content.h"
#include "jkzone_util.h"
#include "jkzone_ws.h"
#include "jkzone_xfer.h"

#ifdef PLATFORM_JKZONE

#include "Main/Main.h"
#include "General/stdString.h"
extern "C" {
#include "Main/jkEpisode.h" // no extern "C" of their own
#include "Main/jkRes.h"
}
#include "stdPlatform.h"
#include "jk.h"

#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

extern "C" void jkzone_LogLine(const char* pLine);

namespace jkzone {
namespace content {

const char* const kDemoEpisodeSha256 = "b7bab76a6552fed1f5e7fe120625dafb037f21b4645f05914326974fa966bc92";
const char* const kDemoEpisodeHttpPath = "/levels/demo/jk1mpdem.b7bab76a6552.gob";

namespace {

ProgressUiFn s_progress = nullptr;
PumpUiFn s_pump = nullptr;
std::string s_caBundle;
std::string s_userAgent;

// Session-scoped demo skin safety state (restored on ResetSession/Shutdown).
bool s_unmoddedDemoSession = false;
bool s_skinClamped = false;
char s_savedModel[32] = {0};
char s_savedSound[32] = {0};

// Exact player 3DOs and SNDs present in res1demo.gob.
const char* const kDemoModels[] = {
    "ky.3do", "kyE6.3do", "kyH4.3do", "kyA9.3do", "kyA15.3do",
    "kyA17.3do", "kyT0.3do", "kyU0.3do", "kyV0.3do", "kyX0.3do",
};
const char* const kDemoSounds[] = {
    "ky.snd", "kyMP2.snd", "kyBobaFett.snd", "kyFemale.snd", "kyTusken.snd", "kyGreedo.snd",
};
const char* const kDemoFallbackModel = "kyE6.3do";
const char* const kDemoFallbackSound = "kyMP2.snd";

const char* BaseName(const char* pPath)
{
    if (!pPath)
        return "";
    const char* pBase = pPath;
    for (const char* p = pPath; *p; p++)
        if (*p == '/' || *p == '\\')
            pBase = p + 1;
    return pBase;
}

std::string StripGobExt(const char* pGob)
{
    std::string gob = pGob ? pGob : "";
    size_t dot = gob.rfind('.');
    if (dot != std::string::npos)
    {
        std::string ext = gob.substr(dot);
        if (!__strcmpi(ext.c_str(), ".gob") || !__strcmpi(ext.c_str(), ".goo"))
            gob = gob.substr(0, dot);
    }
    return gob;
}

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
    std::string name;
    const char* pEnv = getenv("OPENJKDF2_JKZONE_MOD_NAME");
    if (pEnv && pEnv[0])
    {
        name = pEnv;
    }
    else
    {
        std::string path = CurrentModPath();
        while (!path.empty() && (path.back() == '/' || path.back() == '\\'))
            path.pop_back();
        size_t slash = path.find_last_of("/\\");
        name = slash == std::string::npos ? path : path.substr(slash + 1);
    }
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

void SetHttpConfig(const std::string& caBundlePem, const std::string& userAgent)
{
    s_caBundle = caBundlePem;
    s_userAgent = userAgent;
}

std::string LobbyHttpOrigin(const std::string& lobbyUrl)
{
    WsUrl u;
    if (!ParseWsUrl(lobbyUrl, u))
        return "";
    std::string origin = std::string(u.tls ? "https://" : "http://") + u.host;
    if ((u.tls && u.port != 443) || (!u.tls && u.port != 80))
        origin += ":" + std::to_string(u.port);
    return origin;
}

bool IsDemoModel(const char* pModel)
{
    const char* pBase = BaseName(pModel);
    if (!pBase[0])
        return false;
    for (const char* allowed : kDemoModels)
        if (!__strcmpi(pBase, allowed))
            return true;
    return false;
}

bool IsDemoSound(const char* pSound)
{
    const char* pBase = BaseName(pSound);
    if (!pBase[0])
        return false;
    for (const char* allowed : kDemoSounds)
        if (!__strcmpi(pBase, allowed))
            return true;
    return false;
}

bool ClampDemoLook(char* pModel, size_t modelCap, char* pSound, size_t soundCap)
{
    bool changed = false;
    if (pModel && modelCap > 0 && !IsDemoModel(pModel))
    {
        stdString_SafeStrCopy(pModel, kDemoFallbackModel, (int)modelCap);
        changed = true;
    }
    if (pSound && soundCap > 0 && !IsDemoSound(pSound))
    {
        stdString_SafeStrCopy(pSound, kDemoFallbackSound, (int)soundCap);
        changed = true;
    }
    return changed;
}

void RestoreDemoSkinClamp()
{
    if (s_skinClamped)
    {
        stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.model, s_savedModel, sizeof(jkGuiMultiplayer_mpcInfo.model));
        stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.soundClass, s_savedSound, sizeof(jkGuiMultiplayer_mpcInfo.soundClass));
        s_skinClamped = false;
    }
    s_unmoddedDemoSession = false;
}

void ApplyDemoSkinClamp(bool bDemoRoom, bool bModded)
{
    RestoreDemoSkinClamp();
    s_unmoddedDemoSession = bDemoRoom && !bModded && !Main_bMotsCompat;
    if (!s_unmoddedDemoSession)
        return;

    stdString_SafeStrCopy(s_savedModel, jkGuiMultiplayer_mpcInfo.model, sizeof(s_savedModel));
    stdString_SafeStrCopy(s_savedSound, jkGuiMultiplayer_mpcInfo.soundClass, sizeof(s_savedSound));
    if (ClampDemoLook(jkGuiMultiplayer_mpcInfo.model, sizeof(jkGuiMultiplayer_mpcInfo.model),
                      jkGuiMultiplayer_mpcInfo.soundClass, sizeof(jkGuiMultiplayer_mpcInfo.soundClass)))
    {
        s_skinClamped = true;
        Log(std::string("JKZone: Demo skin safety: clamped player look ") +
            s_savedModel + "/" + s_savedSound + " -> " +
            jkGuiMultiplayer_mpcInfo.model + "/" + jkGuiMultiplayer_mpcInfo.soundClass +
            " for this unmodded Demo session");
    }
}

bool IsUnmoddedDemoSession()
{
    return s_unmoddedDemoSession;
}

bool EnsureDemoEpisode(std::string& errText, const std::string& lobbyUrlOverride, bool bRefreshEpisodes)
{
    std::string existing = xfer::FindPath("episode/jk1mpdem.gob");
    if (!existing.empty())
    {
        std::error_code ec;
        uint64_t sz = fs::file_size(fs::path(existing), ec);
        if (!ec && sz == kDemoEpisodeSize && xfer::FileSha256(existing) == kDemoEpisodeSha256)
            return true;
        Log("JKZone: episode/jk1mpdem.gob size/SHA-256 mismatch; downloading official demo episode");
    }

    std::string lobbyUrl = lobbyUrlOverride.empty() ? Net::Get().Url() : lobbyUrlOverride;
    std::string origin = LobbyHttpOrigin(lobbyUrl);
    if (origin.empty())
    {
        errText = "Can't determine the lobby HTTP origin to download the free demo level.";
        return false;
    }

    std::string url = origin + kDemoEpisodeHttpPath;
    Log("JKZone: downloading demo episode from " + url);

    struct DlCtx
    {
        std::vector<uint8_t> body;
        bool tooBig = false;
        bool cancelled = false;
        uint64_t lastPumpMs = 0;
    } ctx;
    ctx.body.reserve(kDemoEpisodeSize);

    CURL* curl = curl_easy_init();
    if (!curl)
    {
        errText = "Couldn't start HTTP download for demo jk1mpdem.gob.";
        return false;
    }

    auto writeCb = [](char* ptr, size_t size, size_t nmemb, void* userdata) -> size_t {
        DlCtx* c = (DlCtx*)userdata;
        size_t total = size * nmemb;
        if (c->body.size() + total > kDemoEpisodeSize)
        {
            c->tooBig = true;
            return 0;
        }
        c->body.insert(c->body.end(), (const uint8_t*)ptr, (const uint8_t*)ptr + total);
        return total;
    };
    auto progressCb = [](void* clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t) -> int {
        DlCtx* c = (DlCtx*)clientp;
        if (s_progress)
            s_progress("jk1mpdem.gob", dlnow > 0 ? (uint64_t)dlnow : 0, dltotal > 0 ? (uint64_t)dltotal : kDemoEpisodeSize);
        uint64_t now = NowMs();
        if (s_pump && now - c->lastPumpMs >= 20)
        {
            c->lastPumpMs = now;
            if (!s_pump())
            {
                c->cancelled = true;
                return 1;
            }
        }
        return 0;
    };

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 10000L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 60L);
    if (!s_userAgent.empty())
        curl_easy_setopt(curl, CURLOPT_USERAGENT, s_userAgent.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, (size_t (*)(char*, size_t, size_t, void*))writeCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, (int (*)(void*, curl_off_t, curl_off_t, curl_off_t, curl_off_t))progressCb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &ctx);

    if (origin.compare(0, 8, "https://") == 0)
    {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
        curl_easy_setopt(curl, CURLOPT_SSLVERSION, (long)CURL_SSLVERSION_TLSv1_2);
        if (!s_caBundle.empty())
        {
            struct curl_blob blob;
            blob.data = (void*)s_caBundle.data();
            blob.len = s_caBundle.size();
            blob.flags = CURL_BLOB_COPY;
            curl_easy_setopt(curl, CURLOPT_CAINFO, NULL);
            curl_easy_setopt(curl, CURLOPT_CAPATH, NULL);
            curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &blob);
            curl_easy_setopt(curl, CURLOPT_SSLCERTTYPE, "PEM");
        }
    }

    CURLcode res = curl_easy_perform(curl);
    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    curl_easy_cleanup(curl);

    if (ctx.cancelled)
    {
        errText = "The demo level download was cancelled.";
        return false;
    }
    if (ctx.tooBig)
    {
        errText = "Downloaded jk1mpdem.gob exceeded expected demo size (674,061 bytes).";
        return false;
    }
    if (res != CURLE_OK)
    {
        errText = std::string("Couldn't download demo jk1mpdem.gob from ") + url + ": " + curl_easy_strerror(res);
        Log("JKZone: " + errText);
        return false;
    }
    if (httpCode != 200)
    {
        errText = "Demo jk1mpdem.gob HTTP download failed (status " + std::to_string(httpCode) + ").";
        Log("JKZone: " + errText);
        return false;
    }
    if (ctx.body.size() != kDemoEpisodeSize)
    {
        errText = "Downloaded jk1mpdem.gob has wrong size (" + std::to_string(ctx.body.size()) + ", expected 674061).";
        Log("JKZone: " + errText);
        return false;
    }

    uint8_t digest[32];
    Sha256::Hash(ctx.body.data(), ctx.body.size(), digest);
    std::string sha = ToHex(digest, 32);
    if (sha != kDemoEpisodeSha256)
    {
        errText = "Downloaded jk1mpdem.gob failed SHA-256 verification.";
        Log("JKZone: demo jk1mpdem.gob SHA-256 mismatch (got " + sha + ")");
        return false;
    }

    if (!xfer::InstallEpisode("jk1mpdem", "gob", ctx.body))
    {
        errText = "Couldn't save verified episode/jk1mpdem.gob into the episode folder.";
        Log("JKZone: " + errText);
        return false;
    }

    Log("JKZone: saved verified episode/jk1mpdem.gob (674061 B, SHA-256 " + sha.substr(0, 12) + ")");

    if (bRefreshEpisodes && pHS)
    {
        char prevGob[32];
        stdString_SafeStrCopy(prevGob, jkRes_episodeGobName, sizeof(prevGob));
        jkEpisode_LoadVerify();
        if (prevGob[0])
            jkRes_LoadGob(prevGob);
    }
    return true;
}

void Shutdown()
{
    RestoreDemoSkinClamp();
    xfer::CancelAll();
    xfer::Unhost();
}

void ResetSession()
{
    RestoreDemoSkinClamp();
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
    if (IsDemoEpisode(entry.episodeGobName))
    {
        if (Main_bMotsCompat)
        {
            errText = "The free Jedi Knight demo can't be joined in Mysteries of the Sith mode.";
            return CONTENT_FAILED;
        }
        if (!EnsureDemoEpisode(errText))
            return CONTENT_FAILED;
        ApplyDemoSkinClamp(true, !tailHex.empty());
        return CONTENT_READY;
    }

    ApplyDemoSkinClamp(false, !tailHex.empty());
    std::string gob = StripGobExt(entry.episodeGobName);
    int st = xfer::FetchMap(gob, GameExt(), errText, ProgressFor(gob + "." + GameExt()), PumpFn());
    return st == xfer::STATE_READY ? CONTENT_READY : CONTENT_FAILED;
}

void BeginHosting(const char* pEpisodeGob)
{
    HostMap(pEpisodeGob);
    if (!CurrentModPath().empty() && !ModFingerprint().empty())
        xfer::HostMod(CurrentModPath());
    ApplyDemoSkinClamp(IsDemoEpisode(pEpisodeGob), !CurrentModPath().empty());
}

void HostMap(const char* pEpisodeGob)
{
    std::string gob = StripGobExt(pEpisodeGob);
    if (!gob.empty())
        xfer::HostMap(gob, GameExt());
}

void HostNext(const char* pEpisodeGob)
{
    std::string gob = StripGobExt(pEpisodeGob);
    if (!gob.empty())
        xfer::HostNext(gob, GameExt());
}

void EndHosting()
{
    RestoreDemoSkinClamp();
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
    if (IsDemoEpisode(pGob))
    {
        if (Main_bMotsCompat)
        {
            errText = "The free Jedi Knight demo can't be loaded in Mysteries of the Sith mode.";
            return false;
        }
        if (!EnsureDemoEpisode(errText))
            return false;
        ApplyDemoSkinClamp(true, !CurrentModPath().empty());
        return true;
    }
    RestoreDemoSkinClamp();
    std::string gob = StripGobExt(pGob);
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

} // namespace content
} // namespace jkzone

#endif // PLATFORM_JKZONE
