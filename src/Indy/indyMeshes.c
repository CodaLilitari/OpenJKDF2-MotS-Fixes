/*
 * OpenJedaii. What somebody in an Infernal Machine level wears or holds.
 */
#include "Indy/indyMeshes.h"
#include "Indy/indyThings.h"

#include "Engine/rdPuppet.h"
#include "Primitives/rdModel3.h"
#include "Primitives/rdVector.h"
#include "World/sithWorld.h"
#include "stdPlatform.h"
#include "jk.h"

typedef enum ojIndySwapKind
{
    OJ_INDY_SWAP_WORN,    // by a script, which has its number
    OJ_INDY_SWAP_HOLSTER, // the number is the place on the belt
    OJ_INDY_SWAP_FACE,    // before everything else, as long as he talks
} ojIndySwapKind;

typedef struct ojIndySwap
{
    ojIndySwapKind kind;
    int number;
    ojIndyRef thing;
    int mesh;
    int part;
    rdModel3* apModels[4]; // more than one for faces only
    int face;
} ojIndySwap;

#define OJ_INDY_MAX_SWAPS (512)
static ojIndySwap ojIndyMeshes_aSwaps[OJ_INDY_MAX_SWAPS]; // the older ones first
static int ojIndyMeshes_numSwaps;
static int ojIndyMeshes_nextNumber = 1;

static int ojIndyMeshes_IsOf(const ojIndySwap* pSwap, const SithThing* pThing)
{
    return pSwap->thing.place == (int32_t)pThing->idx + 1 && pSwap->thing.signature == (int32_t)pThing->signature;
}

static rdMesh* ojIndyMeshes_Get(const rdThing* pRdThing, int mesh, rdMesh* pOwn)
{
    const SithThing* pThing = pRdThing->pThing;
    rdMesh* pMesh = pOwn;
    for (int i = 0; pThing && i < ojIndyMeshes_numSwaps; i++)
    {
        const ojIndySwap* pSwap = &ojIndyMeshes_aSwaps[i];
        if (pSwap->mesh != mesh || !ojIndyMeshes_IsOf(pSwap, pThing) || (pSwap->kind == OJ_INDY_SWAP_FACE && pSwap->face < 0))
            continue;
        const rdModel3* pModel = pSwap->apModels[pSwap->kind == OJ_INDY_SWAP_FACE ? pSwap->face : 0];
        if (pModel && pModel->numGeos && pSwap->part < pModel->aGeos[0].numMeshes)
            pMesh = &pModel->aGeos[0].aMeshes[pSwap->part];
        if (pModel && pSwap->kind == OJ_INDY_SWAP_FACE)
            break;
    }
    return pMesh;
}

static void ojIndyMeshes_Remove(int i)
{
    ojIndyMeshes_numSwaps--;
    memmove(&ojIndyMeshes_aSwaps[i], &ojIndyMeshes_aSwaps[i + 1], sizeof(ojIndySwap) * (ojIndyMeshes_numSwaps - i));
    if (!ojIndyMeshes_numSwaps)
        rdModel3_pfGetMesh = NULL;
}

// Faces stay at the front, so that ojIndyMeshes_Get finds them first.
static ojIndySwap* ojIndyMeshes_Add(ojIndySwapKind kind, const SithThing* pThing, int mesh)
{
    for (int i = ojIndyMeshes_numSwaps - 1; i >= 0; i--)
    {
        if (!ojIndyThings_Recall(ojIndyMeshes_aSwaps[i].thing))
            ojIndyMeshes_Remove(i); // he is gone
    }
    if (ojIndyMeshes_numSwaps == OJ_INDY_MAX_SWAPS)
        ojIndyMeshes_Remove(0);

    ojIndySwap* pSwap = &ojIndyMeshes_aSwaps[ojIndyMeshes_numSwaps];
    if (kind == OJ_INDY_SWAP_FACE)
    {
        memmove(ojIndyMeshes_aSwaps + 1, ojIndyMeshes_aSwaps, sizeof(ojIndySwap) * ojIndyMeshes_numSwaps);
        pSwap = ojIndyMeshes_aSwaps;
    }
    ojIndyMeshes_numSwaps++;
    _memset(pSwap, 0, sizeof(*pSwap));
    pSwap->kind = kind;
    pSwap->thing = ojIndyThings_Remember(pThing);
    pSwap->mesh = mesh;
    rdModel3_pfGetMesh = ojIndyMeshes_Get;
    return pSwap;
}

void ojIndyMeshes_Close(void)
{
    ojIndyMeshes_numSwaps = 0;
    ojIndyMeshes_nextNumber = 1;
    rdModel3_pfGetMesh = NULL;
}

int ojIndyMeshes_FindJoint(const SithThing* pThing, const char* pName)
{
    const rdModel3* pModel = pThing->renderData.type == RD_THING_MODEL3 ? pThing->renderData.model3 : NULL;
    for (int i = 0; pModel && i < (int)pModel->numHNodes; i++)
    {
        if (!__strcmpi(pModel->aHierarchyNodes[i].name, pName))
            return i;
    }
    return -1;
}

