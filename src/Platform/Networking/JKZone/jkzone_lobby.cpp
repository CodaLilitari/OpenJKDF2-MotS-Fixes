// The in-game JK Zone lobby screen's network side (jkzone_lobby.h): the
// lobby's status and the site's room chat, over the watching socket.

#include "jkzone_lobby.h"

#ifdef PLATFORM_JKZONE

#include "jkzone_json.h"
#include "jkzone_net.h"
#include "jkzone_util.h"

extern "C" {
#include "Platform/wuRegistry.h" // no extern "C" of its own
}
#include "Main/Main.h"
#include "General/stdString.h"
#include "stdPlatform.h"
#include "jk.h"

#include <string.h>

#include <string>
#include <vector>

using namespace jkzone;

#define LOBBY_MAX_LINES (150)
#define LOBBY_MAX_SAY (400)

namespace {

struct ChatLine
{
    std::string id;
    std::string kind;   // "", "enter", "exit", "note", or "mine" (this game's own)
    std::string name;
    std::string text;
    bool mod = false;
};

struct Room
{
    const char* key;
    const char* title;
};

const Room kRooms[] = {
    {"nar-shaddaa", "Nar Shaddaa"},
    {"sith-asteroid", "Sith: Asteroid"},
    {"bespin-demo", "Free Demo Room"},
};
const int kNumRooms = 3;

struct State
{
    bool open = false;
    bool caps = false, chatCap = false;
    bool lost = false;
    bool inChat = false;
    int room = 0;               // kRooms index wanted (and in, once inChat)
    bool haveStatus = false;
    json::Value status;

    std::vector<ChatLine> lines;
    std::vector<std::string> who;
    int whoN = 0;
    std::string youName;
    bool slow = false, paused = false;
    bool sending = false;

    int changed = 0;
    int chatCols = 56, onlineCols = 26;
    // The screen's measure and its lists' widths in pixels: lines are fitted
    // by width when there's one, by the columns above otherwise.
    jkZoneLobby_MeasureFn measure = nullptr;
    int chatWidth = 0, onlineWidth = 0;

    bool chatDirty = true, onlineDirty = true;
    std::vector<std::u16string> chatShown;
    std::vector<bool> chatShownNote;
    std::vector<std::u16string> onlineShown;

    std::string bid;
} L;

std::u16string ToU16(const std::string& utf8)
{
    std::vector<uint16_t> buf(utf8.size() + 2);
    Utf8ToUtf16(utf8, buf.data(), buf.size());
    std::u16string out;
    for (size_t i = 0; i < buf.size() && buf[i]; i++)
        out += (char16_t)buf[i];
    return out;
}

void CopyOut(const std::u16string& s, char16_t* pOut, int maxChars)
{
    if (!pOut || maxChars <= 0)
        return;
    int n = (int)s.size() < maxChars - 1 ? (int)s.size() : maxChars - 1;
    for (int i = 0; i < n; i++)
        pOut[i] = s[i];
    pOut[n] = 0;
}

std::string B64Json(const std::string& b64, json::Value& out)
{
    std::string raw;
    if (!Base64Decode(b64, raw) || !json::Parse(raw, out))
        out = json::Value();
    return raw;
}

// The player's name, as the chat takes it (its own limits apply there).
std::string PlayerName()
{
    return Utf16ToUtf8((const uint16_t*)jkPlayer_playerShortName, 32);
}

// This game's browser id for the chat: kept, as a browser keeps its own, so
// the lobby's limits and the player's name follow it.
const std::string& BrowserId()
{
    if (!L.bid.empty())
        return L.bid;
    char buf[64] = {0};
    wuRegistry_GetStr((LPCSTR)"jkzoneChatId", buf, sizeof(buf), "");
    std::string id = buf;
    bool ok = id.size() == 32;
    for (char c : id)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            ok = false;
    if (!ok)
    {
        uint8_t raw[16];
        RandomBytes(raw, sizeof(raw));
        id = ToHex(raw, sizeof(raw));
        wuRegistry_SaveStr((LPCSTR)"jkzoneChatId", id.c_str());
    }
    L.bid = id;
    return L.bid;
}

int DefaultRoom()
{
    return Main_bMotsCompat ? 1 : 0;
}

void Note(const std::string& text)
{
    ChatLine l;
    l.kind = "mine";
    l.text = text;
    L.lines.push_back(l);
    while (L.lines.size() > LOBBY_MAX_LINES)
        L.lines.erase(L.lines.begin());
    L.chatDirty = true;
    L.changed |= JKZONELOBBY_CHAT;
}

void EnterChat()
{
    if (!L.chatCap || !Net::Get().PageIsOpen())
        return;
    std::string name = PlayerName();
    std::string line = std::string("chat in ") + kRooms[L.room].key + " " + BrowserId();
    if (!name.empty())
        line += " " + Base64Encode(name.data(), name.size());
    Net::Get().PageSend(line);
}

ChatLine LineFrom(const json::Value& v)
{
    ChatLine l;
    l.id = v["id"].IsNum() ? std::to_string((long long)v["id"].Num()) : v["id"].Str();
    l.kind = v["kind"].Str();
    l.name = v["name"].Str();
    l.text = v["text"].Str();
    l.mod = v["mod"].Bool();
    return l;
}

bool SameName(const std::string& a, const std::string& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); i++)
    {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z')
            x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z')
            y = (char)(y - 'A' + 'a');
        if (x != y)
            return false;
    }
    return true;
}

