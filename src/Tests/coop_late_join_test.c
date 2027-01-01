// A campaign's guest starts a level that the host has already been through.
//
// The host sends the level as it is by then. After that the guest's own scripts
// start it (SITH_MESSAGE_STARTUP), as they do in every game. The guest's walls and
// rooms must be the host's all the same, whatever its scripts make of a level that
// isn't at its beginning. Run by run_coop_world_test.py, which cuts the
// functions out of the sources.
#include "Dss/sithMulti.h"
#include "Dss/sithDSS.h"
#include "World/sithThing.h"
#include "Cog/sithCog.h"
#include "World/sithSector.h"
#include "World/sithSurface.h"
#include "World/sithSoundClass.h"
#include "World/sithMaterial.h"
#include "Gameplay/jkCoop.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { fprintf(stderr, "FAIL coop_late_join_test line %d (%s): %s\n", __LINE__, g_who, #cond); exit(1); } } while (0)
static const char* g_who = "";

#undef SITH_ASSERTREL
#define SITH_ASSERTREL(cond) ((void)0)
#undef SITHLOG_ERROR
#define SITHLOG_ERROR(...) ((void)0)
#undef SITH_ALLOC
#undef SITH_FREE
#define SITH_ALLOC(size) malloc(size)
#define SITH_FREE(ptr) free(ptr)
#undef _memset
#undef _memcmp
#define _memset memset
#define _memcmp memcmp

enum { FORCEFIELD, SWITCH, SIGN, CONVEYOR, WATERFALL, DOOR_SIDE, WALL_LIGHT, GATE_SIDE, PASSAGE_SIDE, GRATE, WINDOW, NUM_SURFACES };
enum { DOOR, FLOODED, HALL, ROOM, GATE, PASSAGE, WINDY, RED, DIM, FOGGY, NUM_SECTORS };
enum { LIFT, MOVING_LIFT, CRATE, PLAYER, GONE, BOX, NOWHERE, LAMP, SPARE, SWINGING_GATE, NUM_THINGS };
enum { HOST_SLOT, GUEST_SLOT };

static SithWorld g_world;
SithWorld* sithWorld_g_pCurrentWorld = &g_world;
static SithSurface g_surfaces[NUM_SURFACES];
static SithSurfaceAdjoin g_adjoins[NUM_SURFACES];
static SithSector g_sectors[NUM_SECTORS];
static SithThing g_things[NUM_THINGS];
static rdMaterial g_material = {.num_texinfo = 8, .mat_fpath = "wall.mat"};
static rdColormap g_colormaps[2];
rdSurface sithSurface_aSurfaces[256];
int32_t sithSurface_aAvail[256];
int32_t sithSurface_numAvail;
int sithSurface_numSurfaces;
int playerThingIdx;
int sithNet_isMulti, sithNet_isServer, Main_bMotsCompat;
static int g_campaign;
uint32_t sithTime_g_msecGameTime;
int sithMessage_g_outputstream = 1;
uint32_t jkPlayer_currentTickIdx;
SithMessage sithComm_netMsgTmp;
static SithMessage g_sent[256];
static int g_numSent, g_sentTo;
SithThing* sithPlayer_g_pLocalPlayerThing;
DPID stdComm_dplayIdSelf = 2;
SithSector* sithSector_aModifiedSectors[16];
int sithSector_aSyncFlags[16];
uint32_t sithSector_numModifiedSectors;
static int g_movingSounds, g_told;
SithCamera sithCamera_g_aCameras[8];
SithCamera* sithCamera_g_pCurCamera;
void sithCamera_SetCameraFocus(SithCamera* camera, SithThing* focus, SithThing* second) { camera->pPrimaryFocusThing = focus; camera->pSecondaryFocusThing = second; }
int sithCamera_SetCurrentCamera(SithCamera* camera) { sithCamera_g_pCurCamera = camera; return 1; }
static int g_scene; // the camera that the level's scripts begin a scene with, or -1
jkPlayerMpcInfo jkGuiMultiplayer_mpcInfo;

int sithMulti_IsCoop(void) { return sithNet_isMulti && g_campaign; }
int sithComm_SendMsgToPlayer(SithMessage* msg, int idTo, int outstream, int flags) { (void)outstream; (void)flags; CHECK(g_numSent < 256); g_sent[g_numSent++] = *msg; g_sentTo = idTo; return 1; }
SithThing* sithThing_GetThingByIndex(int idx) { return idx >= 0 && idx < NUM_THINGS && g_things[idx].type ? &g_things[idx] : NULL; }
SithSector* sithSector_GetPtrFromIdx(int idx) { return idx >= 0 && idx < NUM_SECTORS ? &g_sectors[idx] : NULL; }
rdMaterial* sithMaterial_GetMaterialByIndex(int idx) { return idx >= 0 ? &g_material : NULL; }
rdMaterial* sithMaterial_FindByName(const char* name) { (void)name; return &g_material; }
void sithSoundClass_StopMode(SithThing* thing, unsigned int mode) { (void)thing; CHECK(mode == SITH_SC_MOVING); --g_movingSounds; }
void sithThing_SetSector(SithThing* thing, SithSector* sector, int bNoNotify) { if (!(thing->flags & SITH_TF_DISABLED) || !bNoNotify) ++g_told; thing->sector = sector; }

void rdVector_Zero3(rdVector3* v) { memset(v, 0, sizeof(*v)); }
void rdVector_Zero2(rdVector2* v) { memset(v, 0, sizeof(*v)); }
flex_t stdMath_Fmod(flex_t a, flex_t b) { return (flex_t)fmod(a, b); }
void sithSurface_ScrollSky(rdSurface* sky, int type, flex_t secs, uint8_t i) { (void)sky; (void)type; (void)secs; (void)i; }
char* _strncpy(char* to, const char* from, size_t n) { for (size_t i = 0; i < n; ++i) if (!(to[i] = from[i])) break; return to; }

