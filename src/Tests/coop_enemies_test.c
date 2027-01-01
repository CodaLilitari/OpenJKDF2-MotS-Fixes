// What a campaign's guest is told of the enemies.
//
// Only the host's game runs them and the scripts that make them. A guest has to get every one
// that a script makes, also where the thing it was made at is long gone in the guest's game,
// and has to see the ones that a script sends somewhere go there. Run by
// run_coop_world_test.py, which cuts the engine's own code out of the sources.
#include "Dss/sithMulti.h"
#include "Dss/sithDSS.h"
#include "Dss/sithDSSThing.h"
#include "World/sithThing.h"
#include "World/sithSector.h"
#include "World/sithTemplate.h"
#include "AI/sithAI.h"
#include "Cog/sithCog.h"
#include "General/stdMath.h"
#include "Primitives/rdMatrix.h"
#include "Primitives/rdVector.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks;
static const char* g_who = "";
#define CHECK(cond) do { ++g_checks; if (!(cond)) { fprintf(stderr, "FAIL coop_enemies_test line %d (%s): %s\n", __LINE__, g_who, #cond); exit(1); } } while (0)

enum { HOST, GUEST, NUM_GAMES };
enum { MARKER, SPARK, NUM_LOADED, NUM_THINGS = 8 };
typedef struct Game { SithWorld world; SithThing things[NUM_THINGS]; SithSector sectors[3]; int nextGuid; } Game;
static Game g_games[NUM_GAMES];
static int g_is, g_campaign, g_multi;
static SithThing g_templates[8];
static sithCog g_cog = {.trigId = SITH_MESSAGE_ENTERED};

SithWorld* sithWorld_g_pCurrentWorld;
int sithNet_isMulti, sithNet_isServer, sithNet_MultiModeFlags, g_submodeFlags;
int32_t Main_bMotsCompat;
int sithMessage_g_outputstream = 1;
uint32_t sithTime_g_msecGameTime;
SithMessage sithComm_netMsgTmp;
static HostServices g_services;
HostServices* pSithHS = &g_services;

int sithMulti_IsCoop(void) { return g_multi && g_campaign; }
#define stdPlatform_Printf(...) ((void)0)
int jk_printf(const char* f, ...) { (void)f; return 0; }
void stdPlatform_Memcpy32(void* to, const void* from, uint32_t n) { memcpy(to, from, n); }
void* _memcpy(void* to, const void* from, size_t n) { return memcpy(to, from, n); }
void* _memset(void* to, int v, size_t n) { return memset(to, v, n); }

static void be(int game)
{
    g_is = game;
    sithWorld_g_pCurrentWorld = &g_games[game].world;
    sithNet_isMulti = g_multi;
    sithNet_isServer = game == HOST;
}
static SithThing* thing_of(int game, int i) { return &g_games[game].things[i]; }

// Making things. The host's game gives each a number of its own, a guest's gives the ones it makes the host's.
SithSector* sithSector_GetPtrFromIdx(int i) { return i >= 0 && i < 3 ? &g_games[g_is].sectors[i] : NULL; }
SithThing* sithTemplate_GetTemplateByIndex(int i) { return i > 0 && i < 8 ? &g_templates[i] : NULL; }
SithThing* sithThing_CreateThingAtPos(SithThing* tmpl, const rdVector3* pos, const rdMatrix34* orient, SithSector* sector, SithThing* parent)
{
    (void)parent;
    for (int i = NUM_LOADED; i < NUM_THINGS; ++i)
    {
        SithThing* t = thing_of(g_is, i);
        if (t->type) continue;
        *t = *tmpl;
        t->idx = i;
        t->pTemplate = tmpl;
        t->position = *pos;
        t->orient = *orient;
        t->sector = sector;
        t->guid = (g_is + 1) << 16 | ++g_games[g_is].nextGuid;
        return t;
    }
    return NULL;
}
SithThing* sithThing_CreateThing(SithThing* tmpl, SithThing* at) { return sithThing_CreateThingAtPos(tmpl, &at->position, &at->orient, at->sector, 0); }
static void sithDSSThing_ApplyPendingTake(SithThing* thing) { (void)thing; }

