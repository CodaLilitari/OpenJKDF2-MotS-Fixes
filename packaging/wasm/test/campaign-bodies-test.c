// Where bodies and dropped things come to rest in a campaign.
//
// They fall and roll in each game by itself. The host's game says where they are on their way and
// where they lie at the end, and a guest's puts them there. Two games with a floor of two rooms and
// a lift, each with a frame time of its own, stand in for the real physics. Run by
// campaign-bodies-test.sh, which cuts the engine's own code out of the sources.
#include "Dss/sithMulti.h"
#include "Dss/sithDSSThing.h"
#include "Gameplay/jkCoop.h"
#include "World/sithThing.h"
#include "World/sithSector.h"
#include "Engine/sithPhysics.h"
#include "General/stdMath.h"
#include "Primitives/rdMatrix.h"
#include "Primitives/rdVector.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks;
static const char* g_who = "";
#define CHECK(cond) do { ++g_checks; if (!(cond)) { fprintf(stderr, "FAIL campaign-bodies-test line %d (%s): %s\n", __LINE__, g_who, #cond); exit(1); } } while (0)

enum { HOST, GUEST, NUM_GAMES };
enum { BODY, DYING, GUN, WALKER, PLAYER, SHOT, STATUE, LIFT, NUM_THINGS };
typedef struct Game { SithWorld world; SithThing things[NUM_THINGS]; SithSector sectors[2]; SithSurface floors[2]; } Game;
static Game g_games[NUM_GAMES];
static int g_is, g_campaign, g_numFloors;

SithWorld* sithWorld_g_pCurrentWorld;
int sithNet_isMulti = 1, sithNet_isServer;
int32_t Main_bMotsCompat;
uint32_t sithTime_g_msecGameTime;
SithMessage sithComm_netMsgTmp;
int sithMulti_IsCoop(void) { return g_campaign; }
void sithActor_SetHeadPYR(SithThing* thing, const rdVector3* angles) { (void)thing; (void)angles; }
void sithPuppet_SetNetVelocity(SithThing* thing, const rdVector3* vel) { (void)thing; (void)vel; }
int stdComm_WSRelay_SendOwnPos(SithThing* thing, int idTo, int flags) { (void)thing; (void)idTo; (void)flags; return 0; }
int stdComm_WSRelay_TakeMotion(SithThing* thing, SithMessage* msg) { (void)thing; (void)msg; return 0; }
void stdComm_WSRelay_NotePos(SithThing* thing, int from) { (void)thing; (void)from; }
static int sithDSSThing_DuelOwner(SithThing* thing, SithMessage* msg) { (void)thing; (void)msg; return 1; }
static const SithThing* g_snapped; // drawn where it's been put, rather than on its way there
#undef sithInterp_Snap
#define sithInterp_Snap(thing) (g_snapped = (thing))
#undef SITHINTERP_COOP
int jk_printf(const char* f, ...) { (void)f; return 0; }
void stdPlatform_Memcpy32(void* to, const void* from, uint32_t n) { memcpy(to, from, n); }
static HostServices g_services;
HostServices* pSithHS = &g_services;

static void be(int game) { g_is = game; sithWorld_g_pCurrentWorld = &g_games[game].world; sithNet_isServer = game == HOST; }
static SithThing* thing_of(int game, int i) { return &g_games[game].things[i]; }

// The floor: a room on each side of x = 1, and a lift half a unit high between x = 3 and 4.
static flex_t floor_at(flex_t x) { return x >= 3 && x < 4 ? 0.5 : 0; }
SithSector* sithSector_GetPtrFromIdx(int i) { return i >= 0 && i < 2 ? &g_games[g_is].sectors[i] : NULL; }
void sithThing_SetSector(SithThing* thing, SithSector* sector, int bNoNotify) { (void)bNoNotify; thing->sector = sector; }
int sithThing_DetachThing(SithThing* thing) { thing->attach_flags = 0; thing->attachedSurface = NULL; thing->attachedThing = NULL; return 0; }
void sithPhysics_FindFloor(SithThing* thing, int bQuiet)
{
    Game* g = &g_games[g_is];
    CHECK(bQuiet);
    ++g_numFloors;
    sithThing_DetachThing(thing);
    if (fabsf(thing->position.z - floor_at(thing->position.x)) > 0.01f) return;
    if (floor_at(thing->position.x) > 0) { thing->attach_flags = SITH_ATTACH_THINGFACE; thing->attachedThing = &g->things[LIFT]; thing->physicsParams.vel.x = 9; } // as the lift goes
    else { thing->attach_flags = SITH_ATTACH_SURFACE; thing->attachedSurface = &g->floors[thing->position.x >= 1]; }
}