// The rest of sithOpenPostProcess.
void sithTime_Startup(void) { sithTime_g_msecGameTime = 0; }
void sithInventory_ResetInventory(SithThing* thing) { (void)thing; }
void sithActor_SetDifficulty(SithThing* thing) { (void)thing; }
void sithPlayer_NewPlayer(SithThing* thing)
{
    CHECK(thing == sithPlayer_g_pLocalPlayerThing);
    sithCamera_SetCameraFocus(&sithCamera_g_aCameras[0], thing, NULL);
    sithCamera_SetCameraFocus(&sithCamera_g_aCameras[1], thing, NULL);
    sithCamera_SetCurrentCamera(&sithCamera_g_aCameras[1]); // the player likes to see the hero from behind
}
void sithMulti_SendWelcome(int from, int slot, int to) { (void)from; (void)slot; (void)to; }
void sithCog_SendMessage(sithCog* cog, int32_t msg, int32_t a, int32_t b, int32_t c, int32_t d, int32_t e) { (void)cog; (void)msg; (void)a; (void)b; (void)c; (void)d; (void)e; }
const char* sithGamesave_AutosaveMapName(void) { return ""; }
#define stdString_snprintf snprintf
#define stdFnames_ChangeExt(a, b) ((void)0)
#define sithGamesave_Save(...) 0

static rdSurface* begin_anim(int surface, uint32_t flags)
{
    rdSurface* anim = &sithSurface_aSurfaces[sithSurface_aAvail[sithSurface_numAvail--]];
    int i = (int)(anim - sithSurface_aSurfaces);
    if (i > sithSurface_numSurfaces) sithSurface_numSurfaces = i;
    memset(anim, 0, sizeof(*anim));
    anim->index = ((playerThingIdx + 1) << 16) | i;
    anim->flags = flags;
    anim->sithSurfaceParent = &g_surfaces[surface];
    anim->material = &g_material;
    if ((flags & 0x120000) == 0x120000) g_surfaces[surface].flags |= SITH_SURFACE_SCROLLING;
    return anim;
}
static void begin_cels(int surface, uint32_t now) { rdSurface* a = begin_anim(surface, 0x220001); a->field_34 = 100; a->field_30 = now + 100; }
static void forget_anims(void)
{
    memset(sithSurface_aSurfaces, 0, sizeof(sithSurface_aSurfaces));
    sithSurface_numSurfaces = -1;
    sithSurface_numAvail = 0;
    for (int i = 63; i >= 0; --i) sithSurface_aAvail[++sithSurface_numAvail] = i;
}
// How many move this wall by themselves, and by whose number.
static int anims_of(int surface, int slot)
{
    int n = 0;
    for (int i = 0; i <= sithSurface_numSurfaces; ++i)
        if (sithSurface_aSurfaces[i].flags && sithSurface_aSurfaces[i].sithSurfaceParent == &g_surfaces[surface])
        {
            CHECK((int)(sithSurface_aSurfaces[i].index >> 16) == slot + 1);
            ++n;
        }
    return n;
}

// What a script's call is given, the last of its numbers first, and what it gives back.
static int g_cogSurface, g_cogInt, g_cogResult, g_cogNextFlex;
static flex_t g_cogFlexes[3];
static void numbers(flex_t last, flex_t before, flex_t first) { g_cogFlexes[0] = last; g_cogFlexes[1] = before; g_cogFlexes[2] = first; g_cogNextFlex = 0; }
int sithCogExec_PopInt(sithCog* cog) { (void)cog; return g_cogInt; }
flex_t sithCogExec_PopFlex(sithCog* cog) { (void)cog; CHECK(g_cogNextFlex < 3); return g_cogFlexes[g_cogNextFlex++]; }
SithSector* sithCogExec_PopSector(sithCog* cog) { (void)cog; return &g_sectors[ROOM]; }
SithThing* sithCogExec_PopThing(sithCog* cog) { (void)cog; return &g_things[LAMP]; }
int sithCogExec_PopVector(sithCog* cog, rdVector3* v) { (void)cog; v->x = 1; v->y = v->z = 0; return 1; }
SithSurface* sithCogExec_PopSurface(sithCog* cog) { (void)cog; return &g_surfaces[g_cogSurface]; }
void sithCogExec_PushInt(sithCog* cog, int v) { (void)cog; g_cogResult = v; }
rdSurface* sithSurface_SlideWall(SithSurface* surface, rdVector3* v) { (void)v; return begin_anim((int)(surface - g_surfaces), 0x120000); }
SithSurface* aSithSurfaces[32];
uint32_t sithSurface_numUnsyncedSurfaces;

rdSurface* sithSurface_SurfaceLightAnim(SithSurface* surface, flex_t to, flex_t secs);
void sithSurface_Tick(flex_t secs);
static void run_for(int steps) { while (steps--) { sithSurface_Tick((flex_t)0.05); sithTime_g_msecGameTime += 50; ++jkPlayer_currentTickIdx; } }

