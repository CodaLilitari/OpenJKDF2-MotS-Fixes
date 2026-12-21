// Standalone unit tests for the JK Zone Spectator Feed protocol
// (../jkzone_feed.cpp), verifying kit 310 (origin/web-mp) wire compatibility:
//   - JKF1 JSON header and end marker generation
//   - kind-0 live batching and kind-1/kind-2 multi-chunk keyframe splitting at 60,000 B
//   - MotionFeedTail 8-byte encoding (STDCOMM_JKZONE_FEED_TIMED = 0x4654)
//   - "say" / "key" / "mod" / "map" / "feed off" / "feed <room> <token>" parsing
//   - Feed URL derivation and HTTP PUT upload manifest/block framing
//
// Build target: jkzone_feed_test (CMakeLists.txt); or standalone:
//   c++ -std=c++17 -O2 -Wall -Wextra -DJKZONE_FEED_CORE_ONLY -o jkzone_feed_test
//       src/Platform/Networking/JKZone/test/jkzone_feed_test.cpp
//       src/Platform/Networking/JKZone/jkzone_feed.cpp
//       src/Platform/Networking/JKZone/jkzone_json.cpp
//       src/Platform/Networking/JKZone/jkzone_util.cpp -lz

#include "../jkzone_feed.h"
#include "../jkzone_json.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>

#include <string>
#include <vector>

// Plain console binary: Windows builds define main=SDL_main for the game.
#undef main

using namespace jkzone;
using namespace jkzone::feed;

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond, ...) do { \
    g_checks++; \
    if (!(cond)) { \
        g_failures++; \
        printf("FAIL %s:%d: ", __FILE__, __LINE__); \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } \
} while (0)

struct DecodedChunk
{
    uint8_t kind = 255;
    std::vector<std::string> packets;
    bool valid = false;
};

static DecodedChunk DecodeChunk(const std::string& raw)
{
    DecodedChunk out;
    if (raw.empty())
        return out;
    out.kind = (uint8_t)raw[0];
    size_t at = 1;
    while (at < raw.size())
    {
        if (at + 2 > raw.size())
            return out;
        uint16_t len = (uint16_t)((uint8_t)raw[at] | ((uint16_t)(uint8_t)raw[at + 1] << 8));
        at += 2;
        if (at + len > raw.size())
            return out;
        out.packets.emplace_back(raw.data() + at, len);
        at += len;
    }
    out.valid = true;
    return out;
}

static void TestJkf1HeaderAndEnd()
{
    // JK1 without sha/lib
    KeyHeaderInfo h;
    h.mots = false;
    h.episode = "JK1MP";
    h.map = "m10.jkl";
    h.gameMs = 0x90001234u; // unsigned > INT32_MAX
    h.modeFlags = 4;
    h.checksum = 0xDEADBEEFu;
    h.tail = "";
    std::string head = MakeKeyHeaderPacket(h);
    CHECK(head.compare(0, 4, "JKF1") == 0, "JKF1 prefix missing");
    json::Value v;
    CHECK(json::Parse(head.substr(4), v) && v.IsObj(), "JKF1 header JSON parse failed: %s", head.c_str());
    CHECK(v["v"].Int() == 1, "v != 1");
    CHECK(v["game"].Str() == "jk1", "game != jk1");
    CHECK(v["episode"].Str() == "JK1MP", "episode mismatch");
    CHECK(v["map"].Str() == "m10.jkl", "map mismatch");
    CHECK((uint64_t)v["t"].Num() == 0x90001234ull, "t unsigned mismatch");
    CHECK(v["mode"].Int() == 4, "mode mismatch");
    CHECK((uint64_t)v["sum"].Num() == 0xDEADBEEFull, "sum unsigned mismatch");
    CHECK(v.Has("tail") && v["tail"].Str().empty(), "tail should be empty string");
    CHECK(!v.Has("sha"), "sha should be omitted when empty");
    CHECK(!v.Has("lib"), "lib should be omitted when empty");

    // MotS with custom sha, tail, and special JSON chars
    KeyHeaderInfo hm;
    hm.mots = true;
    hm.episode = "lumen_cistern";
    hm.map = "lc.jkl";
    hm.gameMs = 98765;
    hm.modeFlags = 0x101;
    hm.checksum = 42;
    hm.tail = "4a4b4d44020103666f6f";
    hm.sha = std::string(64, 'a');
    hm.lib = "lib-123";
    std::string headMots = MakeKeyHeaderPacket(hm);
    json::Value vm;
    CHECK(headMots.compare(0, 4, "JKF1") == 0, "MotS JKF1 prefix missing");
    CHECK(json::Parse(headMots.substr(4), vm) && vm.IsObj(), "MotS header JSON parse failed");
    CHECK(vm["game"].Str() == "mots", "game != mots");
    CHECK(vm["tail"].Str() == hm.tail, "tail mismatch");
    CHECK(vm["sha"].Str() == hm.sha, "sha mismatch");
    CHECK(vm["lib"].Str() == "lib-123", "lib mismatch");

    // Exact end marker
    std::string endPkt = MakeKeyEndPacket();
    CHECK(endPkt == "JKF1{\"v\":1,\"end\":true}", "end marker mismatch: %s", endPkt.c_str());
    json::Value ve;
    CHECK(json::Parse(endPkt.substr(4), ve) && ve["v"].Int() == 1 && ve["end"].Bool(), "end JSON invalid");
}

