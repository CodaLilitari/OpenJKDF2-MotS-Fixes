// A campaign's guest starts a level that the host has already been through.
//
// The host sends the level as it is by then. After that the guest's own scripts
// start it (SITH_MESSAGE_STARTUP), as they do in every game. What only they set up
// has to stay. What the host opened, used, moved or switched off must not go back
// to how the level began. Run by campaign-late-join-test.sh, which cuts the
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
#define CHECK(cond) do { ++g_checks; if (!(cond)) { fprintf(stderr, "FAIL campaign-late-join-test line %d (%s): %s\n", __LINE__, g_who, #cond); exit(1); } } while (0)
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

enum { FORCEFIELD, SWITCH, SIGN, CONVEYOR, WATERFALL, DOOR_SIDE, WALL_LIGHT, NUM_SURFACES };
enum { DOOR, FLOODED, HALL, ROOM, NUM_SECTORS };
enum { LIFT, MOVING_LIFT, CRATE, PLAYER, GONE, BOX, NOWHERE, LAMP, SPARE, NUM_THINGS };
enum { HOST_SLOT, GUEST_SLOT };

static SithWorld g_world;
SithWorld* sithWorld_g_pCurrentWorld = &g_world;
static SithSurface g_surfaces[NUM_SURFACES];
static SithSurfaceAdjoin g_adjoins[NUM_SURFACES];
static SithSector g_sectors[NUM_SECTORS];
static SithThing g_things[NUM_THINGS];
static rdMaterial g_material = {.num_texinfo = 8};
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
static SithMessage g_sent[16];
static int g_numSent, g_sentTo;
SithThing* sithPlayer_g_pLocalPlayerThing;
DPID stdComm_dplayIdSelf = 2;
SithSector* sithSector_aModifiedSectors[16];
int sithSector_aSyncFlags[16];
uint32_t sithSector_numModifiedSectors;
static int g_movingSounds, g_told;

int sithMulti_IsCoop(void) { return sithNet_isMulti && g_campaign; }
int sithComm_SendMsgToPlayer(SithMessage* msg, int idTo, int outstream, int flags) { (void)outstream; (void)flags; CHECK(g_numSent < 16); g_sent[g_numSent++] = *msg; g_sentTo = idTo; return 1; }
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
void sithPlayer_NewPlayer(SithThing* thing) { (void)thing; }
void sithMulti_SendWelcome(int from, int slot, int to) { (void)from; (void)slot; (void)to; }
void sithCog_SendMessage(sithCog* cog, int32_t msg, int32_t a, int32_t b, int32_t c, int32_t d, int32_t e) { (void)cog; (void)msg; (void)a; (void)b; (void)c; (void)d; (void)e; }
const char* sithGamesave_AutosaveMapName(void) { return ""; }
#define stdString_snprintf snprintf
#define stdFnames_ChangeExt(a, b) ((void)0)
#define sithGamesave_Save(...) 0
#undef sithInterp_Snap
#define sithInterp_Snap(thing) ((void)(thing))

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
void sithSurface_SyncSurface(SithSurface* surface) { surface->flags |= SITH_SURFACE_CHANGED; }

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
    sithSector_HideSectorAdjoins(&g_sectors[DOOR]);
    g_sectors[DOOR].extraLight = 0;
    g_sectors[FLOODED].flags &= ~SITH_SECTOR_UNDERWATER;
    g_sectors[HALL].extraLight = 0.5;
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
void sithCog_BroadcastMessage(int32_t msg, int32_t a, int32_t b, int32_t c, int32_t d)
{
    (void)a; (void)b; (void)c; (void)d;
    CHECK(msg == SITH_MESSAGE_STARTUP);
    level_scripts_start();
}

