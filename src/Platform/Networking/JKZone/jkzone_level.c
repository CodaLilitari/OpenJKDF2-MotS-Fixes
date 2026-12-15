// The next level of a JK Zone game, as its host names it (jkzone_level.h).
// After tristamus' jkdf2mp browser build (src/Main/jkPlaylist.c, 0BSD),
// supporting both joiner follow-through and host-side cross-episode playlists
// configured via JK_BOT_PLAYLIST / OPENJKDF2_JKZONE_PLAYLIST.

#include "jkzone_level.h"

#ifdef PLATFORM_JKZONE

#include "stdComm_JKZone.h"
#include "General/stdString.h"
#include "Main/jkRes.h"
#include "stdPlatform.h"
#include "jk.h"

#include <stdlib.h>
#include <string.h>

jkZoneNextLevel jkZoneLevel_next;
static char16_t jkZoneLevel_wError[256];

static jkZonePlaylistEntry jkZoneLevel_aPlaylist[JKZONE_PLAYLIST_MAX];
static int jkZoneLevel_playlistCount = 0;
static int jkZoneLevel_playlistLoop = 0;
static int jkZoneLevel_cur = -1;
static int jkZoneLevel_bPicked = 0;
static int jkZoneLevel_bSynced = 0;
static int jkZoneLevel_bManualPlaylist = 0;

static int jkZoneLevel_IsSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int jkZoneLevel_HasBadChars(const char* pStr)
{
    for (const unsigned char* p = (const unsigned char*)pStr; *p; p++)
    {
        if (*p < 0x20 || *p > 0x7e || *p == '/' || *p == '\\')
            return 1;
    }
    return 0;
}

static void jkZoneLevel_StripGobExt(char* pGob)
{
    size_t len = strlen(pGob);
    if (len > 4 && (!__strcmpi(pGob + len - 4, ".gob") || !__strcmpi(pGob + len - 4, ".goo")))
        pGob[len - 4] = 0;
}

static int jkZoneLevel_ParseBoolEnv(const char* pVal)
{
    if (!pVal || !pVal[0])
        return -1;
    if (!strcmp(pVal, "0") || !__strcmpi(pVal, "false") || !__strcmpi(pVal, "no") || !__strcmpi(pVal, "off"))
        return 0;
    return 1;
}

