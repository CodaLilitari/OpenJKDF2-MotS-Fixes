// jkzone_probe: the JK Zone connection's network side, from the command line,
// without the game: to see whether this computer reaches a JK Zone lobby
// (jediknight.zone by default), what it lists, its room chat, and whether
// game packets get through a room, against the real lobby or a local copy of
// it (tools/jkzone/local_lobby.mjs).
//
//   jkzone_probe [options] status          who's online and the games
//   jkzone_probe [options] list            the games the join screen lists
//   jkzone_probe [options] chat [ROOM]     a room chat; lines on stdin are said
//   jkzone_probe [options] host            hosts a test game, echoes packets
//   jkzone_probe [options] join ROOM       joins a game, pings its host
//
// Options:
//   --lobby URL     the lobby (wss://host/relay, ws://..., or a bare host)
//   --name NAME     the player name (hello, chat); default "Probe"
//   --mots          as Mysteries of the Sith instead of Jedi Knight
//   --seconds N     how long chat/host/join run (default: until stdin ends
//                   for chat, 30 for host and join)
//   --say TEXT      chat: says this line once in the room
//   --password PW   host: the game's password; join: the one to send
//   --verbose       the network side's log lines too
//   --cacert FILE   the certificates (PEM) the lobby's is checked against;
//                   by default the bundle the game carries
//                   (resource/ssl/cacert.pem), or the system's on Linux
//
//   --root DIR      the game folder (episode/, resource/) for the transfers
//   --map NAME      host: the game's level, episode/NAME.gob (or .goo with
//                   --mots), offered to joiners who lack it
//   --mod DIR       host: runs the mod in DIR, offered to joiners who lack it
//   --fetch         join: gets the host's level (into the game folder) and
//                   mod (into jkzone_mods/ there), as the game does
//   --direct        host/join: make the direct WebRTC link the game makes
//                   (when this build has it), and say what went over it
//
// Exit status 0 when it did what it was asked, 1 when it couldn't (the
// lobby unreachable, the room not there, no packets back).

#include "../jkzone_json.h"
#include "../jkzone_lobby.h"
#include "../jkzone_net.h"
#include "../jkzone_rtc.h"
#include "../jkzone_util.h"
#include "../jkzone_xfer.h"

#include "types.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <poll.h>
#include <unistd.h>
#endif

using namespace jkzone;

#ifndef PLATFORM_NO_CACERT_BLOB
// The bundle the game embeds, built in by CMakeLists.txt.
extern "C" const unsigned char jkzone_probe_cacert[];
extern "C" const unsigned long jkzone_probe_cacert_len;
#endif

// The Windows build defines main as SDL_main for the game; this is a console
// program with a main of its own.
#ifdef main
#undef main
#endif

// --- What the engine would have: the bits of it jkzone_lobby.cpp uses.
extern "C" {
int32_t Main_bMotsCompat = 0;
char16_t jkPlayer_playerShortName[32];

static bool g_verbose = false;
static std::string g_chatId;

void jkzone_LogLine(const char* pLine)
{
    if (g_verbose)
        fprintf(stderr, "[net] %s\n", pLine);
}

int wuRegistry_GetStr(const char* lpValueName, char* lpData, int outSize, const char* outDefault)
{
    if (!strcmp(lpValueName, "jkzoneChatId") && !g_chatId.empty())
        snprintf(lpData, outSize, "%s", g_chatId.c_str());
    else
        snprintf(lpData, outSize, "%s", outDefault ? outDefault : "");
    return 1;
}

int wuRegistry_SaveStr(const char* lpValueName, const char* lpData)
{
    if (!strcmp(lpValueName, "jkzoneChatId"))
        g_chatId = lpData;
    return 1;
}
}