int ojIndyMeshes_Find(const SithThing* pThing, const char* pName)
{
    const int joint = ojIndyMeshes_FindJoint(pThing, pName);
    return joint < 0 ? -1 : pThing->renderData.model3->aHierarchyNodes[joint].meshIdx;
}

int ojIndyMeshes_GetJointOf(const SithThing* pThing, int mesh)
{
    const rdModel3* pModel = pThing->renderData.type == RD_THING_MODEL3 ? pThing->renderData.model3 : NULL;
    for (int i = 0; pModel && mesh >= 0 && i < (int)pModel->numHNodes; i++)
    {
        if (pModel->aHierarchyNodes[i].meshIdx == mesh)
            return i;
    }
    return -1;
}

int ojIndyMeshes_GetJoint(SithThing* pThing, int joint, rdMatrix34* pOut)
{
    rdThing* pShown = &pThing->renderData;
    if (pShown->type != RD_THING_MODEL3 || !pShown->paJointMatrices || joint < 0 || joint >= (int)pShown->model3->numHNodes)
        return 0;
    pThing->orient.scale = pThing->position;
    rdPuppet_BuildJointMatrices(pShown, &pThing->orient);
    rdVector_Zero3(&pThing->orient.scale);
    *pOut = pShown->paJointMatrices[joint];
    return 1;
}

int ojIndyMeshes_Wear(SithThing* pThing, int mesh, rdModel3* pModel, int part)
{
    if (!pModel || mesh < 0 || part < 0)
        return -1;
    ojIndySwap* pSwap = ojIndyMeshes_Add(OJ_INDY_SWAP_WORN, pThing, mesh);
    pSwap->number = ojIndyMeshes_nextNumber++;
    pSwap->part = part;
    pSwap->apModels[0] = pModel;
    return pSwap->number;
}

void ojIndyMeshes_TakeOff(SithThing* pThing, int number)
{
    for (int i = ojIndyMeshes_numSwaps - 1; i >= 0; i--)
    {
        const ojIndySwap* pSwap = &ojIndyMeshes_aSwaps[i];
        if (pSwap->kind == OJ_INDY_SWAP_WORN && ojIndyMeshes_IsOf(pSwap, pThing)
            && (number == OJ_INDY_ALL_MESHES || pSwap->number == number))
            ojIndyMeshes_Remove(i);
    }
}

void ojIndyMeshes_SetHolster(SithThing* pThing, int holster, int mesh, rdModel3* pModel)
{
    for (int i = ojIndyMeshes_numSwaps - 1; i >= 0; i--)
    {
        const ojIndySwap* pSwap = &ojIndyMeshes_aSwaps[i];
        if (pSwap->kind == OJ_INDY_SWAP_HOLSTER && ojIndyMeshes_IsOf(pSwap, pThing) && pSwap->number == holster)
            ojIndyMeshes_Remove(i);
    }
    if (!pModel || mesh < 0)
        return;
    ojIndySwap* pSwap = ojIndyMeshes_Add(OJ_INDY_SWAP_HOLSTER, pThing, mesh);
    pSwap->number = holster;
    pSwap->apModels[0] = pModel;
}

void ojIndyMeshes_CopyHolsters(const SithThing* pFrom, SithThing* pTo)
{
    rdModel3* apModels[OJ_INDY_HOLSTERS] = {0};
    int aMeshes[OJ_INDY_HOLSTERS] = {0};
    for (int i = 0; i < ojIndyMeshes_numSwaps; i++)
    {
        const ojIndySwap* pSwap = &ojIndyMeshes_aSwaps[i];
        if (pSwap->kind == OJ_INDY_SWAP_HOLSTER && ojIndyMeshes_IsOf(pSwap, pFrom) && pSwap->number < OJ_INDY_HOLSTERS)
        {
            apModels[pSwap->number] = pSwap->apModels[0];
            aMeshes[pSwap->number] = pSwap->mesh;
        }
    }
    for (int i = 0; i < OJ_INDY_HOLSTERS; i++)
        ojIndyMeshes_SetHolster(pTo, i, aMeshes[i], apModels[i]);
}

static ojIndySwap* ojIndyMeshes_FindFaces(const SithThing* pThing)
{
    for (int i = 0; i < ojIndyMeshes_numSwaps && ojIndyMeshes_aSwaps[i].kind == OJ_INDY_SWAP_FACE; i++)
    {
        if (ojIndyMeshes_IsOf(&ojIndyMeshes_aSwaps[i], pThing))
            return &ojIndyMeshes_aSwaps[i];
    }
    return NULL;
}

void ojIndyMeshes_SetFaces(SithThing* pThing, int mesh, rdModel3* const apFaces[4])
{
    if (mesh < 0)
        return;
    ojIndySwap* pSwap = ojIndyMeshes_FindFaces(pThing);
    if (!pSwap)
    {
        pSwap = ojIndyMeshes_Add(OJ_INDY_SWAP_FACE, pThing, mesh);
        pSwap->face = -1;
    }
    pSwap->mesh = mesh;
    for (int i = 0; i < 4; i++)
        pSwap->apModels[i] = apFaces[i];
}

void ojIndyMeshes_SetFace(SithThing* pThing, int face)
{
    ojIndySwap* pSwap = ojIndyMeshes_FindFaces(pThing);
    if (pSwap)
        pSwap->face = face;
}
