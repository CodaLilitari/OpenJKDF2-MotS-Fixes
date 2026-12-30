/*
 * OpenJedaii. The scripts of an Infernal Machine level.
 *
 * They are COGs, and the engine's own compiler and interpreter run them. A level says which script stands in which
 * place, and then has one list with the values of all of them, in the order in which every script asks for them. What
 * the scripts can say on top of Jedi Knight's is in indyVerbs.c.
 */
#include "Indy/indyScripts.h"
#include "Indy/indyAudio.h"
#include "Indy/indyPlayer.h"
#include "Indy/indyWorld.h"

#include "AI/sithAIClass.h"
#include "Cog/sithCog.h"
#include "Cog/sithCogParse.h"
#include "Engine/sithPuppet.h"
#include "General/stdHashtbl.h"
#include "General/stdString.h"
#include "World/sithModel.h"
#include "World/sithTemplate.h"
#include "World/sithWorld.h"
#include "stdPlatform.h"
#include "jk.h"

#define OJ_INDY_LOCAL (1) // a value that only the script itself knows, see sithCogParse_ParseSymbolRef
#define OJ_INDY_FIRST_SCRIPT_MARK (16) // the engine knows those before it

static int ojIndyScripts_bReady;

typedef struct { char text[SITHCOG_SYMBOL_REF_TEXT]; } ojIndyScripts_Text;
static char* ojIndyScripts_Lower(ojIndyScripts_Text* pOut, const char* pName)
{
    stdString_SafeStrCopy(pOut->text, pName, sizeof(pOut->text));
    stdString_CStrToLower(pOut->text);
    return pOut->text;
}

static sithCog* ojIndyScripts_Load(const char* pName)
{
    ojIndyScripts_Text name;
    ojIndyScripts_Lower(&name, pName);
    sithCog* pCog = sithCog_Load(name.text);
    if (!pCog)
        stdPlatform_Printf("OpenJedaii Indy: cannot read the script `%s`.\n", name.text);
    return pCog;
}

const char* ojIndyScripts_Add(SithWorld* pWorld, const ojIndyObjects* pObjects)
{
    ojIndyThingReader reader;
    ojIndyThing source;
    uint32_t instances = pObjects->cogs.count; // one needs over 2 MB, so there are no spare ones
    ojIndy_ReadThings(&pObjects->templates, &reader);
    while (ojIndy_NextThing(&reader, &source))
        instances += source.script[0] != 0;
    if (!instances)
        return NULL;
    if (!sithCog_AllocWorldCogScripts(pWorld, (int)(pObjects->scripts.count + instances)) || !sithCog_AllocWorldCogs(pWorld, (int)instances))
        return "out of memory for the scripts";
    for (uint32_t i = 0; i < pObjects->cogs.count; i++)
    {
        if (!ojIndyScripts_Load(ojIndy_GetName(&pObjects->cogs, i)))
        {
            stdPlatform_Printf("OpenJedaii Indy: so none of this level's scripts run.\n");
            sithCog_FreeWorldCogs(pWorld);
            return NULL;
        }
    }
    return NULL;
}

sithCog* ojIndyScripts_ForTemplate(const char* pName)
{
    return pName[0] && sithWorld_g_pLastLoadedWorld->aCogs ? ojIndyScripts_Load(pName) : NULL;
}

// ---- whether they can run ----

// How many numbers follow an instruction.
static int ojIndyScripts_Operands(int32_t instruction)
{
    switch (instruction)
    {
    case COG_OPCODE_PUSHINT:
    case COG_OPCODE_PUSHFLOAT:
    case COG_OPCODE_PUSHSYMBOL:
    case COG_OPCODE_GOFALSE:
    case COG_OPCODE_GOTRUE:
    case COG_OPCODE_GO:
    case COG_OPCODE_CALL:
        return 1;
    case COG_OPCODE_PUSHVECTOR:
        return 3;
    default:
        return 0;
    }
}

