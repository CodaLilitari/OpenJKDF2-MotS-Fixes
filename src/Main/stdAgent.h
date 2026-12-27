#ifndef OPENJKDF2_STDAGENT_H
#define OPENJKDF2_STDAGENT_H

#ifdef OPENJKDF2_AGENT_HOOKS
#include <stdint.h>
#define STDAGENT_KEYBOARD_ID 0x7ffffffeu
typedef struct {
    int host;
    int coop;
    uint16_t port;
    int jkzone;
} stdAgentNetwork;

#ifdef __cplusplus
extern "C" {
#endif
const stdAgentNetwork* stdAgent_Network(void);
const char* stdAgent_DroidMission(void);
void stdAgent_FailDroidMission(void);
int stdAgent_DroidMissionFailed(void);
#ifdef __cplusplus
}
#endif
int stdAgent_Init(int argc, char** argv);
int stdAgent_IsActive(void);
int stdAgent_IsQuitRequested(void);
const char* stdAgent_GraphicsBackend(void);
const char* stdAgent_ExpectedVideoDriver(void);
int stdAgent_IsOffscreen(void);
int stdAgent_RequestedWindowSize(int* width, int* height);
void stdAgent_ClearGraphics(void);
int stdAgent_RecordGraphics(const char* driver, const char* sdlVersion,
    const char* vendor, const char* renderer, const char* glVersion);
void stdAgent_Shutdown(void);
void stdAgent_Poll(void);
void stdAgent_BeforeSwap(void);
int stdAgent_KeyDown(int scancode, int physicalDown);
uint32_t stdAgent_MouseButtons(uint32_t physicalButtons);
#endif

#endif
