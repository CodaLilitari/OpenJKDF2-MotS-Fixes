/* What the engine gets from the objects of an Infernal Machine level, see run_indy_world_test.py. The reader and the
 * code that places the objects are the real files. The engine's loaders have stand-ins that note what they are asked.
 */
#include "Indy/indyThings.h"
#include "Indy/indyPoses.h"
#include "Indy/indyScripts.h"
#include "Indy/indyWorld.h"
#include "AI/sithAIClass.h"
#include "Engine/rdKeyframe.h"
#include "Engine/rdPuppet.h"
#include "Engine/rdThing.h"
#include "Engine/rdroid.h"
#include "Engine/sithAnimClass.h"
#include "Engine/sithKeyFrame.h"
#include "Engine/sithPuppet.h"
#include "General/stdHashtbl.h"
#include "World/sithModel.h"
#include "World/sithSoundClass.h"
#include "World/sithSprite.h"
#include "World/sithTemplate.h"
#include "World/sithThing.h"
#include "World/sithWorld.h"
#include "stdPlatform.h"

#include "indy_objects_file.h"
#include <ctype.h>
#include <math.h>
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
int sithAIClass_AllocWorldAIClasses(SithWorld* pWorld, int size) { CHECK(size > 1); return noRoom != 6; }
SithAIClass* sithAIClass_Load(char* pName) { return load(pName, sizeof(SithAIClass)); }
sithSoundClass* sithSoundClass_Load(char* pName)
{
    CHECK(sithWorld_g_pLastLoadedWorld->aSoundClasses && sithWorld_g_pLastLoadedWorld->sizeSoundClasses == 1);
    return load(pName, sizeof(sithSoundClass));
}
static const void* pPosesOf;
void ojIndyPoses_Add(const SithPuppetClass* pClass, const char* pName) { CHECK(!strcmp(pName, "indy.pup")); pPosesOf = pClass; }
static rdMaterial foam;
rdMaterial* ojIndyWorld_FindMaterial(const char* pName, int unused, int unused2) { return strcmp(pName, "foam.mat") ? NULL : &foam; }