// The messages. Those that nobody makes sure of can be lost.
static struct { SithMessage msg; int sure; } g_mail[4096];
static int g_numMail;
int sithComm_SendMsgToPlayer(SithMessage* msg, int idTo, int outstream, int flags)
{
    (void)outstream;
    CHECK(g_is == HOST && idTo == -1 && msg->netMsg.cogMsgId == DSS_THINGPOS && g_numMail < 4096);
    g_mail[g_numMail].msg = *msg;
    g_mail[g_numMail++].sure = flags;
    return 1;
}

static struct jkCoopFalling { int32_t guid; uint32_t toldMs; } s_aFalling[SITH_MAX_THINGS];
typedef struct jkCoopFalling jkCoopFalling;
#include "bodies.inc"

static void new_level(void)
{
    static const int types[NUM_THINGS] = {SITH_THING_CORPSE, SITH_THING_ACTOR, SITH_THING_ITEM, SITH_THING_ACTOR, SITH_THING_PLAYER, SITH_THING_WEAPON, SITH_THING_ITEM, SITH_THING_COG};
    memset(g_games, 0, sizeof(g_games));
    memset(s_aFalling, 0xFF, sizeof(s_aFalling)); // jkCoop_ResetLevelState
    g_numMail = g_numFloors = 0;
    sithTime_g_msecGameTime = 5000;
    for (int game = 0; game < NUM_GAMES; ++game)
    {
        Game* g = &g_games[game];
        g->world.aThings = g->things;
        g->world.numThings = g->world.numThingsLoaded = NUM_THINGS - 1;
        g->sectors[1].id = 1;
        be(game);
        for (int i = 0; i < NUM_THINGS; ++i)
        {
            SithThing* t = &g->things[i];
            t->idx = t->guid = i;
            t->type = types[i];
            t->moveType = i == STATUE ? SITH_MT_NONE : i == LIFT ? SITH_MT_PATH : SITH_MT_PHYSICS;
            t->sector = &g->sectors[0];
            t->orient = rdroid_identMatrix34;
            t->position.y = i;
            t->physicsParams.flags = SITH_PF_USEGRAVITY;
            if (i < PLAYER) sithPhysics_FindFloor(t, 1);
            rdVector_Zero3(&t->physicsParams.vel);
        }
        g->things[WALKER].actorParams.health = 30; // and the dying have none
    }
    g_numFloors = 0;
}

// What stands in for the engine's physics, the same in both games: things fall, and slide until they lie still.
static void fall(int game, flex_t seconds)
{
    be(game);
    for (int i = BODY; i <= GUN; ++i)
    {
        SithThing* t = thing_of(game, i);
        rdVector3* v = &t->physicsParams.vel;
        if (!t->attach_flags)
            v->z -= 4 * seconds;
        else
        {
            rdVector_Scale3Acc(v, 1 - 3 * seconds);
            if (rdVector_Len3(v) < 0.02) rdVector_Zero3(v);
        }
        if (rdVector_IsZero3(v)) continue;
        rdVector_ScaleAdd3Acc(&t->position, v, seconds);
        t->sector = &g_games[game].sectors[t->position.x >= 1];
        const flex_t ground = floor_at(t->position.x);
        if (t->position.z > ground) { if (t->attach_flags) sithThing_DetachThing(t); continue; }
        const rdVector3 was = *v;
        t->position.z = ground;
        sithPhysics_FindFloor(t, 1);
        *v = was;
        v->z = 0;
    }
}