static int jkZoneLevel_ParseSpecInternal(const char* pSpec, int bLoop, int bManual)
{
    _memset(jkZoneLevel_aPlaylist, 0, sizeof(jkZoneLevel_aPlaylist));
    jkZoneLevel_playlistCount = 0;
    jkZoneLevel_playlistLoop = bLoop ? 1 : 0;
    jkZoneLevel_cur = -1;
    jkZoneLevel_bPicked = 0;
    jkZoneLevel_bSynced = 0;
    jkZoneLevel_bManualPlaylist = bManual ? 1 : 0;

    if (!pSpec || !pSpec[0])
        return 0;

    const char* p = pSpec;
    while (*p && jkZoneLevel_playlistCount < JKZONE_PLAYLIST_MAX)
    {
        while (*p && (*p == ',' || *p == ';' || jkZoneLevel_IsSpace(*p)))
            p++;
        if (!*p)
            break;

        const char* pEnd = p;
        while (*pEnd && *pEnd != ',' && *pEnd != ';')
            pEnd++;

        const char* pTokStart = p;
        const char* pTokEnd = pEnd;
        while (pTokEnd > pTokStart && jkZoneLevel_IsSpace(*(pTokEnd - 1)))
            pTokEnd--;

        p = *pEnd ? pEnd + 1 : pEnd;

        const char* pColon1 = NULL;
        for (const char* q = pTokStart; q < pTokEnd; q++)
        {
            if (*q == ':')
            {
                pColon1 = q;
                break;
            }
        }
        if (!pColon1)
        {
            stdPlatform_Printf("OpenJKDF2: JK Zone: ignoring malformed playlist entry (expected episode:map.jkl).\n");
            continue;
        }

        const char* pGobStart = pTokStart;
        const char* pGobEnd = pColon1;
        while (pGobEnd > pGobStart && jkZoneLevel_IsSpace(*(pGobEnd - 1)))
            pGobEnd--;

        const char* pRestStart = pColon1 + 1;
        while (pRestStart < pTokEnd && jkZoneLevel_IsSpace(*pRestStart))
            pRestStart++;

        const char* pColon2 = NULL;
        for (const char* q = pRestStart; q < pTokEnd; q++)
        {
            if (*q == ':')
            {
                pColon2 = q;
                break;
            }
        }

        const char* pJklStart = pRestStart;
        const char* pJklEnd = pColon2 ? pColon2 : pTokEnd;
        while (pJklEnd > pJklStart && jkZoneLevel_IsSpace(*(pJklEnd - 1)))
            pJklEnd--;

        const char* pTitleStart = pColon2 ? pColon2 + 1 : NULL;
        const char* pTitleEnd = pColon2 ? pTokEnd : NULL;
        if (pTitleStart)
        {
            while (pTitleStart < pTitleEnd && jkZoneLevel_IsSpace(*pTitleStart))
                pTitleStart++;
        }

        size_t gobLen = (size_t)(pGobEnd - pGobStart);
        size_t jklLen = (size_t)(pJklEnd - pJklStart);
        if (gobLen == 0 || jklLen == 0 || gobLen >= JKZONE_LEVEL_GOB_LEN + 4 || jklLen >= JKZONE_LEVEL_JKL_LEN)
            continue;

        char aGob[JKZONE_LEVEL_GOB_LEN + 8];
        char aJkl[JKZONE_LEVEL_JKL_LEN];
        _memcpy(aGob, pGobStart, gobLen);
        aGob[gobLen] = 0;
        jkZoneLevel_StripGobExt(aGob);
        if (!aGob[0] || strlen(aGob) >= JKZONE_LEVEL_GOB_LEN || jkZoneLevel_HasBadChars(aGob))
            continue;

        _memcpy(aJkl, pJklStart, jklLen);
        aJkl[jklLen] = 0;
        if (jklLen < 4 || __strcmpi(aJkl + jklLen - 4, ".jkl"))
        {
            if (jklLen + 4 >= JKZONE_LEVEL_JKL_LEN)
                continue;
            _memcpy(aJkl + jklLen, ".jkl", 5);
        }
        if (jkZoneLevel_HasBadChars(aJkl))
            continue;

        jkZonePlaylistEntry* pEntry = &jkZoneLevel_aPlaylist[jkZoneLevel_playlistCount++];
        stdString_SafeStrCopy(pEntry->gob, aGob, JKZONE_LEVEL_GOB_LEN);
        stdString_SafeStrCopy(pEntry->jkl, aJkl, JKZONE_LEVEL_JKL_LEN);

        if (pTitleStart && pTitleEnd > pTitleStart)
        {
            char aTitle[JKZONE_LEVEL_TITLE_LEN];
            size_t tLen = (size_t)(pTitleEnd - pTitleStart);
            if (tLen >= sizeof(aTitle))
                tLen = sizeof(aTitle) - 1;
            _memcpy(aTitle, pTitleStart, tLen);
            aTitle[tLen] = 0;
            stdString_CharToWchar(pEntry->title, aTitle, JKZONE_LEVEL_TITLE_LEN - 1);
            pEntry->title[JKZONE_LEVEL_TITLE_LEN - 1] = 0;
        }
        else
        {
            stdString_CharToWchar(pEntry->title, pEntry->jkl, JKZONE_LEVEL_TITLE_LEN - 1);
            pEntry->title[JKZONE_LEVEL_TITLE_LEN - 1] = 0;
        }
    }

    return jkZoneLevel_playlistCount;
}

int jkZoneLevel_SetPlaylist(const char* pSpec, int bLoop)
{
    return jkZoneLevel_ParseSpecInternal(pSpec, bLoop, 1);
}