// What the level's scripts do as it starts, in the host's game and in the guest's.
static void level_scripts_start(void)
{
    g_surfaces[WALL_LIGHT].surfaceInfo.face.extraLight = (flex_t)0.2;
    sithSurface_SurfaceLightAnim(&g_surfaces[WALL_LIGHT], 1, (flex_t)0.25);
    g_surfaces[FORCEFIELD].surfaceInfo.face.geometryMode = 4;
    g_adjoins[FORCEFIELD].flags &= ~2u;
    g_surfaces[SWITCH].surfaceInfo.face.wallCel = 0;
    g_surfaces[SIGN].surfaceInfo.face.wallCel = 3;
    begin_anim(CONVEYOR, 0x120000);
    begin_cels(WATERFALL, sithTime_g_msecGameTime);
    // A door shuts off the room it is in. One that swings has left its room when it's open.
    sithSector_HideSectorAdjoins(g_things[SWINGING_GATE].sector);
    sithSector_HideSectorAdjoins(&g_sectors[DOOR]);
    g_sectors[DOOR].extraLight = 0;
    g_sectors[FLOODED].flags &= ~SITH_SECTOR_UNDERWATER;
    g_sectors[HALL].extraLight = 0.5;
    g_sectors[WINDY].thrust.x = 5;
    g_sectors[RED].tint.x = 1;
    g_sectors[DIM].ambientLight = 0.25;
    g_sectors[FOGGY].colormap = &g_colormaps[0];
    g_surfaces[GRATE].flags |= SITH_SURFACE_COG_LINKED;
    g_adjoins[WINDOW].flags &= ~2u;
    for (int i = LIFT; i <= MOVING_LIFT; ++i) // MoveToFrame(lift, 0, speed)
    {
        g_things[i].trackParams.flags |= 5;
        g_things[i].trackParams.moveVel = 0.25;
        g_things[i].goalframe = 0;
        ++g_movingSounds;
    }
    g_things[CRATE].flags |= SITH_TF_DISABLED;
    g_things[CRATE].light = 1;
    g_things[NOWHERE].flags |= SITH_TF_DISABLED;
    if (sithPlayer_g_pLocalPlayerThing) sithPlayer_g_pLocalPlayerThing->flags |= SITH_TF_INVULN;
    g_things[GONE].type = 0;
    g_things[BOX].position.z = 9; // JumpToFrame
    g_things[BOX].sector = &g_sectors[HALL];
}
// Use the actual campaign queue when the guest comes in. This fixture sends
// its snapshot in one tick so no time elapses between the queued messages.
static int goes_on_by_the_hosts_game(void);
#undef SITH_REALLOC
#define SITH_REALLOC realloc
#undef _memcpy
#define _memcpy memcpy
#define stdPlatform_GetTimeMsec() 1000u
void* stdHashtbl_Find(tHashTable* table, const char* name) { return NULL; }
void sithThing_LoadPostProcess(void) {}
void sithThing_TakeThingIndex(int index) { CHECK(index >= 0 && index < NUM_THINGS); }
int jkCoopShow_IsLasting(const SithMessage* message) { return 0; }
void jkCoopShow_Reset(void) {}
void jkCoopActor_Reset(void) {}
void jkCoopVerbs_Reset(void) {}
void jkCoopVerbs_ShareOut(void) {}
static void jkCoopStart_MoveOn(uint32_t msec) { CHECK(!msec); }
static void jkCoopStart_EndScene(void) { CHECK(0); }
int g_submodeFlags;
tHashTable* sithCog_g_pHashtable;

void sithCog_BroadcastMessage(int32_t msg, int32_t a, int32_t b, int32_t c, int32_t d)
{
    (void)a; (void)b; (void)c; (void)d;
    CHECK(msg == SITH_MESSAGE_STARTUP);
    level_scripts_start();
    if (g_scene >= 0)
    {
        sithCamera_SetCurrentCamera(&sithCamera_g_aCameras[g_scene]);
        sithCamera_SetCameraFocus(&sithCamera_g_aCameras[g_scene], &g_things[CRATE], &g_things[LAMP]);
    }
    CHECK(!goes_on_by_the_hosts_game());
}

void sithMessage_Dispatch(SithMessage* m);

void jkCoop_SendLevelVerbSurface(int op, SithSurface* t, int i, int j, flex_t a, flex_t b, const rdVector3* vec) {}
void jkCoop_SendLevelVerbThing(int op, SithThing* t, int i, int j, flex_t a, flex_t b, const rdVector3* vec) {}

#include "late-join.inc"

static int goes_on_by_the_hosts_game(void) { return !s_bLevelStarts && sithMulti_IsCoop(); }

// The level as the file has it.
static void new_level(void)
{
    memset(g_surfaces, 0, sizeof(g_surfaces));
    memset(g_adjoins, 0, sizeof(g_adjoins));
    memset(g_sectors, 0, sizeof(g_sectors));
    memset(g_things, 0, sizeof(g_things));
    forget_anims();
    g_world = (SithWorld){0};
    g_world.surfaces = g_surfaces;
    g_world.numSurfaces = NUM_SURFACES;
    g_world.colormaps = g_colormaps;
    g_world.numColormaps = 2;
    g_world.aSectors = g_sectors;
    g_world.numSectors = NUM_SECTORS;
    g_world.aThings = g_things;
    g_world.numThingsLoaded = NUM_THINGS;
    g_world.numThings = NUM_THINGS - 1;
    for (int i = 0; i < NUM_SURFACES; ++i)
    {
        g_surfaces[i].index = i;
        g_surfaces[i].surfaceInfo.face.material = &g_material;
        g_adjoins[i].flags = 7;
        g_surfaces[i].pAdjoin = &g_adjoins[i];
    }
    g_sectors[DOOR].adjoins = &g_adjoins[DOOR_SIDE];
    g_sectors[GATE].adjoins = &g_adjoins[GATE_SIDE];
    g_sectors[PASSAGE].adjoins = &g_adjoins[PASSAGE_SIDE];
    for (int i = 0; i < NUM_SECTORS; ++i)
    {
        g_sectors[i].id = i;
        g_sectors[i].colormap = &g_colormaps[1];
    }
    g_sectors[WINDY].flags = SITH_SECTOR_USETHRUST;
    g_sectors[WINDY].thrust.x = 1;
    for (int i = 0; i < NUM_THINGS; ++i)
    {
        g_things[i].type = i == PLAYER ? SITH_THING_PLAYER : SITH_THING_COG;
        g_things[i].moveType = i == PLAYER ? SITH_MT_PHYSICS : SITH_MT_PATH;
        g_things[i].idx = i;
        g_things[i].guid = 100 + i;
        g_things[i].signature = 1000 * (playerThingIdx + 1) + i; // each game counts its own
        g_things[i].sector = i == NOWHERE ? NULL : &g_sectors[i == SWINGING_GATE ? GATE : DOOR];
    }
    g_movingSounds = g_told = g_numSent = 0;
    sithSurface_numUnsyncedSurfaces = sithSector_numModifiedSectors = 0;
}

