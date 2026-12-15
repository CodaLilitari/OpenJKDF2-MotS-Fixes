#ifndef _PLATFORM_NETWORKING_JKZONE_XFER_H
#define _PLATFORM_NETWORKING_JKZONE_XFER_H

// Levels and mods a JK Zone player lacks, from the game's host, as the
// jkdf2mp browser build sends them (tristamus' OpenJKDF2 fork,
// packaging/wasm/maps.js and mods.js; 0BSD), so desktop and browser players
// can get them from each other:
//
//   - Original game files never cross the wire. Every file in a custom GOB
//     (or a mod's pack) that is a byte-for-byte copy of a file in the host's
//     retail GOBs, or of a whole retail GOB, is sent as a reference (offset,
//     size, SHA-256) the joiner fills in from its own retail GOBs, and the
//     rebuilt file is checked against the host's SHA-256. A GOB made only of
//     retail files isn't sent, and the original episodes never are.
//   - Frames travel like game packets, over a link's "jk-map" data channel or
//     through the lobby: idFrom, idTo (u32), "JKMT", a type, version 1 and a
//     kind byte, padded to 16 bytes:
//       joiner -> host  INFO_REQ;
//                       CHUNK_REQ <id:8> <chunk size u32> <first u32> <count u32>;
//                       STATUS <JSON: n, s, p> (the next level only)
//       host -> joiner  INFO <JSON: status, name, ext, size, sha256,
//                            streamSize, refsBytes, streamSha256>;
//                       CHUNK <id:8> <index u32> <data>
//     id: the first 8 bytes of the file's SHA-256. The stream the chunks cut
//     up is the reference table (u32 count, then per reference u32 offset,
//     u32 size, 32-byte SHA-256), then the file's bytes outside the
//     references, in order. Chunks are 16 KiB over a link, 48 KiB through
//     the lobby (which closes a socket that sends it more than 64 KiB at
//     once). This build asks for and sends chunks; the browser build's
//     deflated blocks are for hosts that say they send them (z), which this
//     one doesn't, and joiners that ask.
//   - Kinds: the host's level (KIND_MAP), its mod (KIND_MOD), and the next
//     level of its playlist (KIND_NEXT), with STATUS frames saying how far
//     along the joiner is, so the host's score screen can wait.
//
// Frames come in on the network's threads (OnFrame) and the transfers run
// on a thread of their own, so a download keeps going while menus and score
// screens are up.

#include <stddef.h>
#include <stdint.h>
#include <functional>
#include <string>
#include <vector>

namespace jkzone {
namespace xfer {

enum
{
    KIND_MAP = 0,
    KIND_MOD = 1,
    KIND_NEXT = 2,
};

enum
{
    STATE_NONE = -1,
    STATE_BUSY = 0,
    STATE_READY = 1,
    STATE_FAILED = 2,
};

struct GobEntry
{
    uint32_t offset = 0;
    uint32_t size = 0;
    std::string name;
};

// --- The game's files.

// The game's folder (episode/, resource/), "" for the working directory.
void SetGameRoot(const std::string& root);
// A path under the game's folder, whatever the case of its parts; "" if
// there's no such file or folder.
std::string FindPath(const std::string& rel);
// The original episodes, which are never sent.
bool IsRetailEpisode(const std::string& name);
bool ValidEpisodeName(const std::string& name);
// A GOB's file list.
bool ParseGob(const uint8_t* pData, size_t len, std::vector<GobEntry>& out);
bool ParseGobFile(const std::string& path, std::vector<GobEntry>& out, uint64_t* pSize);
// The SHA-256 of a file, hex; "" if it can't be read.
std::string FileSha256(const std::string& path);
// Atomically installs an episode GOB/GOO into episode/<name>.<ext>.
bool InstallEpisode(const std::string& name, const std::string& ext, const std::vector<uint8_t>& bytes);

// --- Mods: a folder of files the engine loads ahead of the game's own
// (-path), packed into one GOB the same way everywhere (mods.js pack()), so
// the same files give the same fingerprint: the pack's SHA-256.

struct ModFile
{
    std::string rel;   // with '/' between folders
    std::string path;  // on disk
    uint64_t size = 0;
};
// The mod's files, as the pack takes them, sorted.
bool ListModFiles(const std::string& dir, std::vector<ModFile>& out, std::string& err);
// The pack's SHA-256 (hex) without building it in memory; "" on failure.
std::string ModFingerprint(const std::string& dir, std::string& err);
// Writes a pack's files into dir (made if it isn't there).
bool UnpackMod(const std::vector<uint8_t>& pack, const std::string& dir, std::string& err);

// --- Frames (from the network's threads).

bool IsFrame(const void* pData, size_t len);
// from: the player it's from (the relay or the link stamped it).
void OnFrame(uint32_t from, const void* pData, size_t len, bool direct);

// --- Host.

// Offers our level (an episode GOB by name and extension, "gob" or "goo"),
// worked out on the transfer thread. A retail or missing one answers so.
void HostMap(const std::string& name, const std::string& ext);
// The same for the next level of our playlist (none in this build).
void HostNext(const std::string& name, const std::string& ext);
// Offers our mod: the folder's pack (ext is "gob" for JK1 or "goo" for MotS).
void HostMod(const std::string& dir, const std::string& ext = "gob", const std::string& name = "");
// Not hosting any more.
void Unhost();
// A joiner left: what was on its way to it goes.
void PeerLeft(uint32_t id);

// --- Joiner.

// Progress of a download: bytes done and the total (0 while asking).
typedef std::function<void(uint64_t done, uint64_t total)> ProgressFn;

// Gets the host's episode GOB `name.ext` if this game doesn't have the host's
// copy, and installs it into episode/. Blocks (calling progress and pump
// while it waits). STATE_READY when the level is here; STATE_FAILED with why
// in err.
int FetchMap(const std::string& name, const std::string& ext, std::string& err, const ProgressFn& progress, const std::function<bool()>& pump);

// Gets the host's mod pack (its fingerprint fpHex) into out. Blocks like
// FetchMap.
int FetchMod(const std::string& fpHex, const std::string& ext, std::vector<uint8_t>& out, std::string& err, const ProgressFn& progress, const std::function<bool()>& pump);

// The next level the host's playlist named: started in the background,
// with STATUS frames to the host; NextState says how it's going.
void FetchNext(const std::string& name, const std::string& ext);
int NextState(std::string* pErr = nullptr, float* pProgress = nullptr);

// Cancels any download (the session ended).
void CancelAll();

// For the log and the console.
std::string Describe();

// Read-only accessors for the spectator feed (jkzone_feed.cpp): the hosted
// custom episode GOB's SHA-256 (for JKF1 keyframe headers) and hosted offer
// metadata / stream slices (for HTTP PUT feed uploads).
struct HostedOfferInfo
{
    bool ready = false;
    std::string status;
    std::string name;
    std::string ext;
    uint64_t size = 0;
    std::string sha256;
    uint64_t streamSize = 0;
    uint32_t refsBytes = 0;
    std::string streamSha256;
};
std::string HostedMapSha(const std::string& name, const std::string& ext);
bool GetHostedOfferInfo(int kind, HostedOfferInfo& out);
bool ReadHostedOfferRange(int kind, const std::string& sha256, uint64_t offset, size_t len, std::vector<uint8_t>& out);

// The game is exiting: the transfer thread stops.
void Shutdown();

} // namespace xfer
} // namespace jkzone

#endif // _PLATFORM_NETWORKING_JKZONE_XFER_H
