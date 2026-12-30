/*
 * OpenJedaii. Puts what stands in an Infernal Machine level into the engine's own world.
 *
 * Models, sprites and animation classes are the same kinds of text files as Jedi Knight's, so the engine's own
 * loaders read them. Animations, templates and objects are in the level's file. Templates have the same meaning
 * there, down to the numbers of Kyle's and Indy's physics.
 */
#include "Indy/indyThings.h"

#include "Engine/rdKeyframe.h"
#include "Engine/rdPuppet.h"
#include "Engine/rdThing.h"
#include "Engine/rdroid.h"
#include "Engine/sithAnimClass.h"
#include "Engine/sithKeyFrame.h"
#include "Engine/sithPuppet.h"
#include "General/stdHashtbl.h"
#include "General/stdString.h"
#include "Primitives/rdMatrix.h"
#include "Primitives/rdVector.h"
#include "World/sithModel.h"
#include "World/sithSprite.h"
#include "World/sithTemplate.h"
#include "World/sithThing.h"
#include "World/sithWorld.h"
#include "stdPlatform.h"
#include "jk.h"

extern int sithThing_bInitted2; // the signature of the next object

// Flags that mean the same as in Jedi Knight. The others say what Indy can do with an object, or tell a script about
// something, and there are none yet.
#define OJ_INDY_THING_FLAGS (SITH_TF_10 | SITH_TF_STANDABLE | SITH_TF_80 | SITH_TF_DISABLED | SITH_TF_METAL | SITH_TF_EARTH | SITH_TF_WATER)

// The loaders know names in small letters only.
typedef struct { char text[64]; } ojIndyThings_Name;
static char* ojIndyThings_Lower(ojIndyThings_Name* pOut, const char* pName)
{
    stdString_SafeStrCopy(pOut->text, pName, sizeof(pOut->text));
    stdString_CStrToLower(pOut->text);
    return pOut->text;
}

static void ojIndyThings_AddKey(rdKeyframe* pKey, const ojIndyObjects* pObjects, const ojIndyKey* pSource, uint32_t node, uint32_t entry, int* pbFailed)
{
    pKey->flags = pSource->flags;
    pKey->type = pSource->type;
    pKey->fps = pSource->fps;
    pKey->numFrames = pSource->frames;
    // Its marks are left out. They have other numbers than Jedi Knight's, and there is no sound yet to be played at them.
    pKey->aNodes = (rdJoint*)RDROID_ALLOC(sizeof(rdJoint) * (pSource->joints + 1));
    if (!pKey->aNodes)
    {
        *pbFailed = 1;
        return;
    }
    _memset(pKey->aNodes, 0, sizeof(rdJoint) * (pSource->joints + 1));
    pKey->numJoints = pKey->numJoints2 = pSource->joints;

    for (uint32_t i = 0; i < pSource->nodes; i++)
    {
        ojIndyKeyNode source;
        ojIndy_GetKeyNode(pObjects, node + i, &source);
        rdJoint* pJoint = &pKey->aNodes[source.joint];
#ifdef SITH_DEBUG_STRUCT_NAMES
        stdString_SafeStrCopy(pJoint->aMeshName, source.name, sizeof(pJoint->aMeshName));
#endif
        pJoint->aEntries = (rdAnimEntry*)RDROID_ALLOC(sizeof(rdAnimEntry) * (source.entries + 1)); // one more, as rdKeyframe_LoadEntry
        if (!pJoint->aEntries)
        {
            *pbFailed = 1;
            return;
        }
        _memset(pJoint->aEntries, 0, sizeof(rdAnimEntry) * (source.entries + 1));
        pJoint->nodeNum = source.joint;
        pJoint->numEntries = source.entries;
        for (uint32_t k = 0; k < source.entries; k++, entry++)
        {
            ojIndyKeyEntry step;
            ojIndy_GetKeyEntry(pObjects, entry, &step);
            rdAnimEntry* pEntry = &pJoint->aEntries[k];
            pEntry->frameNum = step.frame;
            pEntry->flags = step.flags;
            rdVector_Set3(&pEntry->pos, step.position[0], step.position[1], step.position[2]);
            rdVector_Set3(&pEntry->orientation, step.turn[0], step.turn[1], step.turn[2]);
            rdVector_Set3(&pEntry->vel, step.move[0], step.move[1], step.move[2]);
            rdVector_Set3(&pEntry->angularVelocity, step.spin[0], step.spin[1], step.spin[2]);
        }
    }
}

