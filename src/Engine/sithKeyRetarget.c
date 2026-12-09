#include "sithKeyRetarget.h"

#include <string.h>

#include "Engine/rdKeyframe.h"
#include "General/stdConffile.h"
#include "General/stdString.h"
#include "General/crc32.h"
#include "stdPlatform.h"
#include "jk.h"

// Added: misc\keyretarget.dat, read the way JKWeb reads it (see the header).
// The recipe's grammar, from JKWeb's sithKeyRetarget.c (tristamus/OpenJKDF2,
// web-mp), which builds the keys this fork only checks:
//
//   source 3do\bo.3do retail     model the keys were made for
//   target 3do\ky.3do retail     model they're made for
//   legs <6 names>               (optional)
//   feet <2 names>               (optional)
//   damage always                (optional)
//   bones 2                      then one line per bone: source, target,
//   torso k_torso dir neck k_neck   ref / dir / blade (dir names a child
//   rsaber k_rhand blade            on each side)
//   keys 3                       then one line per key: the key made, the
//   rt_bochop.key bochop.key 1.5    key it's made from, then optional: a
//   ...                             speed (0 to 10), "upper" or
//   end                             "legs <key>", and "steady <0 to 1>"
//
//   section: own                 (optional, after the first section's end)
//   keys 1                       keys only; the same options but "steady"
//   sbx_twin.key sbx_twin0.key
//   end
//
// A recipe without a source, a target, bones and keys, or with a line JKWeb
// can't read, is ignored as a whole, as JKWeb ignores it.

#define RT_RECIPE_PATH "misc\\keyretarget.dat"
#define RT_MAX_KEYS (64)
#define RT_NAME_LEN (32)
#define RT_PATH_LEN (128)

enum
{
    RT_STATE_UNREAD = 0,
    RT_STATE_NONE = 1,
    RT_STATE_READY = 2,
};

typedef struct rtSwaps
{
    int numSwaps;
    char aKey[RT_MAX_KEYS][RT_NAME_LEN];  // the key asked for
    char aFile[RT_MAX_KEYS][RT_NAME_LEN]; // the file it loads from
} rtSwaps;

static int sithKeyRetarget_state = RT_STATE_UNREAD;
static rtSwaps sithKeyRetarget_swaps;

static int sithKeyRetarget_IsMode(const char* pMode)
{
    return !__strcmpi(pMode, "ref") || !__strcmpi(pMode, "dir") || !__strcmpi(pMode, "blade");
}