// Both games for some seconds. lost: none of the messages that nobody makes sure of arrives. The host's looks at
// what falls each so many frames.
static void play(flex_t seconds, int lost, int each)
{
    int read = 0, frame = 0;
    flex_t mine = 0, theirs = 0;
    for (; mine < seconds; mine += 0.016)
    {
        fall(HOST, 0.016);
        sithTime_g_msecGameTime += 16;
        if (++frame % each == 0) jkCoop_SyncFallingThings();
        for (; theirs < mine; theirs += 0.023) fall(GUEST, 0.023);
        be(GUEST);
        for (; read < g_numMail; ++read)
            if (g_mail[read].sure || !lost) sithDSSThing_ProcessPos(&g_mail[read].msg);
    }
    be(HOST);
}
static void throw(int i, flex_t x, flex_t z)
{
    SithThing* t = thing_of(HOST, i);
    sithThing_DetachThing(t);
    t->physicsParams.vel = (rdVector3){x, 0, z};
}
static int told(int i, int sure)
{
    int n = 0;
    for (int k = 0; k < g_numMail; ++k) { int guid; memcpy(&guid, g_mail[k].msg.pktData, 4); n += guid == (int)thing_of(HOST, i)->guid && g_mail[k].sure == sure; }
    return n;
}

static void lying(void)
{
    for (int lost = 0; lost < 2; ++lost)
    {
        for (flex_t x = -3; x <= 3; x += 0.25)
        {
            new_level();
            for (int i = BODY; i <= GUN; ++i) throw(i, x + i * (flex_t)0.1, 2);
            play(6, lost, 1);
            for (int i = BODY; i <= GUN; ++i)
            {
                const SithThing *h = thing_of(HOST, i), *g = thing_of(GUEST, i);
                CHECK(rdVector_IsZero3(&h->physicsParams.vel) && rdVector_IsZero3(&g->physicsParams.vel));
                CHECK(rdVector_Dist3(&h->position, &g->position) < 0.0002);
                CHECK(h->sector->id == g->sector->id && h->attach_flags && h->attach_flags == g->attach_flags);
                CHECK((h->attachedSurface ? h->attachedSurface - g_games[HOST].floors : -1) == (g->attachedSurface ? g->attachedSurface - g_games[GUEST].floors : -1));
                CHECK(!h->attachedThing == !g->attachedThing);
                CHECK(told(i, 1) == 1 && told(i, 0) >= 2 && told(i, 0) <= 6 * 4 + 1);
            }
            CHECK(told(WALKER, 0) + told(WALKER, 1) + told(PLAYER, 0) + told(PLAYER, 1) + told(SHOT, 0) + told(SHOT, 1) == 0);
            const int before = g_numMail;
            play(3, 0, 1);
            CHECK(g_numMail == before); // once is enough
        }
    }
}

// Things that the host has made since, and whoever dies, in a game that stops for a moment now and then: the
// next look at them can come when they have landed already.
static void between_two_looks(void)
{
    for (int each = 1; each <= 120; each += 17)
    {
        for (int here = 0; here < 2; ++here) // at rest where they are, or in the air
        {
            new_level();
            for (int game = HOST; game <= GUEST; ++game)
            {
                be(game);
                thing_of(game, GUN)->guid = 0x10000 | 77;
                for (int i = BODY; i <= GUN && !here; ++i)
                {
                    sithThing_DetachThing(thing_of(game, i));
                    thing_of(game, i)->position.z = game == HOST ? 0.3 : 0.1; // and not at one place in both
                    thing_of(game, i)->position.x = 0.1 * i;
                }
            }
            be(HOST);
            if (each == 1) jkCoop_SyncFallingThings(); // before it has begun to fall
            CHECK(here || !g_numMail);
            play(5, 0, each);
            for (int i = BODY; i <= GUN; ++i)
            {
                CHECK(told(i, 1) == 1);
                CHECK(rdVector_Dist3(&thing_of(HOST, i)->position, &thing_of(GUEST, i)->position) < 0.0002);
                CHECK(thing_of(GUEST, i)->attach_flags == SITH_ATTACH_SURFACE);
            }
        }
    }
    // One that floats, and one that nothing pulls down.
    for (int i = 0; i < 3; ++i)
    {
        new_level();
        be(HOST);
        SithThing* t = thing_of(HOST, BODY);
        sithThing_DetachThing(t);
        if (i == 1) t->sector->flags |= SITH_SECTOR_UNDERWATER;
        if (i == 2) t->physicsParams.flags = 0;
        jkCoop_SyncFallingThings();
        CHECK(told(BODY, 1) == (i > 0));
    }
}

