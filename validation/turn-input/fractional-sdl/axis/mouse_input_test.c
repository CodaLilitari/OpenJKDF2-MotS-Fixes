#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Public SDL event fields and engine state needed by the production routines. */
typedef struct { float x, y, xrel, yrel; uint64_t timestamp; } SDL_MouseMotionEvent;
typedef struct { struct { unsigned windowID; } window; } SDL_Event;
typedef int SDL_Window;
static SDL_Window *displayWindow;
static SDL_Event mock_event;
static SDL_Event *event = &mock_event;
enum { SDL_EVENT_WINDOW_FOCUS_LOST=1, SDL_WINDOW_KEYBOARD_GRABBED=2, SDL_WINDOW_INPUT_FOCUS=4,
       SDL_WINDOW_MOUSE_FOCUS=8, SDL_WINDOWPOS_CENTERED=1 };
#define stdPlatform_Printf(...) ((void)printf(__VA_ARGS__))
#define SDL_CreateWindow(...) ((SDL_Window*)0)
#define SDL_GetWindowID(window) ((void)(window), 0U)
#define SDL_RaiseWindow(window) ((void)(window))
#define SDL_DestroyWindow(window) ((void)(window))
#define SDL_MinimizeWindow(window) ((void)(window))
#define SDL_RestoreWindow(window) ((void)(window))
static int stdControl_IsSystemKeyboardShowing(void) { return 0; }
static int Window_bNeedsKeyboardFixed, jkQuakeConsole_bOpen;
#define QUAKE_CONSOLE
#define QOL_IMPROVEMENTS
#define SDL2_RENDER
#ifndef TEST_MAPPED_ABI
#define NO_JK_MMAP
#endif
#include "sample_type.inc"
#ifdef TEST_MAPPED_ABI
_Static_assert(_Generic((stdControlAxisValue_t)0, int: 1, default: 0), "legacy raw-axis ABI");
#endif
#define _memset memset
#define stdControl_ShowMouseCursor(a) ((void)(a))
#define SDL_SetWindowRelativeMouseMode(w,a) ((void)(w),(void)(a))
static int stdControl_bOpen=1, stdControl_mouseDirectInputDevice=1;
#define Window_TranslateMouseToCanvas(x,y,ox,oy) ((void)(*(ox)=(x)),(void)(*(oy)=(y)))
#define Window_msg_main_handler(hwnd,msg,param,pos) ((void)(pos))
#define stdControl_UpdateKeyState(key,state,time) ((void)(key),(void)(state),(void)(time))
#define Window_GetWindowSizePoints(w,h) ((void)(*(w)=640),(void)(*(h)=480))
#define SDL_GetMouseState(x,y) ((void)(x),(void)(y),0U)
enum { KEY_MOUSE_WHEELUP, KEY_MOUSE_WHEELDOWN, KEY_MOUSE_B1, KEY_MOUSE_B2, KEY_MOUSE_B3, KEY_MOUSE_B4, KEY_MOUSE_B5 };
enum { SDL_BUTTON_MMASK=4, SDL_BUTTON_X1MASK=8, SDL_BUTTON_X2MASK=16 };
enum { AXIS_GAMEPAD_STICK, AXIS_MOUSE_X, AXIS_MOUSE_Y, AXIS_MOUSE_Z, JK_NUM_AXES };
static int stdControl_bReadMouse = 1, stdControl_bControlsActive = 1, stdControl_curReadTime;
int stdControl_readDeltaTime, stdControl_bControlsIdle, stdControl_dwLastMouseX, stdControl_dwLastMouseY;
static int sithControl_msIdle;
static stdControlAxisValue_t stdControl_aAxisStates[JK_NUM_AXES];
static struct {int uMinVal, uMaxVal, dwXoffs, dwYoffs; unsigned flags; double fRangeConversion;} stdControl_aAxes[JK_NUM_AXES];
typedef float flex_t;
typedef double flex_d_t;
enum { INPUT_FUNC_TURN, INPUT_FUNC_MAX };
typedef struct { int flags, dxKeyNum; float binaryAxisVal; } stdControlKeyInfoEntry;
static struct { stdControlKeyInfoEntry aEntries[1]; unsigned numEntries; } sithControl_aInputFuncToKeyinfo[1] = {{{{8, AXIS_MOUSE_X, 1.0f}}, 1}};
static int sithControl_physStepsThisFrame, sithWeapon_controlOptions;
static flex_t sithControl_turnAxisBank, sithTime_g_fps;
#define DELTA_PHYSTICK_FPS (1.0f / 150.0f)
#define SITH_ASSERTREL assert
#define stdMath_ClipNearZero(value) ((fabs(value) < 0.000001) ? 0.0f : (value))
#include "game.inc"

