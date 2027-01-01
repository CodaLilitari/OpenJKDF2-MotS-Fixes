#ifndef _MAIN_JKHUDNAMES_H
#define _MAIN_JKHUDNAMES_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

// The names of teammates over their heads in a campaign, where everybody is the
// same hero unless they picked a character: of whoever is near, and of whoever
// is under the crosshair, however far.
void jkHudNames_Draw(void);
void jkHudNames_Reset(void); // a level begins, or the HUD's fonts go

#ifdef __cplusplus
}
#endif

#endif // _MAIN_JKHUDNAMES_H