static void TestFeedUrls()
{
    const std::string tok = "0123456789abcdef0123456789abcdef";
    CHECK(IsValidToken(tok), "valid token rejected");
    CHECK(!IsValidToken("0123456789ABCDEF0123456789abcdef"), "uppercase token must be rejected");
    CHECK(!IsValidToken("short"), "short token must be rejected");

    CHECK(BuildFeedWsUrl("jediknight.zone", 7, tok) == "wss://jediknight.zone/feed/7?up=" + tok,
          "bare host feed URL mismatch");
    CHECK(BuildFeedWsUrl("wss://jediknight.zone/relay?net=2&pw=1", 42, tok) ==
              "wss://jediknight.zone/feed/42?up=" + tok,
          "wss /relay feed URL mismatch");
    CHECK(BuildFeedWsUrl("ws://127.0.0.1:8765/relay?net=2", 3, tok) ==
              "ws://127.0.0.1:8765/feed/3?up=" + tok,
          "ws localhost /relay feed URL mismatch");
    CHECK(BuildFeedWsUrl("ws://127.0.0.1:8765/sub/relay", 5, tok) ==
              "ws://127.0.0.1:8765/sub/feed/5?up=" + tok,
          "subpath /relay feed URL mismatch");
    CHECK(BuildFeedWsUrl("wss://jediknight.zone/relay", 0, tok).empty(), "room 0 must fail");
    CHECK(BuildFeedWsUrl("wss://jediknight.zone/relay", 1, "bad").empty(), "bad token must fail");

    CHECK(FeedWsUrlToHttp("wss://jediknight.zone/feed/7?up=" + tok) ==
              "https://jediknight.zone/feed/7?up=" + tok,
          "wss->https mismatch");
    CHECK(FeedWsUrlToHttp("ws://127.0.0.1:8765/feed/7?up=" + tok) ==
              "http://127.0.0.1:8765/feed/7?up=" + tok,
          "ws->http mismatch");
    CHECK(StripQuery("wss://jediknight.zone/feed/7?up=" + tok) == "wss://jediknight.zone/feed/7",
          "StripQuery failed");
}

