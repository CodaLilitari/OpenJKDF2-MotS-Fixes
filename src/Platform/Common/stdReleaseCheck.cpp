// Added: the fork's release check. On startup a thread asks GitHub for the
// fork's latest release, then whether that release has commits this build
// doesn't: GitHub compares the build's commit with the release's tag. If it
// has, the console shows a notice for ten seconds that opens the release's
// page when clicked, and the console's "update" command tells the same any
// time. The fork publishes source releases, so nothing is downloaded or
// replaced, and upstream's updater (stdUpdater.cpp), which fetched
// shinyquagsire23/OpenJKDF2's builds over the running game, isn't called.
//
// net_disableUpdates turns the check off, net_testUpdate shows the notice
// even when this build has the latest release (both are upstream's), and
// net_releaseRepo names the GitHub repository to check, as owner/name.

#include "stdReleaseCheck.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Main/jkStrings.h"
#include "Main/sithCvar.h"
#include "Main/stdCapture.h"
#include "Platform/Common/stdEmbeddedRes.h"
#include "Win95/Window.h"
#include "stdPlatform.h"
#include "version.h"
#include "jk.h"

#ifdef OPENJKDF2_AGENT_HOOKS
extern "C" {
#include "Main/stdAgent.h" // no extern "C" of its own
}
#endif

#if defined(PLATFORM_CURL) && !defined(ARCH_WASM) && !defined(TARGET_RETRO_HOMEBREW)
#define STDRELEASECHECK_NETWORK
#endif

#ifdef STDRELEASECHECK_NETWORK

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include <nlohmann/json.hpp>

#ifdef LINUX
#include <curl/curl.h>
#else
#include "curl/curl.h"
#endif

#ifdef SDL2_RENDER
#include "SDL2_helper.h"
#endif

// The most of an answer the check reads: a release's notes are a few KiB, and
// the comparison it asks for leaves out the changed files.
#define STDRELEASECHECK_MAX_ANSWER (1024 * 1024)

// ---- The check's rules, from GitHub's answers (no network here; the
// release-check host regression group builds these).

struct stdReleaseCheck_Release
{
    std::string tag;
    std::string url; // the release's page
};

// Printable ASCII, at most maxLen characters, for the console and the log.
static std::string stdReleaseCheck_Printable(const std::string& s, size_t maxLen)
{
    std::string out;
    for (size_t i = 0; i < s.size() && out.size() < maxLen; i++)
    {
        unsigned char c = (unsigned char)s[i];
        out += (c >= 0x20 && c < 0x7F) ? (char)c : '?';
    }
    return out;
}

// Added: migrate the previous default before building URLs. Some old profiles
// saved it explicitly. Never follow a redirect or trust a different page owner.
static std::string stdReleaseCheck_ResolveRepo(const std::string& repo)
{
    static const char oldRepo[] = "codalilitari/openjkdf2-mots-fixes";
    if (repo.size() != sizeof(oldRepo) - 1)
        return repo;
    for (size_t i = 0; i < repo.size(); i++)
    {
        if (tolower((unsigned char)repo[i]) != oldRepo[i])
            return repo;
    }
    return STDRELEASECHECK_DEFAULT_REPO;
}

// owner/name, as GitHub spells them.
static bool stdReleaseCheck_ValidRepo(const std::string& repo)
{
    size_t slash = repo.find('/');
    if (slash == std::string::npos || slash == 0 || slash + 1 >= repo.size() || repo.size() > 140)
        return false;
    for (size_t i = 0; i < repo.size(); i++)
    {
        char c = repo[i];
        if (i == slash)
            continue;
        bool ok = isalnum((unsigned char)c) || c == '-' || (i > slash && (c == '.' || c == '_'));
        if (!ok)
            return false;
    }
    std::string name = repo.substr(slash + 1);
    return name != "." && name != "..";
}

// A tag the check puts in a URL as it is.
static bool stdReleaseCheck_ValidTag(const std::string& tag)
{
    if (tag.empty() || tag.size() > 100 || tag[0] == '-' || tag[0] == '.')
        return false;
    for (size_t i = 0; i < tag.size(); i++)
    {
        char c = tag[i];
        if (!isalnum((unsigned char)c) && c != '.' && c != '_' && c != '-')
            return false;
    }
    return tag.find("..") == std::string::npos;
}

