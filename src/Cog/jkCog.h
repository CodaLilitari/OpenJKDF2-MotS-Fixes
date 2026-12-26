#ifndef _JKCOG_H
#define _JKCOG_H

#include "types.h"
#include "globals.h"

#include "sithCog.h"

void jkCog_RegisterVerbs();
int jkCog_Startup();
void jkCog_Shutdown();
int jkCog_StringsInit();

char16_t* jkCog_FindText(int num); // Added

#endif // _JKCOG_H