static void Sleep(int ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

static std::string U16ToU8(const char16_t* p, size_t max)
{
    return Utf16ToUtf8((const uint16_t*)p, max);
}

static std::string EntryLine(const jkMultiEntry& e)
{
    char buf[512];
    snprintf(buf, sizeof(buf), "\"%s\" %s %s %d/%d%s",
             U16ToU8(e.serverName, 32).c_str(), e.episodeGobName, e.mapJklFname,
             e.numPlayers, e.maxPlayers, (e.sessionFlags & 0x400) ? " (password)" : "");
    return buf;
}

// A line from stdin, if one's waiting.
static bool StdinLine(std::string& out)
{
#ifdef _WIN32
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD type = GetFileType(h);
    if (type == FILE_TYPE_PIPE)
    {
        DWORD avail = 0;
        if (!PeekNamedPipe(h, NULL, 0, NULL, &avail, NULL) || !avail)
            return false;
    }
    else if (type == FILE_TYPE_CHAR)
    {
        if (WaitForSingleObject(h, 0) != WAIT_OBJECT_0)
            return false;
    }
#else
    struct pollfd p = {0, POLLIN, 0};
    if (poll(&p, 1, 0) <= 0)
        return false;
#endif
    char buf[1024];
    if (!fgets(buf, sizeof(buf), stdin))
    {
        out = "\x04";
        return true;
    }
    out = buf;
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r'))
        out.pop_back();
    return true;
}

struct Opts
{
    std::string lobby = "jediknight.zone";
    std::string name = "Probe";
    bool mots = false;
    int seconds = -1;
    std::string say;
    std::string password;
    bool direct = false;
    std::string root, map, mod;
    bool fetch = false;
    std::string cacert;
    std::string cmd;
    std::vector<std::string> args;
};

static bool ReadWholeFile(const std::string& path, std::string& out)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    char buf[65536];
    size_t n;
    out.clear();
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
        out.append(buf, n);
    bool ok = !ferror(f);
    fclose(f);
    return ok;
}

static bool Connect(const Opts& o)
{
    Net& net = Net::Get();
    std::string pem;
    if (!o.cacert.empty())
    {
        if (!ReadWholeFile(o.cacert, pem) || pem.empty())
        {
            fprintf(stderr, "can't read certificates from %s\n", o.cacert.c_str());
            return false;
        }
    }
#ifndef PLATFORM_NO_CACERT_BLOB
    else
        pem.assign((const char*)jkzone_probe_cacert, (size_t)jkzone_probe_cacert_len);
#endif
    net.SetCaBundle(pem);
    net.SetVerbose(g_verbose);
    net.SetNetcode(2);
    net.SetUserAgent("jkzone_probe (OpenJKDF2-MotS-Fixes)");
    net.SetUrl(o.lobby);
    net.SetDirectLinks(o.direct);
    net.SetPresence(o.mots, o.name);
    net.Connect();
    if (!net.WaitOpen(8000))
    {
        fprintf(stderr, "can't reach the lobby at %s: %s\n", o.lobby.c_str(), net.LastError().c_str());
        return false;
    }
    printf("connected to %s\n", net.Url().c_str());
    return true;
}

// Waits up to ms for a lobby line starting with one of the ops; game packets
// and other lines meanwhile go to pOther.
static bool WaitLine(const std::vector<std::string>& ops, int ms, std::string& line, std::vector<InItem>* pOther = NULL)
{
    uint64_t until = NowMs() + ms;
    while (NowMs() < until)
    {
        InItem it;
        while (Net::Get().PopInbound(it))
        {
            if (it.isText)
            {
                for (const std::string& op : ops)
                {
                    if (it.text.compare(0, op.size() + 1, op + " ") == 0 || it.text == op)
                    {
                        line = it.text;
                        return true;
                    }
                }
                if (g_verbose)
                    fprintf(stderr, "[lobby] %.200s\n", it.text.c_str());
            }
            if (pOther)
                pOther->push_back(it);
        }
        Sleep(10);
    }
    return false;
}

static int CmdList(const Opts& o)
{
    if (!Connect(o))
        return 1;
    Net::Get().SendText(o.mots ? "list mots" : "list jk1");
    std::string line;
    if (!WaitLine({"list"}, 5000, line))
    {
        fprintf(stderr, "the lobby sent no list\n");
        return 1;
    }
    std::string rest = line.size() > 5 ? line.substr(5) : "";
    std::vector<std::string> toks;
    size_t at = 0;
    while (at < rest.size())
    {
        size_t end = rest.find(' ', at);
        if (end == std::string::npos)
            end = rest.size();
        if (end > at)
            toks.push_back(rest.substr(at, end - at));
        at = end + 1;
    }
    int n = 0;
    for (size_t i = 0; i + 2 < toks.size() + 0 && i + 2 < toks.size(); i += 3)
    {
        jkMultiEntry e;
        memset(&e, 0, sizeof(e));
        const std::string& hex = toks[i + 2];
        if (hex.size() < sizeof(jkMultiEntry) * 2 || !FromHex(hex.c_str(), &e, sizeof(e)))
            continue;
        e.numPlayers = atoi(toks[i + 1].c_str());
        std::string tail = hex.substr(sizeof(jkMultiEntry) * 2);
        printf("room %s: %s%s\n", toks[i].c_str(), EntryLine(e).c_str(), tail.empty() ? "" : " (mod)");
        n++;
    }
    printf("%d game%s (%s)%s\n", n, n == 1 ? "" : "s", o.mots ? "Mysteries of the Sith" : "Jedi Knight",
           Net::Get().ListCheckedPasswords() ? "; the lobby checks passwords" : "");
    return 0;
}