void TakeWho(const json::Value& w)
{
    L.who.clear();
    for (size_t i = 0; i < w["names"].Size(); i++)
        L.who.push_back(w["names"][i].Str());
    L.whoN = w["n"].Int((int)L.who.size());
}

void TakeYou(const json::Value& y)
{
    L.youName = y["name"].Str();
}

std::string NoText(const std::string& why, long long n)
{
    if (why == "link")
        return "Links can't be posted in room chat, in any form.";
    if (why == "long")
        return "That is over 400 characters.";
    if (why == "same")
        return "You just said that.";
    if (why == "paused")
        return "The chat is paused. Only moderators can talk for now.";
    if (why == "name")
        return "Pick a player name to talk.";
    if (why == "taken")
        return "Someone else in this room is using your name, so you can read but not talk. Pick another player name to talk.";
    if (why == "badname")
        return "Your player name can't be used in chat (no web addresses, and not \"Announcement\"), so you can read but not talk.";
    if (why == "crowd")
        return "Four names from your internet connection are already in this room's chat, so you can read it but not talk.";
    if (why == "room")
        return "This room doesn't have a chat.";
    if (why == "muted")
        return "You're muted in room chat for now.";
    if (why == "fast")
    {
        if (n > 60)
            return "Too many lines too fast. You can talk again in " + std::to_string((n + 59) / 60) + " minutes.";
        if (L.slow)
            return "Slow mode is on: one line every 15 seconds. You can talk again in " + std::to_string(n ? n : 1) + " s.";
        return "Slow down a little. You can talk again in " + std::to_string(n ? n : 1) + " s.";
    }
    if (why == "empty")
        return "";
    return "The lobby turned that down.";
}

