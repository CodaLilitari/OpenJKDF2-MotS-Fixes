/*
 * OpenJedaii. What somebody in an Infernal Machine level can do.
 */
#include "Indy/indyPoses.h"
#include "Indy/indyThings.h"

#include "Engine/rdPuppet.h"
#include "Engine/sithPuppet.h"
#include "General/stdConffile.h"
#include "General/stdHashtbl.h"
#include "General/stdString.h"
#include "stdPlatform.h"
#include "jk.h"

// Eight for what he holds on land, eight in the water, eight while he crawls.
#define OJ_INDY_MODES (24)
#define OJ_INDY_IN_WATER (8)
#define OJ_INDY_MAX_HANDS (64)

typedef struct ojIndyPose
{
    rdKeyframe* pKey;
    int flags, low, high;
} ojIndyPose;

typedef struct ojIndyPoseList
{
    struct ojIndyPoseList* pNext;
    const SithPuppetClass* pClass;
    ojIndyPose aPoses[OJ_INDY_MODES][OJ_INDY_POSES];
} ojIndyPoseList;

static ojIndyPoseList* ojIndyPoses_pFirst;
static struct { ojIndyRef thing; int hands; } ojIndyPoses_aHands[OJ_INDY_MAX_HANDS];

static const struct { const char* pName; int number; } ojIndyPoses_aNames[] = {
    {"stand", 1}, {"walk", 2}, {"run", 3}, {"walkback", 4}, {"hopback", 5}, {"hopleft", 6}, {"hopright", 7},
    {"strafeleft", 8}, {"straferight", 9}, {"turnleft", 10}, {"turnright", 11}, {"slidedownfwd", 12}, {"slidedownback", 13},
    {"leap", 14}, {"jumpready", 15}, {"jumpup", 16}, {"jumpfwd", 17}, {"rising", 18}, {"fall", 19}, {"death", 20},
    {"death2", 21}, {"fidget", 22}, {"fidget2", 23}, {"pickup", 24}, {"pushpullready", 25}, {"pushitem", 26},
    {"pullitem", 27}, {"mountledge", 28}, {"grabledge", 29}, {"hangledge", 30}, {"hangshimleft", 31}, {"hangshimright", 32},
    {"mountwall", 33}, {"climbwallidle", 34}, {"climbwallup", 35}, {"climbwalldown", 36}, {"climbwallleft", 37},
    {"climbwallright", 38}, {"climbpullingup", 39}, {"whipclimbmount", 40}, {"whipclimbidle", 41}, {"whipclimbup", 42},
    {"whipclimbdown", 43}, {"whipclimbleft", 44}, {"whipclimbright", 45}, {"whipclimbdismount", 46}, {"whipswingmount", 47},
    {"whipswing", 48}, {"mount1mstep", 51}, {"mount2mledge", 52}, {"jumprollback", 53}, {"jumprollfwd", 54}, {"land", 55},
    {"hitheadl", 56}, {"hitheadr", 57}, {"hitsidel", 58}, {"hitsider", 59}, {"activate", 60}, {"activatehigh", 61},
    {"drawweapon", 62}, {"aimweapon", 63}, {"holsterweapon", 64}, {"fire", 65}, {"fire2", 66}, {"fire3", 67}, {"fire4", 68},
    {"stand2walk", 69}, {"walk2stand", 70}, {"stand2crawl", 71}, {"crawl2stand", 72}, {"hit", 75}, {"hit2", 76},
    {"climbtoclimb", 78}, {"climbtohang", 79}, {"leapleft", 80}, {"leapright", 81}, {"fallforward", 83}};

static int ojIndyPoses_GetNumber(const char* pName)
{
    for (int i = 0; i < (int)(sizeof(ojIndyPoses_aNames) / sizeof(ojIndyPoses_aNames[0])); i++)
    {
        if (!__strcmpi(ojIndyPoses_aNames[i].pName, pName))
            return ojIndyPoses_aNames[i].number;
    }
    return -1;
}

static void ojIndyPoses_ReadPose(ojIndyPose* pPose)
{
    char name[64];
    const StdConffileArg* aArgs = stdConffile_g_entry.aArgs;
    const unsigned int count = stdConffile_g_entry.numArgs;
    int flags = 0;
    stdString_SafeStrCopy(name, aArgs[1].value, sizeof(name));
    stdString_CStrToLower(name);
    if (count > 2u)
        _sscanf(aArgs[2].value, "%x", &flags);
    pPose->pKey = _strcmp(name, "none") ? (rdKeyframe*)stdHashtbl_Find(sithPuppet_pKeyHashtable, name) : NULL;
    pPose->flags = flags;
    pPose->low = count > 3u ? _atoi(aArgs[3].value) : 0;
    pPose->high = count > 4u ? _atoi(aArgs[4].value) : pPose->low;
}

