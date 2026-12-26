#include "jkCoopLook.h"

#include "Dss/sithMulti.h"
#include "Gameplay/jkCoop.h"
#include "General/stdString.h"
#include "Main/jkMain.h"
#include "Main/jkStrings.h"
#include "World/jkPlayer.h"
#include "World/sithModel.h"
#include "World/sithSoundClass.h"
#include "World/sithThing.h"
#include "stdPlatform.h"
#include "jk.h"

// Zone characters packaged by the browser have content-specific names.
// Keep their names intact for peers who have them. On desktop use the
// local story hero when the files are unavailable.
typedef struct jkCoopLookMissing
{
    int bUsed;
    uint32_t netId;           // whose it is: a slot can go to someone else
    const rdModel3* pStandIn; // the hero's model, which they wear meanwhile
    char aModel[32];          // "": the one they have is right, a script's disguise (no pStandIn)
    char aSoundClass[32];     // "": the one they have is right
} jkCoopLookMissing;

static jkCoopLook s_own;
static jkCoopLookMissing s_aMissing[JKPLAYER_NUM_INFOS];

static void jkCoopLook_Set(jkCoopLook* pLook, const char* pModel, const char* pSoundClass, const char* pSideMat, const char* pTipMat)
{
    stdString_SafeStrCopy(pLook->aModel, pModel, sizeof(pLook->aModel));
    stdString_SafeStrCopy(pLook->aSoundClass, pSoundClass, sizeof(pLook->aSoundClass));
    stdString_SafeStrCopy(pLook->aSideMat, pSideMat, sizeof(pLook->aSideMat));
    stdString_SafeStrCopy(pLook->aTipMat, pTipMat, sizeof(pLook->aTipMat));
}

// Mysteries of the Sith begins with Kyle and goes on with Mara from its fifth
// mission, s2l1.
int jkCoopLook_IsMara(const char* pMap)
{
    return Main_bMotsCompat && pMap[0] && pMap[1] >= '2' && pMap[1] <= '5';
}

// What the missions' own things and scripts make of the hero. Kyle's saber is
// green, until on the light side he takes Yun's yellow one (17asarris), and
// yellow in every mission after that. In Mysteries of the Sith his is orange,
// and Mara's purple.
void jkCoopLook_GetStory(const char* pMap, jkCoopLook* pOut)
{
    if (jkCoopLook_IsMara(pMap))
        jkCoopLook_Set(pOut, "mj.3do", "mj.snd", "saberpurple1.mat", "saberpurple0.mat");
    else if (Main_bMotsCompat)
        jkCoopLook_Set(pOut, "kk.3do", "ky.snd", "saberorange1.mat", "saberorange0.mat");
    else if (_atoi(pMap) >= 18 || !_strncmp(pMap, "17a", 3))
        jkCoopLook_Set(pOut, "ky.3do", "ky.snd", "saberyellow1.mat", "saberyellow0.mat");
    else
        jkCoopLook_Set(pOut, "ky.3do", "ky.snd", "sabergreen1.mat", "sabergreen0.mat");
}

void jkCoopLook_GetFor(const char* pMap, jkCoopLook* pOut)
{
    jkCoopLook_GetStory(pMap, pOut);
    if (s_own.aModel[0] && jkCoop_IsCustomSkinsAllowed())
    {
        stdString_SafeStrCopy(pOut->aModel, s_own.aModel, sizeof(pOut->aModel));
        stdString_SafeStrCopy(pOut->aSoundClass, s_own.aSoundClass, sizeof(pOut->aSoundClass));
    }
    if (s_own.aSideMat[0])
    {
        stdString_SafeStrCopy(pOut->aSideMat, s_own.aSideMat, sizeof(pOut->aSideMat));
        stdString_SafeStrCopy(pOut->aTipMat, s_own.aTipMat, sizeof(pOut->aTipMat));
    }
}

// Desktop keeps the profile in the Co-op menu's existing registry settings.
void jkCoopLook_SetOwn(const jkCoopLook* pLook)
{
    s_own = *pLook;
}

// "x", 16 hex digits and ".3do" (packaging/wasm/looks.js). The character's own
// sounds, if it has any, have the same name with ".snd".
static int jkCoopLook_IsNamed(const char* pName, const char* pExt)
{
    int i = 1;

    if (pName[0] != 'x')
        return 0;
    while ((pName[i] >= '0' && pName[i] <= '9') || (pName[i] >= 'a' && pName[i] <= 'f'))
        i++;
    return i == 17 && !strcmp(&pName[i], pExt);
}

int jkCoopLook_IsFromMod(const char* pModel)
{
    return jkCoopLook_IsNamed(pModel, ".3do");
}

static jkCoopLookMissing* jkCoopLook_GetSlot(const SithThing* pThing)
{
    if (!sithMulti_IsCoop() || pThing->type != SITH_THING_PLAYER || !pThing->actorParams.pPlayer)
        return NULL;
    return &s_aMissing[pThing->actorParams.pPlayer - jkPlayer_playerInfos];
}

