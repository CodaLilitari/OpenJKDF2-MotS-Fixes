// The in-game JK Zone lobby screen: who's on jediknight.zone, the games being
// played there, and the room chat along the bottom of the site's room
// windows. Opened from the join screen while JK Zone is the connection
// (jkGuiMultiplayer_Show); the network side is jkzone_lobby.cpp.

#include "jkzone_gui.h"

#ifdef PLATFORM_JKZONE

#include "jkzone_lobby.h"
#include "stdComm_JKZone.h"

#include "Gui/jkGUI.h"
#include "Gui/jkGUIRend.h"
#include "Main/jkStrings.h"
#include "General/stdFont.h"
#include "General/stdString.h"
#include "stdPlatform.h"
#include "jk.h"

#include <string.h>

#define JKZONEGUI_SAY      (2)
#define JKZONEGUI_ROOM     (3)

// About how many characters of the small font fit across each list, for
// when the font can't be measured; jkGuiJKZone_MeasureText fits the lines
// to the lists' real widths.
#define JKZONEGUI_ONLINE_COLS (22)
#define JKZONEGUI_CHAT_COLS   (46)

enum
{
    JKZG_TITLE = 0,
    JKZG_STATUS,
    JKZG_ONLINE_LABEL,
    JKZG_ONLINE,
    JKZG_CHAT_LABEL,
    JKZG_CHAT,
    JKZG_INPUT,
    JKZG_SAY,
    JKZG_ROOM,
    JKZG_BACK,
    JKZG_END,
};

static char16_t jkGuiJKZone_wStatus[160];
static char16_t jkGuiJKZone_wChatTitle[96];
static char16_t jkGuiJKZone_wInput[404]; // the lobby takes 400 characters a line
static int32_t jkGuiJKZone_aListBitmaps[2] = {0xd, 0xe};
static char16_t jkGuiJKZone_wEmpty[1] = {0};

static const jkGuiElement jkGuiJKZone_elementDefaults[JKZG_END + 1] = {
    {ELEMENT_TEXT,  0,  6, NULL,  3, {20, 20, 600, 40},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXT,  0,  0, NULL,  3, {20, 62, 600, 20},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXT,  0,  0, NULL,  2, {20, 90, 190, 20},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_LISTBOX,  0,  0,  0,  0, {20, 112, 190, 250},  1,  0,  0,  0,  0, jkGuiJKZone_aListBitmaps, {0},  0},
    {ELEMENT_TEXT,  0,  0, NULL,  2, {225, 90, 395, 20},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_LISTBOX,  0,  0,  0,  0, {225, 112, 395, 220},  1,  0,  0,  0,  0, jkGuiJKZone_aListBitmaps, {0},  0},
    {ELEMENT_TEXTBOX,  0,  0, NULL, 401, {225, 340, 395, 20},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXTBUTTON,  JKZONEGUI_SAY,  2, NULL,  3, {500, 370, 120, 30},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXTBUTTON,  JKZONEGUI_ROOM,  2, NULL,  3, {225, 370, 200, 30},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_TEXTBUTTON, -1,  2, NULL,  3, {20, 0x1AE, 0xC8, 0x28},  1,  0,  0,  0,  0,  0, {0},  0},
    {ELEMENT_END,  0,  0,  0,  0, {0},  0,  0,  0,  0,  0,  0, {0},  0},
};

static jkGuiElement jkGuiJKZone_aElements[JKZG_END + 1];

// The menu has no hint line (-1). Element 0 is the title, and whenever the
// mouse moves onto or off an element, jkGuiRend_UpdateDrawMenu writes that
// element's hint, or nothing, into the hint line's element.
static jkGuiMenu jkGuiJKZone_menu = {jkGuiJKZone_aElements, -1, 0xFFFF, 0xFFFF, 0xF, 0, 0, jkGui_stdBitmaps, jkGui_stdFonts, 0, NULL, "thermloop01.wav", "thrmlpu2.wav", 0, 0, 0, 0, 0, 0};

static Darray jkGuiJKZone_onlineList;
static Darray jkGuiJKZone_chatList;
static uint32_t jkGuiJKZone_msLastStatus = 0;
static int jkGuiJKZone_bFocusSet = 0;

// The labels this screen sets itself: the strings it would otherwise need
// in the game's string tables.
static void jkGuiJKZone_SetLabels(void)
{
    jkGuiJKZone_aElements[JKZG_TITLE].wstr = u"JK Zone";
    jkGuiJKZone_aElements[JKZG_STATUS].wstr = jkGuiJKZone_wStatus;
    jkGuiJKZone_aElements[JKZG_ONLINE_LABEL].wstr = u"Online";
    jkGuiJKZone_aElements[JKZG_CHAT_LABEL].wstr = jkGuiJKZone_wChatTitle;
    jkGuiJKZone_aElements[JKZG_INPUT].wstr = jkGuiJKZone_wInput;
    jkGuiJKZone_aElements[JKZG_SAY].wstr = u"Say";
    jkGuiJKZone_aElements[JKZG_ROOM].wstr = u"Other room";
    jkGuiJKZone_aElements[JKZG_BACK].wstr = u"Back";
}