static int ojIndyThings_AddKeys(SithWorld* pWorld, const ojIndyObjects* pObjects)
{
    if (!pObjects->keyCount)
        return 1;
    if (!sithKeyFrame_New(pWorld, pObjects->keyCount))
        return 0;

    uint32_t node = 0, entry = 0;
    int bFailed = 0;
    for (uint32_t i = 0; i < pObjects->keyCount && !bFailed; i++)
    {
        ojIndyKey source;
        ojIndyThings_Name name;
        ojIndy_GetKey(pObjects, i, &source);
        rdKeyframe* pKey = &pWorld->aKeyframes[i];
        rdKeyframe_NewEntry(pKey);
        ojIndyThings_Lower(&name, source.name);
#ifdef SITH_DEBUG_STRUCT_NAMES
        stdString_SafeStrCopy(pKey->name, name.text, sizeof(pKey->name));
#endif
        pKey->id = i | (pWorld->level_type_maybe & 1 ? 0x8000 : 0);
        ojIndyThings_AddKey(pKey, pObjects, &source, node, entry, &bFailed);
        for (uint32_t end = node + source.nodes; node < end; node++)
        {
            ojIndyKeyNode row;
            ojIndy_GetKeyNode(pObjects, node, &row);
            entry += row.entries;
        }
#ifdef SITH_DEBUG_STRUCT_NAMES
        stdHashtbl_Add(sithPuppet_pKeyHashtable, pKey->name, pKey);
#endif
        pWorld->numKeyframes = i + 1;
    }
    return !bFailed;
}

// Whatever can't be read stays away, and the rest of the level doesn't depend on it.
static int ojIndyThings_AddLooks(SithWorld* pWorld, const ojIndyObjects* pObjects)
{
    ojIndyThings_Name name;
    if (!sithModel_AllocWorldModels(pWorld, pObjects->models.count)
        || (pObjects->sprites.count && !sithSprite_AllocWorldSprites(pWorld, pObjects->sprites.count)))
        return 0;
    for (uint32_t i = 0; i < pObjects->models.count; i++)
    {
        if (!sithModel_Load(ojIndyThings_Lower(&name, ojIndy_GetName(&pObjects->models, i)), 1))
            stdPlatform_Printf("OpenJedaii Indy: cannot read the model `%s`.\n", name.text);
    }
    for (uint32_t i = 0; i < pObjects->sprites.count; i++)
    {
        if (!sithSprite_Load(ojIndyThings_Lower(&name, ojIndy_GetName(&pObjects->sprites, i))))
            stdPlatform_Printf("OpenJedaii Indy: cannot read the sprite `%s`.\n", name.text);
    }
    return 1;
}

static int ojIndyThings_AddPuppets(SithWorld* pWorld, const ojIndyObjects* pObjects)
{
    ojIndyThings_Name name;
    if (!pObjects->puppets.count)
        return 1;
    if (!sithAnimClass_New(pWorld, pObjects->puppets.count))
        return 0;
    for (uint32_t i = 0; i < pObjects->puppets.count; i++)
    {
        if (!sithAnimClass_LoadEntry(ojIndyThings_Lower(&name, ojIndy_GetName(&pObjects->puppets, i))))
            stdPlatform_Printf("OpenJedaii Indy: cannot read the animation class `%s`.\n", name.text);
    }
    return 1;
}