void ojIndyPoses_Add(const SithPuppetClass* pClass, const char* pName)
{
    char path[128];
    for (const ojIndyPoseList* p = ojIndyPoses_pFirst; p; p = p->pNext)
    {
        if (p->pClass == pClass)
            return;
    }
    stdString_snprintf(path, sizeof(path), "misc\\pup\\%s", pName);
    if (!stdConffile_Open(path))
        return;
    ojIndyPoseList* pList = (ojIndyPoseList*)calloc(1, sizeof(ojIndyPoseList));
    int mode = 0;
    while (pList && stdConffile_ReadArgs())
    {
        const StdConffileArg* aArgs = stdConffile_g_entry.aArgs;
        const unsigned int count = stdConffile_g_entry.numArgs;
        if (!count)
            continue;
        if (!_strcmp(aArgs[0].value, "joints"))
            break; // the last part, which the engine has read
        if (!_strcmp(aArgs[0].key, "mode"))
        {
            mode = _atoi(aArgs[0].value);
            const int base = count > 1u && !_strcmp(aArgs[1].key, "basedon") ? _atoi(aArgs[1].value) : -1;
            if (mode >= 0 && mode < OJ_INDY_MODES && base >= 0 && base < OJ_INDY_MODES && base != mode)
                _memcpy(pList->aPoses[mode], pList->aPoses[base], sizeof(pList->aPoses[mode]));
            continue;
        }
        const int pose = count > 1u ? ojIndyPoses_GetNumber(aArgs[0].value) : -1;
        if (pose >= 0 && mode >= 0 && mode < OJ_INDY_MODES)
            ojIndyPoses_ReadPose(&pList->aPoses[mode][pose]);
    }
    stdConffile_Close();
    if (!pList)
        return;
    pList->pClass = pClass;
    pList->pNext = ojIndyPoses_pFirst;
    ojIndyPoses_pFirst = pList;
}

void ojIndyPoses_Close(void)
{
    while (ojIndyPoses_pFirst)
    {
        ojIndyPoseList* pNext = ojIndyPoses_pFirst->pNext;
        free(ojIndyPoses_pFirst);
        ojIndyPoses_pFirst = pNext;
    }
    _memset(ojIndyPoses_aHands, 0, sizeof(ojIndyPoses_aHands));
}

void ojIndyPoses_SetHands(const SithThing* pThing, int hands)
{
    const ojIndyRef thing = ojIndyThings_Remember(pThing);
    int place = -1;
    for (int i = 0; i < OJ_INDY_MAX_HANDS; i++)
    {
        const SithThing* pOwner = ojIndyThings_Recall(ojIndyPoses_aHands[i].thing);
        if (pOwner == pThing)
        {
            place = i;
            break;
        }
        if (!pOwner && place < 0)
            place = i;
    }
    if (place < 0 || hands < 0 || hands >= OJ_INDY_IN_WATER)
        return;
    ojIndyPoses_aHands[place].thing = thing;
    ojIndyPoses_aHands[place].hands = hands;
}

static int ojIndyPoses_GetMode(const SithThing* pThing)
{
    int mode = pThing->flags & SITH_TF_WATER ? OJ_INDY_IN_WATER : 0;
    for (int i = 0; i < OJ_INDY_MAX_HANDS; i++)
    {
        if (ojIndyPoses_aHands[i].hands && ojIndyThings_Recall(ojIndyPoses_aHands[i].thing) == pThing)
            mode += ojIndyPoses_aHands[i].hands;
    }
    return mode;
}

static ojIndyPose* ojIndyPoses_Find(const SithThing* pThing, int mode, int pose)
{
    if (!pThing->pPuppetClass || !pThing->renderData.puppet || pose < 0 || pose >= OJ_INDY_POSES || mode < 0 || mode >= OJ_INDY_MODES)
        return NULL;
    for (ojIndyPoseList* p = ojIndyPoses_pFirst; p; p = p->pNext)
    {
        if (p->pClass == pThing->pPuppetClass)
            return p->aPoses[mode][pose].pKey ? &p->aPoses[mode][pose] : NULL;
    }
    return NULL;
}

int ojIndyPoses_Play(SithThing* pThing, int pose)
{
    const ojIndyPose* pPose = ojIndyPoses_Find(pThing, ojIndyPoses_GetMode(pThing), pose);
    return pPose ? sithPuppet_PlayKey(pThing->renderData.puppet, pPose->pKey, pPose->low, pPose->high, pPose->flags, NULL) : -1;
}

static int ojIndyPoses_FindTrack(const SithThing* pThing, int pose)
{
    const ojIndyPose* pPose = ojIndyPoses_Find(pThing, ojIndyPoses_GetMode(pThing), pose);
    for (int i = 0; pPose && i < RDPUPPET_MAX_TRACKS; i++)
    {
        const rdPuppetTrack* pTrack = &pThing->renderData.puppet->aTracks[i];
        if (pTrack->status && pTrack->keyframe == pPose->pKey)
            return i;
    }
    return -1;
}

void ojIndyPoses_Stop(SithThing* pThing, int pose, flex_t fade)
{
    const int track = ojIndyPoses_FindTrack(pThing, pose);
    if (track >= 0)
        sithPuppet_StopKey(pThing->renderData.puppet, track, fade);
}

int ojIndyPoses_IsPlaying(const SithThing* pThing, int pose)
{
    return ojIndyPoses_FindTrack(pThing, pose) >= 0;
}

uint32_t ojIndyPoses_GetLength(const SithThing* pThing, int pose)
{
    const ojIndyPose* pPose = ojIndyPoses_Find(pThing, ojIndyPoses_GetMode(pThing), pose);
    return pPose && pPose->pKey->fps > 0.0 ? (uint32_t)(pPose->pKey->numFrames * 1000.0 / pPose->pKey->fps) : 0;
}

void ojIndyPoses_SetSpeed(const SithThing* pThing, int hands, int pose, flex_t fps)
{
    ojIndyPose* pPose = ojIndyPoses_Find(pThing, hands, pose);
    if (pPose && fps > 0.0)
        pPose->pKey->fps = fps;
}