// A whole commit hash.
static bool stdReleaseCheck_ValidCommit(const std::string& commit)
{
    if (commit.size() != 40)
        return false;
    for (size_t i = 0; i < commit.size(); i++)
    {
        if (!isxdigit((unsigned char)commit[i]))
            return false;
    }
    return true;
}

static std::string stdReleaseCheck_LatestUrl(const std::string& repo)
{
    return "https://api.github.com/repos/" + repo + "/releases/latest";
}

// What the release's tag has that this build's commit doesn't. The second
// page of one commit leaves out the changed files, which GitHub lists on the
// first page only, so the answer stays small; its status is the same.
static std::string stdReleaseCheck_CompareUrl(const std::string& repo, const std::string& commit, const std::string& tag)
{
    return "https://api.github.com/repos/" + repo + "/compare/" + commit + "..." + tag + "?per_page=1&page=2";
}

// The latest release's tag and page, from GitHub's answer for releases/latest.
static bool stdReleaseCheck_ReadLatest(const std::string& body, const std::string& repo, stdReleaseCheck_Release& out, std::string& err)
{
    nlohmann::json j = nlohmann::json::parse(body, nullptr, false);
    if (j.is_discarded() || !j.is_object())
    {
        err = "GitHub's answer about the latest release isn't JSON";
        return false;
    }
    for (const char* pFlag : {"draft", "prerelease"})
    {
        auto it = j.find(pFlag);
        if (it != j.end() && it->is_boolean() && it->get<bool>())
        {
            err = std::string("GitHub's latest release is a ") + pFlag;
            return false;
        }
    }
    auto tag = j.find("tag_name");
    if (tag == j.end() || !tag->is_string() || !stdReleaseCheck_ValidTag(tag->get<std::string>()))
    {
        err = "the latest release's tag isn't one this build can check";
        return false;
    }
    auto url = j.find("html_url");
    std::string want = "https://github.com/" + repo + "/releases/";
    std::string page = (url != j.end() && url->is_string()) ? url->get<std::string>() : "";
    bool ok = page.size() > want.size() && page.size() <= 300;
    for (size_t i = 0; ok && i < want.size(); i++)
        ok = tolower((unsigned char)page[i]) == tolower((unsigned char)want[i]);
    for (size_t i = 0; ok && i < page.size(); i++)
    {
        unsigned char c = (unsigned char)page[i];
        ok = c > 0x20 && c < 0x7F && !strchr("\"'<>\\^`{|}", c);
    }
    if (!ok)
    {
        err = "the latest release's page isn't on GitHub";
        return false;
    }
    out.tag = tag->get<std::string>();
    out.url = page;
    return true;
}

// Whether the release's tag has commits this build doesn't, from GitHub's
// comparison of this build's commit (the base) with the tag.
static int stdReleaseCheck_ReadCompare(const std::string& body, std::string& err)
{
    nlohmann::json j = nlohmann::json::parse(body, nullptr, false);
    if (j.is_discarded() || !j.is_object())
    {
        err = "GitHub's comparison isn't JSON";
        return STDRELEASECHECK_UNKNOWN;
    }
    auto status = j.find("status");
    if (status == j.end() || !status->is_string())
    {
        err = "GitHub's comparison has no status";
        return STDRELEASECHECK_UNKNOWN;
    }
    std::string s = status->get<std::string>();
    if (s == "ahead" || s == "diverged")
        return STDRELEASECHECK_NEWER;
    if (s == "identical" || s == "behind")
        return STDRELEASECHECK_CURRENT;
    err = "GitHub's comparison says \"" + stdReleaseCheck_Printable(s, 24) + "\"";
    return STDRELEASECHECK_UNKNOWN;
}

// An answer other than 200, with GitHub's own message when it gave one.
static std::string stdReleaseCheck_AnswerError(long code, const std::string& body)
{
    std::string out = "GitHub answered " + std::to_string(code);
    nlohmann::json j = nlohmann::json::parse(body, nullptr, false);
    if (!j.is_discarded() && j.is_object())
    {
        auto message = j.find("message");
        if (message != j.end() && message->is_string() && !message->get<std::string>().empty())
            out += " (" + stdReleaseCheck_Printable(message->get<std::string>(), 100) + ")";
    }
    return out;
}

