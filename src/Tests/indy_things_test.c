/* What the engine gets from the objects of an Infernal Machine level, see run_indy_world_test.py. The reader and the
 * code that places the objects are the real files. The engine's loaders have stand-ins that note what they are asked.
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
#include "World/sithModel.h"
#include "World/sithSprite.h"
#include "World/sithTemplate.h"
#include "World/sithThing.h"
#include "World/sithWorld.h"
#include "stdPlatform.h"

#include "indy_objects_file.h"
#include <ctype.h>
#include <strings.h>

// ---- stand-ins for the rest of the engine ----

int32_t Main_bIndy = 1;
int sithThing_bInitted2 = 7;

static int allocations, failing = -1, noRoom;
static void* test_alloc(uint32_t size)
{
    if (allocations++ == failing)
        return NULL;
    void* p = malloc(size);
    memset(p, 0xcd, size); // nothing may count on empty memory
    return p;
}
static HostServices services;

void* _memset(void* p, int value, size_t size) { return memset(p, value, size); }
int _strcmp(const char* a, const char* b) { return strcmp(a, b); }
int __strcmpi(const char* a, const char* b) { return strcasecmp(a, b); }
char __tolower(char c) { return (char)tolower((unsigned char)c); }
char* _strncpy(char* to, const char* from, size_t size) { return strncpy(to, from, size); }
int stdPlatform_Printf(const char* pFormat, ...) { return 0; }

/* Everything that is loaded, by name. */
static struct { char name[64]; void* p; int bGone; } aLoaded[32];
static int loaded;
static void* load(const char* pName, size_t size)
{
    int i = 0;
    while (i < loaded && strcmp(aLoaded[i].name, pName)) i++;
    if (i == loaded)
    {
        CHECK(loaded < 32 && strlen(pName) < 64);
        strcpy(aLoaded[loaded++].name, pName);
        aLoaded[i].p = calloc(1, size);
    }
    return aLoaded[i].bGone ? NULL : aLoaded[i].p;
}
static void* find(const char* pName)
{
    for (int i = 0; i < loaded; i++)
        if (!strcmp(aLoaded[i].name, pName)) return aLoaded[i].p;
    return NULL;
}
int sithModel_AllocWorldModels(SithWorld* pWorld, int size) { return noRoom != 1; }
rdModel3* sithModel_Load(const char* pName, int bSkipDefault)
{
    CHECK(bSkipDefault); // no other model in the place of one that isn't there
    rdModel3* p = load(pName, sizeof(rdModel3));
    if (p) strcpy(p->filename, pName);
    return p;
}
int sithSprite_AllocWorldSprites(SithWorld* pWorld, int size) { CHECK(size > 0); return noRoom != 2; }
rdSprite* sithSprite_Load(char* pName) { return load(pName, sizeof(rdSprite)); }
int sithAnimClass_New(SithWorld* pWorld, int size) { return noRoom != 3; }
SithPuppetClass* sithAnimClass_LoadEntry(char* pName) { return load(pName, sizeof(SithPuppetClass)); }
static rdKeyframe aKeys[4];
int sithKeyFrame_New(SithWorld* pWorld, int size) { pWorld->aKeyframes = aKeys; return size <= 4 && noRoom != 4; }
void rdKeyframe_NewEntry(rdKeyframe* p) { memset(p, 0, sizeof(*p)); }
int rdThing_SetModel3(rdThing* p, rdModel3* pModel) { p->type = RD_THING_MODEL3; p->model3 = pModel; return 1; }
int rdThing_SetSprite3(rdThing* p, rdSprite* pSprite) { p->type = RD_THING_SPRITE3; p->sprite3 = pSprite; return 1; }
static int puppets;
rdPuppet* rdPuppet_New(rdThing* p) { static rdPuppet puppet; ++puppets; return p->puppet = &puppet; }

int stdHashtbl_Add(tHashTable* pTable, const char* pName, void* pData) { CHECK(pName && pData); return 1; }
static SithThing aTemplates[16];
int sithTemplate_AllocWorldTemplates(SithWorld* pWorld, unsigned int size)
{
    memset(aTemplates, 0, sizeof(aTemplates));
    pWorld->aThingTemplates = aTemplates;
    pWorld->numThingTemplates = 0;
    return size <= 16 && noRoom != 5;
}
SithThing* sithTemplate_GetTemplate(const char* pName)
{
    for (int i = 0; i < 16; i++)
        if (aTemplates[i].aName[0] && !strcmp(aTemplates[i].aName, pName)) return &aTemplates[i];
    return NULL;
}

