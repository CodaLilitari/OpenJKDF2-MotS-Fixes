#include "types.h"
#include "General/stdMathTables.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
/* SDL3 public event layout. Only SDL_INIT_EVENTS is initialized. */
typedef struct {
    uint32_t type, reserved;
    uint64_t timestamp;
    uint32_t windowID, which, state;
    float x, y, xrel, yrel;
} SDL_MouseMotionEvent;
typedef union { SDL_MouseMotionEvent motion; unsigned char padding[128]; } QueuedEvent;
static _Bool (*submit_event)(QueuedEvent *);
static int (*read_events)(QueuedEvent *, int, int, uint32_t, uint32_t);
static void (*quit_sdl)(void);

static void initialize_queue(const char *library) {
    HMODULE mod = LoadLibraryA(library); assert(mod);
    _Bool (*initialize)(uint32_t) = (void*)GetProcAddress(mod,"SDL_Init");
    int (*version)(void) = (void*)GetProcAddress(mod,"SDL_GetVersion");
    submit_event = (void*)GetProcAddress(mod,"SDL_PushEvent");
    read_events = (void*)GetProcAddress(mod,"SDL_PeepEvents");
    quit_sdl = (void*)GetProcAddress(mod,"SDL_Quit");
    assert(initialize && version && submit_event && read_events && quit_sdl);
    assert(version()==3004012);
    assert(initialize(0x00004000u));
}
static int jkQuakeConsole_bOpen, Window_lastMouseX, Window_lastMouseY, Window_mouseX, Window_mouseY;
static int Window_lastSampleMs, Window_lastSampleTime;
static int Window_mouseWheelX, Window_mouseWheelY;
static int stdControl_bReadMouse = 1, stdControl_bControlsActive = 1, stdControl_bControlsIdle;
static int stdControl_readDeltaTime = 1, stdControl_dwLastMouseX, stdControl_dwLastMouseY;
static AXIS_STORAGE stdControl_aAxisStates[JK_NUM_AXES];
static int sithControl_msIdle;
static stdControlJoystickEntry stdControl_aAxes[JK_NUM_AXES];
static stdControlKeyInfo sithControl_aInputFuncToKeyinfo[INPUT_FUNC_MAX];
static int sithWeapon_controlOptions, sithControl_physStepsThisFrame, jkPlayer_currentTickIdx;
static flex_t sithControl_turnAxisBank, sithTime_g_fps;
static flex_d_t sithTime_physicsRolloverFrames;
static const rdMatrix34 rdroid_identMatrix34 = {{1,0,0},{0,1,0},{0,0,1},{0,0,0}};
static const rdVector3 rdroid_zeroVector3 = {0,0,0};
static rdVector3 sithCamera_g_vecCameraAngleOffset, sithCamera_g_vecCameraPosOffset;
static int Main_bMotsCompat;
static int sithNet_isMulti, sithNet_tickrate;
static SithThing *sithPlayer_g_pLocalPlayerThing;
#define Window_TranslateMouseToCanvas(x,y,ox,oy) (*(ox)=(x),*(oy)=(y))
#define Window_msg_main_handler(...) ((void)0)
#define Window_GetWindowSizePoints(x,y) ((void)0)
#define SDL_GetMouseState(x,y) 0
#define stdControl_UpdateKeyState(...) ((void)0)
#define SITH_ASSERTREL(x) assert(x)
#define stdPlatform_Memcpy32 memcpy
#define stdMath_Sqrt sqrtf
#define stdMath_Floor floorf
#define rdMath_clampf(x,lo,hi) fmaxf(lo,fminf(hi,x))
/* A stationary player has no attached children. Exercise their absence. */
#define sithCollision_MoveThing(...) abort()