int playerThingIdx;
static int g_destroyed;
void sithThing_DestroyThing(SithThing* thing) { (void)thing; ++g_destroyed; }
void sithDSSThing_DestroyThing(int32_t guid, int idTo) { (void)guid; (void)idTo; }
static SithMessage g_mail[8];
static int g_numMail;
int sithComm_SendMsgToPlayer(SithMessage* msg, int idTo, int outstream, int flags) { (void)outstream; (void)flags; CHECK(g_is == HOST && idTo == -1 && g_numMail < 8); g_mail[g_numMail++] = *msg; return 1; }

// What the script's call is given, and what it gives back.
static SithThing *g_cogThing, *g_cogTemplate;
static int g_made;
SithThing* sithCogExec_PopThing(sithCog* cog) { (void)cog; return g_cogThing; }
SithThing* sithCogExec_PopTemplate(sithCog* cog) { (void)cog; return g_cogTemplate; }
void sithCogExec_PushInt(sithCog* cog, int v) { (void)cog; g_made = v; }

// What the host's game says of an enemy.
static struct { rdVector3 pos; uint32_t at; } g_said[256];
static int g_numSaid, g_numStates;
void sithDSSThing_Pos(SithThing* thing, int idTo, int flags) { (void)flags; CHECK(idTo == -1 && g_numSaid < 256); g_said[g_numSaid].pos = thing->position; g_said[g_numSaid++].at = sithTime_g_msecGameTime; }
void sithDSSThing_UpdateState(SithThing* thing, int idTo, int outstream) { (void)thing; (void)idTo; (void)outstream; ++g_numStates; }
void sithDSSThing_FullDescription(SithThing* thing, int idTo, int outstream) { (void)thing; (void)idTo; (void)outstream; CHECK(0); }
void sithDSS_PuppetStatus(SithThing* thing, int idTo, int outstream) { (void)thing; (void)idTo; (void)outstream; CHECK(0); }
void sithDSS_AIStatus(SithAIControlBlock* actor, int idTo, int outstream) { (void)actor; (void)idTo; (void)outstream; CHECK(0); }
enum { SYNCS = 8 };
#undef SITH_MAX_SYNC_THINGS
#define SITH_MAX_SYNC_THINGS SYNCS
SithThing* sithNet_aSyncThings[SYNCS];
uint32_t sithNet_aSyncFlags[SYNCS], sithNet_syncIdx;
int sithMulti_multiModeFlags;
SithAIControlBlock sithAI_actors[SITHAI_MAX_ACTORS];
int sithAI_inittedActors;

static int g_thought;
void sithAI_InstinctUpdate(SithAIControlBlock* actor) { ++g_thought; actor->nextUpdate = sithTime_g_msecGameTime + 250; }
cog_flex_t sithCog_ThingSendMessageEx(SithThing* a, SithThing* b, SITH_MESSAGE m, cog_flex_t p0, cog_flex_t p1, cog_flex_t p2, cog_flex_t p3) { (void)a; (void)b; (void)m; (void)p0; (void)p1; (void)p2; (void)p3; return 0; }

#include "Gameplay/jkCoopFoes.h"
SithThing* sithPlayer_g_pLocalPlayerThing;
int jkCoopStart_IsRunning(void) { return 0; }
static int s_numBytes;
void jkCoopFoes_Send(void) { s_numBytes = 0; }
int sithDSSThing_WritePos(SithThing* t) { sithDSSThing_Pos(t, -1, 0); sithComm_netMsgTmp.netMsg.msg_size = 0; return 1; }

int _memcmp(const void* a, const void* b, size_t n) { return memcmp(a,b,n); }

#include "enemies.inc"

static flex_t apart(const rdVector3* a, const rdVector3* b) { return fmaxf(fabsf(a->x - b->x), fmaxf(fabsf(a->y - b->y), fabsf(a->z - b->z))); }
static void new_level(int campaign, int multi)
{
    static const int types[8] = {0, SITH_THING_ACTOR, SITH_THING_ITEM, SITH_THING_PARTICLE, SITH_THING_EXPLOSION, SITH_THING_GHOST};
    memset(g_games, 0, sizeof(g_games));
    g_campaign = campaign;
    g_multi = multi;
    sithMessage_g_outputstream = multi;
    g_numMail = g_numSaid = g_numStates = g_thought = 0;
    for (int i = 0; i < 8; ++i) { g_templates[i].idx = i; g_templates[i].type = types[i]; }
    for (int game = 0; game < NUM_GAMES; ++game)
    {
        Game* g = &g_games[game];
        g->world.aThings = g->things;
        g->world.numThingsLoaded = g->world.numThings = NUM_THINGS - 1;
        for (int i = 0; i < 3; ++i) g->sectors[i].id = i;
        // A marker that the level has had from the start, and a spark that the host's scripts made since.
        for (int i = 0; i < NUM_LOADED; ++i)
        {
            rdVector3 rot = {(flex_t)(10 * i), (flex_t)(75 + 60 * i), (flex_t)(-20 * i)};
            SithThing* t = &g->things[i];
            t->idx = i;
            t->guid = i == SPARK ? 0x10000 | 77 : i;
            t->type = i == SPARK ? SITH_THING_PARTICLE : SITH_THING_GHOST;
            t->sector = &g->sectors[1 + i];
            t->position = (rdVector3){(flex_t)(3 + i), -2, (flex_t)0.5};
            rdMatrix_BuildRotate34(&t->orient, &rot);
        }
        g->nextGuid = 100;
    }
    sithDSSThing_RemovedGuidOp(0, 0, 0);
    be(HOST);
}