void sithThing_InitializeWorldThings(void)
{
    CHECK(sithWorld_g_pCurrentWorld);
    for (int i = 0; i < sithWorld_g_pCurrentWorld->numThingsLoaded; i++) sithWorld_g_pCurrentWorld->aThings[i].idx = i;
}
SithThing* sithThing_SetThingBasedOn(SithThing* pThing, SithThing* pTemplate)
{
    const int idx = pThing->idx;
    *pThing = *pTemplate;
    pThing->idx = idx;
    return pThing;
}
void sithThing_SetPositionAndOrient(SithThing* pThing, rdVector3* pPos, rdMatrix34* pOrient) { pThing->position = *pPos; pThing->orient = *pOrient; }
void sithThing_EnterSector(SithThing* pThing, SithSector* pSector, int bQuiet, int bNoNotify) { CHECK(bQuiet && bNoNotify); pThing->sector = pSector; }
void sithThing_Initialize(SithThing* pThing) { CHECK(pThing->sector); }
static int finished;
void sithThing_LoadPostProcess(void) { ++finished; }
static int moved;
void sithPuppet_UpdatePuppet(SithThing* pThing, flex_t seconds) { CHECK(seconds == 0.5); moved += 1 << pThing->idx; }

// ---- checks ----

static SithSector aSectors[2];
static SithWorld world;
static uint8_t* copy;

/* What the engine frees with a world. Anything else would be noticed at the end. */
static void forget(void)
{
    for (int i = 0; i < world.numKeyframes; i++)
    {
        for (uint32_t k = 0; aKeys[i].aNodes && k < aKeys[i].numJoints; k++) free(aKeys[i].aNodes[k].aEntries);
        free(aKeys[i].aNodes);
    }
    for (int i = 0; world.aThings && i < world.numThingsLoaded; i++)
        if (world.aThings[i].moveType == SITH_MT_PATH) free(world.aThings[i].trackParams.aFrames);
    free(world.aThings);
    memset(&world, 0, sizeof(world));
    while (loaded) free(aLoaded[--loaded].p);
    memset(aLoaded, 0, sizeof(aLoaded));
}

/* The objects of the file as it is now, from bytes that are gone afterwards. */
static const char* add(void)
{
    ojIndyObjects objects;
    free(copy);
    copy = malloc(level.bytes);
    memcpy(copy, file, level.bytes);
    CHECK(!ojIndy_OpenObjects(copy, level.bytes, &level, &objects));
    memset(&world, 0, sizeof(world));
    world.aSectors = aSectors;
    world.numThings = -1;
    puppets = finished = 0;
    sithWorld_g_pCurrentWorld = sithWorld_g_pLastLoadedWorld = NULL;
    const char* pError = ojIndyThings_Add(&world, &objects);
    memset(copy, 0xee, level.bytes);
    CHECK(sithWorld_g_pLastLoadedWorld == &world);
    return pError;
}

static void prepare(void)
{
    write();
    memcpy(file + at.models, "TENT.3do", 9); // the loaders know small letters only
    memcpy(file + at.templates + 568 * 2 + 216, "TENT.3do", 9);
    put(at.templates + 568 * 2 + 212, OJ_INDY_LOOK_MODEL);
    memcpy(file + at.templates + 568 * 6 + 216, "dust.spr", 9);
    put(at.templates + 568 * 6 + 212, OJ_INDY_LOOK_SPRITE);
    put(at.templates + 164, 0xffffffff); // of its flags only those that this engine knows
    put(at.things + 164, 0xffffffff & ~SITH_TF_DISABLED);
}