static int CmdStatus(const Opts& o)
{
    if (!Connect(o))
        return 1;
    Net& net = Net::Get();
    net.PageOpen();
    uint64_t until = NowMs() + 8000;
    while (NowMs() < until)
    {
        std::string line;
        while (net.PagePop(line))
        {
            if (line.compare(0, 6, "lobby ") == 0)
                printf("the lobby can: %s\n", line.substr(6).c_str());
            if (line.compare(0, 7, "status ") != 0)
                continue;
            std::string raw;
            json::Value v;
            if (!Base64Decode(line.substr(7), raw) || !json::Parse(raw, v))
            {
                fprintf(stderr, "a status that isn't base64 JSON\n");
                return 1;
            }
            printf("%d online", v["online"].Int());
            for (const char* g : {"jk1", "mots"})
                printf(", %d %s", v["byGame"][g]["online"].Int(), g);
            printf("\n");
            for (size_t i = 0; i < v["lobby"].Size(); i++)
                printf("  in the lobby: %s\n", v["lobby"][i].Str().c_str());
            for (size_t i = 0; i < v["games"].Size(); i++)
            {
                const json::Value& r = v["games"][i];
                printf("  room %d (%s): \"%s\" %s %d/%d%s\n", r["id"].Int(), r["game"].Str().c_str(),
                       r["name"].Str().c_str(), r["title"].Str(r["map"].Str()).c_str(),
                       r["players"].Int(), r["max"].Int(), r["locked"].Bool() ? " locked" : "");
            }
            net.PageClose();
            return 0;
        }
        Sleep(20);
    }
    fprintf(stderr, "no status from the lobby\n");
    return 1;
}

static int CmdChat(const Opts& o)
{
    if (!Connect(o))
        return 1;
    jkZoneLobby_SetChatWrap(1000);
    jkZoneLobby_Open();
    if (!o.args.empty())
    {
        // The room by its key or its place (0..2).
        const char* keys[3] = {"nar-shaddaa", "sith-asteroid", "bespin-demo"};
        int want = -1;
        for (int i = 0; i < 3; i++)
            if (o.args[0] == keys[i] || o.args[0] == std::to_string(i))
                want = i;
        int start = o.mots ? 1 : 0;
        for (int i = start; want >= 0 && i != want; i = (i + 1) % 3)
            jkZoneLobby_ChatNextRoom();
    }
    int shown = 0;
    bool said = false, wasOn = false;
    uint64_t until = o.seconds >= 0 ? NowMs() + (uint64_t)o.seconds * 1000 : 0;
    char16_t buf[1024];
    for (;;)
    {
        jkZoneLobby_Poll();
        int n = jkZoneLobby_ChatNumLines();
        if (n < shown)
            shown = 0;
        for (; shown < n; shown++)
        {
            jkZoneLobby_ChatLine(shown, buf, 1024);
            printf("%s\n", U16ToU8(buf, 1024).c_str());
        }
        bool on = jkZoneLobby_ChatOn() != 0;
        if (on && !wasOn)
        {
            jkZoneLobby_ChatTitle(buf, 1024);
            printf("== %s\n", U16ToU8(buf, 1024).c_str());
        }
        wasOn = on;
        if (on && !said && !o.say.empty())
        {
            said = true;
            std::vector<uint16_t> w(o.say.size() + 1);
            Utf8ToUtf16(o.say, w.data(), w.size());
            if (!jkZoneLobby_ChatSay((const char16_t*)w.data()))
                fprintf(stderr, "couldn't say that\n");
        }
        std::string in;
        if (StdinLine(in))
        {
            if (in == "\x04" && o.seconds < 0)
                break;
            if (in != "\x04" && on)
            {
                std::vector<uint16_t> w(in.size() + 1);
                Utf8ToUtf16(in, w.data(), w.size());
                jkZoneLobby_ChatSay((const char16_t*)w.data());
            }
        }
        if (until && NowMs() >= until)
            break;
        Sleep(20);
    }
    jkZoneLobby_Close();
    Sleep(200);
    return wasOn ? 0 : 1;
}

