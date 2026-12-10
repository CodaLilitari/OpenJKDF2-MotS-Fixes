/* The JK Zone lobby screen's title: jkGuiJKZone_SetLabels and the screen's
 * menu from jkzone_gui.c, with jkGuiRend_UpdateDrawMenu from jkGUIRend.c,
 * taken by run_jkzone_lobby_title_test.py. The menu named element 0, the
 * title, as its hint line, so the first time the mouse moved onto a button,
 * jkGuiRend_UpdateDrawMenu wrote that button's hint, none, over the title and
 * "JK Zone" was gone until the screen was opened again. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uchar.h>

typedef struct jkGuiElement jkGuiElement;
typedef struct jkGuiMenu jkGuiMenu;

/* The fields jkGuiRend_UpdateDrawMenu uses. As in types.h, an element's text
 * is one union, so writing str clears wstr. */
struct jkGuiElement
{
    union
    {
        const char* str;
        const char16_t* wstr;
    };
    union
    {
        const char* hintText;
        const char16_t* wHintText;
    };
    int bIsVisible;
    int enableHover;
};

struct jkGuiMenu
{
    jkGuiElement* paElements;
    int32_t clickableIdxIdk;
    jkGuiElement* lastMouseOverClickable;
    const void *palette, *texture;
};

static int g_app_suspended = 1;
static int jkGuiRend_bIsSurfaceValid = 0;
static int redraws;

static void jkGuiRend_UpdateAndDrawClickable(jkGuiElement* pElement, jkGuiMenu* pMenu, int forceRedraw)
{
    (void)pElement;
    (void)pMenu;
    (void)forceRedraw;
    redraws++;
}

/* JKZONE_DECLARATIONS */

static jkGuiElement jkGuiJKZone_aElements[JKZG_END + 1];
static const jkGuiElement jkGuiJKZone_elementDefaults[JKZG_END + 1];
static jkGuiMenu jkGuiJKZone_menu = {jkGuiJKZone_aElements, JKZONE_MENU_HINT_IDX, NULL, NULL, NULL};

typedef struct { const void *palette, *texture; } TestBitmap;
enum { JKGUI_BM_BK_MULTI = 0 };
static TestBitmap *jkGui_stdBitmaps[1];
static void jkGui_InitMenu(jkGuiMenu *menu, TestBitmap *bitmap)
{
    // No original lobby element has a string-table key. Initialization must
    // never receive a previous session's wide label or destroyed list.
    for (int i = 0; i < JKZG_END; ++i)
        assert(!menu->paElements[i].str);
    menu->palette = bitmap->palette;
    menu->texture = bitmap->texture;
}

/* NATIVE_FUNCTIONS */

static const char16_t* aLabels[JKZG_END];
static int checks;

static int Same(const char16_t* pText, const char* pAscii)
{
    if (!pText)
        return 0;
    while (*pAscii && *pText == (char16_t)*pAscii)
    {
        pText++;
        pAscii++;
    }
    return !*pAscii && !*pText;
}

static void ExpectLabels(const char* pWhat, int idx)
{
    for (int i = 0; i < JKZG_END; i++)
    {
        if (jkGuiJKZone_aElements[i].wstr != aLabels[i])
        {
            fprintf(stderr, "jkzone lobby title: %s (element %d) changed element %d's text\n", pWhat, idx, i);
            abort();
        }
    }
    checks++;
}

/* The mouse moves onto element idx (-1: off every element), whose hint is
 * pHint, and jkGuiRend_ClickableMouseover has the menu update its hint line. */
static void Hover(int idx, const char* pHint, const char* pWhat)
{
    jkGuiElement* pElement = idx >= 0 ? &jkGuiJKZone_aElements[idx] : NULL;
    if (pElement)
        pElement->hintText = pHint;
    jkGuiJKZone_menu.lastMouseOverClickable = pElement;
    jkGuiRend_UpdateDrawMenu(&jkGuiJKZone_menu);
    ExpectLabels(pWhat, idx);
    if (pElement)
        pElement->hintText = NULL;
}

int main(void)
{
    // Different bitmap generations for JK, MotS, and JK again. The two
    // consecutive MotS opens also cover reopening without a restart.
    char resource[6];
    TestBitmap backgrounds[] = {
        { &resource[0], &resource[1] }, { &resource[2], &resource[3] }, { &resource[4], &resource[5] }
    };
    const int opens[] = {0, 1, 1, 2};
    for (unsigned i = 0; i < sizeof(opens) / sizeof(opens[0]); ++i) {
        TestBitmap *next = &backgrounds[opens[i]];
        jkGui_stdBitmaps[JKGUI_BM_BK_MULTI] = next;
        jkGuiJKZone_PrepareMenu();
        assert(jkGuiJKZone_menu.palette == next->palette && jkGuiJKZone_menu.texture == next->texture);
        assert(Same(jkGuiJKZone_aElements[JKZG_TITLE].wstr, "JK Zone"));
        checks++;
    }
    /* As the screen's table has them: every element visible, none with a
     * hover of its own, no hints. */
    for (int i = 0; i < JKZG_END; i++)
        jkGuiJKZone_aElements[i].bIsVisible = 1;

    jkGuiJKZone_SetLabels();
    assert(Same(jkGuiJKZone_aElements[JKZG_TITLE].wstr, "JK Zone"));
    assert(Same(jkGuiJKZone_aElements[JKZG_SAY].wstr, "Say"));
    assert(Same(jkGuiJKZone_aElements[JKZG_ROOM].wstr, "Other room"));
    assert(Same(jkGuiJKZone_aElements[JKZG_BACK].wstr, "Back"));
    for (int i = 0; i < JKZG_END; i++)
        aLabels[i] = jkGuiJKZone_aElements[i].wstr;
    checks++;

    /* Off every element, then onto each one, without a hint and with one.
     * Say, Other room and Back are the buttons a player moves over first. */
    Hover(-1, NULL, "moving off every element");
    for (int i = 0; i < JKZG_END; i++)
    {
        Hover(i, NULL, "moving onto an element without a hint");
        Hover(i, "a hint", "moving onto an element with a hint");
    }
    Hover(JKZG_SAY, NULL, "moving onto Say again");
    Hover(-1, NULL, "moving off Say");

    /* The title is still there, and with no hint line nothing was redrawn as
     * one. */
    assert(Same(jkGuiJKZone_aElements[JKZG_TITLE].wstr, "JK Zone"));
    assert(redraws == 0);
    checks += 2;

    printf("jkzone lobby title: %d checks passed\n", checks);
    return 0;
}