static void jkGuiJKZone_FillOnline(int bRedraw)
{
    char16_t line[128];
    jkGuiElement* pList = &jkGuiJKZone_aElements[JKZG_ONLINE];

    jkGuiRend_DarrayFreeEntry(&jkGuiJKZone_onlineList);
    int n = jkZoneLobby_NumOnlineLines();
    for (int i = 0; i < n; i++)
    {
        jkZoneLobby_OnlineLine(i, line, 128);
        jkGuiRend_DarrayReallocStr(&jkGuiJKZone_onlineList, line, 0);
    }
    if (!n)
        jkGuiRend_DarrayReallocStr(&jkGuiJKZone_onlineList, jkGuiJKZone_wEmpty, 0);
    jkGuiRend_DarrayReallocStr(&jkGuiJKZone_onlineList, NULL, 0);
    jkGuiRend_SetClickableString(pList, &jkGuiJKZone_onlineList);
    if (pList->selectedTextEntry >= n)
        pList->selectedTextEntry = n ? n - 1 : 0;
    if (bRedraw)
        jkGuiRend_UpdateAndDrawClickable(pList, &jkGuiJKZone_menu, 1);
}

static void jkGuiJKZone_FillChat(int bRedraw)
{
    char16_t line[128];
    jkGuiElement* pList = &jkGuiJKZone_aElements[JKZG_CHAT];

    jkGuiRend_DarrayFreeEntry(&jkGuiJKZone_chatList);
    int n = jkZoneLobby_ChatNumLines();
    for (int i = 0; i < n; i++)
    {
        jkZoneLobby_ChatLine(i, line, 128);
        jkGuiRend_DarrayReallocStr(&jkGuiJKZone_chatList, line, 0);
    }
    if (!n)
        jkGuiRend_DarrayReallocStr(&jkGuiJKZone_chatList, jkGuiJKZone_wEmpty, 0);
    jkGuiRend_DarrayReallocStr(&jkGuiJKZone_chatList, NULL, 0);
    jkGuiRend_SetClickableString(pList, &jkGuiJKZone_chatList);
    // The newest lines in view.
    pList->selectedTextEntry = n ? n - 1 : 0;
    pList->texInfo.textScrollY = n;

    jkZoneLobby_ChatTitle(jkGuiJKZone_wChatTitle, 96);
    if (bRedraw)
    {
        jkGuiRend_UpdateAndDrawClickable(&jkGuiJKZone_aElements[JKZG_CHAT_LABEL], &jkGuiJKZone_menu, 1);
        jkGuiRend_UpdateAndDrawClickable(pList, &jkGuiJKZone_menu, 1);
    }
}

static void jkGuiJKZone_FillStatus(int bRedraw)
{
    jkZoneLobby_StatusText(jkGuiJKZone_wStatus, 160);
    if (bRedraw)
        jkGuiRend_UpdateAndDrawClickable(&jkGuiJKZone_aElements[JKZG_STATUS], &jkGuiJKZone_menu, 1);
}

// The width of text in the lists' font, in pixels, or -1 before the fonts
// are there. The selected line's font is measured too, in case it's wider.
static int jkGuiJKZone_MeasureText(const char16_t* pText, int len)
{
    char16_t buf[512];
    if (len < 0)
        len = 0;
    if (len > 511)
        len = 511;
    memcpy(buf, pText, len * sizeof(char16_t));
    buf[len] = 0;

    int width = -1;
    int textType = jkGuiJKZone_aElements[JKZG_CHAT].textType;
    for (int i = 0; i < 2; i++)
    {
        stdFont* pFont = jkGuiJKZone_menu.fonts ? jkGuiJKZone_menu.fonts[textType + i] : NULL;
        if (!pFont)
            continue;
        int w = stdFont_sub_4355F0(pFont, buf);
        if (w > width)
            width = w;
    }
    return width;
}

// The room a list leaves for its lines: jkGuiRend_ListBoxDraw draws them 6
// pixels in, and a couple more keep them off the edge.
static int jkGuiJKZone_ListTextWidth(int idx)
{
    return jkGuiJKZone_aElements[idx].rect.width - 8;
}

static void jkGuiJKZone_ShowChatControls(int bRedraw)
{
    int bOn = jkZoneLobby_ChatOn();
    jkGuiElement* pSay = &jkGuiJKZone_aElements[JKZG_SAY];
    jkGuiElement* pInput = &jkGuiJKZone_aElements[JKZG_INPUT];
    if (pSay->bIsVisible != bOn)
    {
        // A hidden chat box can't keep the focus. jkGuiJKZone_Idle gives it
        // back when chat returns.
        if (!bOn && jkGuiJKZone_menu.focusedElement == pInput)
            jkGuiJKZone_menu.focusedElement = NULL;
        jkGuiJKZone_bFocusSet = 0;
        if (bRedraw)
        {
            jkGuiRend_SetVisibleAndDraw(pSay, &jkGuiJKZone_menu, bOn);
            jkGuiRend_SetVisibleAndDraw(pInput, &jkGuiJKZone_menu, bOn);
        }
        else
        {
            pSay->bIsVisible = bOn;
            pInput->bIsVisible = bOn;
        }
    }
}