static void MakeEntry(const Opts& o, jkMultiEntry& e)
{
    memset(&e, 0, sizeof(e));
    std::string title = o.name + "'s probe";
    Utf8ToUtf16(title, (uint16_t*)e.serverName, 32);
    snprintf(e.episodeGobName, sizeof(e.episodeGobName), "%s", !o.map.empty() ? o.map.c_str() : o.mots ? "MOTSMP" : "JK1MP");
    snprintf(e.mapJklFname, sizeof(e.mapJklFname), "%s", o.mots ? "m1.jkl" : "m2.jkl");
    e.maxPlayers = 8;
    e.numPlayers = 1;
    e.tickRateMs = 50;
    e.field_E0 = 10;
    e.multiModeFlags = 0;
    if (!o.password.empty())
    {
        Utf8ToUtf16(o.password, (uint16_t*)e.wPassword, 32);
        e.sessionFlags |= 0x400;
    }
}

static int CmdHost(const Opts& o)
{
    if (!Connect(o))
        return 1;
    Net& net = Net::Get();
    jkMultiEntry e;
    MakeEntry(o, e);
    std::string hex = ToHex(&e, sizeof(e));
    std::string modFp;
    if (!o.mod.empty())
    {
        // The lobby tail naming the mod (mods.js): "JKMD", 2, 1, name length,
        // fingerprint, name.
        std::string err;
        modFp = xfer::ModFingerprint(o.mod, err);
        if (modFp.empty())
        {
            fprintf(stderr, "can't fingerprint the mod: %s\n", err.c_str());
            return 1;
        }
        std::string name = "probe-mod";
        std::string tail = "JKMD";
        tail += (char)2;
        tail += (char)1;
        tail += (char)name.size();
        uint8_t raw[32];
        FromHex(modFp.c_str(), raw, 32);
        tail.append((const char*)raw, 32);
        tail += name;
        hex += ToHex(tail.data(), tail.size());
        printf("mod %s\n", modFp.c_str());
    }
    net.BeginSession(true);
    net.SetHostEntry(hex);
    net.SendText("host " + hex);
    std::string line;
    if (!WaitLine({"hosted", "error"}, 5000, line) || line.compare(0, 6, "hosted"))
    {
        fprintf(stderr, "the lobby didn't open a room: %s\n", line.c_str());
        return 1;
    }
    printf("%s\n", line.c_str());
    fflush(stdout);
    if (o.direct)
        rtc::Begin(true, 1);
    if (!o.map.empty())
        xfer::HostMap(o.map, o.mots ? "goo" : "gob");
    if (!o.mod.empty())
        xfer::HostMod(o.mod, o.mots ? "goo" : "gob");
    int got = 0, gotDirect = 0, gotFast = 0;
    uint64_t until = NowMs() + (uint64_t)(o.seconds >= 0 ? o.seconds : 30) * 1000;
    while (NowMs() < until)
    {
        InItem it;
        while (net.PopInbound(it))
        {
            if (it.isText)
            {
                printf("lobby: %.160s\n", it.text.c_str());
                size_t sp = it.text.find(' ');
                std::string op = it.text.substr(0, sp);
                if (op == "peer-joined")
                {
                    // As the engine welcomes a joiner: the entry, with how many play.
                    int id = atoi(it.text.c_str() + sp + 1);
                    jkMultiEntry w = e;
                    w.numPlayers = 2;
                    net.SendText("welcome " + std::to_string(id) + " " + ToHex(&w, sizeof(w)) + hex.substr(sizeof(jkMultiEntry) * 2));
                }
                continue;
            }
            if (it.packet.size() < 8)
                continue;
            uint32_t from, to;
            memcpy(&from, it.packet.data(), 4);
            memcpy(&to, it.packet.data() + 4, 4);
            std::string payload = it.packet.substr(8);
            printf("packet from %u to %u via %s%s: %s\n", from, to, it.via == VIA_DIRECT ? "link" : "lobby",
                   it.hasSeq ? " (fast lane)" : "", payload.c_str());
            got++;
            if (it.via == VIA_DIRECT)
                gotDirect++;
            if (it.hasSeq)
            {
                gotFast++;
                continue; // positions aren't answered
            }
            // Back to the sender.
            std::string reply = "echo:" + payload;
            std::string pkt(8, '\0');
            uint32_t me = 1;
            memcpy(&pkt[0], &me, 4);
            memcpy(&pkt[4], &from, 4);
            pkt += reply;
            net.SendPacket(pkt.data(), pkt.size(), from, false);
        }
        fflush(stdout);
        Sleep(10);
    }
    if (o.direct)
        printf("links: %s\n", rtc::Describe().c_str());
    if (!o.map.empty() || !o.mod.empty())
        printf("transfers: %s\n", xfer::Describe().c_str());
    net.SendText("leave");
    Sleep(200);
    printf("%d packet%s in, %d over the link, %d on the fast lane\n", got, got == 1 ? "" : "s", gotDirect, gotFast);
    rtc::End();
    return 0;
}

