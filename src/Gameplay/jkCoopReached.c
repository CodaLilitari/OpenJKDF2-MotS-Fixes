#include "jkCoopReached.h"

#include "General/stdConffile.h"
#include "General/stdString.h"
#include "Main/jkEpisode.h"
#include "World/jkPlayer.h"

#include "jk.h"

enum { ROW_LEVEL = 0, ROW_VIDEO = 1 }; // jkEpisodeEntry.type; anything else is a choice

// Beside the player's character in co-op (jkCoopLook).
static void jkCoopReached_GetPath(char* pOut, int num)
{
    char name[32];

    stdString_WcharToChar(name, jkPlayer_playerShortName, 31);
    name[31] = 0;
    stdString_snprintf(pOut, num, "player\\%s\\coop.mission", name);
}

static const jkEpisodeEntry* jkCoopReached_FindRow(const jkEpisodeLoad* pEpisode, int line)
{
    for (int i = 0; i < pEpisode->numSeq; ++i)
    {
        if (pEpisode->paEntries[i].lineNum == line)
            return &pEpisode->paEntries[i];
    }
    return NULL;
}

int jkCoopReached_GetLine(const jkEpisodeLoad* pEpisode)
{
    char path[128];
    char file[32];
    int line = 0;

    jkCoopReached_GetPath(path, sizeof(path));
    if (!stdConffile_Open(path))
        return 0;
    while (stdConffile_ReadLine())
    {
        int read;
        if (_sscanf(stdConffile_g_aLine, "mission: %d %31s", &read, file) != 2)
            continue;
        // By its file too: another version of the game may count otherwise.
        const jkEpisodeEntry* pRow = jkCoopReached_FindRow(pEpisode, read);
        line = pRow && pRow->type == ROW_LEVEL && !__strcmpi(pRow->fileName, file) ? read : 0;
    }
    stdConffile_Close();
    return line;
}

// pRow NULL: the story begins again.
static void jkCoopReached_Keep(const jkEpisodeLoad* pEpisode, const jkEpisodeEntry* pRow)
{
    char path[128];

    if (jkCoopReached_GetLine(pEpisode) == (pRow ? pRow->lineNum : 0))
        return;
    jkCoopReached_GetPath(path, sizeof(path));
    if (!stdConffile_OpenWriteBypass(path))
        return;
    stdConffile_Printf("version %d\n", 1);
    if (pRow)
        stdConffile_Printf("mission: %d %s\n", pRow->lineNum, pRow->fileName);
    stdConffile_CloseWrite();
}

void jkCoopReached_Begin(const jkEpisodeLoad* pEpisode)
{
    if (pEpisode->numSeq > 0 && pEpisode->paEntries[pEpisode->currentEpisodeEntryIdx].type == ROW_LEVEL)
        jkCoopReached_Keep(pEpisode, &pEpisode->paEntries[pEpisode->currentEpisodeEntryIdx]);
}

void jkCoopReached_Done(const jkEpisodeLoad* pEpisode, int bIsAPath)
{
    if (pEpisode->numSeq <= 0)
        return;

    const jkEpisodeEntry* pRow = &pEpisode->paEntries[pEpisode->currentEpisodeEntryIdx];
    if (!bIsAPath && pRow->gotoB == -1)
        return; // a mission lost is played again
    int line = bIsAPath ? pRow->gotoA : pRow->gotoB;
    for (int i = 0; i < pEpisode->numSeq; ++i)
    {
        pRow = jkCoopReached_FindRow(pEpisode, line);
        if (!pRow || pRow->type == ROW_LEVEL)
        {
            jkCoopReached_Keep(pEpisode, pRow);
            return;
        }
        if (pRow->type != ROW_VIDEO)
            return; // what comes next is the party's choice
        line = pRow->gotoA;
    }
}