void HandleChat(const std::string& rest)
{
    size_t sp = rest.find(' ');
    std::string op = rest.substr(0, sp);
    std::string arg = sp == std::string::npos ? "" : rest.substr(sp + 1);
    json::Value v;

    if (op == "log")
    {
        B64Json(arg, v);
        if (!v.IsObj())
            return;
        std::string key = v["room"].Str();
        for (int i = 0; i < kNumRooms; i++)
            if (key == kRooms[i].key)
                L.room = i;
        L.inChat = true;
        L.lines.clear();
        for (size_t i = 0; i < v["lines"].Size(); i++)
            if (v["lines"][i].IsObj())
                L.lines.push_back(LineFrom(v["lines"][i]));
        while (L.lines.size() > LOBBY_MAX_LINES)
            L.lines.erase(L.lines.begin());
        L.slow = v["slow"].Bool();
        L.paused = v["paused"].Bool();
        TakeWho(v["who"]);
        TakeYou(v["you"]);
        L.sending = false;
        Note(std::string("You came into the ") + kRooms[L.room].title + " chat" +
             (L.youName.empty() ? ", to read: talking takes a player name." : " as " + L.youName + "."));
        if (L.paused)
            Note("The chat is paused. Only moderators can talk for now.");
        else if (L.slow)
            Note("Slow mode is on: one line every 15 seconds.");
        L.chatDirty = true;
        L.changed |= JKZONELOBBY_CHAT;
    }
    else if (op == "line")
    {
        B64Json(arg, v);
        if (!v.IsObj() || !L.inChat)
            return;
        ChatLine l = LineFrom(v);
        // Our own coming and going shows as the note above, or not at all.
        if ((l.kind == "enter" || l.kind == "exit") && SameName(l.name, L.youName))
            return;
        L.lines.push_back(l);
        while (L.lines.size() > LOBBY_MAX_LINES)
            L.lines.erase(L.lines.begin());
        L.chatDirty = true;
        L.changed |= JKZONELOBBY_CHAT;
    }
    else if (op == "del")
    {
        for (size_t i = 0; i < L.lines.size(); i++)
        {
            if (L.lines[i].kind != "mine" && L.lines[i].id == arg)
            {
                L.lines.erase(L.lines.begin() + i);
                L.chatDirty = true;
                L.changed |= JKZONELOBBY_CHAT;
                break;
            }
        }
    }
    else if (op == "clear")
    {
        L.lines.clear();
        L.chatDirty = true;
        L.changed |= JKZONELOBBY_CHAT;
    }
    else if (op == "state")
    {
        B64Json(arg, v);
        bool slow = v["slow"].Bool(), paused = v["paused"].Bool();
        if (paused != L.paused)
            Note(paused ? "The chat is paused. Only moderators can talk for now." : "The chat is open again.");
        else if (slow != L.slow)
            Note(slow ? "Slow mode is on: one line every 15 seconds." : "Slow mode is off.");
        L.slow = slow;
        L.paused = paused;
    }
    else if (op == "who")
    {
        B64Json(arg, v);
        TakeWho(v);
        L.changed |= JKZONELOBBY_NOTICE;
    }
    else if (op == "you")
    {
        B64Json(arg, v);
        TakeYou(v);
        L.changed |= JKZONELOBBY_NOTICE;
    }
    else if (op == "ok")
    {
        L.sending = false;
    }
    else if (op == "no")
    {
        L.sending = false;
        size_t sp2 = arg.find(' ');
        std::string why = arg.substr(0, sp2);
        long long n = sp2 == std::string::npos ? 0 : atoll(arg.c_str() + sp2 + 1);
        if (why == "muted")
        {
            // n is when the mute ends (the lobby's clock, ms).
            Note("You're muted in room chat for now.");
            return;
        }
        std::string text = NoText(why, n);
        if (!text.empty())
            Note(text);
    }
    else if (op == "reported")
    {
        Note("Reported. A moderator will look at it.");
    }
}

void HandleLine(const std::string& line)
{
    if (line == "jkzone-page-lost")
    {
        L.caps = L.chatCap = false;
        L.inChat = false;
        L.lost = true;
        L.sending = false;
        L.changed |= JKZONELOBBY_STATUS | JKZONELOBBY_CHAT;
        L.onlineDirty = true;
        return;
    }
    size_t sp = line.find(' ');
    std::string op = line.substr(0, sp);
    std::string rest = sp == std::string::npos ? "" : line.substr(sp + 1);

    if (op == "lobby")
    {
        L.caps = true;
        L.lost = false;
        L.chatCap = (" " + rest + " ").find(" chat ") != std::string::npos;
        L.changed |= JKZONELOBBY_STATUS | JKZONELOBBY_CHAT;
        if (L.chatCap)
            EnterChat();
    }
    else if (op == "status")
    {
        json::Value v;
        B64Json(rest, v);
        if (v.IsObj())
        {
            L.status = v;
            L.haveStatus = true;
            L.onlineDirty = true;
            L.changed |= JKZONELOBBY_STATUS;
        }
    }
    else if (op == "chat")
    {
        HandleChat(rest);
    }
}

