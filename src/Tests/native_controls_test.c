/* Dependencies around the extracted native functions. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#define __strcmpi strcasecmp
#define __strnicmp strncasecmp
#define BOOL int
#define JK_NUM_AXES 3
#define JK_TOTAL_NUM_KEYS 256
#define OPENJKDF2_RESTART_PATH 2
#define DSS_MAX 66

static int jkGuiKeyboard_bOnceIdk, stdControl_bControlsActive, stdControl_bDisableKeyboard;
static uint8_t stdControl_bindingPress[256], stdControl_aDebounce[256];
static const char *stdControl_aAxisNames[JK_NUM_AXES + 1] = {[JK_NUM_AXES] = "last-axis"};
static struct { unsigned val; const char *pStr; } stdControl_aDikNumToStr[JK_TOTAL_NUM_KEYS];
typedef struct { struct { int cogMsgId; } netMsg; } SithMessage;
typedef int (*cogMsg_Handler)(SithMessage *);
static cogMsg_Handler sithMessage_aTypeFuncs[SITH_NUM_DSS_HANDLERS];

static int Main_bMotsCompat, jkGuiControlSaveLoad_darray, jkGuiControlSaveLoad_dword_559C84;
static const char *formats[2];
static int count;
static void jkGuiRend_DarrayNewStr(int *array, int size, int mode) { (void)array; assert(size == 50 && mode == 1); count = 0; }
static void jkGuiRend_DarrayReallocStr(int *array, int text, int id) { (void)array; assert(!text && !id); }
static void stdFileUtil_MkDir(const char *path) { assert(strcmp(path, "controls") == 0); }
static void jkGuiControlSaveLoad_ScanExt(const char *ext) { assert(count < 2); formats[count++] = ext; }

typedef struct { int bIsVisible, selectedTextEntry; } jkGuiElement;
typedef struct { jkGuiElement *enter, *escape; } jkGuiMenu;
typedef struct { int dxKeyNum; } jkGuiKeyboardEntry;
static jkGuiElement jkGuiKeyboard_aElements[18];
static jkGuiKeyboardEntry jkGuiKeyboard_darrEntries;
static jkGuiKeyboardEntry *jkGuiRend_GetId(jkGuiKeyboardEntry *entry, int index) { return index == 0 ? entry : NULL; }
static void jkGuiRend_MenuSetReturnKeyShortcutElement(jkGuiMenu *menu, jkGuiElement *element) { menu->enter = element; }
static void jkGuiRend_MenuSetEscapeKeyShortcutElement(jkGuiMenu *menu, jkGuiElement *element) { menu->escape = element; }

/* Standalone SDL relative input. Cursor positioning and buttons are outside this test. */
#define NO_JK_MMAP
#define SDL2_RENDER
/* AXIS_VALUE_TYPE */
typedef double flex_d_t;
#ifndef _MSC_VER
#define __int64 int64_t
#endif
typedef struct { uint64_t timestamp; float x, y, xrel, yrel; } SDL_MouseMotionEvent;
enum { AXIS_MOUSE_X, AXIS_MOUSE_Y, AXIS_MOUSE_Z };
enum { KEY_MOUSE_WHEELUP, KEY_MOUSE_WHEELDOWN, KEY_MOUSE_B1, KEY_MOUSE_B2, KEY_MOUSE_B3, KEY_MOUSE_B4, KEY_MOUSE_B5 };
enum { SDL_BUTTON_MMASK = 2, SDL_BUTTON_X1MASK = 8, SDL_BUTTON_X2MASK = 16 };
static struct { int flags, dwXoffs, dwYoffs, uMinVal, uMaxVal; double fRangeConversion; } stdControl_aAxes[JK_NUM_AXES];
static int Window_lastMouseX, Window_lastMouseY, Window_mouseX, Window_mouseY;
static int Window_lastSampleMs, Window_lastSampleTime, jkQuakeConsole_bOpen;
static int Window_mouseWheelX, Window_mouseWheelY, Window_bMouseLeft, Window_bMouseRight;
int stdControl_readDeltaTime, stdControl_dwLastMouseX, stdControl_dwLastMouseY;
static int Window_screenXSize = 640, stdControl_bReadMouse = 1, stdControl_curReadTime, stdControl_bControlsIdle;
#define Window_TranslateMouseToCanvas(x, y, ox, oy) (*(ox) = (x), *(oy) = (y))
#define Window_msg_main_handler(hwnd, msg, param, pos) ((void)(pos))
#define SDL_GetMouseState(x, y) ((void)(x), (void)(y), 0u)
#define stdControl_UpdateKeyState(key, down, time) ((void)(key), (void)(down), (void)(time))