static void TestKind0BatchingAndSplit()
{
    Batcher b;
    b.Reset(1000);
    // Closed socket drops packets
    CHECK(!b.CopyPacket("abc", 3), "CopyPacket should fail while closed");

    b.OnSocketOpen(1000);
    const char p1[] = {1, 2, 3};
    const char p2[] = {4, 5};
    CHECK(b.CopyPacket(p1, sizeof(p1)), "CopyPacket p1 failed");
    CHECK(b.CopyPacket(p2, sizeof(p2)), "CopyPacket p2 failed");

    auto chunks = b.FlushTick(1250);
    CHECK(chunks.size() == 1, "expected 1 batched kind-0 chunk, got %zu", chunks.size());
    if (chunks.size() == 1)
    {
        DecodedChunk dc = DecodeChunk(chunks[0]);
        CHECK(dc.valid && dc.kind == CHUNK_LIVE, "expected valid kind-0 chunk");
        CHECK(dc.packets.size() == 2, "expected 2 packets in kind-0 chunk");
        CHECK(dc.packets[0] == std::string(p1, sizeof(p1)), "p1 mismatch");
        CHECK(dc.packets[1] == std::string(p2, sizeof(p2)), "p2 mismatch");
    }

    // Split live packets at 60,000 B boundary: 3 packets of 25,000 B each
    // rec size = 25,002 B -> 2 recs = 50,004 B <= 60,000; 3rd rec forces split
    std::string big(25000, 'X');
    CHECK(b.CopyPacket(big.data(), big.size()), "big 1");
    CHECK(b.CopyPacket(big.data(), big.size()), "big 2");
    CHECK(b.CopyPacket(big.data(), big.size()), "big 3");

    auto splitChunks = b.FlushTick(1500);
    CHECK(splitChunks.size() == 2, "expected 2 split kind-0 chunks, got %zu", splitChunks.size());
    for (const auto& c : splitChunks)
        CHECK(c.size() <= kMaxChunkBytes + 1, "live chunk exceeded 60001 B: %zu", c.size());
    if (splitChunks.size() == 2)
    {
        DecodedChunk c0 = DecodeChunk(splitChunks[0]);
        DecodedChunk c1 = DecodeChunk(splitChunks[1]);
        CHECK(c0.valid && c0.kind == CHUNK_LIVE && c0.packets.size() == 2, "first live chunk should hold 2 packets");
        CHECK(c1.valid && c1.kind == CHUNK_LIVE && c1.packets.size() == 1, "second live chunk should hold 1 packet");
    }
}