static jkCoopLookMissing* jkCoopLook_GetMissing(const SithThing* pThing)
{
    jkCoopLookMissing* pMissing = jkCoopLook_GetSlot(pThing);

    return pMissing && pMissing->bUsed && pMissing->netId == pThing->actorParams.pPlayer->playerNetId ? pMissing : NULL;
}

static rdModel3* jkCoopLook_LoadStory(jkCoopLook* pOut)
{
    jkCoopLook_GetStory(jkMain_aLevelJklFname, pOut);
    return sithModel_Load(pOut->aModel, 1);
}

static void jkCoopLook_SetMissing(jkCoopLookMissing* pMissing, const SithThing* pThing, const char* pModel, const char* pSoundClass,
                                  const rdModel3* pStandIn)
{
    jkCoopLookMissing missing = {.bUsed = 1, .netId = pThing->actorParams.pPlayer->playerNetId, .pStandIn = pStandIn};

    stdString_SafeStrCopy(missing.aModel, pModel, sizeof(missing.aModel));
    stdString_SafeStrCopy(missing.aSoundClass, pSoundClass, sizeof(missing.aSoundClass));
    *pMissing = missing;
}

rdModel3* jkCoopLook_Load(SithThing* pPlayerThing, char* pModel, char* pSoundClass)
{
    jkCoopLookMissing* pMissing = jkCoopLook_GetSlot(pPlayerThing);
    jkCoopLook story;
    if (!jkCoop_IsCustomSkinsAllowed())
    {
        jkCoopLook_GetStory(jkMain_aLevelJklFname, &story);
        stdString_SafeStrCopy(pModel, story.aModel, sizeof(story.aModel));
        stdString_SafeStrCopy(pSoundClass, story.aSoundClass, sizeof(story.aSoundClass));
    }
    rdModel3* pLoaded = jkCoopLook_IsFromMod(pModel) ? NULL : sithModel_Load(pModel, 1);

    if (pMissing)
        pMissing->bUsed = 0;
    if (pLoaded)
    {
        if (!jkCoopLook_IsNamed(pSoundClass, ".snd"))
            return pLoaded;
        // The voice of a character whose player is in a disguise now.
        if (pMissing)
            jkCoopLook_SetMissing(pMissing, pPlayerThing, "", pSoundClass, NULL);
        jkCoopLook_GetStory(jkMain_aLevelJklFname, &story);
        stdString_SafeStrCopy(pSoundClass, story.aSoundClass, sizeof(story.aSoundClass));
        return pLoaded;
    }
    pLoaded = jkCoopLook_LoadStory(&story);
    if (pMissing)
        jkCoopLook_SetMissing(pMissing, pPlayerThing, pModel, pSoundClass, pLoaded);
    stdString_SafeStrCopy(pModel, story.aModel, sizeof(story.aModel));
    stdString_SafeStrCopy(pSoundClass, story.aSoundClass, sizeof(story.aSoundClass));
    return pLoaded;
}

rdModel3* jkCoopLook_LoadChange(SithThing* pThing, const char* pModel)
{
    jkCoopLookMissing* pSlot = jkCoopLook_GetSlot(pThing);
    jkCoopLookMissing* pMissing = jkCoopLook_GetMissing(pThing);
    rdModel3* pLoaded = jkCoopLook_IsFromMod(pModel) ? NULL : sithModel_Load(pModel, 1);
    jkCoopLook story;

    if (pLoaded || !jkCoopLook_IsFromMod(pModel))
        return pLoaded;
    // Back in the look they came with, after a disguise, or already in it when
    // this game came in.
    pLoaded = jkCoopLook_LoadStory(&story);
    if (pSlot && !(pMissing && !strcmp(pMissing->aModel, pModel)))
    {
        char aSoundClass[32];

        stdString_SafeStrCopy(aSoundClass, pMissing ? pMissing->aSoundClass : "", sizeof(aSoundClass));
        jkCoopLook_SetMissing(pSlot, pThing, pModel, aSoundClass, pLoaded);
    }
    return pLoaded;
}

const char* jkCoopLook_GetModelToTell(const SithThing* pThing)
{
    const jkCoopLookMissing* pMissing = jkCoopLook_GetMissing(pThing);

    // A script's disguise is told as it is.
    if (pMissing && pThing->renderData.model3 == pMissing->pStandIn)
        return pMissing->aModel;
    return pThing->renderData.model3->filename;
}

const char* jkCoopLook_GetSoundClassToTell(const SithThing* pThing)
{
    const jkCoopLookMissing* pMissing = jkCoopLook_GetMissing(pThing);

    if (pMissing && pMissing->aSoundClass[0])
        return pMissing->aSoundClass;
#ifdef SITH_DEBUG_STRUCT_NAMES
    return pThing->pSoundClass->aName;
#else
    return "ky.snd";
#endif
}

void jkCoopLook_ResetLevel(void)
{
    memset(s_aMissing, 0, sizeof(s_aMissing));
}
