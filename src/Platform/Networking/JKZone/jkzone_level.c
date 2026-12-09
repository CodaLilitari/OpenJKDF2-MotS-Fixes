// The next level of a JK Zone game, as its host names it (jkzone_level.h).
// After tristamus' jkdf2mp browser build (src/Main/jkPlaylist.c, 0BSD), the
// part a joiner needs: this build hosts no playlist.

#include "jkzone_level.h"

#ifdef PLATFORM_JKZONE

#include "General/stdString.h"
#include "stdPlatform.h"
#include "jk.h"

jkZoneNextLevel jkZoneLevel_next;
static char16_t jkZoneLevel_wError[256];

void jkZoneLevel_GameStarted(void)
{
    _memset(&jkZoneLevel_next, 0, sizeof(jkZoneLevel_next));
    jkZoneLevel_wError[0] = 0;
}

int jkZoneLevel_HostPick(void)
{
    // No playlist to host here: the episode's own order, as before.
    return 0;
}

void jkZoneLevel_Named(const jkZoneNextLevel* pNext)
{
    if ( !pNext || jkZoneLevel_next.bNamed )
        return;
    jkZoneLevel_next = *pNext;
    jkZoneLevel_next.gob[JKZONE_LEVEL_GOB_LEN - 1] = 0;
    jkZoneLevel_next.jkl[JKZONE_LEVEL_JKL_LEN - 1] = 0;
    jkZoneLevel_next.title[JKZONE_LEVEL_TITLE_LEN - 1] = 0;
    jkZoneLevel_next.bNamed = 1;
    if ( jkZoneLevel_next.bEnd )
        stdPlatform_Printf("OpenJKDF2: JK Zone: the host's playlist is over.\n");
    else
        stdPlatform_Printf("OpenJKDF2: JK Zone: the host goes on to %s (%s), %d of %d.\n",
                           jkZoneLevel_next.jkl, jkZoneLevel_next.gob,
                           jkZoneLevel_next.idx + 1, jkZoneLevel_next.count);
}

void jkZoneLevel_LevelStarted(void)
{
    jkZoneLevel_next.bNamed = 0;
}

const char16_t* jkZoneLevel_ErrorText(void)
{
    return jkZoneLevel_wError;
}

void jkZoneLevel_SetError(const char16_t* pText)
{
    if ( !pText )
    {
        jkZoneLevel_wError[0] = 0;
        return;
    }
    stdString_SafeWStrCopy(jkZoneLevel_wError, pText, 256);
}

void jkZoneLevel_ClearError(void)
{
    jkZoneLevel_wError[0] = 0;
}

#endif // PLATFORM_JKZONE
