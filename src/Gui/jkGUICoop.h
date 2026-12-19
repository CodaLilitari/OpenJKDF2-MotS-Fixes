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
int  jkGuiCoop_ShowCharacterSelect(void);
int  jkGuiCoop_ShowIntermissionReady(int bIsHost);
int  jkGuiCoop_ShowStoryVote(void); // jkCoopStoryVoteChoice, NONE on disconnect

#ifdef __cplusplus
}
#endif

#endif // _JKGUICOOP_H
