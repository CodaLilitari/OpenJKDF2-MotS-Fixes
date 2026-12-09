#ifndef _PLATFORM_COMMON_STD_RELEASE_CHECK_H
#define _PLATFORM_COMMON_STD_RELEASE_CHECK_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

// Added: the fork's release check (stdReleaseCheck.cpp): whether the fork's
// latest GitHub release has commits this build doesn't.
#define STDRELEASECHECK_OFF      (0) // not checking: net_disableUpdates, a capture, or no network support
#define STDRELEASECHECK_CHECKING (1)
#define STDRELEASECHECK_CURRENT  (2) // this build has the latest release
#define STDRELEASECHECK_NEWER    (3) // the latest release has commits this build doesn't
#define STDRELEASECHECK_UNKNOWN  (4) // GitHub couldn't be reached, or couldn't tell

// The GitHub repository the check asks about, unless net_releaseRepo names
// another, as owner/name.
#define STDRELEASECHECK_DEFAULT_REPO ("CodaLilitari/OpenJKDF2-MotS-Fixes")

void stdReleaseCheck_StartupCvars(void);
void stdReleaseCheck_Start(void);
int stdReleaseCheck_State(void);
int stdReleaseCheck_TakeNotice(void);
void stdReleaseCheck_GetNoticeText(char16_t* pOut, size_t outChars);
void stdReleaseCheck_Describe(char* pOut, size_t outSize);
int stdReleaseCheck_OpenPage(void);

#ifdef __cplusplus
}
#endif

#endif // _PLATFORM_COMMON_STD_RELEASE_CHECK_H