#include "late-join.inc"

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
    }
    g_surfaces[FORCEFIELD].pAdjoin = &g_adjoins[FORCEFIELD];
    g_surfaces[DOOR_SIDE].pAdjoin = &g_adjoins[DOOR_SIDE];
    g_sectors[DOOR].adjoins = &g_adjoins[DOOR_SIDE];
    for (int i = 0; i < NUM_SECTORS; ++i) g_sectors[i].id = i;
    for (int i = 0; i < NUM_THINGS; ++i)
    {
        g_things[i].type = i == PLAYER ? SITH_THING_PLAYER : SITH_THING_COG;
        g_things[i].moveType = i == PLAYER ? SITH_MT_PHYSICS : SITH_MT_PATH;
        g_things[i].idx = i;
        g_things[i].guid = 100 + i;
        g_things[i].signature = 1000 * (playerThingIdx + 1) + i; // each game counts its own
        g_things[i].sector = i == NOWHERE ? NULL : &g_sectors[DOOR];
    }
    g_movingSounds = g_told = g_numSent = 0;
}

// The level as the host has it after a while, by way of the engine's own marks.
static void played_level(void)
{
    g_surfaces[FORCEFIELD].surfaceInfo.face.geometryMode = 0;
    g_adjoins[FORCEFIELD].flags = 7;
    g_surfaces[FORCEFIELD].flags |= SITH_SURFACE_CHANGED;
    g_surfaces[SWITCH].surfaceInfo.face.wallCel = 1;
    g_surfaces[SWITCH].flags |= SITH_SURFACE_CHANGED;
    // Its light came up as the level started, and has long been at its brightest.
    g_surfaces[WALL_LIGHT].surfaceInfo.face.extraLight = (flex_t)0.2;
    sithSurface_SurfaceLightAnim(&g_surfaces[WALL_LIGHT], 1, (flex_t)0.25);
    run_for(8);
    CHECK(sithSurface_numSurfaces < 0 && g_surfaces[WALL_LIGHT].surfaceInfo.face.extraLight == 1);
    sithSector_ShowSectorAdjoins(&g_sectors[DOOR]);
    sithSector_SyncSector(&g_sectors[DOOR], 0);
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

static void test_start(void)
{
    static const struct { const char* who; int multi, campaign, server, slot; } games[] = {
        {"a campaign's guest", 1, 1, 0, GUEST_SLOT}, {"its host", 1, 1, 1, HOST_SLOT}, {"a joiner in an ordinary match", 1, 0, 0, GUEST_SLOT}, {"single player", 0, 0, 0, HOST_SLOT}};
    for (size_t n = 0; n < sizeof(games) / sizeof(games[0]); ++n)
    {
        int guest = n == 0;
        g_who = games[n].who;
        new_level();
        sithNet_isMulti = 1;
        sithNet_isServer = g_campaign = 1; // the marks are a campaign host's
        played_level();
        // The host's own conveyor and waterfall, sent to the guest ten minutes on by the
        // host's clock. Its sign has been shot, and the host's game has no more of it.
        SithMessage sent[16], stop = {0};
        int numSent = 0;
        if (guest)
        {
            playerThingIdx = HOST_SLOT;
            sithNet_isServer = 1;
            begin_anim(CONVEYOR, 0x120000);
            begin_cels(WATERFALL, 600000);
            sithSurface_SyncFullTo(7, 1);
            memcpy(sent, g_sent, sizeof(sent));
            numSent = g_numSent;
            CHECK(numSent == 2 && g_sentTo == 7);
            sithCog cog = {0};
            g_cogSurface = CONVEYOR;
            sithCogFunction_StopSurfaceAnim(&cog); // later, see below
            stop = g_sent[g_numSent - 1];
            g_surfaces[CONVEYOR].flags = 0;
            forget_anims();
        }
        sithNet_isMulti = games[n].multi;
        g_campaign = games[n].campaign;
        sithNet_isServer = games[n].server;
        playerThingIdx = games[n].slot;
        sithTime_g_msecGameTime = 5000; // it starts over with the level
        for (int i = 0; i < numSent; ++i) CHECK(sithDSS_ProcessAnimStatus(&sent[i]) == 1);
        sithPlayer_g_pLocalPlayerThing = &g_things[PLAYER];

        sithOpenPostProcess();

        // What only a level's scripts set up is there in every game.
        CHECK(g_surfaces[SIGN].surfaceInfo.face.wallCel == 3 && g_sectors[HALL].extraLight == (flex_t)0.5);
        CHECK(g_things[PLAYER].flags & SITH_TF_INVULN);
        CHECK(g_things[GONE].type == 0);
        CHECK(g_things[NOWHERE].flags & SITH_TF_DISABLED); // the host sends nothing of it
        // The rest is the host's, for the guest alone.
        CHECK(g_surfaces[FORCEFIELD].surfaceInfo.face.geometryMode == (guest ? 0 : 4));
        CHECK(g_adjoins[FORCEFIELD].flags == (guest ? 7 : 5));
        CHECK(g_surfaces[SWITCH].surfaceInfo.face.wallCel == (guest ? 1 : 0));
        CHECK(g_surfaces[WALL_LIGHT].surfaceInfo.face.extraLight == (guest ? 1 : (flex_t)0.2) && anims_of(WALL_LIGHT, games[n].slot) == !guest);
        CHECK(!!(g_sectors[DOOR].flags & SITH_SECTOR_ADJOINSOFF) == !guest);
        CHECK(!!(g_adjoins[DOOR_SIDE].flags & 1) == guest);
        CHECK(g_sectors[DOOR].extraLight == (guest ? 1 : 0));
        CHECK(!!(g_sectors[FLOODED].flags & SITH_SECTOR_UNDERWATER) == guest);
        CHECK(g_things[LIFT].trackParams.flags == (guest ? 0 : 5) && g_things[LIFT].goalframe == (guest ? 1 : 0));
        CHECK(g_things[LIFT].position.z == 2 && g_things[LIFT].curframe == 1);
        CHECK(g_things[MOVING_LIFT].trackParams.flags == 5 && g_things[MOVING_LIFT].goalframe == (guest ? 1 : 0));
        CHECK(g_things[MOVING_LIFT].trackParams.moveVel == (guest ? (flex_t)0.5 : (flex_t)0.25));
        CHECK(!!(g_things[CRATE].flags & SITH_TF_DISABLED) == !guest && g_things[CRATE].light == (guest ? 0 : 1));
        CHECK(g_things[BOX].position.z == (guest ? 0 : 9) && g_things[BOX].sector == &g_sectors[guest ? FLOODED : HALL]);
        CHECK(!(g_things[BOX].flags & SITH_TF_DISABLED));
        // Only the lift that moves is heard, and no script hears of any of this.
        CHECK(g_movingSounds == (guest ? 1 : 2) && g_told == 0);

        // One of each that moves by itself, by the host's numbers, and running.
        int whose = guest ? HOST_SLOT : games[n].slot;
        CHECK(anims_of(CONVEYOR, whose) == 1 && anims_of(WATERFALL, whose) == 1);
        for (int i = 0; i <= sithSurface_numSurfaces; ++i)
            if (sithSurface_aSurfaces[i].flags & 0x200000) CHECK(sithSurface_aSurfaces[i].field_30 <= sithTime_g_msecGameTime + 100);
        CHECK(g_surfaces[CONVEYOR].flags & SITH_SURFACE_SCROLLING);
        CHECK(!s_keptSurfaces && !s_keptSectors && !s_keptThings);
        if (guest)
        {
            // And when the host stops the conveyor, the guest's lets go as well.
            CHECK(sithDSS_ProcessAnimStatus(&stop) == 1);
            CHECK(anims_of(CONVEYOR, whose) == 0 && anims_of(WATERFALL, whose) == 1);
            CHECK(!(g_surfaces[CONVEYOR].flags & SITH_SURFACE_SCROLLING));
        }
    }
    puts("PASS a guest's own start leaves the level as the host has it, and adds what only it can");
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
            CHECK(!!(g_sectors[DOOR].flags & SITH_SECTOR_SYNC) == (flags || campaign));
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
    sithSurface_SyncFullTo(7, 1);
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
    test_start();
    test_marks();
    test_moving_walls();
    test_lights();
    printf("campaign late join: %d checks passed\n", g_checks);
    return 0;
}