static uint32_t ojIndyThings_Type(uint32_t type)
{
    switch (type)
    {
    case OJ_INDY_THING_HINT: // Jedi Knight has no such objects, and these don't do anything here yet either
    case OJ_INDY_THING_SPRITE:
    case OJ_INDY_THING_POLYLINE:
        return SITH_THING_GHOST;
    default:
        return type;
    }
}

static void ojIndyThings_SetPhysics(SithPhysicsInfo* pPhysics, const ojIndyPhysics* pSource)
{
    pPhysics->flags = pSource->flags;
    pPhysics->mass = pSource->mass;
    pPhysics->height = pSource->height;
    pPhysics->airDrag = pSource->airDrag;
    pPhysics->surfDrag = pSource->surfaceDrag;
    pPhysics->staticDrag = pSource->staticDrag;
    pPhysics->maxRotationVelocity = pSource->maxSpin;
    pPhysics->maxVelocity = pSource->maxVelocity;
    pPhysics->orientSpeed = pSource->orientSpeed;
    pPhysics->buoyancy = pSource->buoyancy;
    rdVector_Set3(&pPhysics->angularVelocity, pSource->spin[0], pSource->spin[1], pSource->spin[2]);
    rdVector_Set3(&pPhysics->vel, pSource->velocity[0], pSource->velocity[1], pSource->velocity[2]);
}

static void ojIndyThings_SetActor(SithActorInfo* pActor, const ojIndyActor* pSource)
{
    pActor->health = pSource->health;
    pActor->maxHealth = pSource->maxHealth;
    pActor->maxThrust = pSource->maxThrust;
    pActor->maxRotVelocity = pSource->maxTurnThrust;
    pActor->jumpSpeed = pSource->jumpSpeed;
    rdVector_Set3(&pActor->eyeOffset, pSource->eyeOffset[0], pSource->eyeOffset[1], pSource->eyeOffset[2]);
    pActor->minHeadPitch = pSource->minHeadPitch;
    pActor->maxHeadPitch = pSource->maxHeadPitch;
}

static int ojIndyThings_SetLook(SithThing* pThing, uint32_t look, const char* pPicture)
{
    ojIndyThings_Name name;
    ojIndyThings_Lower(&name, pPicture);
    if (!name.text[0])
        return 1;
    if (look == OJ_INDY_LOOK_MODEL)
    {
        rdModel3* pModel = sithModel_Load(name.text, 1);
        return !pModel || rdThing_SetModel3(&pThing->renderData, pModel);
    }
    if (look == OJ_INDY_LOOK_SPRITE)
    {
        rdSprite* pSprite = sithSprite_Load(name.text);
        return !pSprite || rdThing_SetSprite3(&pThing->renderData, pSprite);
    }
    return 1;
}