// What the host does in the level, by way of the engine's own marks.
static void play_level(void)
{
    // The light that came up as the level started has long been at its brightest.
    run_for(8);
    CHECK(g_surfaces[WALL_LIGHT].surfaceInfo.face.extraLight == 1);
    g_surfaces[FORCEFIELD].surfaceInfo.face.geometryMode = 0;
    g_adjoins[FORCEFIELD].flags = 7;
    sithSurface_SyncSurface(&g_surfaces[FORCEFIELD]);
    g_surfaces[SWITCH].surfaceInfo.face.wallCel = 1;
    sithSurface_SyncSurface(&g_surfaces[SWITCH]);
    sithSector_ShowSectorAdjoins(&g_sectors[DOOR]);
    sithSector_SyncSector(&g_sectors[DOOR], 0);
    sithSector_ShowSectorAdjoins(&g_sectors[GATE]);
    sithSector_SyncSector(&g_sectors[GATE], 0);
    g_things[SWINGING_GATE].sector = &g_sectors[PASSAGE];
    g_surfaces[GRATE].flags &= ~SITH_SURFACE_COG_LINKED;
    sithSurface_SyncSurface(&g_surfaces[GRATE]);
    g_sectors[WINDY].thrust.x = 9;
    g_sectors[RED].tint.x = 0;
    g_sectors[DIM].ambientLight = 0.75;
    g_sectors[FOGGY].colormap = &g_colormaps[1];
    for (int i = WINDY; i <= FOGGY; ++i) sithSector_SyncSector(&g_sectors[i], 1);
    g_sectors[DOOR].extraLight = 1;
    g_sectors[FLOODED].flags |= SITH_SECTOR_UNDERWATER;
    sithSector_SyncSector(&g_sectors[FLOODED], 0);
    g_things[LIFT].trackParams.flags = 0;
    g_things[LIFT].curframe = g_things[LIFT].goalframe = 1;
    g_things[LIFT].position.z = 2;
    g_things[MOVING_LIFT].trackParams.flags = 5;
    g_things[MOVING_LIFT].trackParams.moveVel = 0.5;
    g_things[MOVING_LIFT].goalframe = 1;
    g_things[CRATE].flags &= ~SITH_TF_DISABLED;
    g_things[CRATE].light = 0;
    g_things[BOX].position.z = 0;
    g_things[BOX].sector = &g_sectors[FLOODED];
}

// A level as one game has it at some time.
typedef struct Level { SithSurface surfaces[NUM_SURFACES]; SithSurfaceAdjoin adjoins[NUM_SURFACES]; SithSector sectors[NUM_SECTORS]; SithThing things[NUM_THINGS]; } Level;
static Level level_now(void)
{
    Level l;
    memcpy(l.surfaces, g_surfaces, sizeof(g_surfaces));
    memcpy(l.adjoins, g_adjoins, sizeof(g_adjoins));
    memcpy(l.sectors, g_sectors, sizeof(g_sectors));
    memcpy(l.things, g_things, sizeof(g_things));
    return l;
}
static int same_wall(int i, const Level* l)
{
    return !memcmp(&g_surfaces[i].surfaceInfo.face, &l->surfaces[i].surfaceInfo.face, sizeof(rdFace)) && g_adjoins[i].flags == l->adjoins[i].flags &&
           !((g_surfaces[i].flags ^ l->surfaces[i].flags) & ~SITH_SURFACE_CHANGED);
}
static int same_room(int i, const Level* l)
{
    const SithSector *a = &g_sectors[i], *b = &l->sectors[i];
    return !((a->flags ^ b->flags) & ~SITH_SECTOR_SYNC) && a->colormap == b->colormap && a->ambientLight == b->ambientLight && a->extraLight == b->extraLight &&
           !memcmp(&a->thrust, &b->thrust, sizeof(a->thrust)) && !memcmp(&a->tint, &b->tint, sizeof(a->tint));
}

// A joiner is sent the walls and rooms that carry a mark (sithMulti_Update), what moves
// by itself, and the things.
static int send_level(SithMessage* out)
{
    g_numSent = 0;
    for (int i = 0; i < NUM_SURFACES; ++i)
        if (g_surfaces[i].flags & SITH_SURFACE_CHANGED) sithDSS_SurfaceStatus(&g_surfaces[i], 7, 1);
    for (int i = 0; i < NUM_SECTORS; ++i)
        if (g_sectors[i].flags & SITH_SECTOR_SYNC) sithDSS_SectorStatus(&g_sectors[i], 7, 1);
        else if (g_sectors[i].flags & (SITH_SECTOR_ADJOINSOFF | SITH_SECTOR_COOP_CHANGED)) sithDSS_SectorFlags(&g_sectors[i], 7, 1);
    sithSurface_CoopSyncTo(7);
    CHECK(g_sentTo == 7 && g_numSent <= 32);
    memcpy(out, g_sent, sizeof(SithMessage) * g_numSent);
    return g_numSent;
}
static const Level* g_snapshot;

void sithMessage_Dispatch(SithMessage* m)
{
    int id = m->netMsg.cogMsgId;
    switch (id)
    {
    case DSS_SURFACESTATUS: CHECK(sithDSS_ProcessSurfaceStatus(m) == 1); break;
    case DSS_SECTORSTATUS: CHECK(sithDSS_ProcessSectorStatus(m) == 1); break;
    case DSS_SECTORFLAGS: CHECK(sithDSS_ProcessSectorFlags(m) == 1); break;
    case DSS_SURFACE: CHECK(sithDSS_ProcessAnimStatus(m) == 1); break;
    case DSS_COOP_LEVEL_VERB:
        CHECK(m->netMsg.msg_size == 2 && ((const uint8_t*)m->pktData)[0] == JK_COOP_VERB_ANIM_SYNC);
        if (((const uint8_t*)m->pktData)[1]) sithSurface_CoopSyncBegin();
        else sithSurface_CoopSyncEnd();
        break;
    case DSS_THINGFULLDESC:
    {
        // Stand in for the full description with its first field, the index.
        int16_t i;
        memcpy(&i, m->pktData, sizeof(i));
        CHECK(g_snapshot && i >= 0 && i < NUM_THINGS && jkCoopStart_IsCatchingUp());
        int signature = g_things[i].signature;
        if (g_things[i].trackParams.flags && !g_snapshot->things[i].trackParams.flags)
            sithSoundClass_StopMode(&g_things[i], SITH_SC_MOVING);
        g_things[i] = g_snapshot->things[i];
        g_things[i].signature = signature;
        break;
    }
    default: CHECK(0);
    }
}