int jkZoneLevel_LoadEnv(void)
{
    const char* pSpec = getenv("JK_BOT_PLAYLIST");
    if (!pSpec || !pSpec[0])
        pSpec = getenv("OPENJKDF2_JKZONE_PLAYLIST");

    int bLoop = jkZoneLevel_ParseBoolEnv(getenv("JK_BOT_CYCLE_MAPS"));
    if (bLoop < 0)
        bLoop = jkZoneLevel_ParseBoolEnv(getenv("OPENJKDF2_JKZONE_PLAYLIST_LOOP"));
    if (bLoop < 0)
        bLoop = 0;

    return jkZoneLevel_ParseSpecInternal(pSpec, bLoop, 0);
}

void jkZoneLevel_HostSyncStart(const char* pEpisodeGob, const char* pMapJkl)
{
    char aGob[JKZONE_LEVEL_GOB_LEN + 8];
    aGob[0] = 0;
    if (pEpisodeGob && pEpisodeGob[0])
    {
        stdString_SafeStrCopy(aGob, pEpisodeGob, sizeof(aGob));
        jkZoneLevel_StripGobExt(aGob);
    }

    jkZoneLevel_cur = -1;
    if (aGob[0] && pMapJkl && pMapJkl[0])
    {
        for (int i = 0; i < jkZoneLevel_playlistCount; i++)
        {
            if (!__strcmpi(jkZoneLevel_aPlaylist[i].gob, aGob) && !__strcmpi(jkZoneLevel_aPlaylist[i].jkl, pMapJkl))
            {
                jkZoneLevel_cur = i;
                break;
            }
        }
    }
    jkZoneLevel_bSynced = 1;
    jkZoneLevel_bPicked = 0;
}

int jkZoneLevel_PlaylistCount(void)
{
    return jkZoneLevel_playlistCount;
}

int jkZoneLevel_PlaylistLoops(void)
{
    return jkZoneLevel_playlistLoop;
}

int jkZoneLevel_GetFirst(char* pGobOut, int gobLen, char* pJklOut, int jklLen)
{
    if (!jkZoneLevel_bManualPlaylist && jkZoneLevel_playlistCount <= 0)
        jkZoneLevel_LoadEnv();
    if (jkZoneLevel_playlistCount <= 0)
        return 0;
    if (pGobOut && gobLen > 0)
        stdString_SafeStrCopy(pGobOut, jkZoneLevel_aPlaylist[0].gob, gobLen);
    if (pJklOut && jklLen > 0)
        stdString_SafeStrCopy(pJklOut, jkZoneLevel_aPlaylist[0].jkl, jklLen);
    return 1;
}

void jkZoneLevel_GameStarted(void)
{
    _memset(&jkZoneLevel_next, 0, sizeof(jkZoneLevel_next));
    jkZoneLevel_wError[0] = 0;
    jkZoneLevel_bPicked = 0;
    jkZoneLevel_bSynced = 0;
    jkZoneLevel_cur = -1;

    if (sithNet_isServer)
    {
        if (!jkZoneLevel_bManualPlaylist)
            jkZoneLevel_LoadEnv();
        if (jkZoneLevel_playlistCount > 0)
        {
            jkZoneLevel_HostSyncStart(jkRes_episodeGobName, jkMain_aLevelJklFname);
            stdPlatform_Printf("OpenJKDF2: JK Zone: host playlist active (%d %s%s, start idx %d).\n",
                               jkZoneLevel_playlistCount,
                               jkZoneLevel_playlistCount == 1 ? "level" : "levels",
                               jkZoneLevel_playlistLoop ? ", looping" : "",
                               jkZoneLevel_cur);
        }
    }
}

