#ifndef _JKGUICOOP_H
#define _JKGUICOOP_H

#include "types.h"
#include "globals.h"

#ifdef __cplusplus
extern "C" {
#endif

void jkGuiCoop_Startup(void);
void jkGuiCoop_Shutdown(void);
int  jkGuiCoop_Show(void);
int  jkGuiCoop_ShowHostScreen(void);
void jkGuiCoop_ApplyCharacterToEngine(void);
int  jkGuiCoop_DescribeRoom(int idx, char16_t* detail, int capacity);
int  jkGuiCoop_ShowCharacterSelect(void);
int  jkGuiCoop_ShowIntermissionReady(int bIsHost, int bAfterVideo);
void jkGuiCoop_ToggleNames(void);
int  jkGuiCoop_ShowStoryVote(void); // jkCoopStoryVoteChoice, NONE on disconnect

#ifdef __cplusplus
}
#endif

#endif // _JKGUICOOP_H