static void take(const SithMessage* in, int n)
{
    for (int i = 0; i < n; ++i)
    {
        SithMessage m = in[i];
        CHECK(!jkCoopStart_Hold(&m));
        sithMessage_Dispatch(&m);
    }
}

static void take_level(const SithMessage* in, int n, const Level* host)
{
    g_snapshot = host;
    g_submodeFlags |= 8;
    for (int i = 0; i < n; ++i)
        CHECK(jkCoopStart_Hold(&in[i]));
    for (int16_t i = 0; i < NUM_THINGS; ++i)
    {
        if (i == PLAYER || i == GONE || !host->things[i].sector) continue;
        SithMessage m = {0};
        m.netMsg.cogMsgId = DSS_THINGFULLDESC;
        m.netMsg.msg_size = sizeof(i);
        memcpy(m.pktData, &i, sizeof(i));
        CHECK(jkCoopStart_Hold(&m));
    }
    CHECK(s_keptUsed);
    g_submodeFlags &= ~8;
}

static void test_guest(void)
{
    SithMessage sent[32], stop;
    Level file, host;

    g_who = "a campaign's host";
    sithNet_isMulti = sithNet_isServer = g_campaign = 1;
    playerThingIdx = HOST_SLOT;
    sithPlayer_g_pLocalPlayerThing = &g_things[PLAYER];
    new_level();
    file = level_now();
    sithOpenPostProcess();
    // Whatever its scripts changed is marked, and nothing else is.
    for (int i = 0; i < NUM_SURFACES; ++i) CHECK(!!(g_surfaces[i].flags & SITH_SURFACE_CHANGED) == !same_wall(i, &file));
    for (int i = 0; i < NUM_SECTORS; ++i) CHECK(!!(g_sectors[i].flags & SITH_SECTOR_SYNC) == !same_room(i, &file));
    for (int i = 0; i < NUM_SURFACES; ++i) CHECK(same_wall(i, &file) == (i == SWITCH || i == WATERFALL || i == PASSAGE_SIDE));
    for (int i = 0; i < NUM_SECTORS; ++i) CHECK(same_room(i, &file) == (i == FLOODED || i == ROOM || i == PASSAGE));
    CHECK(s_keptWorld == &g_world); // for a saved game
    CHECK(goes_on_by_the_hosts_game());
    play_level();
    sithTime_g_msecGameTime = 600000; // ten minutes later
    run_for(3);
    g_movingSounds = 0;
    host = level_now();
    int numSent = send_level(sent);
    sithCog cog = {0};
    g_cogSurface = CONVEYOR;
    sithCogFunction_StopSurfaceAnim(&cog); // later, see below
    stop = g_sent[g_numSent - 1];

    g_who = "a campaign's guest";
    sithNet_isServer = 0;
    playerThingIdx = GUEST_SLOT;
    new_level();
    sithTime_g_msecGameTime = 5000; // it starts over with the level
    take_level(sent, numSent, &host);
    sithOpenPostProcess();

    // Every wall and every room is as in the host's game.
    for (int i = 0; i < NUM_SURFACES; ++i) CHECK(same_wall(i, &host));
    for (int i = 0; i < NUM_SECTORS; ++i) CHECK(same_room(i, &host));
    CHECK(g_surfaces[FORCEFIELD].surfaceInfo.face.geometryMode == 0 && g_surfaces[SIGN].surfaceInfo.face.wallCel == 3 && g_surfaces[WALL_LIGHT].surfaceInfo.face.extraLight == 1);
    CHECK(!(g_sectors[PASSAGE].flags & SITH_SECTOR_ADJOINSOFF) && g_adjoins[PASSAGE_SIDE].flags == 7 && (g_adjoins[GATE_SIDE].flags & 1) && (g_adjoins[DOOR_SIDE].flags & 1));
    // The things are the host's as well.
    CHECK(g_things[LIFT].trackParams.flags == 0 && g_things[LIFT].goalframe == 1 && g_things[LIFT].curframe == 1 && g_things[LIFT].position.z == 2);
    CHECK(g_things[MOVING_LIFT].trackParams.flags == 5 && g_things[MOVING_LIFT].goalframe == 1 && g_things[MOVING_LIFT].trackParams.moveVel == (flex_t)0.5);
    CHECK(!(g_things[CRATE].flags & SITH_TF_DISABLED) && g_things[CRATE].light == 0);
    CHECK(g_things[BOX].position.z == 0 && g_things[BOX].sector == &g_sectors[FLOODED] && !(g_things[BOX].flags & SITH_TF_DISABLED));
    // Only the lift that moves is heard, and no script hears of any of this.
    CHECK(g_movingSounds == 1 && g_told == 0);
    // What its own scripts did to what the host doesn't send stays.
    CHECK(g_things[PLAYER].flags & SITH_TF_INVULN);
    CHECK(g_things[GONE].type == 0);
    CHECK(g_things[NOWHERE].flags & SITH_TF_DISABLED);
    // One of each that moves by itself, by the host's numbers, and running.
    CHECK(anims_of(CONVEYOR, HOST_SLOT) == 1 && anims_of(WATERFALL, HOST_SLOT) == 1 && anims_of(WALL_LIGHT, HOST_SLOT) == 0);
    for (int i = 0; i <= sithSurface_numSurfaces; ++i)
        if (sithSurface_aSurfaces[i].flags & 0x200000) CHECK(sithSurface_aSurfaces[i].field_30 <= sithTime_g_msecGameTime + 100);
    CHECK(g_surfaces[CONVEYOR].flags & SITH_SURFACE_SCROLLING);
    CHECK(!s_keptSurfaces && !s_keptSectors && goes_on_by_the_hosts_game());
    // And when the host stops the conveyor, the guest's lets go as well.
    CHECK(sithDSS_ProcessAnimStatus(&stop) == 1);
    CHECK(anims_of(CONVEYOR, HOST_SLOT) == 0 && anims_of(WATERFALL, HOST_SLOT) == 1 && !(g_surfaces[CONVEYOR].flags & SITH_SURFACE_SCROLLING));
    puts("PASS a guest's level is the host's after its own scripts have started it, and they still do what only they can");
}