static void TestKeyframeMultiChunkAndCadence()
{
    Batcher b;
    b.Reset(10000);
    CHECK(!b.KeyWanted(true, true, 10000), "no keyframe while closed");

    b.OnSocketOpen(10000);
    // Joiner never makes keyframes
    CHECK(!b.KeyWanted(false, true, 10000), "joiner must never emit keyframe");
    // Host makes one once open
    CHECK(b.KeyWanted(true, false, 10000), "host should emit keyframe on open");

    // Live packet BEFORE keyframe
    const uint8_t pre[] = {9, 9};
    b.CopyPacket(pre, sizeof(pre));

    // Keyframe with 6 x 25,000 B payloads + small packets -> splits into kind 1, 2, 2
    KeyHeaderInfo h;
    h.mots = false;
    h.episode = "JK1MP";
    h.map = "m10.jkl";
    h.gameMs = 98765;
    h.modeFlags = 4;
    h.checksum = 0x12345678u;
    b.KeyBegin(MakeKeyHeaderPacket(h));
    const uint8_t small1[] = {1, 2};
    b.KeyAdd(small1, sizeof(small1));
    std::string big(25000, '\x03');
    for (int i = 0; i < 6; i++)
        b.KeyAdd(big.data(), big.size());
    const uint8_t small2[] = {4};
    b.KeyAdd(small2, sizeof(small2));
    std::string note;
    CHECK(b.KeyEnd(&note), "KeyEnd failed: %s", note.c_str());

    // Live packet AFTER keyframe
    const uint8_t post[] = {8};
    b.CopyPacket(post, sizeof(post));

    // Flush tick 1: capped at kSendsPerTick = 4 chunks (kind 0, 1, 2, 2)
    auto tick1 = b.FlushTick(10250);
    CHECK(tick1.size() == 4, "expected 4 chunks on tick 1, got %zu", tick1.size());
    // Flush tick 2: remaining chunk (kind 0 post-keyframe)
    auto tick2 = b.FlushTick(10500);
    CHECK(tick2.size() == 1, "expected 1 chunk on tick 2, got %zu", tick2.size());

    std::vector<std::string> all = tick1;
    all.insert(all.end(), tick2.begin(), tick2.end());
    CHECK(all.size() == 5, "expected 5 total chunks, got %zu", all.size());
    if (all.size() == 5)
    {
        std::vector<DecodedChunk> dc;
        for (const auto& raw : all)
        {
            CHECK(raw.size() <= kMaxChunkBytes + 1, "chunk exceeded 60001 B: %zu", raw.size());
            dc.push_back(DecodeChunk(raw));
            CHECK(dc.back().valid, "chunk decode failed");
        }
        CHECK(dc[0].kind == CHUNK_LIVE, "chunk 0 should be kind 0");
        CHECK(dc[1].kind == CHUNK_KEY_START, "chunk 1 should be kind 1");
        CHECK(dc[2].kind == CHUNK_KEY_CONT, "chunk 2 should be kind 2");
        CHECK(dc[3].kind == CHUNK_KEY_CONT, "chunk 3 should be kind 2");
        CHECK(dc[4].kind == CHUNK_LIVE, "chunk 4 should be kind 0");

        CHECK(dc[0].packets.size() == 1 && dc[0].packets[0] == std::string((const char*)pre, 2), "pre packet mismatch");
        CHECK(dc[4].packets.size() == 1 && dc[4].packets[0] == std::string((const char*)post, 1), "post packet mismatch");

        std::vector<std::string> keyPkts;
        for (int i = 1; i <= 3; i++)
            keyPkts.insert(keyPkts.end(), dc[i].packets.begin(), dc[i].packets.end());
        CHECK(keyPkts.size() == 10, "expected 10 keyframe packets (head + 8 + end), got %zu", keyPkts.size());
        CHECK(keyPkts.front().compare(0, 4, "JKF1") == 0, "first keyframe pkt must be JKF1 header");
        CHECK(keyPkts.back() == "JKF1{\"v\":1,\"end\":true}", "last keyframe pkt must be JKF1 end");
    }

    // Keyframe cadence: not again immediately, yes on newLevel, yes on "key" (5 s rate limit), yes at 60 s
    CHECK(!b.KeyWanted(true, false, 11000), "should not want keyframe after 1 s");
    CHECK(b.KeyWanted(true, true, 11000), "should want keyframe immediately on level change");
    b.KeyBegin(MakeKeyHeaderPacket(h));
    b.KeyEnd();
    b.FlushTick(11250);

    // "key" ask sets keyWant, rate limited to 5 s
    b.OnControl(ParseFeedControl("key"), true, 12000);
    CHECK(b.KeyWanted(true, false, 12000), "should want keyframe after 'key' ask");
    b.KeyBegin(MakeKeyHeaderPacket(h));
    b.KeyEnd();
    b.FlushTick(12250);

    b.OnControl(ParseFeedControl("key"), true, 14000); // only 2 s since last ask
    CHECK(!b.KeyWanted(true, false, 14000), "'key' ask within 5 s must be rate-limited");

    b.OnControl(ParseFeedControl("key"), true, 17000); // 5 s since 12000
    CHECK(b.KeyWanted(true, false, 17000), "'key' ask after 5 s must be honored");
    b.KeyBegin(MakeKeyHeaderPacket(h));
    b.KeyEnd();
    b.FlushTick(17250);

    // Periodic 60 s timer
    CHECK(!b.KeyWanted(true, false, 76999), "should not fire periodic keyframe before 60 s");
    CHECK(b.KeyWanted(true, false, 77000), "should fire periodic keyframe at 60 s");
    b.KeyBegin(MakeKeyHeaderPacket(h));
    b.KeyEnd();

    // > 4 MiB keyframe is rejected without queuing chunks
    b.FlushTick(77250);
    size_t queuedBefore = b.QueuedChunks();
    b.KeyBegin(MakeKeyHeaderPacket(h));
    std::string slab(50000, 'Z');
    for (int i = 0; i < 90; i++) // 4.5 MiB > 4 MiB
        b.KeyAdd(slab.data(), slab.size());
    std::string failNote;
    CHECK(!b.KeyEnd(&failNote), "oversized keyframe must fail");
    CHECK(failNote.find("over 4 MiB") != std::string::npos, "unexpected failure note: %s", failNote.c_str());
    CHECK(b.QueuedChunks() == queuedBefore, "failed keyframe must not push chunks");
}

static void TestMotionFeedTail()
{
    uint8_t out[8] = {0};
    // 123456.6 ms rounds to 123457 (0x0001E241), warp = 0x1234, mark = 0x4654
    jkzone_EncodeMotionFeedTail(out, 123456.6, 0x00051234u);
    CHECK(out[0] == 0x41 && out[1] == 0xE2 && out[2] == 0x01 && out[3] == 0x00,
          "t32 LE mismatch: %02x %02x %02x %02x", out[0], out[1], out[2], out[3]);
    CHECK(out[4] == 0x34 && out[5] == 0x12,
          "warp LE mismatch: %02x %02x", out[4], out[5]);
    CHECK(out[6] == 0x54 && out[7] == 0x46,
          "STDCOMM_JKZONE_FEED_TIMED (0x4654) LE mismatch: %02x %02x", out[6], out[7]);

    // 0.4 rounds to 0, warp 0
    jkzone_EncodeMotionFeedTail(out, 0.4, 0);
    CHECK(out[0] == 0 && out[1] == 0 && out[2] == 0 && out[3] == 0, "zero t32 mismatch");
    CHECK(out[4] == 0 && out[5] == 0, "zero warp mismatch");
    CHECK(out[6] == 0x54 && out[7] == 0x46, "mark mismatch");
}