/* Whether the level's scripts run. */
static int bScripts, scripts, checked;
const char* ojIndyScripts_Add(SithWorld* pWorld, const ojIndyObjects* pObjects)
{
    CHECK(!pWorld->numThingTemplates && pObjects->cogs.count == 2); // before the templates, which can have some of their own
    ++scripts;
    return NULL;
}
sithCog* ojIndyScripts_ForTemplate(const char* pName) { return load(pName, 8); }
void ojIndyScripts_Check(void) { CHECK(!sithWorld_g_pCurrentWorld); ++checked; } // before the objects
int ojIndyScripts_AreReady(void) { return bScripts; }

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
static SithAIControlBlock guard;
void sithThing_Initialize(SithThing* pThing)
{
    CHECK(pThing->sector);
    pThing->actor = NULL;
    if (pThing->controlType != SITH_CT_AI)
        return;
    memset(&guard, 0, sizeof(guard));
    pThing->actor = &guard;
}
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
    free(world.aSoundClasses);
    free(guard.aFrames);
    memset(&guard, 0, sizeof(guard));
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
    puppets = finished = scripts = checked = 0;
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
    CHECK(aKeys[0].type == 0xffff && aKeys[0].numFrames == 30 && aKeys[0].fps == 15.0 && aKeys[0].numJoints == 5);
    CHECK(aKeys[0].numMarkers == 2 && aKeys[0].markers.marker_float[0] == 3.5 && aKeys[0].markers.marker_int[1] == 19);
    CHECK(aKeys[1].numMarkers == 1 && aKeys[1].markers.marker_int[0] == 2);
    CHECK(!strcmp(aKeys[0].aNodes[4].aMeshName, "a") && aKeys[0].aNodes[4].numEntries == 3 && aKeys[0].aNodes[4].nodeNum == 4);
    CHECK(aKeys[0].aNodes[0].numEntries == 1 && !aKeys[0].aNodes[1].numEntries && !aKeys[0].aNodes[1].aEntries);
    const rdAnimEntry* pStep = &aKeys[0].aNodes[4].aEntries[2];
    CHECK(pStep->frameNum == 12.5 && pStep->flags == 2 && pStep->pos.x == 200.0 && pStep->orientation.x == 203.0);
    CHECK(pStep->vel.z == 208.0 && pStep->angularVelocity.z == 211.0);
    CHECK(aKeys[1].aNodes[63].numEntries == 2 && aKeys[1].aNodes[63].aEntries[1].frameNum == 1.0);

    const SithThing* t = aTemplates;
    CHECK(world.numThingTemplates == 9 && !strcmp(t[0].aName, "_actor") && t[0].type == SITH_THING_ACTOR);
    CHECK(t[0].flags == (SITH_TF_10 | SITH_TF_STANDABLE | SITH_TF_80 | SITH_TF_CAPTURED | SITH_TF_DISABLED | SITH_TF_METAL | SITH_TF_EARTH
                         | SITH_TF_WATER | SITH_TF_DROWNS | SITH_TF_WATERCREATURE | SITH_TF_SPLASHES));
    CHECK(t[0].moveType == SITH_MT_PHYSICS && t[0].collide == SITH_COLLIDE_FACE && t[0].moveSize == 0.25 && t[0].collideSize == 0.5);
    CHECK((float)t[0].ownLight.y == 0.1f * 2.0f);
    CHECK(t[1].physicsParams.flags == 0x4a50 && t[1].physicsParams.mass == 1000.0 && t[1].physicsParams.height == 1001.0);
    CHECK(t[1].physicsParams.airDrag == 1002.0 && t[1].physicsParams.surfDrag == 1003.0);
    // Who is slower than this stands still. It goes by a frame of the original, and this engine takes five steps in one.
    CHECK(fabs(t[1].physicsParams.staticDrag - 1004.0 * 30.0 * DELTA_PHYSTICK_FPS) < 0.01);
    CHECK(t[1].physicsParams.angularVelocity.x == 1005.0 && t[1].physicsParams.vel.x == 1008.0 && t[1].physicsParams.maxRotationVelocity == 1011.0);
    CHECK(t[1].physicsParams.maxVelocity == 1012.0 && t[1].physicsParams.orientSpeed == 1013.0 && t[1].physicsParams.buoyancy == 1014.0);
    CHECK(t[1].actorParams.health == 50.0 && t[1].actorParams.maxHealth == 51.0 && t[1].actorParams.maxThrust == 52.0);
    CHECK(t[1].actorParams.maxRotVelocity == 53.0 && t[1].actorParams.jumpSpeed == 56.0 && t[1].actorParams.eyeOffset.x == 57.0);
    CHECK(t[1].actorParams.minHeadPitch == 60.0 && t[1].actorParams.maxHeadPitch == 61.0);
    // He takes the animations of the template that he is based on. Nobody else has any.
    CHECK(t[0].pPuppetClass == find("indy.pup") && t[1].pPuppetClass == t[0].pPuppetClass && !t[2].pPuppetClass && puppets == 2);
    CHECK(t[1].renderData.model3 == find("indy.3do") && t[2].renderData.model3 == find("tent.3do") && t[6].renderData.sprite3 == find("dust.spr"));
    CHECK(t[3].type == SITH_THING_WEAPON && t[7].type == SITH_THING_GHOST && t[8].type == SITH_THING_GHOST);
    CHECK(pPosesOf == t[0].pPuppetClass && t[1].pSoundClass == find("indy.snd") && !t[2].pSoundClass);

    // What only some of them have. Whoever makes one is turned some way, and its own turn comes on top.
    rdMatrix34 orient;
    rdVector3 turn = {13.0, 14.0, 15.0};
    rdMatrix_BuildRotate34(&orient, &turn);
    CHECK(!memcmp(&t[2].orient, &orient, sizeof(orient)) && t[2].msecLifeLeft == 1507);
    CHECK(t[0].actorParams.flags == 0x20 && t[0].controlType == SITH_CT_AI && t[0].pClass == find("guard.ai"));
    CHECK(!t[0].actorParams.pWeaponTemplate && t[1].pCog == find("door.cog") && !t[2].pCog); // nobody has read `shot` yet
    const SithWeaponInfo* w = &t[3].weaponParams;
    CHECK(w->flags == 0x300 && w->damage == 7.0 && w->minDamage == 3.0 && w->damageType == 16 && w->range == 2.5);
    const SithExplosionInfo* e = &t[4].explosionParams;
    CHECK(e->damage == 20.0 && e->damageType == 4 && e->range == 1.5 && e->force == 60.0 && e->msecBlastTime == 100);
    const SithParticleInfo* c = &t[6].particleParams;
    CHECK(t[6].type == SITH_THING_PARTICLE && c->flags == 0x11 && c->count == 80 && c->material == &foam && (float)c->size == 0.008f);
    CHECK(c->growthSpeed == 9.0 && (float)c->minRadius == 0.01f && (float)c->range == 0.1f && c->rate == 15.0);
    CHECK(c->pitchRange == 30.0 && c->yawRange == 60.0);

    const SithThing* p = world.aThings;
    CHECK(sithWorld_g_pCurrentWorld == &world && finished == 1 && world.numThingsLoaded == 5 && scripts == 1 && checked == 1);
    CHECK(p[0].type == SITH_THING_COG && p[0].sector == &aSectors[1] && p[0].position.x == 10.0 && p[0].position.z == 12.0);
    CHECK(!memcmp(&p[0].orient, &orient, sizeof(orient)) && p[0].flags == (aTemplates[0].flags & ~SITH_TF_DISABLED));
    CHECK(p[0].trackParams.loadedFrames == 1 && p[0].trackParams.sizeFrames == 1 && p[0].trackParams.aFrames[0].pos.y == 1.0);
    CHECK(p[0].trackParams.aFrames[0].rot.z == 5.0 && p[0].signature == 7 && p[0].guid == 0);
    CHECK(p[1].type == SITH_THING_PLAYER && p[1].sector == &aSectors[0] && p[1].pPuppetClass && p[1].signature == 8 && p[1].guid == 1);
    CHECK(!p[2].type && !p[3].type); // one has no room, the other is an empty place
    CHECK(p[4].type == SITH_THING_ACTOR && p[4].controlType == SITH_CT_PLOT && !p[4].actor); // no scripts, so he only stands there

    // An object that is gone isn't mistaken for the one that has its place now.
    world.numThings = 4;
    const ojIndyRef tent = ojIndyThings_Remember(&p[0]), nobody = ojIndyThings_Remember(NULL);
    CHECK(ojIndyThings_Recall(tent) == &p[0] && !ojIndyThings_Recall(nobody));
    world.aThings[0].signature = 100;
    CHECK(!ojIndyThings_Recall(tent));
    world.aThings[0].signature = tent.signature;
    world.aThings[0].type = SITH_THING_FREE;
    CHECK(!ojIndyThings_Recall(tent));
    world.aThings[0].type = SITH_THING_COG;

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