// ---- The check's thread.

struct stdReleaseCheck_Job
{
    // Set before the thread starts.
    std::string repo;
    std::string commit;
    std::string userAgent;
    std::string caPem; // empty: the system's certificates

    // Set by the thread, under lock, before state leaves CHECKING.
    std::mutex lock;
    std::atomic<int> state{STDRELEASECHECK_CHECKING};
    stdReleaseCheck_Release release;
    std::string error;
};

static size_t stdReleaseCheck_Write(char* pData, size_t size, size_t count, void* pUser)
{
    std::string* pOut = (std::string*)pUser;
    size_t n = size * count;
    if (pOut->size() + n > STDRELEASECHECK_MAX_ANSWER)
        return 0; // ends the transfer
    pOut->append(pData, n);
    return n;
}

static bool stdReleaseCheck_Get(const stdReleaseCheck_Job& job, const std::string& url, std::string& body, long& code, std::string& err)
{
    body.clear();
    code = 0;
    CURL* curl = curl_easy_init();
    if (!curl)
    {
        err = "curl_easy_init failed";
        return false;
    }
    struct curl_slist* pHeaders = curl_slist_append(NULL, "Accept: application/vnd.github+json");
    pHeaders = curl_slist_append(pHeaders, "X-GitHub-Api-Version: 2022-11-28");
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, pHeaders);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, job.userAgent.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, stdReleaseCheck_Write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, (long)CURL_SSLVERSION_TLSv1_2);
#ifndef PLATFORM_NO_CACERT_BLOB
    struct curl_blob blob;
    if (!job.caPem.empty())
    {
        blob.data = (void*)job.caPem.c_str();
        blob.len = job.caPem.size();
        blob.flags = CURL_BLOB_COPY;
        curl_easy_setopt(curl, CURLOPT_CAINFO, NULL);
        curl_easy_setopt(curl, CURLOPT_CAPATH, NULL);
        curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &blob);
        curl_easy_setopt(curl, CURLOPT_SSLCERTTYPE, "PEM");
    }
#endif
    CURLcode res = curl_easy_perform(curl);
    if (res == CURLE_OK)
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    else
        err = curl_easy_strerror(res);
    curl_easy_cleanup(curl);
    curl_slist_free_all(pHeaders);
    return res == CURLE_OK;
}

static void stdReleaseCheck_Worker(std::shared_ptr<stdReleaseCheck_Job> pJob)
{
    stdReleaseCheck_Job& job = *pJob;
    stdReleaseCheck_Release release;
    std::string body, err;
    long code = 0;
    int state = STDRELEASECHECK_UNKNOWN;

    if (!stdReleaseCheck_Get(job, stdReleaseCheck_LatestUrl(job.repo), body, code, err))
        err = "GitHub couldn't be reached: " + err;
    else if (code == 404)
        err = job.repo + " has no releases on GitHub";
    else if (code != 200)
        err = stdReleaseCheck_AnswerError(code, body);
    else if (stdReleaseCheck_ReadLatest(body, job.repo, release, err))
    {
        if (!stdReleaseCheck_Get(job, stdReleaseCheck_CompareUrl(job.repo, job.commit, release.tag), body, code, err))
            err = "GitHub couldn't be reached: " + err;
        else if (code == 404)
            err = "GitHub doesn't have this build's commit, " + job.commit.substr(0, 8);
        else if (code != 200)
            err = stdReleaseCheck_AnswerError(code, body);
        else
            state = stdReleaseCheck_ReadCompare(body, err);
    }

    {
        std::lock_guard<std::mutex> guard(job.lock);
        job.release = release;
        job.error = err;
    }
    job.state.store(state);
}

#endif // STDRELEASECHECK_NETWORK

// ---- The game's side, on the main thread.

extern "C" {
// Upstream's switches (stdUpdater.cpp), which the fork's check keeps.
extern int stdUpdater_bDisableUpdates;
extern int stdUpdater_bTestUpdate;
}