typedef float flex_t;
static void *scriptOwner;
static flex_t drawnYaw, sithControl_turnAxisBank, sithTime_g_fps = 600;
static int sithControl_physStepsThisFrame;
#define DELTA_PHYSTICK_FPS (1.0f / 150.0f)
#define INPUT_FUNC_TURN AXIS_MOUSE_X
static flex_t sithControl_GetAxis(int axis);

/* NATIVE_FUNCTIONS */

static flex_t sithControl_GetAxis(int axis)
{
    return stdControl_ReadAxisRaw(axis);
}

static void test_pending_turn_on_reset(void)
{
    SDL_MouseMotionEvent event = { .xrel = 0.25f };
    for (int clear = 0; clear <= 1; ++clear)
    {
        sithControl_physStepsThisFrame = 0;
        Window_HandleMouseMove(&event);
        stdControl_ReadMouse();
        assert(sithControl_GetTurnAxisVelocity(1.0) == 150.0f);
        if (clear)
            Window_ClearMouseMotion();
        stdControl_ReadMouse();
        sithControl_physStepsThisFrame = 1;
        flex_t turn = sithControl_GetTurnAxisVelocity(1.0) * DELTA_PHYSTICK_FPS;
        assert(turn == (clear ? 0.0f : 0.25f));
        assert(sithControl_GetTurnAxisVelocity(1.0) == 0.0f);
    }
}

static int handler(SithMessage *msg) { return msg->netMsg.cogMsgId + 10; }

static void test_fractional_mouse_axes(void)
{
    SDL_MouseMotionEvent event = { .xrel = 0.25f, .yrel = -0.375f };
    stdControl_bControlsActive = 1;
    stdControl_aAxes[AXIS_MOUSE_X].flags = stdControl_aAxes[AXIS_MOUSE_Y].flags = 2;

    Window_HandleMouseMove(&event);
    Window_HandleMouseMove(&event);
    stdControl_ReadMouse();
    assert(stdControl_ReadAxisRaw(AXIS_MOUSE_X) == 0.5);
    assert(stdControl_ReadAxisRaw(AXIS_MOUSE_Y) == -0.75);

    stdControl_ReadMouse();
    assert(stdControl_ReadAxisRaw(AXIS_MOUSE_X) == 0);
    assert(stdControl_ReadAxisRaw(AXIS_MOUSE_Y) == 0);
}

