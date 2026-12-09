// JK Zone's text fitting: the console's jkzone lines (sithCommand.c) and the
// lobby screen's lists (jkzone_lobby.cpp), taken from the source by
// run_jkzone_text_test.py. The console showed lines cut at 127 characters and
// at its right edge, and the lists clipped lines wrapped by a character count
// wider than they are.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

// --- the console ---------------------------------------------------------

static std::vector<std::string> printed;

static void sithConsole_PrintString(const char *pString)
{
    printed.push_back(pString);
}

// --- the lobby's lists ---------------------------------------------------

typedef int (*jkZoneLobby_MeasureFn)(const char16_t *pText, int len);

static struct
{
    jkZoneLobby_MeasureFn measure = nullptr;
    int chatWidth = 0, onlineWidth = 0;
    int onlineCols = 22;
    std::vector<std::u16string> onlineShown;
} L;

static std::u16string ToU16(const std::string &s)
{
    return std::u16string(s.begin(), s.end());
}

// A font where wide letters are wider, as JK's is: 'W' and 'M' take 11
// pixels, a space 4, the rest 7.
static int FakeMeasure(const char16_t *pText, int len)
{
    int w = 0;
    for (int i = 0; i < len; i++)
        w += (pText[i] == u'W' || pText[i] == u'M') ? 11 : pText[i] == u' ' ? 4 : 7;
    return w;
}

/* NATIVE_FUNCTIONS */

static std::string Narrow(const std::u16string &s)
{
    return std::string(s.begin(), s.end());
}

// A console 1024 pixels wide shows about 83 characters at the default HUD
// scale, and the console keeps 127 of a line.
static_assert(SITHCOMMAND_JKZONE_COLS <= 83, "jkzone lines must fit a 1024-pixel console");

static void CheckConsole(const std::string &in)
{
    printed.clear();
    sithCommand_PrintJKZoneLines(in.c_str());
    std::string joined;
    for (size_t i = 0; i < printed.size(); i++)
    {
        assert(printed[i].size() <= SITHCOMMAND_JKZONE_COLS);
        if (i == 0)
            joined = printed[i];
        else
        {
            assert(printed[i].compare(0, 2, "  ") == 0);
            joined += printed[i].substr(2);
        }
    }
    assert(joined == in);
}

static void CheckWrap(const std::string &text, int maxCols, int width, bool atSpaces = true)
{
    std::vector<std::u16string> out;
    std::vector<bool> notes;
    Wrap(ToU16(text), maxCols, width, out, &notes, true);
    assert(!out.empty() && out.size() == notes.size());
    std::string joined;
    for (size_t i = 0; i < out.size(); i++)
    {
        if (L.measure)
            assert(FakeMeasure(out[i].c_str(), (int)out[i].size()) <= width);
        else
            assert((int)out[i].size() <= maxCols);
        std::string line = Narrow(out[i]);
        if (i > 0)
        {
            assert(line.compare(0, 2, "  ") == 0);
            line = line.substr(2);
            joined += ' ';
        }
        joined += line;
    }
    if (atSpaces)
        assert(joined == text); // words kept, cut at single spaces
    else
    {
        std::string unspaced;
        for (char c : joined)
            if (c != ' ')
                unspaced += c;
        assert(unspaced == text); // one long word, cut where it had to be
    }
}

int main()
{
    // The console: lines past 80 columns, as jkzone prints them.
    CheckConsole("JK Zone lobby jediknight.zone (connected), hosting room 1381 as id 1; direct links built; "
                 "packets: 17/1 relay, 418/77 direct, 12/388 fast lane");
    CheckConsole("links: player 2: up, fast lane, direct; transfers: offering jk1mp: retail; "
                 "hit rules: Hit what you see (reach 350 ms); player 2: claims, timed motion; player 3: Classic");
    CheckConsole(std::string(300, 'x'));
    CheckConsole("short line");
    printed.clear();
    sithCommand_PrintJKZoneLines("short line");
    assert(printed.size() == 1 && printed[0] == "short line");

    // The chat list, by width: a 389-pixel list and lines of wide letters.
    const std::string chat = "VesperWeb> [test] web to desktop ok, and a longer line WITH MANY WIDE "
                             "WORDS MMMM WWWW to see where it wraps in the chat list of the lobby";
    L.measure = FakeMeasure;
    CheckWrap(chat, 46, 389);
    CheckWrap(chat, 46, 150);
    CheckWrap("WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW", 46, 100, false);
    // Without a measure, by columns, as before.
    L.measure = nullptr;
    CheckWrap(chat, 46, 389);

    // The online list: a long entry is cut to fit with "...", a short one kept.
    L.measure = FakeMeasure;
    L.onlineWidth = 182;
    L.onlineShown.clear();
    PushOnline("VesperTest's Game (JK1MP, m4.jkl) 1/4 Hit what you see");
    PushOnline("Probe");
    assert(L.onlineShown.size() == 2);
    const std::u16string &cut = L.onlineShown[0];
    assert(cut.size() > 3 && cut.compare(cut.size() - 3, 3, u"...") == 0);
    assert(FakeMeasure(cut.c_str(), (int)cut.size()) <= L.onlineWidth);
    assert(L.onlineShown[1] == u"Probe");
    // Without a measure, by columns.
    L.measure = nullptr;
    L.onlineShown.clear();
    PushOnline("VesperTest's Game (JK1MP, m4.jkl) 1/4 Hit what you see");
    assert((int)L.onlineShown[0].size() == L.onlineCols);

    puts("jkzone text: console lines and list fitting passed");
    return 0;
}