// The host's script makes something at one of the two, and the guest hears of it. Returns the guest's copy.
static SithThing* make(int kind, int at, int bGone)
{
    be(HOST);
    g_cogThing = thing_of(HOST, at);
    g_cogTemplate = &g_templates[kind];
    g_numMail = 0;
    sithCogFunctionThing_CreateThing(&g_cog);
    CHECK(g_made >= NUM_LOADED && thing_of(HOST, g_made)->type == g_templates[kind].type);
    if (!g_multi) { CHECK(!g_numMail); return NULL; }
    CHECK(g_numMail == 1);
    be(GUEST);
    if (bGone) thing_of(GUEST, at)->type = SITH_THING_FREE;
    const int took = sithDSSThing_ProcessCreateThing(&g_mail[0]);
    SithThing* copy = sithThing_GetGuidThing(thing_of(HOST, g_made)->guid);
    CHECK(took == (copy != NULL));
    be(HOST);
    return copy;
}
static void alike(const SithThing* copy)
{
    const SithThing* made = thing_of(HOST, g_made);
    CHECK(copy && copy->type == made->type && copy->sector->id == made->sector->id && apart(&copy->position, &made->position) < (flex_t)0.001);
    CHECK((copy->flags & SITH_TF_INVULN) != 0); // it's the host's
    CHECK(apart(&copy->orient.lvec, &made->orient.lvec) < (flex_t)0.002);
}
static void making(void)
{
    for (int kind = 1; kind <= 2; ++kind) // an enemy, and something to pick up
    {
        new_level(1, 1);
        alike(make(kind, MARKER, 0));
        CHECK(g_mail[0].netMsg.msg_size == 10); // by the marker's number, as ever
        alike(make(kind, SPARK, 0));
        alike(make(kind, SPARK, 1));
    }
    // An effect goes by what it was made at, and a guest that hasn't got that does without.
    for (int kind = 3; kind <= 4; ++kind)
    {
        new_level(1, 1);
        alike(make(kind, SPARK, 0));
        CHECK(!make(kind, SPARK, 1));
    }
    // Other games send what they always have.
    for (int kind = 1; kind <= 4; ++kind)
    {
        new_level(0, 1);
        alike(make(kind, SPARK, 0));
        CHECK(g_mail[0].netMsg.msg_size == 10);
        CHECK(!make(kind, SPARK, 1));
    }
    new_level(1, 0);
    make(1, SPARK, 0);
}

// As a scene ends, each game's own script clears its camera away, by its slot. The camera may be long gone for a guest
// who came later, and something of the host's in that slot.
static int gone(int game, int slot, int guid, int message, int campaign, int multi)
{
    new_level(campaign, multi);
    be(game);
    playerThingIdx = game == GUEST;
    g_cog.trigId = message;
    g_cogThing = thing_of(game, slot);
    g_cogThing->guid = guid;
    g_destroyed = 0;
    sithCogFunctionThing_DestroyThing(&g_cog);
    g_cog.trigId = SITH_MESSAGE_ENTERED;
    playerThingIdx = 0;
    be(HOST);
    return g_destroyed;
}
static void clearing_away(void)
{
    enum { HOSTS = 0x10000 | 5, OWN = 0x20000 | 5 };
    CHECK(gone(GUEST, MARKER, MARKER, SITH_MESSAGE_STARTUP, 1, 1)); // the camera itself
    CHECK(gone(GUEST, SPARK, OWN, SITH_MESSAGE_STARTUP, 1, 1));
    CHECK(!gone(GUEST, SPARK, HOSTS, SITH_MESSAGE_STARTUP, 1, 1));
    CHECK(gone(GUEST, SPARK, HOSTS, SITH_MESSAGE_ENTERED, 1, 1)); // what a guest's player does
    CHECK(gone(HOST, SPARK, HOSTS, SITH_MESSAGE_STARTUP, 1, 1));
    CHECK(gone(HOST, SPARK, OWN, SITH_MESSAGE_STARTUP, 1, 1));
    CHECK(gone(GUEST, SPARK, HOSTS, SITH_MESSAGE_STARTUP, 0, 1)); // other games as ever
    CHECK(gone(HOST, SPARK, HOSTS, SITH_MESSAGE_STARTUP, 0, 0));
}

