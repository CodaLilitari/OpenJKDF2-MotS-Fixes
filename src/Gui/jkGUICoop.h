#ifndef _JKGUICOOP_H
#define _JKGUICOOP_H

#include "types.h"
#include "globals.h"

#ifdef __cplusplus
extern "C" {
#endif

int  jkGuiCoop_HostPending(void);
void jkGuiCoop_Startup(void);
void jkGuiCoop_Shutdown(void);
int  jkGuiCoop_ShowHostScreen(void);
void jkGuiCoop_ApplyCharacterToEngine(void);
int  jkGuiCoop_ShowIntermissionReady(int bIsHost);
int  jkGuiCoop_ShowStoryVote(void); // jkCoopStoryVoteChoice, NONE on disconnect

#ifdef __cplusplus
}
#endif

#endif // _JKGUICOOP_H