int main(void)
{
    test_fractional_mouse_axes();
    test_pending_turn_on_reset();
    jkGuiMenu menu = {0};
    jkGuiKeyboard_darrEntries.dxKeyNum = 100;
    jkGuiKeyboard_UpdateCaptureUi(&menu, 1);
    assert(jkGuiKeyboard_aElements[11].bIsVisible && !menu.enter && !menu.escape);
    for (int i = 12; i < 18; ++i) assert(!jkGuiKeyboard_aElements[i].bIsVisible);
    jkGuiKeyboard_UpdateCaptureUi(&menu, 0);
    assert(!jkGuiKeyboard_aElements[11].bIsVisible && menu.enter && menu.escape);
    assert(jkGuiKeyboard_aElements[14].bIsVisible);
    jkGuiKeyboard_darrEntries.dxKeyNum = -1;
    jkGuiKeyboard_UpdateCaptureUi(&menu, 0);
    assert(!jkGuiKeyboard_aElements[14].bIsVisible);
    const int key = 40;
    stdControl_bControlsActive = 1;
    stdControl_RecordBindingKeydown(key);
    assert(!stdControl_ReadBindingKey(key, 0));
    jkGuiKeyboard_bOnceIdk = 1;
    stdControl_aDebounce[key] = 1;
    stdControl_RecordBindingKeydown(key);
    assert(!stdControl_aDebounce[key] && stdControl_ReadBindingKey(key, 0));
    assert(!stdControl_ReadBindingKey(key, 0));
    assert(stdControl_ReadBindingKey(key, 1));
    stdControl_bDisableKeyboard = 1;
    stdControl_RecordBindingKeydown(key);
    assert(!stdControl_ReadBindingKey(key, 0));

    stdControl_aDikNumToStr[JK_TOTAL_NUM_KEYS - 1].val = 572;
    stdControl_aDikNumToStr[JK_TOTAL_NUM_KEYS - 1].pStr = "late-button";
    assert(!strcmp(jkGuiKeyboard_DIKNumToStr(572, 0), "late-button"));
    assert(!strcmp(jkGuiKeyboard_DIKNumToStr(0, 0), "KEY_UNKNOWN"));
    assert(!strcmp(jkGuiKeyboard_DIKNumToStr(JK_NUM_AXES, 1), "last-axis"));
    assert(!strcmp(jkGuiKeyboard_DIKNumToStr(JK_NUM_AXES + 1, 1), "AXIS_UNKNOWN"));

    int slot = -1;
    assert(jkGuiControlSaveLoad_PresetSlot("SET0076.CtM", &slot) && slot == 76);
    assert(jkGuiControlSaveLoad_PresetSlot("set0000.CTL", &slot) && slot == 0);
    assert(!jkGuiControlSaveLoad_PresetSlot("set-001.ctl", &slot));
    assert(!jkGuiControlSaveLoad_PresetSlot("set0004.bak", &slot));
    assert(!jkGuiControlSaveLoad_PresetSlot("set0004.ctlx", &slot));
    jkGuiControlSaveLoad_FindFile();
    assert(count == 1 && !strcmp(formats[0], "ctl"));
    Main_bMotsCompat = 1;
    jkGuiControlSaveLoad_FindFile();
    assert(count == 2 && !strcmp(formats[0], "ctm") && !strcmp(formats[1], "ctl"));

    char *path[] = {"game", "-MoTsCompat", "/path", "episode", "-keep", "/path", NULL};
    clear_restart_options(6, path, OPENJKDF2_RESTART_PATH);
    assert(!strcmp(path[1], "-MoTsCompat") && !*path[2] && !*path[3] && !strcmp(path[4], "-keep") && !*path[5] && !path[6]);
    char *game[] = {"game", "/motsCompat", "-df2", "/DF2", NULL};
    clear_restart_options(4, game, 0);
    assert(!*game[1] && !*game[2] && !*game[3] && !game[4]);

    SithMessage msg = { { SITH_NUM_DSS_HANDLERS - 1 } };
    sithMessage_RegisterFunction(msg.netMsg.cogMsgId, handler);
    assert(sithMessage_Process(&msg) == SITH_NUM_DSS_HANDLERS + 9);
    msg.netMsg.cogMsgId = SITH_NUM_DSS_HANDLERS;
    sithMessage_RegisterFunction(msg.netMsg.cogMsgId, handler);
    assert(sithMessage_Process(&msg) == 1);
    assert(!strcmp(sithDSS_IdToStr(DSS_MAX - 1), "DSS_MAX"));
    assert(!strcmp(sithDSS_IdToStr(DSS_MAX), "UNK_TOOLARGE"));
    puts("native mouse axes, binding, profiles, restart and DSS checks passed");
    return 0;
}