static char stdReleaseCheck_aRepo[SITHCVAR_MAX_STRLEN];

#ifdef STDRELEASECHECK_NETWORK
static std::shared_ptr<stdReleaseCheck_Job> stdReleaseCheck_pJob;
static stdReleaseCheck_Release stdReleaseCheck_release;
#endif
static int stdReleaseCheck_state = STDRELEASECHECK_OFF;
static char stdReleaseCheck_aWhy[160] = "it hasn't run";
static int stdReleaseCheck_bNoticeTaken = 0;

void stdReleaseCheck_StartupCvars(void)
{
    sithCvar_RegisterStr("net_releaseRepo", STDRELEASECHECK_DEFAULT_REPO, &stdReleaseCheck_aRepo, CVARFLAG_GLOBAL | CVARFLAG_UPDATABLE_DEFAULT);
}

// Ends a check before it asks GitHub anything, and logs why.
static void stdReleaseCheck_Stop(int state, const char* pWhy)
{
    char line[512];
    stdReleaseCheck_state = state;
    snprintf(stdReleaseCheck_aWhy, sizeof(stdReleaseCheck_aWhy), "%s", pWhy);
    stdReleaseCheck_Describe(line, sizeof(line));
    stdPlatform_Printf("stdReleaseCheck: %s\n", line);
}

#ifdef STDRELEASECHECK_NETWORK
// A session nobody watches: captures, render probes and agent sessions.
static int stdReleaseCheck_Unattended(void)
{
    if (stdCapture_IsRequested() || Window_bRenderProbe)
        return 1;
#ifdef OPENJKDF2_AGENT_HOOKS
    if (stdAgent_IsActive())
        return 1;
#endif
    return 0;
}

// Takes the thread's answer once it has one, and logs it.
static void stdReleaseCheck_Sync(void)
{
    if (!stdReleaseCheck_pJob)
        return;
    stdReleaseCheck_Job& job = *stdReleaseCheck_pJob;
    int state = job.state.load();
    if (state == STDRELEASECHECK_CHECKING)
        return;
    std::string err;
    {
        std::lock_guard<std::mutex> guard(job.lock);
        stdReleaseCheck_release = job.release;
        err = job.error;
    }
    stdReleaseCheck_pJob.reset();
    stdReleaseCheck_state = state;
    snprintf(stdReleaseCheck_aWhy, sizeof(stdReleaseCheck_aWhy), "%s", stdReleaseCheck_Printable(err, sizeof(stdReleaseCheck_aWhy) - 1).c_str());

    char line[512];
    stdReleaseCheck_Describe(line, sizeof(line));
    stdPlatform_Printf("stdReleaseCheck: %s\n", line);
}
#endif

void stdReleaseCheck_Start(void)
{
#ifdef STDRELEASECHECK_NETWORK
    if (stdReleaseCheck_pJob)
        return; // one check at a time
    if (stdReleaseCheck_Unattended())
        return stdReleaseCheck_Stop(STDRELEASECHECK_OFF, "nobody watches this session (a capture, render probe or agent session)");
    if (stdUpdater_bDisableUpdates)
        return stdReleaseCheck_Stop(STDRELEASECHECK_OFF, "net_disableUpdates is 1");
    std::string repo = stdReleaseCheck_ResolveRepo(stdReleaseCheck_aRepo);
    if (repo != stdReleaseCheck_aRepo)
        sithCvar_SetStr("net_releaseRepo", repo.c_str());
    if (!stdReleaseCheck_ValidRepo(repo))
        return stdReleaseCheck_Stop(STDRELEASECHECK_UNKNOWN, "net_releaseRepo isn't a GitHub owner/name");
    std::string commit = openjkdf2_aReleaseCommit ? openjkdf2_aReleaseCommit : "";
    if (!stdReleaseCheck_ValidCommit(commit))
        return stdReleaseCheck_Stop(STDRELEASECHECK_UNKNOWN, "this build doesn't know which commit it was built from");

    std::shared_ptr<stdReleaseCheck_Job> pJob = std::make_shared<stdReleaseCheck_Job>();
    pJob->repo = repo;
    for (size_t i = 0; i < commit.size(); i++)
        pJob->commit += (char)tolower((unsigned char)commit[i]);
    pJob->userAgent = std::string("OpenJedaii/") + openjkdf2_aReleaseVersion + " (" + openjkdf2_aReleaseCommitShort + "; release check)";
#ifndef PLATFORM_NO_CACERT_BLOB
    char* pPem = stdEmbeddedRes_Load("ssl/cacert.pem", NULL);
    if (pPem)
    {
        pJob->caPem = pPem;
        free(pPem);
    }
#endif

    static int bCurlReady = 0;
    if (!bCurlReady)
    {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        bCurlReady = 1;
    }

    try
    {
        std::thread(stdReleaseCheck_Worker, pJob).detach();
    }
    catch (...)
    {
        return stdReleaseCheck_Stop(STDRELEASECHECK_UNKNOWN, "its thread couldn't start");
    }
    stdReleaseCheck_pJob = pJob;
    stdReleaseCheck_state = STDRELEASECHECK_CHECKING;
#else
    stdReleaseCheck_Stop(STDRELEASECHECK_OFF, "this build has no network support for it");
#endif
}