// Who walks, runs or flies is told of elsewhere. What floats and never rests is told of four times a second.
static void others(void)
{
    new_level();
    for (int i = WALKER; i <= STATUE; ++i) thing_of(HOST, i)->physicsParams.vel.x = 1;
    play(2, 0, 1);
    CHECK(g_numMail == 2 && told(BODY, 1) == 1 && told(DYING, 1) == 1); // the level's own gun has lain there from the start
    be(HOST);
    for (int k = 0; k < 625; ++k)
    {
        sithTime_g_msecGameTime += 16;
        thing_of(HOST, GUN)->physicsParams.vel.z = k % 2 ? 0.1 : -0.1;
        jkCoop_SyncFallingThings();
    }
    CHECK(told(GUN, 0) >= 38 && told(GUN, 0) <= 41 && !told(GUN, 1));
    // The next level's clock starts anew.
    g_numMail = 0;
    sithTime_g_msecGameTime = 0;
    jkCoop_SyncFallingThings();
    CHECK(told(GUN, 0) == 1);
    sithTime_g_msecGameTime = 16;
    jkCoop_SyncFallingThings();
    CHECK(told(GUN, 0) == 1);
}

// One message about somebody or something at rest. What does a game make of it?
static void take(int game, int i, flex_t x, int attached, int attachedThere)
{
    new_level();
    be(HOST);
    SithThing* t = thing_of(HOST, i);
    t->position.x = x;
    t->position.z = floor_at(x);
    t->sector = &g_games[HOST].sectors[x >= 1];
    t->attach_flags = attached;
    sithDSSThing_Pos(t, -1, 1);
    be(game);
    if (attachedThere) thing_of(game, i)->attach_flags = attachedThere < 0 ? 0 : attachedThere;
    if (game == HOST) thing_of(HOST, i)->position.x = 0;
    g_numFloors = 0;
    g_snapped = NULL;
    CHECK(sithDSSThing_ProcessPos(&g_mail[0].msg));
}
static void at_rest(void)
{
    const SithThing* t = thing_of(GUEST, GUN);
    take(GUEST, GUN, 0.4, SITH_ATTACH_SURFACE, 0);
    CHECK(t->position.x == thing_of(HOST, GUN)->position.x && rdVector_IsZero3(&t->physicsParams.vel) && g_numFloors == 1 && g_snapped == t);
    take(GUEST, GUN, 3.5, SITH_ATTACH_THINGFACE, 0); // on the lift
    CHECK(t->attachedThing == thing_of(GUEST, LIFT) && rdVector_IsZero3(&t->physicsParams.vel) && t->sector->id == 1);
    take(GUEST, GUN, 0, SITH_ATTACH_SURFACE, 0); // it's there already
    CHECK(!g_numFloors && t->attach_flags == SITH_ATTACH_SURFACE);
    take(GUEST, GUN, 0, SITH_ATTACH_SURFACE, -1); // it has just come with the level
    CHECK(g_numFloors == 1 && t->attach_flags == SITH_ATTACH_SURFACE);
    take(GUEST, GUN, 0, 0, -1); // it floats
    CHECK(!g_numFloors && !t->attach_flags);
    take(GUEST, GUN, 0.4, SITH_ATTACH_NOMOVE | SITH_ATTACH_THING, SITH_ATTACH_NOMOVE | SITH_ATTACH_THING); // held by a script
    CHECK(!g_numFloors && t->attach_flags == (SITH_ATTACH_NOMOVE | SITH_ATTACH_THING) && t->position.x > 0.39);
    // Those who walk go there, as ever, and so does everything in the host's own game and in other games.
    take(GUEST, WALKER, 0.4, SITH_ATTACH_SURFACE, 0);
    CHECK(thing_of(GUEST, WALKER)->position.x == 0 && thing_of(GUEST, WALKER)->physicsParams.vel.x > 1.5 && !g_numFloors);
    take(HOST, GUN, 0.4, SITH_ATTACH_SURFACE, 0);
    CHECK(thing_of(HOST, GUN)->position.x == 0 && thing_of(HOST, GUN)->physicsParams.vel.x > 1.5);
    g_campaign = 0;
    take(GUEST, GUN, 0.4, SITH_ATTACH_SURFACE, 0);
    CHECK(t->position.x == 0 && t->physicsParams.vel.x > 1.5);
    g_campaign = 1;
}

int main(void)
{
    g_campaign = 1;
    for (Main_bMotsCompat = 0; Main_bMotsCompat <= 1; ++Main_bMotsCompat)
    {
        g_who = Main_bMotsCompat ? "Mysteries of the Sith" : "Jedi Knight";
        lying();
        between_two_looks();
        others();
        at_rest();
    }
    printf("campaign bodies: %d checks passed\n", g_checks);
    return 0;
}
