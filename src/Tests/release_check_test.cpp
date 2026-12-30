// The fork's release check: the rules it reads GitHub's answers by, taken
// from stdReleaseCheck.cpp by run_release_check_test.py. The check asks
// GitHub for the fork's latest release, then compares this build's commit
// with the release's tag; a release with commits this build doesn't have is
// news. The check builds the URLs it fetches and the page it opens from what
// GitHub answers, so the tag, the repository and the page are held to what
// they should look like.
#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include <string>

#include <nlohmann/json.hpp>

#ifdef RELEASE_CHECK_LIVE
#include <stdlib.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>

#include <curl/curl.h>
#endif

/* RELEASE_CHECK_DECLARATIONS */

/* NATIVE_FUNCTIONS */

#ifdef RELEASE_CHECK_LIVE
/* LIVE_FUNCTIONS */
#endif

static int checks;

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "release check: failed at line %d: %s\n", __LINE__, #cond); return 1; } checks++; } while (0)

static const char* kRepo = "CodaLilitari/OpenJedaii";
static const char* kPage = "https://github.com/CodaLilitari/OpenJedaii/releases/tag/mots-fixes-2026.12.09.1";

// A releases/latest answer, as GitHub gives it, with the fields the check reads.
static std::string Latest(const std::string& tag, const std::string& page, const char* extra = "")
{
    return std::string("{\"url\":\"https://api.github.com/repos/CodaLilitari/OpenJedaii/releases/475282481\",")
         + "\"html_url\":\"" + page + "\",\"id\":475282481,\"tag_name\":\"" + tag + "\","
         + "\"target_commitish\":\"release/mots-fixes-2026.12.09.1\",\"name\":\"OpenJKDF2 MotS Fixes \\u00b7 JK Zone multiplayer\","
         + "\"draft\":false,\"prerelease\":false" + extra + ",\"assets\":[],\"body\":\"Notes\"}";
}

static int Rules()
{
    // Repositories: owner/name as GitHub spells them, and nothing that would
    // change the URL the check builds from one.
    CHECK(std::string(STDRELEASECHECK_DEFAULT_REPO) == kRepo);
    CHECK(stdReleaseCheck_ResolveRepo("CodaLilitari/OpenJKDF2-MotS-Fixes") == kRepo);
    CHECK(stdReleaseCheck_ResolveRepo("codalilitari/openjkdf2-mots-fixes") == kRepo);
    CHECK(stdReleaseCheck_ResolveRepo(kRepo) == kRepo);
    CHECK(stdReleaseCheck_ResolveRepo("someone/OpenJKDF2-MotS-Fixes") == "someone/OpenJKDF2-MotS-Fixes");
    CHECK(stdReleaseCheck_ResolveRepo("CodaLilitari/OpenJKDF2-MotS-Fixes2") == "CodaLilitari/OpenJKDF2-MotS-Fixes2");
    CHECK(stdReleaseCheck_ValidRepo(kRepo));
    CHECK(stdReleaseCheck_ValidRepo("a/b"));
    CHECK(stdReleaseCheck_ValidRepo("some-owner/repo.name_2"));
    for (const char* pBad : {"", "noslash", "/repo", "owner/", "a/b/c", "own er/x", "own.er/x", "own_er/x",
                             "owner/.", "owner/..", "owner/x?y", "owner/x#y", "owner/x%2F", "owner/x\n"})
        CHECK(!stdReleaseCheck_ValidRepo(pBad));
    CHECK(!stdReleaseCheck_ValidRepo("o/" + std::string(140, 'x')));

    // Tags go into a URL as they are.
    CHECK(stdReleaseCheck_ValidTag("mots-fixes-2026.12.09.1"));
    CHECK(stdReleaseCheck_ValidTag("v0.9.9"));
    for (const char* pBad : {"", "-x", ".x", "a..b", "a/b", "a b", "a%2Fb", "a?b", "a#b", "a\\b", "..", "a\"b"})
        CHECK(!stdReleaseCheck_ValidTag(pBad));
    CHECK(stdReleaseCheck_ValidTag(std::string(100, 'a')));
    CHECK(!stdReleaseCheck_ValidTag(std::string(101, 'a')));

    // A whole commit, as the build carries it.
    CHECK(stdReleaseCheck_ValidCommit("d44329be73bce6aa1006bd59244f0c01ca97ba89"));
    CHECK(stdReleaseCheck_ValidCommit("D44329BE73BCE6AA1006BD59244F0C01CA97BA89"));
    CHECK(!stdReleaseCheck_ValidCommit("d44329be"));
    CHECK(!stdReleaseCheck_ValidCommit("d44329be73bce6aa1006bd59244f0c01ca97ba8"));
    CHECK(!stdReleaseCheck_ValidCommit("d44329be73bce6aa1006bd59244f0c01ca97ba890"));
    CHECK(!stdReleaseCheck_ValidCommit("g44329be73bce6aa1006bd59244f0c01ca97ba89"));
    CHECK(!stdReleaseCheck_ValidCommit(""));

    // The two questions, and the comparison's second page, which leaves the
    // changed files out.
    CHECK(stdReleaseCheck_LatestUrl(kRepo) == "https://api.github.com/repos/CodaLilitari/OpenJedaii/releases/latest");
    CHECK(stdReleaseCheck_CompareUrl(kRepo, "63a2cd49e5a7d3c3f9b4f2d7e1a0b9c8d7e6f5a4", "mots-fixes-2026.12.09.1")
          == "https://api.github.com/repos/CodaLilitari/OpenJedaii/compare/"
             "63a2cd49e5a7d3c3f9b4f2d7e1a0b9c8d7e6f5a4...mots-fixes-2026.12.09.1?per_page=1&page=2");
    return 0;
}