// Says which commands of a script the engine doesn't know, each once. Their names go into aSeen.
static int ojIndyScripts_CountUnknown(const SithCogScript* pScript, const char** aSeen, int numSeen, int most)
{
    const int32_t* pCode = pScript->pCode;
    for (uint32_t i = 0; i + 2 < (uint32_t)pScript->codeSize; i += 1 + ojIndyScripts_Operands(pCode[i]))
    {
        // A command's name comes last, after everything that goes with it.
        if (pCode[i] != COG_OPCODE_PUSHSYMBOL || pCode[i + 2] != COG_OPCODE_CALLFUNC)
            continue;
        const SithCogSymbol* pSymbol = sithCogParse_GetSymbolByID(pScript->pSymbolTable, (unsigned int)pCode[i + 1]);
        if (!pSymbol || (pSymbol->val.type == SITHCOG_VALUE_POINTER && pSymbol->val.dataAsFunc))
            continue;
        int seen = 0;
        while (seen < numSeen && _strcmp(aSeen[seen], pSymbol->pName))
            seen++;
        if (seen < numSeen || numSeen == most)
            continue;
        aSeen[numSeen++] = pSymbol->pName;
        stdPlatform_Printf("%s `%s`", numSeen == 1 ? "OpenJedaii Indy: this level's scripts stay off. The engine doesn't know" : ",", pSymbol->pName);
    }
    return numSeen;
}

int ojIndyScripts_AreReady(void)
{
    return ojIndyScripts_bReady;
}

static void ojIndyScripts_Remove(SithWorld* pWorld)
{
    for (int i = 0; i < (int)pWorld->numThingTemplates; i++)
        pWorld->aThingTemplates[i].pCog = NULL;
    sithCog_FreeWorldCogs(pWorld);
}

void ojIndyScripts_Check(void)
{
    SithWorld* const apWorlds[] = {sithWorld_g_pStaticWorld, sithWorld_g_pLastLoadedWorld};
    const char* aSeen[64];
    int numSeen = 0;
    for (int i = 0; i < 2 && apWorlds[1]->numCogs; i++)
    {
        for (int k = 0; apWorlds[i] && k < (int)apWorlds[i]->numCogScripts; k++)
            numSeen = ojIndyScripts_CountUnknown(&apWorlds[i]->aCogScripts[k], aSeen, numSeen, (int)(sizeof(aSeen) / sizeof(aSeen[0])));
    }
    if (numSeen)
        stdPlatform_Printf(" yet.\n");
    ojIndyScripts_bReady = apWorlds[1]->numCogs && !numSeen;
    for (int i = 0; i < 2 && !ojIndyScripts_bReady; i++)
    {
        if (apWorlds[i])
            ojIndyScripts_Remove(apWorlds[i]);
    }
}

// ---- what the level hands to a script ----

// Scripts name things by their number in this engine's lists, and -1 is none. Models are read if nobody has yet.
static int ojIndyScripts_Number(int type, const char* pText)
{
    ojIndyScripts_Text name;
    ojIndyScripts_Lower(&name, pText);
    switch (type)
    {
    case SITHCOG_SYM_REF_TEMPLATE:
    {
        const SithThing* pTemplate = sithTemplate_GetTemplate(name.text);
        return pTemplate ? pTemplate->idx : -1;
    }
    case SITHCOG_SYM_REF_KEYFRAME:
    {
        const rdKeyframe* pKey = (const rdKeyframe*)stdHashtbl_Find(sithPuppet_pKeyHashtable, name.text);
        return pKey ? pKey->id : -1;
    }
    case SITHCOG_SYM_REF_SOUND:
    {
        const sithSound* pSound = ojIndyAudio_Find(name.text);
        return pSound ? pSound->id : -1;
    }
    case SITHCOG_SYM_REF_MATERIAL:
    {
        const rdMaterial* pMaterial = ojIndyWorld_FindMaterial(name.text, 0, 0);
        return pMaterial ? (int)pMaterial->id : -1;
    }
    case SITHCOG_SYM_REF_MODEL:
    {
        const rdModel3* pModel = sithModel_Load(name.text, 1);
        return pModel ? pModel->id : -1;
    }
    case SITHCOG_SYM_REF_AICLASS:
    {
        const SithAIClass* pClass = sithAIClass_Load(name.text);
        return pClass ? pClass->index : -1;
    }
    default: // objects, rooms, surfaces, scripts and plain numbers
        return _atoi(name.text);
    }
}