// An enemy walks for two seconds and then stands for three. How often does the host say where it is, and where was it last?
static void walk(int mode, int thinks)
{
    SithAIControlBlock* ai = &sithAI_actors[0];
    SithThing* t = thing_of(HOST, MARKER);
    static SithAIClass mind;
    be(HOST);
    memset(sithAI_actors, 0, sizeof(sithAI_actors));
    jkCoopFoes_Reset();
    t->type = SITH_THING_ACTOR;
    t->moveType = SITH_MT_PHYSICS;
    t->actorParams.health = 60;
    t->actor = ai;
    ai->thing = t;
    ai->pClass = &mind;
    ai->flags = mode | SITHAI_MODE_MOVING;
    for (int n = 0; n < 300; ++n)
    {
        sithTime_g_msecGameTime += 16;
        if (n < 125) t->position.x += (flex_t)0.01;
        else ai->flags &= ~SITHAI_MODE_MOVING;
        sithAI_Process();
        sithThing_SyncThings();
    }
    CHECK(thinks ? g_thought > 10 : !g_thought);
}
static void walking(void)
{
    // As it goes about its own business.
    new_level(1, 1);
    walk(SITHAI_MODE_ACTIVE, 1);
    CHECK(g_numSaid >= 15 && g_numSaid <= 21 && g_numStates == 1 && apart(&g_said[g_numSaid - 1].pos, &thing_of(HOST, MARKER)->position) == 0);
    // A changed state gets through; an identical one is only refreshed after ten seconds.
    SithThing* enemy = thing_of(HOST, MARKER);
    enemy->light = (flex_t)0.25;
    for (int i = 0; i < 64; ++i)
    {
        sithTime_g_msecGameTime += 16;
        sithAI_Process();
        sithThing_SyncThings();
    }
    CHECK(g_numStates == 2);
    for (int i = 0; i < 625; ++i)
    {
        sithTime_g_msecGameTime += 16;
        sithAI_Process();
        sithThing_SyncThings();
    }
    CHECK(g_numStates == 3 && g_numSaid >= 17 && g_numSaid <= 24);
    // Where a script sends it, with its own mind switched off: ten times a second, once more where it stops, and then no more.
    new_level(1, 1);
    const uint32_t from = sithTime_g_msecGameTime;
    walk(SITHAI_MODE_DISABLED, 0);
    CHECK(g_numSaid >= 15 && g_numSaid <= 21 && !g_numStates);
    CHECK(apart(&g_said[g_numSaid - 1].pos, &thing_of(HOST, MARKER)->position) == 0 && g_said[g_numSaid - 1].at - from < 2100);
    for (int i = 1; i + 1 < g_numSaid; ++i) CHECK(g_said[i].at - g_said[i - 1].at >= 100 && g_said[i].at - g_said[i - 1].at < 130);
    // One that sleeps isn't followed, nor is anybody by a guest or in other games.
    new_level(1, 1);
    walk(SITHAI_MODE_DISABLED | SITHAI_MODE_SLEEPING, 0);
    CHECK(!g_numSaid);
    new_level(0, 1);
    walk(SITHAI_MODE_DISABLED, 0);
    CHECK(!g_numSaid);
    new_level(1, 0);
    walk(SITHAI_MODE_DISABLED, 0);
    CHECK(!g_numSaid);
}

int main(void)
{
    for (Main_bMotsCompat = 0; Main_bMotsCompat < 2; ++Main_bMotsCompat)
    {
        g_who = Main_bMotsCompat ? "Mysteries of the Sith" : "Jedi Knight";
        making();
        clearing_away();
        walking();
    }
    printf("co-op enemies: %d checks passed\n", g_checks);
    return 0;
}