// The host goes on from a saved game, which can be single player's. That marks less of
// what changed: nothing that the scripts did as the level started, and no room whose flags
// alone are different. Whoever joins gets the level as it was saved all the same.
static void test_saved_game(void)
{
    static SithMessage saved[64], sent[32];
    for (int coop = 0; coop < 2; ++coop)
    {
        g_who = coop ? "a campaign's saved game" : "single player's saved game";
        sithNet_isMulti = g_campaign = coop;
        sithNet_isServer = 1;
        playerThingIdx = HOST_SLOT;
        sithPlayer_g_pLocalPlayerThing = &g_things[PLAYER];
        new_level();
        Level file = level_now();
        sithOpenPostProcess();
        play_level();
        sithSurface_SetThingLight(&g_things[LAMP], 1, 1, 1);
        run_for(3);
        const Level was = level_now();
        // sithGamesave_SaveCurrentWorld, for the walls, the rooms and what moves by itself.
        sithMessage_g_outputstream = 4;
        g_numSent = 0;
        for (int i = 0; i < NUM_SURFACES; ++i) sithDSS_SurfaceStatus(&g_surfaces[i], 0, 4);
        for (int i = 0; i < NUM_SECTORS; ++i) sithDSS_SectorStatus(&g_sectors[i], 0, 4);
        sithSurface_SyncFull(4);
        sithMessage_g_outputstream = 1;
        const int numSaved = g_numSent;
        CHECK(numSaved > NUM_SURFACES + NUM_SECTORS && numSaved <= 64);
        memcpy(saved, g_sent, sizeof(SithMessage) * numSaved);

        // The host begins the level, and then has the saved one put in its place.
        sithNet_isMulti = g_campaign = 1;
        new_level();
        sithOpenPostProcess();
        forget_anims();
        take(saved, numSaved);
        memcpy(g_things, was.things, sizeof(g_things));
        jkCoop_SettleRestoredLevel();
        for (int i = 0; i < NUM_SURFACES; ++i) CHECK(same_wall(i, &was) && (same_wall(i, &file) || (g_surfaces[i].flags & SITH_SURFACE_CHANGED)));
        for (int i = 0; i < NUM_SECTORS; ++i) CHECK(same_room(i, &was) && (same_room(i, &file) || (g_sectors[i].flags & SITH_SECTOR_SYNC)));
        CHECK(goes_on_by_the_hosts_game());
        // The lamp is the one it was, by its place and its signature: a save has no use for guids.
        int lamps = 0;
        for (int i = 0; i <= sithSurface_numSurfaces; ++i)
            if (sithSurface_aSurfaces[i].flags & 0x40000)
                lamps += sithSurface_aSurfaces[i].parent_thing == &g_things[LAMP] && sithSurface_aSurfaces[i].signature == was.things[LAMP].signature;
        CHECK(lamps == 1);
        Level host = level_now();
        const int numSent = send_level(sent);

        sithNet_isServer = 0;
        playerThingIdx = GUEST_SLOT;
        new_level();
        take_level(sent, numSent, &host);
        sithOpenPostProcess();
        for (int i = 0; i < NUM_SURFACES; ++i) CHECK(same_wall(i, &was));
        for (int i = 0; i < NUM_SECTORS; ++i) CHECK(same_room(i, &was));
        CHECK(anims_of(CONVEYOR, HOST_SLOT) == 1 && anims_of(WATERFALL, HOST_SLOT) == 1);
    }

    // Nothing to compare with in another game, or in another level.
    g_who = "no campaign";
    jkCoop_ForgetLevel();
    sithNet_isMulti = g_campaign = 0;
    sithNet_isServer = 1;
    new_level();
    jkCoop_SettleRestoredLevel();
    for (int i = 0; i < NUM_SURFACES; ++i) CHECK(!(g_surfaces[i].flags & SITH_SURFACE_CHANGED));
    CHECK(!goes_on_by_the_hosts_game());
    puts("PASS a guest gets the level of a host who goes on from a saved game, single player's too");
}

// Added: On a saved start, rebuilding things can occupy an animation slot
// before the saved wall that used it is read back (MotS Rebel Base).
static void test_saved_wall_replaces_thing_light(void)
{
    g_who = "a saved wall over a temporary thing light";
    sithNet_isMulti = sithNet_isServer = g_campaign = 1;
    playerThingIdx = HOST_SLOT;
    new_level();
    sithTime_g_msecGameTime = 0;
    begin_cels(WATERFALL, 0);
    sithDSS_AnimStatus(&sithSurface_aSurfaces[0], 0, 4);
    CHECK(g_numSent == 1);

    forget_anims();
    CHECK(sithSurface_SetThingLight(&g_things[SPARE], 1, 1, 1) == &sithSurface_aSurfaces[0]);
    CHECK(sithDSS_ProcessAnimStatus(&g_sent[0]) == 1);
    ++g_things[SPARE].signature;
    run_for(3);
    CHECK(anims_of(WATERFALL, HOST_SLOT) == 1);
    CHECK(g_surfaces[WATERFALL].surfaceInfo.face.wallCel == 1);
}