int stdReleaseCheck_State(void)
{
#ifdef STDRELEASECHECK_NETWORK
    stdReleaseCheck_Sync();
#endif
    return stdReleaseCheck_state;
}

// 1 the first time a newer release is known (or, with net_testUpdate, the
// latest release), for the console's notice.
int stdReleaseCheck_TakeNotice(void)
{
    int state = stdReleaseCheck_State();
    if (stdReleaseCheck_bNoticeTaken)
        return 0;
    if (state != STDRELEASECHECK_NEWER && !(stdUpdater_bTestUpdate && state == STDRELEASECHECK_CURRENT))
        return 0;
    stdReleaseCheck_bNoticeTaken = 1;
    return 1;
}

void stdReleaseCheck_GetNoticeText(char16_t* pOut, size_t outChars)
{
    if (!pOut || !outChars)
        return;
    pOut[0] = 0;
#ifdef STDRELEASECHECK_NETWORK
    jk_snwprintf(pOut, outChars, jkStrings_GetUniStringWithFallback("GUIEXT_RELEASE_IS_OUT"), stdReleaseCheck_release.tag.c_str());
#endif
}

void stdReleaseCheck_Describe(char* pOut, size_t outSize)
{
    if (!pOut || !outSize)
        return;
#ifdef STDRELEASECHECK_NETWORK
    stdReleaseCheck_Sync();
    const char* pTag = stdReleaseCheck_release.tag.c_str();
    const char* pUrl = stdReleaseCheck_release.url.c_str();
#else
    const char* pTag = "";
    const char* pUrl = "";
#endif
    switch (stdReleaseCheck_state)
    {
        case STDRELEASECHECK_CHECKING:
            snprintf(pOut, outSize, "Asking GitHub about the latest release...");
            break;
        case STDRELEASECHECK_CURRENT:
            snprintf(pOut, outSize, "This build (%s) has the latest release, %s.", openjkdf2_aReleaseCommitShort, pTag);
            break;
        case STDRELEASECHECK_NEWER:
            snprintf(pOut, outSize, "%s is out, with changes this build (%s) doesn't have: %s", pTag, openjkdf2_aReleaseCommitShort, pUrl);
            break;
        case STDRELEASECHECK_UNKNOWN:
            snprintf(pOut, outSize, "Couldn't tell whether a newer release is out: %s.", stdReleaseCheck_aWhy);
            break;
        default:
            snprintf(pOut, outSize, "No release check: %s.", stdReleaseCheck_aWhy);
            break;
    }
}

// Opens the latest release's page in the web browser.
int stdReleaseCheck_OpenPage(void)
{
    int state = stdReleaseCheck_State();
    if (state != STDRELEASECHECK_NEWER && state != STDRELEASECHECK_CURRENT)
        return 0;
#if defined(STDRELEASECHECK_NETWORK) && defined(SDL2_RENDER)
    if (stdReleaseCheck_release.url.empty())
        return 0;
    return SDL_OpenURL(stdReleaseCheck_release.url.c_str()) ? 1 : 0;
#else
    return 0;
#endif
}