// Reads the recipe; 1 with the own section's plain swaps in pSwaps, 0 when
// there's no recipe or JKWeb would reject it.
static int sithKeyRetarget_ReadRecipe(rtSwaps* pSwaps)
{
    char path[RT_PATH_LEN];
    char w[7][RT_PATH_LEN];
    int n, count;
    int bOwnSection = 0;
    int bSource = 0, bTarget = 0, numBones = 0, numKeys = 0;

    memset(pSwaps, 0, sizeof(*pSwaps));
    stdString_SafeStrCopy(path, RT_RECIPE_PATH, sizeof(path));
    if (!stdConffile_Open(path))
        return 0;

    while (stdConffile_ReadLine())
    {
        n = _sscanf(stdConffile_g_aLine, "%127s %127s %127s %127s %127s %127s %127s", w[0], w[1], w[2], w[3], w[4], w[5], w[6]);
        if (n <= 0)
            continue;
        if (!strcmp(w[0], "section:"))
        {
            bOwnSection = (n >= 2 && !strcmp(w[1], "own"));
            continue;
        }
        if (!strcmp(w[0], "end"))
            continue;
        // The own section has keys only
        if (bOwnSection && strcmp(w[0], "keys"))
            goto fail;

        if (!strcmp(w[0], "source") && n >= 2)
            bSource = 1;
        else if (!strcmp(w[0], "target") && n >= 2)
            bTarget = 1;
        else if (!strcmp(w[0], "legs") && n == 7)
            ;
        else if (!strcmp(w[0], "feet") && n == 3)
            ;
        else if (!strcmp(w[0], "damage") && n == 2 && !strcmp(w[1], "always"))
            ;
        else if (!strcmp(w[0], "bones") && n == 2)
        {
            count = _atoi(w[1]);
            if (count <= 0 || count > 32)
                goto fail;
            for (int i = 0; i < count; i++)
            {
                if (!stdConffile_ReadLine())
                    goto fail;
                n = _sscanf(stdConffile_g_aLine, "%127s %127s %127s %127s %127s", w[0], w[1], w[2], w[3], w[4]);
                if (n < 3 || !sithKeyRetarget_IsMode(w[2]))
                    goto fail;
                if (!__strcmpi(w[2], "dir") && n < 5)
                    goto fail;
            }
            numBones = count;
        }
        else if (!strcmp(w[0], "keys") && n == 2)
        {
            // Each section's keys go after the last section's
            count = _atoi(w[1]);
            if (count <= 0 || count > RT_MAX_KEYS - numKeys)
                goto fail;
            for (int k = 0; k < count; k++)
            {
                double speed = 1.0;
                int bPlain = 1, bLegs = 0;
                if (!stdConffile_ReadLine())
                    goto fail;
                n = _sscanf(stdConffile_g_aLine, "%127s %127s %127s %127s %127s %127s %127s", w[0], w[1], w[2], w[3], w[4], w[5], w[6]);
                if (n < 2)
                    goto fail;
                // Then a speed, "upper" or "legs <key>", and "steady <keep>",
                // each optional
                int at = 2;
                if (at < n && strcmp(w[at], "upper") && strcmp(w[at], "legs") && strcmp(w[at], "steady"))
                {
                    speed = _atof(w[at++]);
                    if (speed != 1.0)
                        bPlain = 0;
                }
                if (at < n && !strcmp(w[at], "upper"))
                {
                    at++;
                    bPlain = 0;
                }
                else if (at + 1 < n && !strcmp(w[at], "legs"))
                {
                    at += 2;
                    bPlain = 0;
                    bLegs = 1;
                }
                if (at + 1 < n && !strcmp(w[at], "steady") && !bOwnSection)
                {
                    double keep = _atof(w[at + 1]);
                    if (keep < 0.0 || keep > 1.0)
                        goto fail;
                    at += 2;
                    bPlain = 0;
                }
                if (at != n || speed < 0.0 || speed > 10.0)
                    goto fail;
                if (speed == 0.0 && !bLegs)
                    goto fail;

                // A key made for this skeleton, with nothing to change, is
                // the one this fork can give as JKWeb does
                if (bOwnSection && bPlain && pSwaps->numSwaps < RT_MAX_KEYS)
                {
                    stdString_SafeStrCopy(pSwaps->aKey[pSwaps->numSwaps], w[0], RT_NAME_LEN);
                    stdString_SafeStrCopy(pSwaps->aFile[pSwaps->numSwaps], w[1], RT_NAME_LEN);
                    pSwaps->numSwaps++;
                }
            }
            numKeys += count;
        }
        else
        {
            goto fail;
        }
    }
    stdConffile_Close();

    if (!bSource || !bTarget || !numBones || !numKeys)
    {
        stdPlatform_Printf("OpenJKDF2: Key swap: `%s` needs a source, target, bones and keys\n", path);
        memset(pSwaps, 0, sizeof(*pSwaps));
        return 0;
    }
    stdPlatform_Printf("OpenJKDF2: Key swap: %d of %d listed keys load from another file (`%s`)\n", pSwaps->numSwaps, numKeys, path);
    return 1;

fail:
    stdPlatform_Printf("OpenJKDF2: Key swap: can't read line %d of `%s`\n", stdConffile_linenum, path);
    stdConffile_Close();
    memset(pSwaps, 0, sizeof(*pSwaps));
    return 0;
}

void sithKeyRetarget_Reset()
{
    sithKeyRetarget_state = RT_STATE_UNREAD;
}

const char* sithKeyRetarget_FindSwap(const char* pName)
{
    if (sithKeyRetarget_state == RT_STATE_UNREAD)
        sithKeyRetarget_state = sithKeyRetarget_ReadRecipe(&sithKeyRetarget_swaps) ? RT_STATE_READY : RT_STATE_NONE;
    if (sithKeyRetarget_state != RT_STATE_READY)
        return NULL;

    for (int i = 0; i < sithKeyRetarget_swaps.numSwaps; i++)
    {
        if (!__strcmpi(sithKeyRetarget_swaps.aKey[i], pName))
            return sithKeyRetarget_swaps.aFile[i];
    }
    return NULL;
}

int sithKeyRetarget_LoadEntry(const char* pName, char* pPath, rdKeyframe* pKeyframe)
{
    char name[RT_NAME_LEN];
    char swapPath[RT_PATH_LEN];
    const char* pSwap;

    // The name can be in a line buffer that loading reuses
    stdString_SafeStrCopy(name, pName, sizeof(name));
    pSwap = sithKeyRetarget_FindSwap(name);
    if (pSwap)
    {
        stdString_snprintf(swapPath, sizeof(swapPath), "3do\\key\\%s", pSwap);
        if (rdKeyframe_LoadEntry(swapPath, pKeyframe))
        {
            // Known by the name it was asked for, so it's found, numbered and
            // freed under that name like any other key
#ifdef SITH_DEBUG_STRUCT_NAMES
            stdString_SafeStrCopy(pKeyframe->name, name, 32);
#endif
#ifdef STDHASHTABLE_CRC32_KEYS
            pKeyframe->namecrc = stdCrc32(name, strlen(name));
#endif
            stdPlatform_Printf("OpenJKDF2: Key swap: `%s` from `%s`\n", name, pSwap);
            return 1;
        }
        // A key whose swap can't be read loads from its own file, so it still
        // takes its place in the world's key list
        stdPlatform_Printf("OpenJKDF2: Key swap: loading `%s` from its file instead\n", name);
    }
    return rdKeyframe_LoadEntry(pPath, pKeyframe);
}