static int CmdJoin(const Opts& o)
{
    if (o.args.empty())
    {
        fprintf(stderr, "join needs a room number (from list)\n");
        return 1;
    }
    if (!Connect(o))
        return 1;
    Net& net = Net::Get();
    net.BeginSession(false);
    std::string line = "join " + o.args[0];
    if (!o.password.empty())
    {
        std::vector<uint16_t> w(o.password.size() + 1);
        Utf8ToUtf16(o.password, w.data(), w.size());
        std::string pwHex;
        for (size_t i = 0; i < w.size() && w[i]; i++)
        {
            uint8_t le[2] = {(uint8_t)(w[i] & 0xFF), (uint8_t)(w[i] >> 8)};
            pwHex += ToHex(le, 2);
        }
        line += " " + pwHex;
    }
    net.SendText(line);
    std::string reply;
    if (!WaitLine({"welcome", "error"}, 6000, reply) || reply.compare(0, 7, "welcome"))
    {
        fprintf(stderr, "not let in: %s\n", reply.empty() ? "(no answer)" : reply.c_str());
        return 1;
    }
    size_t sp1 = reply.find(' '), sp2 = reply.find(' ', sp1 + 1);
    uint32_t myId = (uint32_t)atoi(reply.c_str() + sp1 + 1);
    jkMultiEntry e;
    memset(&e, 0, sizeof(e));
    if (sp2 != std::string::npos)
        FromHex(reply.c_str() + sp2 + 1, &e, sizeof(e));
    printf("in as id %u: %s\n", myId, EntryLine(e).c_str());
    if (o.direct)
    {
        rtc::Begin(false, myId);
        rtc::OfferHost();
    }
    if (o.fetch)
    {
        // As the game does before the level loads: the host's mod, then its
        // level.
        std::string ext = o.mots ? "goo" : "gob";
        std::string entryHex = sp2 == std::string::npos ? "" : reply.substr(sp2 + 1);
        std::string tail = entryHex.size() > sizeof(jkMultiEntry) * 2 ? entryHex.substr(sizeof(jkMultiEntry) * 2) : "";
        auto progress = [](uint64_t done, uint64_t total) {
            static uint64_t last = 0;
            if (total && (done == total || NowMs() - last > 500))
            {
                last = NowMs();
                printf("  %llu / %llu bytes\n", (unsigned long long)done, (unsigned long long)total);
                fflush(stdout);
            }
        };
        auto pump = []() { return true; };
        if (tail.size() >= 14 + 64 && tail.compare(0, 8, "4a4b4d44") == 0)
        {
            std::string fp = tail.substr(14, 64);
            std::vector<uint8_t> pack;
            std::string err;
            if (xfer::FetchMod(fp, ext, pack, err, progress, pump) != xfer::STATE_READY)
            {
                printf("mod: failed: %s\n", err.c_str());
                return 1;
            }
            std::string dir = (o.root.empty() ? std::string(".") : o.root) + "/jkzone_mods/" + fp.substr(0, 16);
            if (!xfer::UnpackMod(pack, dir, err))
            {
                printf("mod: couldn't unpack: %s\n", err.c_str());
                return 1;
            }
            std::string again = xfer::ModFingerprint(dir, err);
            printf("mod: got %zu bytes into %s, fingerprint %s\n", pack.size(), dir.c_str(), again == fp ? "matches" : "DIFFERS");
        }
        std::string err;
        int st = xfer::FetchMap(e.episodeGobName, ext, err, progress, pump);
        printf("level %s.%s: %s%s\n", e.episodeGobName, ext.c_str(), st == xfer::STATE_READY ? "ready" : "failed: ", err.c_str());
        if (st != xfer::STATE_READY)
            return 1;
    }

    int sent = 0, back = 0, backDirect = 0, posSent = 0;
    uint64_t nextPing = 0, nextPos = 0;
    int pings = o.direct ? 10 : 5;
    uint64_t until = NowMs() + (uint64_t)(o.seconds >= 0 ? o.seconds : 30) * 1000;
    while (NowMs() < until)
    {
        // With a link, positions every 20 ms once it's up, for the fast lane.
        if (o.direct && rtc::Open(1) && NowMs() >= nextPos && posSent < 50)
        {
            nextPos = NowMs() + 20;
            std::string pkt(8, '\0');
            uint32_t to = 1;
            memcpy(&pkt[0], &myId, 4);
            memcpy(&pkt[4], &to, 4);
            pkt += "pos " + std::to_string(++posSent);
            net.SendPacket(pkt.data(), pkt.size(), 1, true);
        }
        if (NowMs() >= nextPing && sent < pings)
        {
            nextPing = NowMs() + 1000;
            std::string pkt(8, '\0');
            uint32_t to = 1;
            memcpy(&pkt[0], &myId, 4);
            memcpy(&pkt[4], &to, 4);
            pkt += "ping " + std::to_string(++sent);
            net.SendPacket(pkt.data(), pkt.size(), 1, false);
        }
        InItem it;
        while (net.PopInbound(it))
        {
            if (it.isText)
            {
                printf("lobby: %.160s\n", it.text.c_str());
                continue;
            }
            if (it.packet.size() < 8)
                continue;
            uint32_t from;
            memcpy(&from, it.packet.data(), 4);
            printf("packet from %u via %s: %s\n", from, it.via == VIA_DIRECT ? "link" : "lobby", it.packet.substr(8).c_str());
            back++;
            if (it.via == VIA_DIRECT)
                backDirect++;
        }
        fflush(stdout);
        if (back >= pings && (!o.direct || posSent >= 50))
            break;
        Sleep(10);
    }
    if (o.direct)
        printf("links: %s\n", rtc::Describe().c_str());
    net.SendText("leave");
    Sleep(200);
    printf("%d sent, %d back (%d over the link), %d positions sent\n", sent, back, backDirect, posSent);
    rtc::End();
    return back > 0 ? 0 : 1;
}