static void jkGuiJKZone_Idle(jkGuiMenu* pMenu)
{
    int changed = jkZoneLobby_Poll();
    uint32_t now = stdPlatform_GetTimeMsec();

    if ((changed & JKZONELOBBY_STATUS) || now - jkGuiJKZone_msLastStatus > 1000)
    {
        jkGuiJKZone_msLastStatus = now;
        jkGuiJKZone_FillStatus(1);
    }
    if (changed & JKZONELOBBY_STATUS)
        jkGuiJKZone_FillOnline(1);
    if (changed & (JKZONELOBBY_CHAT | JKZONELOBBY_NOTICE))
    {
        jkGuiJKZone_FillChat(1);
        jkGuiJKZone_ShowChatControls(1);
    }

    // Typing goes to the chat box from the start.
    if (!jkGuiJKZone_bFocusSet && jkGuiJKZone_aElements[JKZG_INPUT].bIsVisible)
    {
        jkGuiJKZone_bFocusSet = 1;
        pMenu->focusedElement = &jkGuiJKZone_aElements[JKZG_INPUT];
        jkGuiRend_UpdateAndDrawClickable(&jkGuiJKZone_aElements[JKZG_INPUT], pMenu, 1);
    }
}

static void jkGuiJKZone_PrepareMenu(void)
{
    // JK/MotS and mod switches replace the GUI bitmaps in the same process.
    // Start from the original elements so initialization sees resource keys,
    // never label or list pointers left over from a previous opening.
    memcpy(jkGuiJKZone_aElements, jkGuiJKZone_elementDefaults, sizeof(jkGuiJKZone_aElements));
    jkGui_InitMenu(&jkGuiJKZone_menu, jkGui_stdBitmaps[JKGUI_BM_BK_MULTI]);
    jkGuiJKZone_SetLabels();
}

void jkGuiJKZone_ShowLobby(void)
{
    jkGuiJKZone_PrepareMenu();
    if (stdComm_JKZone_IsCoopMode())
        jkGuiJKZone_aElements[JKZG_TITLE].wstr = u"JK Zone (Co-op)";
    jkGuiJKZone_menu.idkFunc = jkGuiJKZone_Idle;

    jkZoneLobby_SetOnlineWrap(JKZONEGUI_ONLINE_COLS);
    jkZoneLobby_SetChatWrap(JKZONEGUI_CHAT_COLS);
    jkZoneLobby_SetMeasure(jkGuiJKZone_MeasureText, jkGuiJKZone_ListTextWidth(JKZG_ONLINE),
                           jkGuiJKZone_ListTextWidth(JKZG_CHAT));
    jkZoneLobby_Open();

    jkGuiRend_DarrayNewStr(&jkGuiJKZone_onlineList, 32, 1);
    jkGuiRend_DarrayNewStr(&jkGuiJKZone_chatList, 64, 1);
    jkGuiJKZone_wInput[0] = 0;
    jkGuiJKZone_aElements[JKZG_ONLINE].selectedTextEntry = 0;

    jkZoneLobby_Poll();
    jkGuiJKZone_FillStatus(0);
    jkGuiJKZone_FillOnline(0);
    jkGuiJKZone_FillChat(0);
    jkGuiJKZone_ShowChatControls(0);
    jkGuiJKZone_msLastStatus = stdPlatform_GetTimeMsec();

    for (;;)
    {
        jkGuiJKZone_bFocusSet = 0;
        jkGuiRend_MenuSetReturnKeyShortcutElement(&jkGuiJKZone_menu, &jkGuiJKZone_aElements[JKZG_SAY]);
        jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiJKZone_menu, &jkGuiJKZone_aElements[JKZG_BACK]);
        int clicked = jkGuiRend_DisplayAndReturnClicked(&jkGuiJKZone_menu);
        if (clicked == JKZONEGUI_SAY)
        {
            if (jkZoneLobby_ChatSay(jkGuiJKZone_wInput))
                jkGuiJKZone_wInput[0] = 0;
            jkZoneLobby_Poll();
            jkGuiJKZone_FillChat(0);
            continue;
        }
        if (clicked == JKZONEGUI_ROOM)
        {
            jkZoneLobby_ChatNextRoom();
            jkZoneLobby_Poll();
            jkGuiJKZone_FillChat(0);
            jkGuiJKZone_ShowChatControls(0);
            continue;
        }
        break;
    }

    jkZoneLobby_Close();
    jkZoneLobby_SetMeasure(NULL, 0, 0);
    jkGuiRend_DarrayFree(&jkGuiJKZone_onlineList);
    jkGuiRend_DarrayFree(&jkGuiJKZone_chatList);
    jkGuiJKZone_aElements[JKZG_ONLINE].unistr = NULL;
    jkGuiJKZone_aElements[JKZG_CHAT].unistr = NULL;
}

#endif // PLATFORM_JKZONE
