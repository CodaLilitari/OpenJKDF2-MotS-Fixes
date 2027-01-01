/* Menu focus when an element hides: jkGuiRend_UpdateAndDrawClickable,
 * jkGuiRend_RenderIdk2_alt and jkGuiRend_SetVisibleAndDraw, taken from
 * jkGUIRend.c by run_gui_focus_test.py and built with SDL2_RENDER, as the fork
 * builds them. Hiding the focused element used to loop through those two
 * functions until the stack ran out (JK Zone's chat box when chat dropped, and
 * the join screen's password box after a mod restart). */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef int BOOL;
typedef struct { int32_t x, y; } rdVector2i;
typedef struct { int32_t x, y, width, height; } rdRect;

enum
{
    ELEMENT_TEXTBUTTON,
    ELEMENT_PICBUTTON,
    ELEMENT_TEXT,
    ELEMENT_CHECKBOX,
    ELEMENT_LISTBOX,
    ELEMENT_TEXTBOX,
    ELEMENT_SLIDER,
    ELEMENT_CUSTOM,
    ELEMENT_END
};

typedef struct jkGuiElement jkGuiElement;
typedef struct jkGuiMenu jkGuiMenu;
typedef void (*jkGuiDrawFunc_t)(jkGuiElement *, jkGuiMenu *, void *, BOOL);

struct jkGuiElement
{
    int type;
    rdRect rect;
    int bIsVisible;
    int enableHover;
    jkGuiDrawFunc_t drawFuncOverride;
};

struct jkGuiMenu
{
    jkGuiElement *paElements;
    jkGuiElement *focusedElement;
    jkGuiElement *lastMouseOverClickable;
    jkGuiElement *lastMouseDownClickable;
};

static int g_app_suspended = 1;
static int jkGuiRend_bIsSurfaceValid = 0;
static void *jkGuiRend_menuBuffer = NULL;
static int draws, copies;

static void jkGuiRend_GetMousePos(int32_t *pX, int32_t *pY)
{
    *pX = -1000;
    *pY = -1000;
}

static void stdControl_ShowMouseCursor(int bShow)
{
    (void)bShow;
}

/* Called once each time a hidden element is redrawn. The old loop redrew the
 * hidden focused element forever, so stop it here rather than on the stack. */
static void jkGuiRend_CopyVBuffer(jkGuiMenu *menu, rdRect *rect)
{
    (void)menu;
    (void)rect;
    if (++copies > 1000)
    {
        fprintf(stderr, "focus loop: a hidden element was redrawn %d times\n", copies);
        exit(1);
    }
}

static int jkGuiRend_sub_5103E0(jkGuiElement *element)
{
    return element->bIsVisible;
}

static void draw(jkGuiElement *element, jkGuiMenu *menu, void *vbuf, BOOL redraw)
{
    (void)element;
    (void)menu;
    (void)vbuf;
    (void)redraw;
    draws++;
}

static struct { jkGuiDrawFunc_t draw; } jkGuiRend_elementHandlers[ELEMENT_END + 1] = {
    {draw}, {draw}, {draw}, {draw}, {draw}, {draw}, {draw}, {draw}, {draw}
};

void jkGuiRend_UpdateAndDrawClickable(jkGuiElement *clickable, jkGuiMenu *menu, BOOL forceRedraw);
void jkGuiRend_RenderIdk2_alt(jkGuiMenu *menu);
void jkGuiRend_SetVisibleAndDraw(jkGuiElement *clickable, jkGuiMenu *menu, int32_t bVisible);

static jkGuiMenu *jkGuiRend_activeMenu;
enum { WM_PAINT = 15, WM_KEYFIRST = 0x100, WM_MOUSEMOVE = 0x200,
       WM_LBUTTONDOWN = 0x201, WM_MBUTTONDOWN = 0x207 };
static int32_t jkGuiRend_mouseX, jkGuiRend_mouseY;
static uint32_t jkGuiRend_msLastInput;
static uint32_t stdPlatform_GetTimeMsec(void) { return 1234; }
typedef int *LPRECT;
typedef int PAINTSTRUCT;
static int updateRegion, begins, ends, paints;

static int jk_GetUpdateRect(int window, LPRECT rect, int erase)
{
    (void)window; (void)rect; (void)erase;
    return updateRegion;
}