// The width of text by the screen's measure, or -1 without one.
int Measure(const std::u16string& text)
{
    if (!L.measure)
        return -1;
    return L.measure(text.c_str(), (int)text.size());
}

// How many of text's first characters fit in width pixels after head, or -1
// when there's no measure to tell (then the columns decide).
int FitWidth(const std::u16string& head, const std::u16string& text, int width)
{
    if (width <= 0 || Measure(head) < 0)
        return -1;
    int lo = 0, hi = (int)text.size();
    while (lo < hi)
    {
        int mid = (lo + hi + 1) / 2;
        if (Measure(head + text.substr(0, mid)) <= width)
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo;
}

// Wraps text at maxCols, or to width pixels when there's a measure, at a
// space where there's one, the lines after the first indented by two.
void Wrap(const std::u16string& text, int maxCols, int width, std::vector<std::u16string>& out, std::vector<bool>* pNote, bool note)
{
    if (maxCols < 8)
        maxCols = 8;
    std::u16string rest = text;
    bool first = true;
    while (!rest.empty())
    {
        int cols = FitWidth(first ? u"" : u"  ", rest, width);
        if (cols < 0)
            cols = first ? maxCols : maxCols - 2;
        if (cols < 1)
            cols = 1;
        std::u16string piece;
        if ((int)rest.size() <= cols)
        {
            piece = rest;
            rest.clear();
        }
        else
        {
            int cut = cols;
            for (int i = cols; i > cols / 2; i--)
            {
                if (rest[i] == u' ')
                {
                    cut = i;
                    break;
                }
            }
            piece = rest.substr(0, cut);
            size_t skip = cut;
            while (skip < rest.size() && rest[skip] == u' ')
                skip++;
            rest = rest.substr(skip);
        }
        out.push_back(first ? piece : u"  " + piece);
        if (pNote)
            pNote->push_back(note);
        first = false;
    }
}

void BuildChat()
{
    if (!L.chatDirty)
        return;
    L.chatDirty = false;
    L.chatShown.clear();
    L.chatShownNote.clear();
    for (const ChatLine& l : L.lines)
    {
        std::string text;
        if (l.kind == "enter")
            text = "(Enter)> " + l.name;
        else if (l.kind == "exit")
            text = "(Exit)> " + l.name;
        else if (l.kind == "note" || l.kind == "mine")
            text = "* " + l.text;
        else
            text = l.name + (l.mod ? " (mod)" : "") + "> " + l.text;
        // A line may have two lines of its own.
        size_t at = 0;
        bool firstPart = true;
        while (at <= text.size())
        {
            size_t nl = text.find('\n', at);
            std::string part = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
            if (!part.empty() && part.back() == '\r')
                part.pop_back();
            Wrap(ToU16(firstPart ? part : "  " + part), L.chatCols, L.chatWidth, L.chatShown, &L.chatShownNote, l.kind == "mine");
            firstPart = false;
            if (nl == std::string::npos)
                break;
            at = nl + 1;
        }
    }
}

void PushOnline(const std::string& text)
{
    std::u16string s = ToU16(text);
    int whole = Measure(s);
    if (whole >= 0 && L.onlineWidth > 0)
    {
        if (whole > L.onlineWidth)
        {
            int n = FitWidth(u"", s, L.onlineWidth - Measure(u"..."));
            s = s.substr(0, n > 0 ? n : 1) + u"...";
        }
    }
    else if ((int)s.size() > L.onlineCols)
        s = s.substr(0, L.onlineCols > 3 ? L.onlineCols - 3 : L.onlineCols) + u"...";
    L.onlineShown.push_back(s);
}

void BuildOnline()
{
    if (!L.onlineDirty)
        return;
    L.onlineDirty = false;
    L.onlineShown.clear();
    if (!L.haveStatus)
        return;
    const char* game = Main_bMotsCompat ? "mots" : "jk1";
    const json::Value& g = L.status["byGame"][game];
    const json::Value& names = g["lobby"];
    int online = g["online"].Int(0);

    int numGames = 0;
    for (size_t i = 0; i < L.status["games"].Size(); i++)
        if (L.status["games"][i]["game"].Str() == game)
            numGames++;

    int inGames = 0;
    for (size_t i = 0; i < L.status["games"].Size(); i++)
        if (L.status["games"][i]["game"].Str() == game)
            inGames += L.status["games"][i]["players"].Int(0);
    int inLobby = online - inGames;
    if (inLobby < (int)names.Size())
        inLobby = (int)names.Size();

    PushOnline("In the lobby: " + std::to_string(inLobby));
    for (size_t i = 0; i < names.Size(); i++)
        PushOnline("  " + names[i].Str());
    if (inLobby > (int)names.Size())
        PushOnline("  and " + std::to_string(inLobby - (int)names.Size()) + " without a name");

    if (!numGames)
        return;
    PushOnline("");
    PushOnline("Playing: " + std::to_string(numGames) + (numGames == 1 ? " game" : " games"));
    for (size_t i = 0; i < L.status["games"].Size(); i++)
    {
        const json::Value& r = L.status["games"][i];
        if (r["game"].Str() != game)
            continue;
        std::string line = "  " + r["name"].Str() + " " + std::to_string(r["players"].Int(0)) + "/" + std::to_string(r["max"].Int(0));
        if (r["locked"].Bool())
            line += " (locked)";
        PushOnline(line);
        std::string map = r["title"].Str(r["map"].Str());
        if (!map.empty())
            PushOnline("    " + map);
        const json::Value& players = r["names"];
        for (size_t j = 0; j < players.Size(); j++)
            if (!players[j].Str().empty())
                PushOnline("    " + players[j].Str());
    }
}

std::string LobbyHost()
{
    std::string url = Net::Get().Url();
    size_t at = url.find("://");
    if (at != std::string::npos)
        url = url.substr(at + 3);
    size_t slash = url.find('/');
    if (slash != std::string::npos)
        url = url.substr(0, slash);
    return url.empty() ? std::string("jediknight.zone") : url;
}

} // namespace