static void TestControlAndLobbyParsing()
{
    // "key"
    ControlMsg ck = ParseFeedControl("key");
    CHECK(ck.kind == CTRL_KEY, "expected CTRL_KEY");
    CHECK(ParseFeedControl("key extra").kind == CTRL_NONE, "key with trailing text must be ignored");

    // "say <text>"
    ControlMsg cs = ParseFeedControl("say WatchTester (watching): hello there!");
    CHECK(cs.kind == CTRL_SAY && cs.text == "WatchTester (watching): hello there!", "valid say failed");
    CHECK(ParseFeedControl("say ").kind == CTRL_NONE, "empty say must be rejected");
    CHECK(ParseFeedControl("say " + std::string(126, 'a')).kind == CTRL_SAY, "126-byte say should pass");
    CHECK(ParseFeedControl("say " + std::string(127, 'a')).kind == CTRL_NONE, "127-byte say must be rejected");
    CHECK(ParseFeedControl("say bad\x01line").kind == CTRL_NONE, "control char in say must be rejected");
    CHECK(ParseFeedControl("say bad\xC3\xA9line").kind == CTRL_NONE, "non-ASCII in say must be rejected");

    // Host say queue capped at kSaidMax (8); non-host drops say
    Batcher b;
    b.Reset(1000);
    b.OnSocketOpen(1000);
    b.OnControl(cs, false, 1000);
    std::string line;
    CHECK(!b.TakeSay(line), "joiner must not queue spectator say");
    for (int i = 0; i < 12; i++)
        b.OnControl(ParseFeedControl("say msg" + std::to_string(i)), true, 1000);
    int taken = 0;
    while (b.TakeSay(line))
    {
        CHECK(line == "msg" + std::to_string(taken), "FIFO order mismatch at %d: %s", taken, line.c_str());
        taken++;
    }
    CHECK(taken == (int)kSaidMax, "expected %zu queued say lines, got %d", kSaidMax, taken);

    // "mod <64hex>" & "map <name> <64hex>"
    std::string fp(64, 'f');
    ControlMsg cm = ParseFeedControl("mod " + fp);
    CHECK(cm.kind == CTRL_UPLOAD_MOD && cm.fp == fp, "valid mod upload ctrl failed");
    CHECK(ParseFeedControl("mod nope").kind == CTRL_NONE, "bad mod fp must be rejected");
    ControlMsg cmap = ParseFeedControl("map lumen_cistern " + fp);
    CHECK(cmap.kind == CTRL_UPLOAD_MAP && cmap.name == "lumen_cistern" && cmap.fp == fp, "valid map upload ctrl failed");
    CHECK(ParseFeedControl("map lumen_cistern badsha").kind == CTRL_NONE, "bad map sha must be rejected");

    // Lobby "feed ..." lines
    LobbyFeedCmd loff = ParseLobbyFeedLine("off");
    CHECK(loff.kind == LOBBY_FEED_OFF, "feed off parse failed");
    std::string tok = "abcdef0123456789abcdef0123456789";
    LobbyFeedCmd lstart = ParseLobbyFeedLine("19 " + tok);
    CHECK(lstart.kind == LOBBY_FEED_START && lstart.room == 19 && lstart.token == tok, "feed start parse failed");
    CHECK(ParseLobbyFeedLine("0 " + tok).kind == LOBBY_FEED_IGNORE, "room 0 must be ignored");
    CHECK(ParseLobbyFeedLine("-5 " + tok).kind == LOBBY_FEED_IGNORE, "negative room must be ignored");
    CHECK(ParseLobbyFeedLine("19 shorttoken").kind == LOBBY_FEED_IGNORE, "short token must be ignored");
    CHECK(ParseLobbyFeedLine("").kind == LOBBY_FEED_IGNORE, "empty feed line must be ignored");
}