static int LatestRelease()
{
    stdReleaseCheck_Release r;
    std::string err;

    CHECK(stdReleaseCheck_ReadLatest(Latest("mots-fixes-2026.12.09.1", kPage), kRepo, r, err));
    CHECK(r.tag == "mots-fixes-2026.12.09.1" && r.url == kPage);

    // GitHub spells the repository its own way; net_releaseRepo needn't.
    r = stdReleaseCheck_Release();
    CHECK(stdReleaseCheck_ReadLatest(Latest("mots-fixes-2026.12.09.1", kPage), "codalilitari/openjedaii", r, err));
    CHECK(r.url == kPage);

    // What isn't a published release, a tag the check can use, or a page on
    // GitHub under this repository's releases isn't taken.
    struct { std::string body; const char* pWhy; } bad[] = {
        {Latest("mots-fixes-2026.12.09.1", kPage, ",\"draft\":true"), "draft"},
        {Latest("mots-fixes-2026.12.09.1", kPage, ",\"prerelease\":true"), "prerelease"},
        {Latest("a/b", kPage), "tag"},
        {Latest("", kPage), "tag"},
        {"{\"html_url\":\"https://github.com/CodaLilitari/OpenJedaii/releases/tag/x\"}", "tag"},
        {"{\"tag_name\":7,\"html_url\":\"https://github.com/CodaLilitari/OpenJedaii/releases/tag/x\"}", "tag"},
        {Latest("x", "https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/releases/tag/x"), "page"},
        {Latest("x", "https://evil.example/CodaLilitari/OpenJedaii/releases/tag/x"), "page"},
        {Latest("x", "http://github.com/CodaLilitari/OpenJedaii/releases/tag/x"), "page"},
        {Latest("x", "https://github.com/someone/else/releases/tag/x"), "page"},
        {Latest("x", "https://github.com/CodaLilitari/OpenJedaii/releases/"), "page"},
        {Latest("x", "https://github.com/CodaLilitari/OpenJedaii/releases/tag/x y"), "page"},
        {Latest("x", "https://github.com/CodaLilitari/OpenJedaii/releases/tag/x<script>"), "page"},
        {Latest("x", "https://github.com/CodaLilitari/OpenJedaii/releases/tag/" + std::string(300, 'x')), "page"},
        {"{\"tag_name\":\"x\"}", "page"},
        {"not json", "JSON"},
        {"[{\"tag_name\":\"x\"}]", "JSON"},
        {"", "JSON"},
    };
    for (auto& b : bad)
    {
        r = stdReleaseCheck_Release();
        err.clear();
        CHECK(!stdReleaseCheck_ReadLatest(b.body, kRepo, r, err));
        CHECK(err.find(b.pWhy) != std::string::npos);
        CHECK(r.tag.empty() && r.url.empty());
    }
    return 0;
}