static void values(void)
{
    prepare();
    CHECK(!add());
    CHECK(find("tent.3do") && find("hat.3do") && find("dust.spr") && find("indy.pup") && find("indy.3do") && !find("TENT.3do"));

    CHECK(world.numKeyframes == 2 && !strcmp(aKeys[0].name, "walk.key") && aKeys[1].id == 1);
    CHECK(aKeys[0].type == 0xffff && aKeys[0].numFrames == 30 && aKeys[0].fps == 15.0 && aKeys[0].numJoints == 5 && !aKeys[0].numMarkers);
    CHECK(!strcmp(aKeys[0].aNodes[4].aMeshName, "a") && aKeys[0].aNodes[4].numEntries == 3 && aKeys[0].aNodes[4].nodeNum == 4);
    CHECK(aKeys[0].aNodes[0].numEntries == 1 && !aKeys[0].aNodes[1].numEntries && !aKeys[0].aNodes[1].aEntries);
    const rdAnimEntry* pStep = &aKeys[0].aNodes[4].aEntries[2];
    CHECK(pStep->frameNum == 12.5 && pStep->flags == 2 && pStep->pos.x == 200.0 && pStep->orientation.x == 203.0);
    CHECK(pStep->vel.z == 208.0 && pStep->angularVelocity.z == 211.0);
    CHECK(aKeys[1].aNodes[63].numEntries == 2 && aKeys[1].aNodes[63].aEntries[1].frameNum == 1.0);

    const SithThing* t = aTemplates;
    CHECK(world.numThingTemplates == 9 && !strcmp(t[0].aName, "_actor") && t[0].type == SITH_THING_ACTOR);
    CHECK(t[0].flags == (SITH_TF_10 | SITH_TF_STANDABLE | SITH_TF_80 | SITH_TF_DISABLED | SITH_TF_METAL | SITH_TF_EARTH | SITH_TF_WATER));
    CHECK(t[0].moveType == SITH_MT_PHYSICS && t[0].collide == SITH_COLLIDE_FACE && t[0].moveSize == 0.25 && t[0].collideSize == 0.5);
    CHECK((float)t[0].ownLight.y == 0.1f * 2.0f);
    CHECK(t[1].physicsParams.flags == 0x4a50 && t[1].physicsParams.mass == 1000.0 && t[1].physicsParams.height == 1001.0);
    CHECK(t[1].physicsParams.airDrag == 1002.0 && t[1].physicsParams.surfDrag == 1003.0 && t[1].physicsParams.staticDrag == 1004.0);
    CHECK(t[1].physicsParams.angularVelocity.x == 1005.0 && t[1].physicsParams.vel.x == 1008.0 && t[1].physicsParams.maxRotationVelocity == 1011.0);
    CHECK(t[1].physicsParams.maxVelocity == 1012.0 && t[1].physicsParams.orientSpeed == 1013.0 && t[1].physicsParams.buoyancy == 1014.0);
    CHECK(t[1].actorParams.health == 50.0 && t[1].actorParams.maxHealth == 51.0 && t[1].actorParams.maxThrust == 52.0);
    CHECK(t[1].actorParams.maxRotVelocity == 53.0 && t[1].actorParams.jumpSpeed == 56.0 && t[1].actorParams.eyeOffset.x == 57.0);
    CHECK(t[1].actorParams.minHeadPitch == 60.0 && t[1].actorParams.maxHeadPitch == 61.0);
    // He takes the animations of the template that he is based on. Nobody else has any.
    CHECK(t[0].pPuppetClass == find("indy.pup") && t[1].pPuppetClass == t[0].pPuppetClass && !t[2].pPuppetClass && puppets == 2);
    CHECK(t[1].renderData.model3 == find("indy.3do") && t[2].renderData.model3 == find("tent.3do") && t[6].renderData.sprite3 == find("dust.spr"));
    CHECK(t[3].type == SITH_THING_WEAPON && t[7].type == SITH_THING_GHOST && t[8].type == SITH_THING_GHOST);

    const SithThing* p = world.aThings;
    CHECK(sithWorld_g_pCurrentWorld == &world && finished == 1 && world.numThingsLoaded == 4);
    CHECK(p[0].type == SITH_THING_COG && p[0].sector == &aSectors[1] && p[0].position.x == 10.0 && p[0].position.z == 12.0);
    rdMatrix34 orient;
    rdVector3 turn = {13.0, 14.0, 15.0};
    rdMatrix_BuildRotate34(&orient, &turn);
    CHECK(!memcmp(&p[0].orient, &orient, sizeof(orient)) && p[0].flags == (aTemplates[0].flags & ~SITH_TF_DISABLED));
    CHECK(p[0].trackParams.loadedFrames == 1 && p[0].trackParams.sizeFrames == 1 && p[0].trackParams.aFrames[0].pos.y == 1.0);
    CHECK(p[0].trackParams.aFrames[0].rot.z == 5.0 && p[0].signature == 7 && p[0].guid == 0);
    CHECK(p[1].type == SITH_THING_PLAYER && p[1].sector == &aSectors[0] && p[1].pPuppetClass && p[1].signature == 8 && p[1].guid == 1);
    CHECK(!p[2].type && !p[3].type); // one has no room, the other is an empty place

    // Only those who are there and awake get new poses.
    world.numThings = 3;
    moved = 0;
    ojIndyThings_Advance(0.5, NULL);
    CHECK(moved == 3);
    world.aThings[0].flags |= SITH_TF_DISABLED;
    moved = 0;
    ojIndyThings_Advance(0.5, NULL);
    CHECK(moved == 2);
    moved = 0;
    ojIndyThings_Advance(0.5, &world.aThings[1]);
    CHECK(!moved);
    forget();
}