typedef struct { double x, y; } Pair;
static int passed, failed;
static void emit(float x, float y)
{
    SDL_MouseMotionEvent motion = {.xrel=x, .yrel=y};
    Window_HandleMouseMove(&motion);
}
static Pair read_axes(void)
{
    stdControl_ReadMouse();
    sithControl_aInputFuncToKeyinfo[0].aEntries[0].dxKeyNum = AXIS_MOUSE_Y;
    double vertical = sithControl_GetAxis(INPUT_FUNC_TURN);
    sithControl_aInputFuncToKeyinfo[0].aEntries[0].dxKeyNum = AXIS_MOUSE_X;
    return (Pair){sithControl_GetAxis(INPUT_FUNC_TURN), vertical};
}
static void add(Pair *total, Pair delta) { total->x += delta.x; total->y += delta.y; }
static void check(const char *name, Pair actual, double x, double y)
{
    int ok = fabs(actual.x - x) < 1e-4 && fabs(actual.y - y) < 1e-4;
    printf("%-5s %-43s got (%8.3f,%8.3f) expected (%8.3f,%8.3f)\n",
           ok ? "PASS" : "FAIL", name, actual.x, actual.y, x, y);
    if (ok) ++passed; else ++failed;
}
static void reset(void) {
    change_menu();
    memset(stdControl_aAxisStates, 0, sizeof(stdControl_aAxisStates));
    stdControl_aAxes[AXIS_MOUSE_X].flags |= 2;
    stdControl_aAxes[AXIS_MOUSE_Y].flags |= 2;
    stdControl_aAxes[AXIS_MOUSE_Z].flags |= 2;
    sithControl_turnAxisBank = 0;
}
static void fractions(void) {
    Pair total = {0};
    reset(); emit(.5f, -.25f);
    check("isolated fractional delta delivered now",read_axes(),.5,-.25);
    check("scaled mouse axis retains same fraction", (Pair){stdControl_ReadAxis(AXIS_MOUSE_X),
          stdControl_ReadAxis(AXIS_MOUSE_Y)}, .5 / 250.0, -.25 / 150.0);
    check("stop immediately after fractional motion",read_axes(),0,0);
    emit(-.5f, .25f);
    check("first reverse delta delivered now",read_axes(),-.5,.25);
    emit(.25f,-.5f); (void)read_axes();
    sithControl_aInputFuncToKeyinfo[0].aEntries[0].flags = 8|4;
    sithControl_aInputFuncToKeyinfo[0].aEntries[0].binaryAxisVal = 3.0f;
    check("inverted scaled gameplay mapping", (Pair){sithControl_GetAxis(INPUT_FUNC_TURN),0},-.75,0);
    sithControl_aInputFuncToKeyinfo[0].aEntries[0].flags = 8;
    sithControl_aInputFuncToKeyinfo[0].aEntries[0].binaryAxisVal = 1.0f;
    stdControl_aAxes[AXIS_MOUSE_X].flags &= ~2u;
    check("disabled raw mouse binding suppressed",(Pair){sithControl_GetAxis(INPUT_FUNC_TURN),0},0,0);
    stdControl_aAxes[AXIS_MOUSE_X].flags |= 2;
    stdControl_bControlsActive = 0;
    check("inactive controls suppressed",(Pair){sithControl_GetAxis(INPUT_FUNC_TURN),0},0,0);
    stdControl_bControlsActive = 1;
    reset(); emit(.5f,-.5f); emit(.5f,-.5f);
    check("two half reports in one read", read_axes(), 1,-1);
    reset(); emit(-.25f,.75f); add(&total,read_axes());
    for (int i=0; i<3; ++i) {emit(-.25f,.75f); add(&total,read_axes());}
    check("fractional motion across four reads", total, -1,3);
    reset(); emit(.75f,-.75f); emit(-.75f,.75f);
    check("opposite fractional reports cancel",read_axes(),0,0);
    total = (Pair){0};
    reset(); emit(.75f,-.75f); add(&total,read_axes());
    emit(-.25f,.25f); add(&total,read_axes());
    emit(.50f,-.50f); add(&total,read_axes());
    check("reversal before a full count, both axes",total,1,-1);
    reset(); emit(-4,9); check("ordinary integer reports",read_axes(),-4,9);
    emit(11,-2);emit(-9,2);check("mixed whole counts accumulated once",read_axes(),2,0);
    check("idle produces no replay",read_axes(),0,0);
}
static void boundaries(void) {
    void (*edges[])(void) = {lose_focus,change_menu,change_console};
    const char *names[] = {"window focus loss clears pending motion","menu change clears pending motion",
                           "console exit clears pending motion"};
    for (int i=0; i<3; ++i) {
        reset();
        emit(.75f,-.75f); (void)read_axes();
        emit(8,-8);
        edges[i]();
        Pair total={0};
        emit(.25f,-.25f); add(&total,read_axes());
        emit(-.25f,.25f); add(&total,read_axes());
        check(names[i],total,0,0);
        emit(.5f,-.5f); emit(.5f,-.5f);
        check("post-reset movement accepted",read_axes(),1,-1);
    }
    reset(); jkQuakeConsole_bOpen=1;emit(3,-3);jkQuakeConsole_bOpen=0;
    check("open console ignores motion",read_axes(),0,0);
    reset(); emit(.5f,-.75f); mock_event.window.windowID=1;lose_focus();mock_event.window.windowID=0;
    check("other window focus event retains motion",read_axes(),.5,-.75);
    reset(); emit(7,-7); (void)read_axes(); emit(3,-3);
    stdControl_SetActivation(0); stdControl_SetActivation(1);
    double previous = sithControl_GetAxis(INPUT_FUNC_TURN);
    check("reactivation discards pending and sampled", (Pair){previous,read_axes().x},0,0);
    reset(); emit(6,-6); stdControl_SetActivation(1);
    check("unchanged active state retains input",read_axes(),6,-6);
    reset(); emit(5,-5); (void)read_axes(); emit(4,-4);
    stdControl_ToggleMouse(); stdControl_ToggleMouse();
    double old = sithControl_GetAxis(INPUT_FUNC_TURN);
    check("mouse toggle clears sampled and pending", (Pair){old, read_axes().x},0,0);
    reset();Window_mouseWheelY=1; (void)read_axes();
    double wheel=stdControl_ReadAxisRaw(AXIS_MOUSE_Z);
    (void)read_axes();
    check("mouse wheel and subsequent clear", (Pair){wheel,stdControl_ReadAxisRaw(AXIS_MOUSE_Z)},1,0);
}
static void other_device(void) {
    void (*clearers[])(void)={clear_axes0,clear_axes1};
    for(int i=0;i<2;++i){
        for(int axis=0;axis<JK_NUM_AXES;++axis)stdControl_aAxisStates[axis]=257;
        clearers[i]();
        double sum=0;
        for(int axis=0;axis<JK_NUM_AXES;++axis)sum+=stdControl_aAxisStates[axis];
        check(i ? "per-frame clear reaches the last axis" : "startup clear reaches the last axis",(Pair){sum,0},0,0);
    }
    stdControl_aAxes[AXIS_GAMEPAD_STICK].flags=3;
    stdControl_aAxes[AXIS_GAMEPAD_STICK].dwXoffs=120;
    stdControl_aAxes[AXIS_GAMEPAD_STICK].dwYoffs=50;
    stdControl_aAxes[AXIS_GAMEPAD_STICK].fRangeConversion=1.0/32768;
    stdControl_aAxisStates[AXIS_GAMEPAD_STICK]=100;
    check("controller offset and deadzone", (Pair){stdControl_ReadAxisRaw(AXIS_GAMEPAD_STICK),
        stdControl_ReadAxis(AXIS_GAMEPAD_STICK)},-20,0);
    stdControl_aAxisStates[AXIS_GAMEPAD_STICK]=1120;
    check("controller normalized integer parity",(Pair){stdControl_ReadAxisRaw(AXIS_GAMEPAD_STICK),
        stdControl_ReadAxis(AXIS_GAMEPAD_STICK)},1000,1000.0/32768);
}
static Pair simulate(int fps, int poll, int fixed, float count) {
    reset();
    sithTime_g_fps=(float)fps;
    int phases[3]={poll,-poll,0};
    Pair yaw={0};
    for(int phase=0;phase<3;++phase){
        double pos=0;
        for(int frame=0;frame<fps;++frame){
            int reports=(frame+1)*poll/fps-frame*poll/fps;
            for(int k=0; k<reports; ++k) emit(phases[phase] > 0 ? count : phases[phase]<0 ? -count : 0,0);
            (void)read_axes();
            int ticks=fixed ? (frame+1)*150/fps-frame*150/fps : 1;
            sithControl_physStepsThisFrame=fixed?ticks:-1;
            double velocity=sithControl_GetTurnAxisVelocity();
            pos+=velocity*(fixed?ticks/150.0:1.0/fps);
        }
        if(phase==0) yaw.x=pos;
        else if (phase==1) yaw.y=pos;
        else assert(fabs(pos)<1e-5);
    }
    return yaw;
}
int main(void) {
#ifdef TEST_MAPPED_ABI
    reset(); emit(.5f,-.5f);emit(.5f,-.5f);check("mapped per-event quantization",read_axes(),0,0);
    emit(3,-4);check("mapped whole integer input",read_axes(),3,-4);
    other_device();
    printf("%d mapped samples passed, %d failed\n",passed,failed);
    if (passed || failed) return failed != 0;
#endif
    fractions();
    boundaries();
    other_device();
    int rates[]={60,144,200,600,1000},polls[]={125,1000};
    for(size_t f=0; f<sizeof(rates)/sizeof(rates[0]); ++f)
        for(size_t p=0; p<sizeof(polls)/sizeof(polls[0]); ++p)
            for(int fixed=0; fixed<=1; ++fixed)
                for(int integral=0;integral<=1;++integral){
                    char label[80];
                    float count=integral?1.0f:0.4f;
                    snprintf(label,sizeof(label),"%d fps %d Hz %s count %.1f",rates[f],polls[p],fixed?"fixed":"variable",count);
                    double expected=round(polls[p]*count);
                    check(label,simulate(rates[f],polls[p],fixed,count),expected,-expected);
                }
    printf("%d passed, %d failed\n",passed,failed);
    return failed ? 1 : 0;
}