static int Comparison()
{
    std::string err;

    // GitHub compares this build's commit (the base) with the release's tag:
    // a tag ahead of the build, or off on a line of its own, has commits the
    // build doesn't.
    CHECK(stdReleaseCheck_ReadCompare("{\"status\":\"ahead\",\"ahead_by\":3,\"behind_by\":0}", err) == STDRELEASECHECK_NEWER);
    CHECK(stdReleaseCheck_ReadCompare("{\"status\":\"diverged\",\"ahead_by\":2,\"behind_by\":5}", err) == STDRELEASECHECK_NEWER);
    // The release itself, or a build made after it.
    CHECK(stdReleaseCheck_ReadCompare("{\"status\":\"identical\",\"ahead_by\":0,\"behind_by\":0}", err) == STDRELEASECHECK_CURRENT);
    CHECK(stdReleaseCheck_ReadCompare("{\"status\":\"behind\",\"ahead_by\":0,\"behind_by\":37}", err) == STDRELEASECHECK_CURRENT);

    struct { const char* pBody; const char* pWhy; } unknown[] = {
        {"{\"status\":\"sideways\"}", "sideways"},
        {"{\"status\":5}", "no status"},
        {"{\"ahead_by\":3}", "no status"},
        {"<html>", "JSON"},
        {"[]", "JSON"},
    };
    for (auto& u : unknown)
    {
        err.clear();
        CHECK(stdReleaseCheck_ReadCompare(u.pBody, err) == STDRELEASECHECK_UNKNOWN);
        CHECK(err.find(u.pWhy) != std::string::npos);
    }

    // GitHub's own words when it says no, kept short and printable.
    CHECK(stdReleaseCheck_AnswerError(403, "{\"message\":\"API rate limit exceeded for 192.0.2.1.\"}")
          == "GitHub answered 403 (API rate limit exceeded for 192.0.2.1.)");
    CHECK(stdReleaseCheck_AnswerError(502, "<html>Bad gateway</html>") == "GitHub answered 502");
    CHECK(stdReleaseCheck_AnswerError(500, "{\"message\":\"\"}") == "GitHub answered 500");
    CHECK(stdReleaseCheck_AnswerError(403, "{\"message\":\"a\\nb\\u00e9\"}") == "GitHub answered 403 (a?b?" "?)"); // "??)" would be a trigraph
    CHECK(stdReleaseCheck_AnswerError(403, "{\"message\":\"" + std::string(300, 'm') + "\"}").size() == strlen("GitHub answered 403 ()") + 100);
    return 0;
}

#ifdef RELEASE_CHECK_LIVE
// Asks GitHub itself, as the game does, about one commit.
static int Live(const char* pRepo, const char* pCommit)
{
    std::shared_ptr<stdReleaseCheck_Job> pJob = std::make_shared<stdReleaseCheck_Job>();
    pJob->repo = stdReleaseCheck_ResolveRepo(pRepo);
    pJob->commit = pCommit;
    pJob->userAgent = "OpenJedaii/test (release check test)";
    stdReleaseCheck_Worker(pJob);
    static const char* aStates[] = {"off", "checking", "current", "newer", "unknown"};
    int state = pJob->state.load();
    printf("%s at %.8s: %s, latest %s (%s)%s%s\n", pRepo, pCommit, aStates[state], pJob->release.tag.c_str(),
           pJob->release.url.c_str(), pJob->error.empty() ? "" : "; ", pJob->error.c_str());
    return state;
}
#endif

int main(int argc, char** argv)
{
#ifdef RELEASE_CHECK_LIVE
    if (argc == 4)
    {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        int want = atoi(argv[3]);
        return Live(argv[1], argv[2]) == want ? 0 : 1;
    }
#endif
    (void)argc;
    (void)argv;
    if (Rules() || LatestRelease() || Comparison())
        return 1;
    printf("release check: %d checks passed\n", checks);
    return 0;
}