static const char* ojIndyThings_AddTemplates(SithWorld* pWorld, const ojIndyObjects* pObjects)
{
    static const char* const pNoRoom = "out of memory for the templates";
    ojIndyThingReader reader;
    ojIndyThing source;
    if (!pObjects->templates.count)
        return NULL;
    if (!sithTemplate_AllocWorldTemplates(pWorld, pObjects->templates.count))
        return pNoRoom;

    ojIndy_ReadThings(&pObjects->templates, &reader);
    while (ojIndy_NextThing(&reader, &source))
    {
        ojIndyThings_Name name;
        SithThing* pTemplate = &pWorld->aThingTemplates[pWorld->numThingTemplates++];
        // A template that is based on another one leaves the names of a puppet that it took over from there empty.
        const SithThing* pBase = sithTemplate_GetTemplate(ojIndyThings_Lower(&name, source.base));
        pTemplate->type = ojIndyThings_Type(source.type);
        pTemplate->flags = source.flags & OJ_INDY_THING_FLAGS;
        pTemplate->moveType = source.move;
        pTemplate->collide = source.collide <= SITH_COLLIDE_FACE ? source.collide : SITH_COLLIDE_NONE;
        pTemplate->moveSize = source.moveSize;
        pTemplate->collideSize = source.collideSize;
        rdVector_Set3(&pTemplate->ownLight, source.light[0], source.light[1], source.light[2]);
        if (source.hasPhysics)
            ojIndyThings_SetPhysics(&pTemplate->physicsParams, &source.physics);
        if (source.isActor)
            ojIndyThings_SetActor(&pTemplate->actorParams, &source.actor);
        if (!ojIndyThings_SetLook(pTemplate, source.look, source.picture))
            return pNoRoom;
        ojIndyThings_Lower(&name, source.puppet);
        pTemplate->pPuppetClass = name.text[0] ? sithAnimClass_LoadEntry(name.text) : pBase ? pBase->pPuppetClass : NULL;
        if (pTemplate->pPuppetClass && !rdPuppet_New(&pTemplate->renderData))
            return pNoRoom;
#ifdef SITH_DEBUG_STRUCT_NAMES
        ojIndyThings_Lower(&name, source.name);
        stdString_SafeStrCopy(pTemplate->aName, name.text, sizeof(pTemplate->aName));
        stdHashtbl_Add(sithTemplate_pHashtable, pTemplate->aName, pTemplate);
#endif
    }
    return NULL;
}

// Boards in front of a camera that only a scene's script brings into view: black or white ones to fade with, and the
// first level's titles.
static int ojIndyThings_IsBoard(const SithThing* pTemplate)
{
    static const char* const aBoards[] = {"gen_fadeplate.3do", "cyn_plate_cl.3do", "cyn_plate_ij_b.3do"};
    for (int i = 0; pTemplate->renderData.type == RD_THING_MODEL3 && i < 3; i++)
    {
        if (!_strcmp(pTemplate->renderData.model3->filename, aBoards[i]))
            return 1;
    }
    return 0;
}

static const char* ojIndyThings_AddObjects(SithWorld* pWorld, const ojIndyObjects* pObjects)
{
    const uint32_t count = pObjects->things.count;
    ojIndyThingReader reader;
    ojIndyThing source;
    if (!count)
        return NULL;
    if (count >= SITH_MAX_THINGS)
        return "more objects than this engine can hold";
    pWorld->aThings = (SithThing*)SITH_ALLOC(sizeof(SithThing) * count);
    if (!pWorld->aThings)
        return "out of memory for the objects";
    _memset(pWorld->aThings, 0, sizeof(SithThing) * count);
    pWorld->numThingsLoaded = count;
    sithWorld_g_pCurrentWorld = pWorld; // the engine keeps its list of free places for this one
    sithThing_InitializeWorldThings();

    ojIndy_ReadThings(&pObjects->things, &reader);
    for (uint32_t i = 0; ojIndy_NextThing(&reader, &source); i++)
    {
        ojIndyThings_Name name;
        SithThing* pThing = &pWorld->aThings[i];
        if (source.type == OJ_INDY_THING_FREE)
            continue;
        SithThing* pTemplate = sithTemplate_GetTemplate(ojIndyThings_Lower(&name, source.name));
        if (!pTemplate || !pTemplate->type || source.sector < 0)
        {
            stdPlatform_Printf("OpenJedaii Indy: object %u (`%s`) has no %s and is left out.\n", i, name.text,
                               source.sector < 0 ? "room" : "template");
            continue;
        }
        sithThing_SetThingBasedOn(pThing, pTemplate);
        if (pThing->renderData.type != RD_THING_MODEL3)
            pThing->pPuppetClass = NULL; // nothing that could move
        pThing->flags = source.flags & OJ_INDY_THING_FLAGS;
        rdVector_Set3(&pThing->ownLight, source.light[0], source.light[1], source.light[2]);
        if (ojIndyThings_IsBoard(pTemplate))
            pThing->flags |= SITH_TF_DISABLED;
        if (source.frameCount && pThing->moveType == SITH_MT_PATH)
        {
            pThing->trackParams.aFrames = (SithPathFrame*)SITH_ALLOC(sizeof(SithPathFrame) * source.frameCount);
            if (!pThing->trackParams.aFrames)
                return "out of memory for the objects";
            pThing->trackParams.sizeFrames = pThing->trackParams.loadedFrames = source.frameCount;
            for (uint32_t k = 0; k < source.frameCount; k++)
            {
                float position[3], turn[3];
                ojIndy_GetFrame(&source, k, position, turn);
                rdVector_Set3(&pThing->trackParams.aFrames[k].pos, position[0], position[1], position[2]);
                rdVector_Set3(&pThing->trackParams.aFrames[k].rot, turn[0], turn[1], turn[2]);
            }
        }
        rdVector3 position, turn;
        rdMatrix34 orient;
        rdVector_Set3(&position, source.position[0], source.position[1], source.position[2]);
        rdVector_Set3(&turn, source.turn[0], source.turn[1], source.turn[2]);
        rdMatrix_BuildRotate34(&orient, &turn);
        sithThing_SetPositionAndOrient(pThing, &position, &orient);
        sithThing_EnterSector(pThing, &pWorld->aSectors[source.sector], 1, 1);
        sithThing_Initialize(pThing);
        pThing->signature = sithThing_bInitted2++;
        pThing->guid = pThing->idx;
    }
    sithThing_LoadPostProcess();
    return NULL;
}

