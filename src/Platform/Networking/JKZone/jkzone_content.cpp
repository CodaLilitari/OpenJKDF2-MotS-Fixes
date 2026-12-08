#include "jkzone_content.h"
#include "jkzone_util.h"

#ifdef PLATFORM_JKZONE

#include "General/stdString.h"
#include "stdPlatform.h"
#include "jk.h"

#include <string.h>

namespace jkzone {
namespace content {

static int s_joinedHits = -1;

void Startup()
{
}

void Shutdown()
{
}

void ResetSession()
{
    s_joinedHits = -1;
}

bool IsDemoEpisode(const char* pGobName)
{
    if (!pGobName)
        return false;
    return !__strnicmp(pGobName, "jk1mpdem", 8) && (!pGobName[8] || !__strcmpi(pGobName + 8, ".gob"));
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
static Tail ParseTail(const std::string& hex)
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

std::string HostModTail()
{
    return "";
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
    if (tailHex.empty())
        return CONTENT_READY;
    Tail t = ParseTail(tailHex);
    if (!t.valid)
    {
        errText = "The host runs a mod this game can't read the description of.";
        return CONTENT_FAILED;
    }
    errText = "The host runs " + DescribeTail(tailHex) + ", which this game doesn't run.";
    return CONTENT_FAILED;
}

void BeginHosting(const char* pEpisodeGob)
{
}

void HostFrame()
{
}

void PeerLeft(int id)
{
}

bool OnPacket(const InItem& item)
{
    // "JKMT" transfer frames start where a game message's id would.
    const std::string& b = item.packet;
    return b.size() >= 12 && !memcmp(b.data() + 8, "JKMT", 4);
}

void NoteReceived(const InItem& item)
{
}

int HostHitRules()
{
    // Classic: each player's game decides the hits on its own player.
    return 0 | (300 << 8);
}

void SetJoinedHitRules(int rules)
{
    s_joinedHits = rules;
}

} // namespace content
} // namespace jkzone

#endif // PLATFORM_JKZONE