// In every other game a level's start is what the scripts make of it, and leaves no marks.
static void test_other_games(void)
{
    static const struct { const char* who; int multi, server, slot; } games[] = {
        {"a joiner in an ordinary match", 1, 0, GUEST_SLOT}, {"its host", 1, 1, HOST_SLOT}, {"single player", 0, 1, HOST_SLOT}};
    for (size_t n = 0; n < sizeof(games) / sizeof(games[0]); ++n)
    {
        Level want;
        g_who = games[n].who;
        sithNet_isMulti = games[n].multi;
        sithNet_isServer = games[n].server;
        g_campaign = 0;
        playerThingIdx = games[n].slot;
        for (int by_hand = 1; by_hand >= 0; --by_hand)
        {
            new_level();
            level_scripts_start();
            play_level();
            forget_anims();
            if (by_hand) level_scripts_start();
            else sithOpenPostProcess();
            if (by_hand) want = level_now();
        }
        Level got = level_now();
        CHECK(!memcmp(&got, &want, sizeof(got)));
        CHECK(anims_of(CONVEYOR, games[n].slot) == 1 && anims_of(WALL_LIGHT, games[n].slot) == 1);
    }
    puts("PASS other games start a level as they always have");
}

// A level can begin with a scene, such as the one before a boss. The camera stays on that in a
// campaign, as in single player. Players who come into an ordinary match look out of their own eyes.
static void test_scene(void)
{
    g_who = "a scene at the start";
    for (int campaign = 0; campaign < 2; ++campaign)
        for (sithNet_isMulti = campaign; sithNet_isMulti < 2; ++sithNet_isMulti)
            for (sithNet_isServer = !sithNet_isMulti; sithNet_isServer < 2; ++sithNet_isServer)
                for (g_scene = -1; g_scene < 5; ++g_scene)
                {
                    g_campaign = campaign;
                    playerThingIdx = sithNet_isServer ? HOST_SLOT : GUEST_SLOT;
                    new_level();
                    for (int i = 0; i < 8; ++i) sithCamera_SetCameraFocus(&sithCamera_g_aCameras[i], sithPlayer_g_pLocalPlayerThing, sithPlayer_g_pLocalPlayerThing);
                    sithCamera_SetCurrentCamera(&sithCamera_g_aCameras[0]);
                    sithOpenPostProcess();
                    const int shown = g_scene >= 0 && (campaign || !sithNet_isMulti);
                    CHECK(sithCamera_g_pCurCamera == &sithCamera_g_aCameras[shown ? g_scene : sithNet_isMulti]);
                    CHECK(sithCamera_g_pCurCamera->pPrimaryFocusThing == (shown ? &g_things[CRATE] : sithPlayer_g_pLocalPlayerThing));
                    if (shown) CHECK(sithCamera_g_pCurCamera->pSecondaryFocusThing == &g_things[LAMP]);
                }
    g_scene = -1;
    puts("PASS a campaign's level that begins with a scene shows it");
}

// More rooms and walls than the lists hold change in one frame. A campaign's guests get them all.
static void test_many_at_once(void)
{
    static SithSector rooms[50];
    static SithSurface walls[90];
    g_who = "many at once";
    for (int campaign = 0; campaign < 2; ++campaign)
    {
        int roomsSent = 0, wallsSent = 0, inOrder = 1;
        new_level();
        sithNet_isMulti = sithNet_isServer = 1;
        g_campaign = campaign;
        for (int i = 0; i < 50; ++i) { rooms[i] = (SithSector){.id = i}; sithSector_SyncSector(&rooms[i], 1); }
        for (int i = 0; i < 90; ++i) { walls[i] = (SithSurface){.index = i}; sithSurface_SyncSurface(&walls[i]); }
        sithSector_SyncSectors();
        sithSurface_SyncSurfaces();
        for (int i = 0; i < g_numSent; ++i)
        {
            int16_t id;
            memcpy(&id, g_sent[i].pktData, sizeof(id));
            if (g_sent[i].netMsg.cogMsgId == DSS_SECTORSTATUS) inOrder &= id == roomsSent++;
            else inOrder &= id == wallsSent++;
        }
        CHECK(inOrder && roomsSent == (campaign ? 50 : 16) && wallsSent == (campaign ? 90 : 32));
        // Nothing to send to: the lists stay within their size.
        sithMessage_g_outputstream = 0;
        for (int i = 0; i < 90; ++i) { sithSurface_SyncSurface(&walls[i]); sithSector_SyncSector(&rooms[i % 50], 1); }
        CHECK(sithSurface_numUnsyncedSurfaces <= 32 && sithSector_numModifiedSectors <= 16);
        sithMessage_g_outputstream = 1;
    }
    puts("PASS rooms and walls beyond what the lists hold are sent as well");
}

// A door's sector, whose light stayed the same, is marked for who joins later. Not in other games.
static void test_marks(void)
{
    g_who = "marks";
    for (int campaign = 0; campaign < 2; ++campaign)
        for (int flags = 0; flags < 2; ++flags)
        {
            new_level();
            sithNet_isMulti = 1;
            g_campaign = campaign;
            sithSector_SyncSector(&g_sectors[DOOR], flags);
            CHECK(!!(g_sectors[DOOR].flags & SITH_SECTOR_SYNC) == flags);
            CHECK(!!(g_sectors[DOOR].flags & SITH_SECTOR_COOP_CHANGED) == (!flags && campaign));
        }
    puts("PASS a campaign's host marks every sector that changed");
}