static void ojIndyScripts_SetValue(SithCogSymbol* pSymbol, const SithCogSymbolRef* pRef, const char* pText)
{
    float x, y, z;
    switch (pRef->type)
    {
    case SITHCOG_SYM_REF_FLEX:
        pSymbol->val.type = SITHCOG_VALUE_FLOAT;
        pSymbol->val.dataAsFloat[0] = (cog_flex_t)_atof(pText);
        return;
    case SITHCOG_SYM_REF_VECTOR:
        pSymbol->val.type = SITHCOG_VALUE_VECTOR;
        if (_sscanf(pText, "(%f/%f/%f)", &x, &y, &z) != 3)
            x = y = z = 0.0f;
        pSymbol->val.dataAsFloat[0] = x;
        pSymbol->val.dataAsFloat[1] = y;
        pSymbol->val.dataAsFloat[2] = z;
        return;
    default:
        pSymbol->val.type = SITHCOG_VALUE_INT;
        pSymbol->val.data[0] = ojIndyScripts_Number(pRef->type, pText);
    }
}

// pNext is where this instance's values are in the level's list, or NULL if the level says nothing about it.
static void ojIndyScripts_LinkOne(sithCog* pCog, const ojIndyNames* pValues, uint32_t* pNext)
{
    SithCogScript* pScript = pCog->pScript;
    for (uint32_t i = 0; i < pScript->numSymbolRefs; i++)
    {
        SithCogSymbolRef* pRef = &pScript->aSymRefs[i];
        SithCogSymbol* pSymbol = &pCog->pSymbolTable->aSymbols[pRef->hash];
        const int bLocal = (pRef->flags & OJ_INDY_LOCAL) != 0;
        const char* pText = pRef->value;
        if (!bLocal && pNext && *pNext < pValues->count)
            pText = ojIndy_GetName(pValues, (*pNext)++);
        if (pText[0])
            ojIndyScripts_SetValue(pSymbol, pRef, pText);
        if (!bLocal && pNext)
            sithCog_LinkCog(pCog, pRef, pSymbol);
    }
}

void ojIndyScripts_Link(const ojIndyObjects* pObjects)
{
    SithWorld* pShared = sithWorld_g_pStaticWorld;
    SithWorld* pWorld = sithWorld_g_pCurrentWorld;
    for (int i = 0; pShared && i < (int)pShared->numCogs; i++)
        ojIndyScripts_LinkOne(&pShared->aCogs[i], NULL, NULL);

    uint32_t next = 0;
    for (int i = 0; i < (int)pWorld->numCogs; i++)
        ojIndyScripts_LinkOne(&pWorld->aCogs[i], &pObjects->cogValues, (uint32_t)i < pObjects->cogs.count ? &next : NULL);
    if (next != pObjects->cogValues.count)
        stdPlatform_Printf("OpenJedaii Indy: the scripts take %u of the level's %u values.\n", next, pObjects->cogValues.count);
}

int ojIndyScripts_HandleMark(SithThing* pThing, uint32_t mark)
{
    const int bAll = pThing == ojIndyPlayer_GetThing() && ojIndyPlayer_HandleMark(mark);
    if (mark < OJ_INDY_FIRST_SCRIPT_MARK)
        return bAll;
    sithCog_ThingSendMessageEx(pThing, NULL, SITH_MESSAGE_INDY_CALLBACK, 0.0, (cog_flex_t)mark, 0.0, 0.0);
    return 1;
}

void ojIndyScripts_Close(void)
{
    ojIndyScripts_bReady = 0;
}

void ojIndyScripts_Start(void)
{
    SithWorld* pWorld = sithWorld_g_pCurrentWorld;
    sithCog_BroadcastMessage(SITH_MESSAGE_STARTUP, 0, 0, 0, 0);
    for (int i = 0; i < (int)pWorld->numThingsLoaded; i++)
    {
        const SithThing* pThing = &pWorld->aThings[i];
        if (pThing->type && pThing->pCog)
            sithCog_SendMessage(pThing->pCog, SITH_MESSAGE_CREATED, SENDERTYPE_THING, pThing->idx, 0, 0, 0);
    }
}