int jkZoneLevel_HostPick(void)
{
    if (!sithNet_isMulti || !sithNet_isServer || !stdComm_JKZone_bActive)
        return 0;

    if (!jkZoneLevel_bSynced)
    {
        if (!jkZoneLevel_bManualPlaylist)
            jkZoneLevel_LoadEnv();
        if (jkZoneLevel_playlistCount > 0)
            jkZoneLevel_HostSyncStart(jkRes_episodeGobName, jkMain_aLevelJklFname);
    }

    if (jkZoneLevel_playlistCount <= 0)
        return 0;

    if (jkZoneLevel_bPicked)
        return jkZoneLevel_next.bNamed;
    jkZoneLevel_bPicked = 1;

    _memset(&jkZoneLevel_next, 0, sizeof(jkZoneLevel_next));
    jkZoneLevel_next.bNamed = 1;
    jkZoneLevel_next.count = jkZoneLevel_playlistCount;
    jkZoneLevel_next.bLoop = jkZoneLevel_playlistLoop ? 1 : 0;

    int idx = jkZoneLevel_cur + 1;
    if (idx >= jkZoneLevel_playlistCount)
    {
        if (!jkZoneLevel_playlistLoop)
        {
            jkZoneLevel_next.bEnd = 1;
            jkZoneLevel_next.idx = jkZoneLevel_playlistCount;
            stdPlatform_Printf("OpenJKDF2: JK Zone: host playlist finished (%d levels).\n", jkZoneLevel_playlistCount);
            return 1;
        }
        idx = 0;
    }

    jkZonePlaylistEntry* pEntry = &jkZoneLevel_aPlaylist[idx];
    jkZoneLevel_next.idx = idx;
    stdString_SafeStrCopy(jkZoneLevel_next.gob, pEntry->gob, JKZONE_LEVEL_GOB_LEN);
    stdString_SafeStrCopy(jkZoneLevel_next.jkl, pEntry->jkl, JKZONE_LEVEL_JKL_LEN);
    stdString_SafeWStrCopy(jkZoneLevel_next.title, pEntry->title, JKZONE_LEVEL_TITLE_LEN);

    stdPlatform_Printf("OpenJKDF2: JK Zone: host playlist goes on to %s:%s (%d of %d%s).\n",
                       jkZoneLevel_next.gob, jkZoneLevel_next.jkl,
                       idx + 1, jkZoneLevel_next.count,
                       jkZoneLevel_next.bLoop ? ", looping" : "");
    stdComm_JKZone_HostNextLevel(jkZoneLevel_next.gob);
    return 1;
}

void jkZoneLevel_Named(const jkZoneNextLevel* pNext)
{
    if (!pNext || sithNet_isServer || jkZoneLevel_next.bNamed)
        return;
    jkZoneLevel_next = *pNext;
    jkZoneLevel_next.gob[JKZONE_LEVEL_GOB_LEN - 1] = 0;
    jkZoneLevel_next.jkl[JKZONE_LEVEL_JKL_LEN - 1] = 0;
    jkZoneLevel_next.title[JKZONE_LEVEL_TITLE_LEN - 1] = 0;
    jkZoneLevel_next.bNamed = 1;
    if (jkZoneLevel_next.bEnd)
        stdPlatform_Printf("OpenJKDF2: JK Zone: the host's playlist is over.\n");
    else
        stdPlatform_Printf("OpenJKDF2: JK Zone: the host goes on to %s (%s), %d of %d.\n",
                           jkZoneLevel_next.jkl, jkZoneLevel_next.gob,
                           jkZoneLevel_next.idx + 1, jkZoneLevel_next.count);
}

void jkZoneLevel_LevelStarted(void)
{
    if (jkZoneLevel_next.bNamed && !jkZoneLevel_next.bEnd && sithNet_isServer)
        jkZoneLevel_cur = jkZoneLevel_next.idx;
    jkZoneLevel_next.bNamed = 0;
    jkZoneLevel_bPicked = 0;
}

const char16_t* jkZoneLevel_ErrorText(void)
{
    return jkZoneLevel_wError;
}

void jkZoneLevel_SetError(const char16_t* pText)
{
    if (!pText)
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