static void Usage()
{
    fprintf(stderr,
            "usage: jkzone_probe [--lobby URL] [--name NAME] [--mots] [--seconds N] [--say TEXT]\n"
            "                    [--password PW] [--verbose] [--cacert FILE] status|list|chat [ROOM]|host|join ROOM\n");
}

int main(int argc, char** argv)
{
    Opts o;
    for (int i = 1; i < argc; i++)
    {
        std::string a = argv[i];
        auto next = [&](std::string& out) {
            if (i + 1 < argc)
                out = argv[++i];
        };
        if (a == "--lobby")
            next(o.lobby);
        else if (a == "--name")
            next(o.name);
        else if (a == "--mots")
            o.mots = true;
        else if (a == "--seconds")
        {
            std::string s;
            next(s);
            o.seconds = atoi(s.c_str());
        }
        else if (a == "--say")
            next(o.say);
        else if (a == "--password")
            next(o.password);
        else if (a == "--verbose")
            g_verbose = true;
        else if (a == "--cacert")
            next(o.cacert);
        else if (a == "--direct")
            o.direct = true;
        else if (a == "--root")
            next(o.root);
        else if (a == "--map")
            next(o.map);
        else if (a == "--mod")
            next(o.mod);
        else if (a == "--fetch")
            o.fetch = true;
        else if (a == "--help" || a == "-h")
        {
            Usage();
            return 0;
        }
        else if (o.cmd.empty())
            o.cmd = a;
        else
            o.args.push_back(a);
    }
    if (o.cmd.empty())
    {
        Usage();
        return 1;
    }
    Main_bMotsCompat = o.mots ? 1 : 0;
    if (!o.root.empty())
        xfer::SetGameRoot(o.root);
    Utf8ToUtf16(o.name, (uint16_t*)jkPlayer_playerShortName, 32);

    int ret = 1;
    if (o.cmd == "status")
        ret = CmdStatus(o);
    else if (o.cmd == "list")
        ret = CmdList(o);
    else if (o.cmd == "chat")
        ret = CmdChat(o);
    else if (o.cmd == "host")
        ret = CmdHost(o);
    else if (o.cmd == "join")
        ret = CmdJoin(o);
    else
        Usage();
    fflush(stdout);
    Net::Get().Shutdown();
    return ret;
}