extern "C" {

void jkZoneLobby_Open(void)
{
    if (L.open)
        return;
    L.open = true;
    L.caps = L.chatCap = L.inChat = L.lost = false;
    L.haveStatus = false;
    L.lines.clear();
    L.who.clear();
    L.whoN = 0;
    L.youName.clear();
    L.sending = false;
    L.room = DefaultRoom();
    L.chatDirty = L.onlineDirty = true;
    L.changed = JKZONELOBBY_STATUS | JKZONELOBBY_CHAT;
    std::string line;
    while (Net::Get().PagePop(line))
        ;
    Net::Get().PageOpen();
}

void jkZoneLobby_Close(void)
{
    if (!L.open)
        return;
    if (L.inChat)
        Net::Get().PageSend("chat out");
    Net::Get().PageClose();
    L.open = false;
    L.inChat = false;
}

int jkZoneLobby_Poll(void)
{
    if (!L.open)
        return 0;
    std::string line;
    int n = 0;
    while (n++ < 200 && Net::Get().PagePop(line))
        HandleLine(line);
    int changed = L.changed;
    L.changed = 0;
    return changed;
}

void jkZoneLobby_StatusText(char16_t* pOut, int maxChars)
{
    std::string host = LobbyHost();
    std::string text;
    if (!Net::Get().PageIsOpen())
        text = L.lost ? "Lost " + host + ". Trying again..." : "Connecting to " + host + "...";
    else if (!L.haveStatus)
        text = host + ": connected";
    else
    {
        const char* game = Main_bMotsCompat ? "mots" : "jk1";
        int total = L.status["online"].Int(0);
        int here = L.status["byGame"][game]["online"].Int(0);
        text = host + ": " + std::to_string(total) + " online, " + std::to_string(here) +
               (Main_bMotsCompat ? " in Mysteries of the Sith" : " in Jedi Knight");
    }
    CopyOut(ToU16(text), pOut, maxChars);
}

int jkZoneLobby_NumOnlineLines(void)
{
    BuildOnline();
    return (int)L.onlineShown.size();
}

void jkZoneLobby_OnlineLine(int idx, char16_t* pOut, int maxChars)
{
    BuildOnline();
    if (idx < 0 || idx >= (int)L.onlineShown.size())
    {
        CopyOut(u"", pOut, maxChars);
        return;
    }
    CopyOut(L.onlineShown[idx], pOut, maxChars);
}

void jkZoneLobby_SetOnlineWrap(int maxCols)
{
    if (maxCols != L.onlineCols && maxCols > 4)
    {
        L.onlineCols = maxCols;
        L.onlineDirty = true;
    }
}

int jkZoneLobby_ChatOn(void)
{
    return L.open && L.inChat;
}

void jkZoneLobby_ChatTitle(char16_t* pOut, int maxChars)
{
    std::string text;
    if (!Net::Get().PageIsOpen() || !L.caps)
        text = "Chat";
    else if (!L.chatCap)
        text = "This lobby has no chat";
    else if (!L.inChat)
        text = std::string(kRooms[L.room].title) + " chat: coming in...";
    else
    {
        text = std::string(kRooms[L.room].title) + " chat, " + std::to_string(L.whoN) + " here";
        if (L.youName.empty())
            text += " (reading)";
    }
    CopyOut(ToU16(text), pOut, maxChars);
}

void jkZoneLobby_SetMeasure(jkZoneLobby_MeasureFn measure, int onlineWidth, int chatWidth)
{
    if (measure != L.measure || onlineWidth != L.onlineWidth || chatWidth != L.chatWidth)
    {
        L.measure = measure;
        L.onlineWidth = onlineWidth;
        L.chatWidth = chatWidth;
        L.onlineDirty = true;
        L.chatDirty = true;
    }
}

void jkZoneLobby_SetChatWrap(int maxCols)
{
    if (maxCols != L.chatCols && maxCols > 8)
    {
        L.chatCols = maxCols;
        L.chatDirty = true;
    }
}

int jkZoneLobby_ChatNumLines(void)
{
    BuildChat();
    return (int)L.chatShown.size();
}

void jkZoneLobby_ChatLine(int idx, char16_t* pOut, int maxChars)
{
    BuildChat();
    if (idx < 0 || idx >= (int)L.chatShown.size())
    {
        CopyOut(u"", pOut, maxChars);
        return;
    }
    CopyOut(L.chatShown[idx], pOut, maxChars);
}

int jkZoneLobby_ChatLineIsNote(int idx)
{
    BuildChat();
    return idx >= 0 && idx < (int)L.chatShownNote.size() && L.chatShownNote[idx];
}

int jkZoneLobby_ChatSay(const char16_t* pText)
{
    if (!pText || !L.inChat)
        return 0;
    std::string text = Utf16ToUtf8((const uint16_t*)pText, LOBBY_MAX_SAY + 1);
    while (!text.empty() && text.back() == ' ')
        text.pop_back();
    size_t lead = 0;
    while (lead < text.size() && text[lead] == ' ')
        lead++;
    text = text.substr(lead);
    if (text.empty())
        return 0;
    if (L.youName.empty())
    {
        Note("Pick a player name to talk.");
        return 0;
    }
    if (!Net::Get().PageSend("chat say " + Base64Encode(text.data(), text.size())))
        return 0;
    L.sending = true;
    return 1;
}

void jkZoneLobby_ChatNextRoom(void)
{
    if (!L.open)
        return;
    L.room = (L.room + 1) % kNumRooms;
    L.inChat = false;
    L.lines.clear();
    L.chatDirty = true;
    L.changed |= JKZONELOBBY_CHAT;
    if (L.chatCap)
        EnterChat();
}

} // extern "C"

#endif // PLATFORM_JKZONE