static void jk_BeginPaint(int window, PAINTSTRUCT *paint)
{
    (void)window; (void)paint;
    ++begins;
}

static void jk_EndPaint(int window, const PAINTSTRUCT *paint)
{
    (void)window; (void)paint;
    ++ends;
}

static void jkGuiRend_Paint(jkGuiMenu *menu)
{
    assert(menu != NULL);
    ++paints;
}

/* NATIVE_FUNCTIONS */

/* A label, a list, a text box, a button: the shape of JK Zone's lobby screen
 * and of the join screen around its password box. */
static jkGuiElement els[5];
static jkGuiMenu menu;

static void reset(jkGuiElement *focus)
{
    static const int types[5] = {ELEMENT_TEXT, ELEMENT_LISTBOX, ELEMENT_TEXTBOX, ELEMENT_TEXTBUTTON, ELEMENT_END};
    for (int i = 0; i < 5; i++)
    {
        els[i].type = types[i];
        els[i].rect.x = 0;
        els[i].rect.y = 30 * i;
        els[i].rect.width = 100;
        els[i].rect.height = 20;
        els[i].bIsVisible = types[i] != ELEMENT_END;
        els[i].enableHover = 0;
        els[i].drawFuncOverride = NULL;
    }
    menu.paElements = els;
    menu.focusedElement = focus;
    menu.lastMouseOverClickable = NULL;
    menu.lastMouseDownClickable = NULL;
    draws = 0;
    copies = 0;
}

int main(void)
{
    /* The focused text box hides: it gives up the focus, is cleared once, and
     * the list after it is drawn. */
    reset(&els[2]);
    jkGuiRend_SetVisibleAndDraw(&els[2], &menu, 0);
    assert(menu.focusedElement == NULL);
    assert(copies == 1);
    assert(draws == 1);

    /* Another element hides: the focus stays where it was. */
    reset(&els[2]);
    jkGuiRend_SetVisibleAndDraw(&els[3], &menu, 0);
    assert(menu.focusedElement == &els[2]);
    assert(copies == 1);

    /* The focus was already on a hidden element (left there across a menu's
     * last use) when another element hides: it is let go, not redrawn forever. */
    reset(&els[2]);
    els[2].bIsVisible = 0;
    jkGuiRend_SetVisibleAndDraw(&els[3], &menu, 0);
    assert(menu.focusedElement == NULL);
    assert(copies == 2);

    /* Nothing left that could take the focus. */
    reset(&els[2]);
    els[1].bIsVisible = 0;
    jkGuiRend_SetVisibleAndDraw(&els[2], &menu, 0);
    assert(menu.focusedElement == NULL);
    assert(copies == 1);
    assert(draws == 0);

    /* Showing an element again draws it and leaves the focus alone. */
    reset(NULL);
    els[2].bIsVisible = 0;
    jkGuiRend_SetVisibleAndDraw(&els[2], &menu, 1);
    assert(menu.focusedElement == NULL);
    assert(draws == 1 && copies == 0);

    /* Window events can arrive during room or game transitions, between menus. */
    dispatch_message(WM_LBUTTONDOWN, 0);
    assert(jkGuiRend_msLastInput == 0);
    updateRegion = 1;
    assert(dispatch_message(WM_PAINT, 0) == 0 && paints == 0 && begins == 0 && ends == 0);
    jkGuiRend_activeMenu = &menu;
    assert(dispatch_message(WM_PAINT, 0) == 1 && paints == 1 && begins == 1 && ends == 1);
    updateRegion = 0;
    assert(dispatch_message(WM_PAINT, 0) == 1 && paints == 2 && begins == 1 && ends == 1);

    /* A repaint or stationary pointer must not keep an idle menu awake. */
    jkGuiRend_mouseX = 17;
    jkGuiRend_mouseY = 21;
    dispatch_message(WM_MOUSEMOVE, (21 << 16) | 17);
    assert(jkGuiRend_msLastInput == 0);
    dispatch_message(WM_MOUSEMOVE, (22 << 16) | 17);
    assert(jkGuiRend_msLastInput == 1234);
    jkGuiRend_msLastInput = 0;
    dispatch_message(WM_KEYFIRST, 0);
    assert(jkGuiRend_msLastInput == 1234);

    puts("gui focus: focus, paint dispatch and menu input timer cases passed");
    return 0;
}