const char* ojIndyThings_Add(SithWorld* pWorld, const ojIndyObjects* pObjects)
{
    sithWorld_g_pLastLoadedWorld = pWorld;
    if (!ojIndyThings_AddLooks(pWorld, pObjects))
        return "out of memory for the models";
    if (!ojIndyThings_AddKeys(pWorld, pObjects) || !ojIndyThings_AddPuppets(pWorld, pObjects))
        return "out of memory for the animations";
    const char* pError = ojIndyThings_AddTemplates(pWorld, pObjects);
    return pError ? pError : ojIndyThings_AddObjects(pWorld, pObjects);
}

void ojIndyThings_Wear(SithThing* pThing, const char* pMesh, const char* pModel)
{
    ojIndyThings_Name name;
    rdModel3* pPart = sithModel_Load(ojIndyThings_Lower(&name, pModel), 1);
    rdModel3* pWhole = pThing->renderData.type == RD_THING_MODEL3 ? pThing->renderData.model3 : NULL;
    if (!pWhole || !pPart || pWhole == pPart || !pWhole->numGeos || !pPart->numGeos || pPart->aGeos[0].numMeshes != 1)
        return;
    for (int i = 0; i < (int)pWhole->numHNodes; i++)
    {
        const int mesh = pWhole->aHierarchyNodes[i].meshIdx;
        if (__strcmpi(pWhole->aHierarchyNodes[i].name, pMesh) || mesh < 0 || mesh >= pWhole->aGeos[0].numMeshes)
            continue;
        // They change places, so that each is freed once. A mesh keeps to its number.
        rdMesh* pOld = &pWhole->aGeos[0].aMeshes[mesh];
        rdMesh* pNew = &pPart->aGeos[0].aMeshes[0];
        const rdMesh worn = *pNew;
        *pNew = *pOld;
        *pOld = worn;
        pNew->mesh_num = 0;
        pOld->mesh_num = mesh;
        return;
    }
}

void ojIndyThings_Advance(flex_t seconds, const SithThing* pBut)
{
    SithWorld* pWorld = sithWorld_g_pCurrentWorld;
    for (int i = 0; i <= pWorld->numThings; i++)
    {
        SithThing* pThing = &pWorld->aThings[i];
        if (pThing->type && pThing != pBut && !(pThing->flags & (SITH_TF_DISABLED | SITH_TF_DESTROYED)))
            sithPuppet_UpdatePuppet(pThing, seconds);
    }
}
