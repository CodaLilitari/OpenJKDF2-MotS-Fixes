#ifndef _PLATFORM_NETWORKING_JKZONE_FEED_H
#define _PLATFORM_NETWORKING_JKZONE_FEED_H

// Spectator feed (Watch button on jediknight.zone): matches tristamus'
// OpenJKDF2 origin/web-mp kit 310 protocol (stdComm_WSRelay.c + maps.js +
// mods.js, 0BSD).
//
// While a lobby advertising "feed" says "feed <room> <token>", every player in
// the room opens a WebSocket to <ws-origin>/feed/<room>?up=<token> and sends
// batched binary chunks of its broadcast messages (kind 0, <= 60,000 B body,
// flushed every 250 ms, at most 4 chunks/tick). The host additionally emits
// JKF1 world keyframes (kind 1 start, kind 2 continuation) on feed open, level
// change, "key" ask (5 s rate limit), or every 60 s, injects spectator "say"
// lines into match chat, and uploads custom map/mod blocks on "mod <fp>" /
// "map <name> <fp>" via HTTP PUT /feed/<room>/mod/<fp>/{info,0..N-1}?up=<token>.

#include <stddef.h>
#include <stdint.h>

// Magic u16 marker appended after (t32 u32, warp u16) on own-player DSS_THINGPOS
// copies sent to the feed (matches STDCOMM_WSRELAY_FEED_TIMED = 0x4654).
#define STDCOMM_JKZONE_FEED_TIMED (0x4654)

