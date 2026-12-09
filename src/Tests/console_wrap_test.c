/* The in-game console wrapping long lines: jkQuakeConsole_TextWidth,
 * jkQuakeConsole_StoreLine and jkQuakeConsole_PrintLine, taken from
 * jkQuakeConsole.c by run_console_wrap_test.py. The console used to draw a
 * line wider than the screen cut off at its right edge. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef float flex_t;
typedef struct stdFont { int unused; } stdFont;

static stdFont font;
static stdFont *jkQuakeConsole_pFont = &font;
static flex_t jkPlayer_hudScale = 2.0f;
static struct { struct { int width, height; } format; } Video_menuBuffer = {{1280, 960}};
static char *jkQuakeConsole_aLines[JKQUAKECONSOLE_NUM_LINES];
static uint32_t jkQuakeConsole_realLines;
static int jkQuakeConsole_bOpen, jkQuakeConsole_scrollPos;

/* The console font at a scale: 6 pixels a character before scaling, about
 * what msgFont16 measured in a retest (104 across 1280 pixels at scale 2). */
static uint32_t stdFont_DrawAsciiWidth(stdFont *pFont, unsigned int blit_x, int blit_y, int x_max,
                                       const char *str, int alpha, flex_t scale)
{
    (void)pFont;
    (void)blit_y;
    (void)alpha;
    uint32_t w = blit_x;
    for (; *str; str++)
    {
        uint32_t g = (uint32_t)(6 * scale);
        if ((int)(w + g) >= (int)(blit_x + x_max))
            break;
        w += g;
    }
    return w - blit_x;
}

/* NATIVE_FUNCTIONS */

static uint32_t Width(const char *s)
{
    return stdFont_DrawAsciiWidth(&font, 0, 0, 1 << 28, s, 1, jkPlayer_hudScale);
}

static void Reset(void)
{
    for (int i = 0; i < JKQUAKECONSOLE_NUM_LINES; i++)
    {
        free(jkQuakeConsole_aLines[i]);
        jkQuakeConsole_aLines[i] = NULL;
    }
    jkQuakeConsole_realLines = 0;
    jkQuakeConsole_bOpen = 0;
    jkQuakeConsole_scrollPos = 0;
}

/* Prints in, then checks the stored lines: each narrower than the screen,
 * the ones after the first indented by two, and together the text again
 * (at single spaces where atSpaces, else with every space taken out). */
static void Check(const char *in, int wantLines, int atSpaces)
{
    Reset();
    jkQuakeConsole_PrintLine(in);
    int n = (int)jkQuakeConsole_realLines;
    if (wantLines)
        assert(n == wantLines);
    char joined[8192] = "";
    for (int k = n - 1; k >= 0; k--) /* the first piece went in first */
    {
        const char *line = jkQuakeConsole_aLines[k];
        assert(line);
        assert(Width(line) < (uint32_t)Video_menuBuffer.format.width);
        if (k != n - 1)
        {
            assert(line[0] == ' ' && line[1] == ' ');
            line += 2;
            if (atSpaces)
                strcat(joined, " ");
        }
        strcat(joined, line);
    }
    /* a trailing space is kept where a line was broken after one */
    char a[8192], b[8192];
    int ia = 0, ib = 0;
    for (const char *p = joined; *p; p++)
        if (!(atSpaces ? (p[0] == ' ' && p[1] == ' ') : *p == ' '))
            a[ia++] = *p;
    a[ia] = 0;
    for (const char *p = in; *p; p++)
        if (atSpaces || *p != ' ')
            b[ib++] = *p;
    b[ib] = 0;
    assert(strcmp(a, b) == 0);
}

int main(void)
{
    const char *links = "links: player 1: up, fast lane, direct; transfers: getting jhs.gob: done; "
                        "hit rules: Hit what you see (reach 300 ms);";

    /* A short line is kept as it is. */
    Check("short line", 1, 1);

    /* A 1280-pixel console at scale 2 fits 106 characters: a 117-character
     * line becomes two. */
    Check(links, 2, 1);

    /* A long log line over several lines, and a narrower window. */
    char longLine[700] = "";
    while (strlen(longLine) < 600)
        strcat(longLine, "OpenJKDF2: JKZone: direct link to the host isn't up; ");
    Check(longLine, 0, 1);
    assert(jkQuakeConsole_realLines >= 6);
    Video_menuBuffer.format.width = 800;
    Check(links, 0, 1);
    assert(jkQuakeConsole_realLines >= 2);
    Video_menuBuffer.format.width = 1280;

    /* One long word is cut where it has to be. */
    char word[301];
    memset(word, 'x', 300);
    word[300] = 0;
    Check(word, 3, 0);

    /* Before the font or the screen is there, a line is kept whole. */
    Reset();
    jkQuakeConsole_pFont = NULL;
    jkQuakeConsole_PrintLine(links);
    assert(jkQuakeConsole_realLines == 1 && strcmp(jkQuakeConsole_aLines[0], links) == 0);
    jkQuakeConsole_pFont = &font;
    Reset();
    Video_menuBuffer.format.width = 0;
    jkQuakeConsole_PrintLine(links);
    assert(jkQuakeConsole_realLines == 1 && strcmp(jkQuakeConsole_aLines[0], links) == 0);
    Video_menuBuffer.format.width = 1280;

    /* Scrolled back while a long line comes in: each stored piece moves the
     * view by one, as a line always did. */
    Reset();
    jkQuakeConsole_bOpen = 1;
    jkQuakeConsole_scrollPos = 5;
    jkQuakeConsole_PrintLine(links);
    assert(jkQuakeConsole_scrollPos == 7);

    Reset();
    puts("console wrap: 9 checks passed");
    return 0;
}