static void TestUploadManifestAndBlock()
{
    UploadOfferMeta meta;
    meta.status = "ok";
    meta.name = "lumen_cistern";
    meta.ext = "gob";
    meta.size = 2500000;
    meta.sha256 = std::string(64, 'b');
    meta.streamSize = kUploadBlockBytes * 2 + 123;
    meta.refsBytes = 44;
    meta.streamSha256 = std::string(64, 'c');

    uint32_t parts = 0;
    std::string j = MakeUploadInfoJson(meta, parts);
    CHECK(parts == 3, "expected 3 upload parts, got %u", parts);
    json::Value v;
    CHECK(json::Parse(j, v) && v.IsObj(), "upload info JSON parse failed: %s", j.c_str());
    CHECK(v["status"].Str() == "ok", "status mismatch");
    CHECK(v["z"].Int() == (int)kUploadBlockBytes, "z mismatch");
    CHECK(v["parts"].Int() == 3, "parts mismatch");
    CHECK(v["sha256"].Str() == meta.sha256, "sha256 mismatch");
    CHECK(v["streamSha256"].Str() == meta.streamSha256, "streamSha256 mismatch");

    const uint8_t raw[] = {0x11, 0x22, 0x33, 0x44};
    std::string blk = EncodeUploadBlock(raw, sizeof(raw));
    CHECK(blk.size() == 1 + sizeof(raw), "encoded block size mismatch");
    CHECK((uint8_t)blk[0] == 0, "expected CODEC_STORED (0)");
    CHECK(memcmp(blk.data() + 1, raw, sizeof(raw)) == 0, "encoded block payload mismatch");
}

static void TestFeedTransfer()
{
    CHECK(UploadRateBps(nullptr) == kUploadRateBps, "default rate");
    CHECK(UploadRateBps("2048") == 2097152, "configured rate");
    CHECK(UploadRateBps("256") == 262144, "legacy rate");
    for (const char* invalid : {"", "0", "12", "-1", "4097", "256x", "99999999999999999999999"})
        CHECK(UploadRateBps(invalid) == kUploadRateBps, "invalid rate %s", invalid);
    CHECK(UploadPauseMs(1048576, 20, 2097152) == 480, "fast path pacing");
    CHECK(UploadPauseMs(1048576, 1200, 2097152) == 0, "slow link already paid for its bytes");
    CHECK(UploadPauseMs(1024, 27000, 2097152) == 0, "never double-charge retries");
    CHECK(UploadPauseMs(1024, 0, 0) == 1, "fallback rate");
    CHECK(UploadPauseMs(1048576, 500, 2097152) == 0, "on budget");
    CHECK(UploadPauseMs(200, 0, 2097152) == 1, "small compressed body");
    for (size_t n : {size_t(673), size_t(kUploadBlockBytes)})
    {
        std::vector<uint8_t> in(n), result(n);
        for (size_t i = 0; i < n; ++i)
            in[i] = (uint8_t)(i % 31);
        std::string block = EncodeUploadBlock(in.data(), n);
        CHECK(block[0] == 1 && block.size() < n + 1, "compressed block %zu", n);
        z_stream z{};
        CHECK(inflateInit2(&z, -MAX_WBITS) == Z_OK, "inflate init");
        z.next_in = reinterpret_cast<Bytef*>(&block[1]);
        z.avail_in = (uInt)(block.size() - 1);
        z.next_out = result.data();
        z.avail_out = (uInt)n;
        int rc = inflate(&z, Z_FINISH);
        CHECK(rc == Z_STREAM_END && z.total_out == n && !z.avail_in && result == in, "deflate-raw round trip");
        inflateEnd(&z);
    }
    std::vector<uint8_t> noise(kUploadBlockBytes);
    uint32_t state = 123;
    for (auto& byte : noise)
    {
        state = 1664525u * state + 1013904223u;
        byte = (uint8_t)(state >> 24);
    }
    std::string block = EncodeUploadBlock(noise.data(), noise.size());
    CHECK(block.size() == noise.size() + 1 && block[0] == 0 &&
          !memcmp(block.data() + 1, noise.data(), noise.size()), "stored noise block");
}

int main()
{
    TestJkf1HeaderAndEnd();
    TestFeedUrls();
    TestKind0BatchingAndSplit();
    TestKeyframeMultiChunkAndCadence();
    TestMotionFeedTail();
    TestControlAndLobbyParsing();
    TestUploadManifestAndBlock();
    TestFeedTransfer();

    printf("jkzone_feed_test: %d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures ? 1 : 0;
}