#ifdef __cplusplus
extern "C" {
#endif

// Encodes the exact 8-byte MotionFeedTail:
//   [0..3]: (uint32_t)(int64_t)floor(motionNow + 0.5)  (LE)
//   [4..5]: (uint16_t)motionWarp                       (LE)
//   [6..7]: STDCOMM_JKZONE_FEED_TIMED (0x4654)         (LE)
void jkzone_EncodeMotionFeedTail(uint8_t pOut[8], double motionNow, uint32_t motionWarp);

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus

#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace jkzone {
namespace feed {

// Protocol limits matching origin/web-mp kit 310 (stdComm_WSRelay.c & maps.js).
static const uint64_t kBatchMs = 250;
static const size_t kMaxChunkBytes = 60000;
static const uint64_t kLogMs = 60000;
static const int kRetries = 6;
static const uint64_t kRetryMaxMs = 8000;
static const uint64_t kKeyMs = 60000;
static const uint64_t kKeyAskMs = 5000;
static const size_t kKeyMaxBytes = 4 * 1024 * 1024;
static const size_t kSendsPerTick = 4;
static const size_t kQueueMax = 400;
static const size_t kSaidMax = 8;
static const uint64_t kAskMs = 5000;
static const uint64_t kAskMaxMs = 60000;
static const uint64_t kAskResetMs = 60000;

static const uint32_t kUploadBlockBytes = 1024 * 1024;
// Rate of encoded HTTP body bytes, with an optional host override in KiB/s.
static const uint64_t kUploadRateBps = 1024 * 1024;
static const int kUploadTries = 5;
static const uint64_t kUploadReadyMs = 120000;
static const uint64_t kUploadAgainMs = 60000;

enum ChunkKind
{
    CHUNK_LIVE = 0,
    CHUNK_KEY_START = 1,
    CHUNK_KEY_CONT = 2,
};

struct KeyHeaderInfo
{
    bool mots = false;
    std::string episode;
    std::string map;
    uint32_t gameMs = 0;
    int modeFlags = 0;
    uint32_t checksum = 0;
    std::string tail;
    std::string sha;  // optional 64-hex custom episode GOB SHA-256
    std::string lib;  // optional Mod Library id
};

enum ControlKind
{
    CTRL_NONE = 0,
    CTRL_KEY = 1,
    CTRL_SAY = 2,
    CTRL_UPLOAD_MOD = 3,
    CTRL_UPLOAD_MAP = 4,
};

struct ControlMsg
{
    ControlKind kind = CTRL_NONE;
    std::string text;  // CTRL_SAY payload (1..126 printable ASCII)
    std::string fp;    // 64-hex SHA-256 for CTRL_UPLOAD_MOD / CTRL_UPLOAD_MAP
    std::string name;  // map name for CTRL_UPLOAD_MAP
};

enum LobbyFeedKind
{
    LOBBY_FEED_IGNORE = 0,
    LOBBY_FEED_START = 1,
    LOBBY_FEED_OFF = 2,
};

struct LobbyFeedCmd
{
    LobbyFeedKind kind = LOBBY_FEED_IGNORE;
    int room = 0;
    std::string token;
};

struct UploadOfferMeta
{
    std::string status;
    std::string name;
    std::string ext;
    uint64_t size = 0;
    std::string sha256;
    uint64_t streamSize = 0;
    uint32_t refsBytes = 0;
    std::string streamSha256;
};

// --- Pure protocol helpers (engine-free, directly unit-tested).

bool IsValidToken(const std::string& token);
bool IsValidSha256(const std::string& sha);

// Derives wss://<host>/feed/<room>?up=<token> (or ws://...) from the lobby URL.
// Returns "" if room <= 0, token is invalid, or lobbyUrl cannot be parsed.
std::string BuildFeedWsUrl(const std::string& lobbyUrl, int room, const std::string& token);
// Converts wss:// -> https:// and ws:// -> http://.
std::string FeedWsUrlToHttp(const std::string& feedWsUrl);
// Strips "?..." query string for safe logging (never logs the secret token).
std::string StripQuery(const std::string& url);

// Builds JKF1 JSON header and end marker packets.
std::string MakeKeyHeaderPacket(const KeyHeaderInfo& info);
std::string MakeKeyEndPacket();

// Parses a text control line received on the feed WS ("key", "say ...",
// "mod <64hex>", or "map <name> <64hex>").
ControlMsg ParseFeedControl(const std::string& text);

// Parses the argument part after "feed " received on the lobby WS
// ("off" or "<room> <32hex-token>").
LobbyFeedCmd ParseLobbyFeedLine(const std::string& rest);

// Builds the HTTP PUT .../mod/<fp>/info JSON manifest and computes block count.
std::string MakeUploadInfoJson(const UploadOfferMeta& meta, uint32_t& outParts);
uint64_t UploadRateBps(const char* kibPerSec);
uint64_t UploadPauseMs(size_t bytes, uint64_t tookMs, uint64_t bytesPerSec);
// Independent block. Codec 0 is stored, 1 is raw DEFLATE.
std::string EncodeUploadBlock(const uint8_t* pData, size_t len);

// --- Pure deterministic feed chunking & keyframe state machine.

class Batcher
{
public:
    Batcher();

    void Reset(uint64_t nowMs);
    void OnSocketOpen(uint64_t nowMs);
    void OnSocketClosed();
    bool IsOpen() const { return m_open; }

    // Appends a live broadcast packet (from cogMsgId onward) into kind-0 chunks.
    bool CopyPacket(const void* pData, size_t len);
    void CloseLiveChunk();

    // Host keyframe lifecycle: KeyWanted -> KeyBegin -> KeyAdd* -> KeyEnd.
    bool KeyWanted(bool isHost, bool newLevel, uint64_t nowMs);
    void KeyBegin(const std::string& headPacket);
    void KeyAdd(const void* pData, size_t len);
    bool KeyEnd(std::string* pNoteOut = nullptr);
    bool InKeyframe() const { return m_keyActive; }

    // Applies parsed feed control message ("key" or "say").
    void OnControl(const ControlMsg& msg, bool isHost, uint64_t nowMs);
    bool TakeSay(std::string& out);
    void ClearSaid();

    // Flushes up to kSendsPerTick (4) chunks and optionally produces a 60 s log line.
    std::vector<std::string> FlushTick(uint64_t nowMs, std::string* pLogLineOut = nullptr);

    size_t QueuedChunks() const { return m_out.size(); }
    uint64_t OpenAt() const { return m_openAt; }

private:
    static std::string BuildChunk(uint8_t kind, const std::vector<std::string>& parts, size_t bodySize);
    static std::string BuildRecord(const void* pData, size_t len);

    bool m_open = false;
    uint64_t m_openAt = 0;
    uint64_t m_sinceMs = 0;

    // Live kind-0 batch
    std::vector<std::string> m_parts;
    size_t m_partsSize = 0;

    // Outbound chunk queue (each entry begins with 1-byte kind)
    std::deque<std::string> m_out;

    // Periodic stats
    uint64_t m_chunksSent = 0;
    uint64_t m_bytesSent = 0;
    uint64_t m_packetsQueued = 0;
    uint64_t m_keysSent = 0;

    // Keyframe assembly
    bool m_keyActive = false;
    uint8_t m_keyKind = CHUNK_KEY_START;
    std::vector<std::string> m_keyParts;
    size_t m_keySize = 0;
    std::vector<std::string> m_keyChunks;
    size_t m_keyBytes = 0;
    size_t m_keyPackets = 0;
    std::string m_keyFailed;

    // Keyframe cadence
    bool m_keyWant = true;
    uint64_t m_keyAt = 0;
    bool m_hasKeyAt = false;
    uint64_t m_keyAskAt = 0;
    bool m_hasKeyAsk = false;

    // Spectator chat queue (host only)
    std::deque<std::string> m_said;
};

#ifndef JKZONE_FEED_CORE_ONLY

// --- Live feed runtime (thread-safe; called from jkzone_net & stdComm_JKZone).

// Registers callback used to re-ask "feed" on the game WS after backoff.
void SetAskCallback(std::function<void()> cb);

// Handles "feed <rest>" from the lobby WS ("feed off" or "feed <room> <token>").
void OnLobbyFeed(const std::string& rest, int seatRoom, bool isHost,
                 const std::string& lobbyUrl, const std::string& caBundle,
                 const std::string& userAgent);

// Stops the active feed (e.g. on EndSession / Disconnect).
// If cancelReask is true, also clears any pending re-ask backoff.
void Stop(const char* pWhy, bool cancelReask);

// Updates whether the local game is running MotS (used for mod upload manifest ext).
void SetMots(bool mots);

// Fast check whether a feed WS is currently open.
bool IsOpen();

// Copies a broadcast packet (from cogMsgId onward) into the live kind-0 feed batch.
void CopyPacket(const void* pData, size_t len);

// Takes the next queued spectator "say" line (host only).
bool TakeSay(std::string& out);

// Host keyframe emission API (called on the game thread from stdComm_JKZone_FeedFrame).
bool KeyWanted(bool newLevel);
void KeyBegin(const KeyHeaderInfo& info);
void KeyPacket(const void* pData, size_t len);
void KeyEnd();

// Stops worker and upload threads cleanly on process exit.
void Shutdown();

#endif // JKZONE_FEED_CORE_ONLY

} // namespace feed
} // namespace jkzone

#endif // __cplusplus

#endif // _PLATFORM_NETWORKING_JKZONE_FEED_H