/* With scripts people think for themselves, and what a scene fades with waits for its script. */
static void alive(void)
{
    bScripts = 1;
    prepare();
    memcpy(file + at.templates + 568 * 2 + 216, "gen_FadePlate.3do", 18);
    CHECK(!add());
    const SithThing* p = world.aThings;
    CHECK(!(p[0].flags & SITH_TF_DISABLED) && p[4].controlType == SITH_CT_AI && p[4].pClass == find("guard.ai") && p[4].actor == &guard);
    CHECK(guard.sizeFrames == 1 && guard.loadedFrames == 1 && guard.aFrames[0].x == 80.0 && guard.aFrames[0].z == 82.0);
    forget();

    prepare();
    memcpy(file + at.particles + 36, "gone.mat", 8);
    memcpy(file + at.templates + 64, "shot", 5); // a name that two of them have: the first one counts
    CHECK(!add());
    CHECK(aTemplates[6].type == SITH_THING_GHOST); // particles without a picture
    forget();
    bScripts = 0;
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
    static const char* const aErrors[] = {"models", "models", "animations", "animations", "templates", "people"};
    bScripts = 1;
    for (noRoom = 1; noRoom <= 6; noRoom++)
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
    CHECK(needed == 9); // two lists of joints, three joints, sounds of people, the objects, one way and one point to go to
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

int main(void)
{
    services.alloc = test_alloc;
    services.free = free;
    pSithHS = rdroid_g_pHS = std_g_pHS = &services;
    values();
    gaps();
    alive();
    refusals();
    free(copy);
    puts("Infernal Machine models, animations, templates and objects passed");
    return 0;
}