// A wall that a script starts and stops during play does so in the guest's game too, once each time.
static void test_moving_walls(void)
{
    static const struct { int surface; void (*start)(sithCog*); } walls[] = {{SWITCH, sithCogFunction_SurfaceAnim}, {CONVEYOR, sithCogFunctionSurface_SlideWall}};
    g_who = "moving walls";
    sithNet_isMulti = 1;
    for (int campaign = 1; campaign >= 0; --campaign)
        for (int i = 0; i < 2; ++i)
        {
            sithCog cog = {.trigId = SITH_MESSAGE_ACTIVATE};
            SithMessage sent[6];
            int n = 0;
            g_campaign = campaign;
            g_cogSurface = walls[i].surface;
            g_cogInt = 1; // over and over
            new_level();
            playerThingIdx = HOST_SLOT;
            sithNet_isServer = 1;
            sithTime_g_msecGameTime = 600000;
            for (int on = 1; on >= 0; --on)
            {
                g_numSent = 0;
                numbers(10, 0, 0);
                (on ? walls[i].start : sithCogFunction_StopSurfaceAnim)(&cog);
                CHECK(anims_of(g_cogSurface, HOST_SLOT) == on);
                CHECK(g_numSent == (campaign || !on) && (!g_numSent || g_sentTo == -1));
                if (g_numSent) sent[n++] = g_sent[0];
            }
            // In an ordinary match only the stop is sent, as always, and the joiner has nothing to stop.
            new_level();
            playerThingIdx = GUEST_SLOT;
            sithNet_isServer = 0;
            sithTime_g_msecGameTime = 1000;
            for (int again = 0; again < 3; ++again)
                for (int k = 0; k < n; ++k)
                {
                    CHECK(sithDSS_ProcessAnimStatus(&sent[k]) == 1);
                    CHECK(anims_of(g_cogSurface, HOST_SLOT) == (campaign && k == 0));
                    if (campaign && k == 0 && walls[i].surface == SWITCH) CHECK(sithSurface_aSurfaces[0].field_30 == 1100);
                }
        }

    // An ordinary match's joiner numbers what it is sent itself, as always.
    new_level();
    playerThingIdx = HOST_SLOT;
    begin_anim(CONVEYOR, 0x120000);
    sithSurface_CoopSyncTo(7);
    new_level();
    playerThingIdx = GUEST_SLOT;
    CHECK(sithDSS_ProcessAnimStatus(&g_sent[0]) == 1 && anims_of(CONVEYOR, GUEST_SLOT) == 1);

    // For a saved game all of them go to nobody in particular.
    new_level();
    begin_anim(CONVEYOR, 0x120000);
    begin_cels(WATERFALL, 0);
    sithSurface_SyncFull(1);
    CHECK(g_numSent == 2 && g_sentTo == 0);
    puts("PASS walls that move by themselves start and stop in the guest's game with the host's");
}

// A wall and a room fade to another light, and a lamp pulses until a script stops it.
static void test_lights(void)
{
    g_who = "lights";
    sithNet_isMulti = 1;
    for (int campaign = 1; campaign >= 0; --campaign)
    {
        sithCog cog = {.trigId = SITH_MESSAGE_ACTIVATE};
        SithMessage sent[3], stop;
        const flex_t bright = (flex_t)0.8;
        g_campaign = campaign;
        playerThingIdx = HOST_SLOT;
        new_level();
        sithNet_isServer = 1;
        g_cogSurface = WALL_LIGHT;
        numbers((flex_t)0.5, bright, 0);
        sithCogFunctionSurface_SetSurfaceLight(&cog);
        numbers((flex_t)0.5, bright, 0);
        sithCogFunctionSector_SetSectorLight(&cog);
        numbers(1, bright, (flex_t)0.3);
        sithCogFunctionThing_ThingLightAnim(&cog);
        g_cogInt = g_cogResult;
        CHECK(g_numSent == 3 * campaign && (!campaign || g_sentTo == -1));
        memcpy(sent, g_sent, sizeof(sent));
        run_for(12);
        CHECK(g_surfaces[WALL_LIGHT].surfaceInfo.face.extraLight == bright && g_sectors[ROOM].extraLight == bright);
        // Whoever joins later is sent both.
        CHECK(!!(g_surfaces[WALL_LIGHT].flags & SITH_SURFACE_CHANGED) == campaign && !!(g_sectors[ROOM].flags & SITH_SECTOR_SYNC) == campaign);
        g_numSent = 0;
        sithCogFunction_StopAnim(&cog);
        CHECK(sithSurface_numSurfaces < 0 && g_numSent == 1);
        stop = g_sent[0];
        if (!campaign) break; // where each game runs the scripts itself

        // The guest has the lamp elsewhere, and something else in its place. Or it has neither.
        for (int has = 1; has >= 0; --has)
        {
            playerThingIdx = GUEST_SLOT;
            new_level();
            sithNet_isServer = 0;
            g_things[SPARE].type = has ? SITH_THING_COG : 0;
            g_things[SPARE].guid = 100 + LAMP;
            g_things[LAMP].type = has ? SITH_THING_COG : 0;
            g_things[LAMP].guid = 100 + SPARE;
            g_things[LAMP].signature = 1000 * (HOST_SLOT + 1) + LAMP;
            for (int i = 0; i < 3; ++i) CHECK(sithDSS_ProcessAnimStatus(&sent[i]) == 1);
            flex_t least = 9, most = -9;
            for (int i = 0; i < 60; ++i)
            {
                run_for(1);
                least = fminf(least, g_things[SPARE].light);
                most = fmaxf(most, g_things[SPARE].light);
            }
            CHECK(g_surfaces[WALL_LIGHT].surfaceInfo.face.extraLight == bright && g_sectors[ROOM].extraLight == bright);
            CHECK(!(g_surfaces[WALL_LIGHT].flags & SITH_SURFACE_CHANGED) && !(g_sectors[ROOM].flags & SITH_SECTOR_SYNC));
            CHECK(g_things[LAMP].light == 0 && !(g_things[LAMP].flags & SITH_TF_EMITLIGHT));
            CHECK(has ? least < (flex_t)0.35 && most > (flex_t)0.75 : least == 0 && most == 0);
            CHECK(!!(g_things[SPARE].flags & SITH_TF_EMITLIGHT) == has && g_things[SPARE].bExplicitThingLight == has);
            CHECK((sithSurface_numSurfaces >= 0) == has); // nothing is left running for a lamp that isn't there
            CHECK(sithDSS_ProcessAnimStatus(&stop) == 1 && sithSurface_numSurfaces < 0);
        }
    }
    puts("PASS lights that fade or pulse do so in the guest's game, stop with the host's, and stay as they end");
}

int main(void)
{
    g_scene = -1;
    test_guest();
    test_saved_game();
    test_saved_wall_replaces_thing_light();
    test_other_games();
    test_scene();
    test_marks();
    test_many_at_once();
    test_moving_walls();
    test_lights();
    jkCoop_ForgetLevel();
    printf("co-op late join: %d checks passed\n", g_checks);
    return 0;
}