/* A model or an animation class that can't be read, and objects that aren't meant to be seen yet. */
static void gaps(void)
{
    prepare();
    memcpy(file + at.templates + 568 * 2 + 216, "gen_FadePlate.3do", 18);
    CHECK(!add());
    CHECK(world.aThings[0].flags & SITH_TF_DISABLED); // a board to darken the picture with
    forget();

    prepare();
    load("tent.3do", sizeof(rdModel3));
    load("indy.3do", sizeof(rdModel3));
    aLoaded[0].bGone = aLoaded[1].bGone = 1;
    CHECK(!add());
    CHECK(world.aThings[0].type == SITH_THING_COG && world.aThings[0].renderData.type != RD_THING_MODEL3);
    CHECK(world.aThings[1].type == SITH_THING_PLAYER && !world.aThings[1].pPuppetClass); // nothing that could move
    forget();

    prepare();
    memcpy(file + at.things, "nobody", 7);
    memcpy(file + at.things + 64, "nobody", 7);
    CHECK(!add());
    CHECK(!world.aThings[0].type && world.aThings[1].type == SITH_THING_PLAYER);
    forget();
}

static void refusals(void)
{
    static const char* const aErrors[] = {"models", "models", "animations", "animations", "templates"};
    for (noRoom = 1; noRoom <= 5; noRoom++)
    {
        prepare();
        const char* pError = add();
        CHECK(pError && strstr(pError, aErrors[noRoom - 1]));
        forget();
    }
    noRoom = 0;
    prepare();
    allocations = 0;
    CHECK(!add());
    forget();
    const int needed = allocations;
    CHECK(needed == 7); // two lists of joints, three joints, the list of objects and one way
    for (failing = 0; failing < needed; failing++)
    {
        prepare();
        allocations = 0;
        const char* pError = add();
        CHECK(pError && strstr(pError, "out of memory"));
        forget();
    }
    failing = -1;
}

static void wear(void)
{
    static rdMesh aBody[2], aHat[1], aTwo[2];
    static rdHierarchyNode aNodes[2];
    static SithThing thing;
    static rdModel3 body;
    rdModel3* pHat = load("hat.3do", sizeof(rdModel3));
    rdModel3* pTwo = load("two.3do", sizeof(rdModel3));
    aBody[0].mesh_num = 0; aBody[1].mesh_num = 1;
    aBody[0].radius = 1.0; aBody[1].radius = 2.0; aHat[0].radius = 3.0;
    strcpy(aNodes[0].name, "INBODY"); strcpy(aNodes[1].name, "INHAT");
    aNodes[1].meshIdx = 1;
    body.numGeos = 1; body.aGeos[0].numMeshes = 2; body.aGeos[0].aMeshes = aBody; body.numHNodes = 2; body.aHierarchyNodes = aNodes;
    pHat->numGeos = 1; pHat->aGeos[0].numMeshes = 1; pHat->aGeos[0].aMeshes = aHat;
    pTwo->numGeos = 1; pTwo->aGeos[0].numMeshes = 2; pTwo->aGeos[0].aMeshes = aTwo;
    thing.renderData.type = RD_THING_MODEL3;
    thing.renderData.model3 = &body;
    ojIndyThings_Wear(&thing, "inhat", "two.3do"); // of these one doesn't know which
    ojIndyThings_Wear(&thing, "inshoe", "hat.3do");
    ojIndyThings_Wear(&thing, "inhat", "not_here.3do");
    CHECK(aBody[0].radius == 1.0 && aBody[1].radius == 2.0 && aHat[0].radius == 3.0);
    ojIndyThings_Wear(&thing, "inhat", "HAT.3do");
    CHECK(aBody[0].radius == 1.0 && aBody[1].radius == 3.0 && aHat[0].radius == 2.0);
    CHECK(aBody[1].mesh_num == 1 && aHat[0].mesh_num == 0);
    forget();
}

int main(void)
{
    services.alloc = test_alloc;
    services.free = free;
    pSithHS = rdroid_g_pHS = std_g_pHS = &services;
    values();
    gaps();
    refusals();
    wear();
    free(copy);
    puts("Infernal Machine models, animations, templates and objects passed");
    return 0;
}
