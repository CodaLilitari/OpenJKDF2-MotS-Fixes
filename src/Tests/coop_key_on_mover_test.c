// A level's script plays a key on something that otherwise goes from stop to stop, such as
// a pump's pistons or a ship that takes off.
//
// The key moves it from where it stands. The game that runs the script saw to that and the
// others didn't: there it went from where it had last set off, or from the middle of the map.
// Here are two games, with the engine's own code for the script's call, the messages and the
// moving. A campaign's guest who comes while a key is playing sees the rest of it.
// Run by run_coop_world_test.py, which cuts some of that out of the sources.
#include "Dss/sithMulti.h"
#include "Dss/sithDSS.h"
#include "Dss/sithDSSThing.h"
#include "World/sithThing.h"
#include "World/sithTrackThing.h"
#include "World/sithSoundClass.h"
#include "Engine/sithCollision.h"
#include "Engine/sithPuppet.h"
#include "Cog/sithCog.h"
#include "Gameplay/jkCoop.h"
#include "General/stdMath.h"
#include "General/stdConffile.h"
#include "Primitives/rdMatrix.h"
#include "Primitives/rdVector.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks;
static const char* g_who = "";
#define CHECK(cond) do { ++g_checks; if (!(cond)) { fprintf(stderr, "FAIL coop_key_on_mover_test line %d (%s): %s\n", __LINE__, g_who, #cond); exit(1); } } while (0)
#undef SITH_ASSERTREL
#define SITH_ASSERTREL(cond) ((void)0)

enum { HOST, GUEST, NUM_GAMES };
enum { PISTON, SHIP, LIFT, ENEMY, NUM_THINGS };
enum { LATE = 5, KEY = 3 };
#define DT ((flex_t)0.0625)

typedef struct Game { SithWorld world; SithThing things[NUM_THINGS]; rdPuppet puppets[NUM_THINGS]; sithPuppet states[NUM_THINGS]; rdMatrix34 joints[NUM_THINGS]; SithPathFrame stops[2]; } Game;
static Game g_games[NUM_GAMES];
static int g_is, g_reported;
static rdModel3 g_model = {.numHNodes = 1};
static rdKeyframe g_key = {.id = KEY};
static SithPuppetClass g_class;
static sithCog g_cog = {.trigId = SITH_MESSAGE_ACTIVATE};

SithThing* sithPlayer_g_pLocalPlayerThing;
int32_t Main_bMotsCompat;
int32_t Main_bIndy = 0;
int sithMessage_g_outputstream = 1, g_debugmodeFlags;
SithMessage sithComm_netMsgTmp;
static void* host_alloc(uint32_t n) { return malloc(n); }
static HostServices g_services = {.alloc = host_alloc, .free = free};
HostServices* pSithHS = &g_services;

static int g_campaign;
int sithMulti_IsCoop(void) { return g_campaign; }
int jkCoop_IsActive(void) { return g_campaign; }
int sithNet_isMulti = 1, sithNet_isServer, playerThingIdx;
SithWorld* sithWorld_g_pCurrentWorld;
int jk_printf(const char* f, ...) { (void)f; return 0; }
void stdPlatform_Memcpy32(void* to, const void* from, uint32_t n) { memcpy(to, from, n); }
void* _memcpy(void* to, const void* from, size_t n) { return memcpy(to, from, n); }
void* _memset(void* to, int v, size_t n) { return memset(to, v, n); }
int _atoi(const char* s) { return atoi(s); }
int _sscanf(const char* s, const char* f, ...) { (void)s; (void)f; CHECK(0); return 0; }
void sithSoundClass_PlayModeFirst(SithThing* thing, uint32_t mode) { (void)thing; (void)mode; }
void sithSoundClass_StopMode(SithThing* thing, unsigned int mode) { (void)thing; (void)mode; }
void sithCog_ThingSendMessage(SithThing* thing, SithThing* source, int32_t event) { (void)thing; (void)source; (void)event; g_reported += g_is == GUEST; }
flex_t sithCollision_MoveThing(SithThing* thing, rdVector3* dir, flex_t dist, int flags) { (void)flags; rdVector_ScaleAdd3Acc(&thing->position, dir, dist); return dist; }
void sithCollision_sub_4E77A0(SithThing* thing, rdMatrix34* orient) { rdVector_Zero3(&orient->scale); thing->orient = *orient; }
static void sithPuppet_TraceTracks(SithThing* thing) { (void)thing; }
int jkRoleplay_ShouldSuppressLocomotion(SithThing* thing) { (void)thing; return 0; }
flex_t sithPuppet_UpdateThingMove(SithThing* thing) { (void)thing; return 0; }
void sithPuppet_PlayFidgetMode(SithThing* thing) { (void)thing; }
void rdPuppet_AdvanceTrack(rdPuppet* puppet, int track, flex_t a) { (void)puppet; (void)track; (void)a; }
static int IsPlayerBlockKey(rdKeyframe* key) { (void)key; return 0; }
static void ClearPreviousPlayerBlocks(rdPuppet* puppet) { (void)puppet; }
static void invalidate(rdPuppet* puppet, int track) { (void)puppet; (void)track; }
#define rdPuppet_InvalidateProtectedHandles invalidate
#define rdPuppet_CreateProtectedHandle(puppet, track) (track)

static void be(int game)
{
    g_is = playerThingIdx = game;
    sithNet_isServer = game == HOST;
    sithWorld_g_pCurrentWorld = &g_games[game].world;
}

// A key that plays from its start: field_120 is how long it has run. The ship's takes it up and away, the others stay where they are.
rdKeyframe* sithKeyFrame_GetByIdx(int id) { return id == KEY ? &g_key : NULL; }
int sithPuppet_PlayKey(rdPuppet* puppet, rdKeyframe* key, int lowPri, int highPri, int flags, rdPuppetTrackCallback_t done)
{
    (void)done;
    CHECK(key == &g_key && lowPri == 2 && highPri == 4 && flags == 0x14);
    int i = 0;
    while (puppet->aTracks[i].status) CHECK(++i < RDPUPPET_MAX_TRACKS);
    puppet->aTracks[i] = (rdPuppetTrack){.status = 2, .keyframe = key, .lowPri = lowPri, .highPri = highPri, .speed = 1, .playSpeed = 1, .field_130 = (g_is + 1) << 16 | (i + 1)};
    return i;
}
int sithPuppet_StopKey(rdPuppet* puppet, int track, flex_t fade) { CHECK(fade == 0); if (!puppet->aTracks[track].keyframe) return 0; memset(&puppet->aTracks[track], 0, sizeof(puppet->aTracks[track])); return 1; }
int rdPuppet_NewEntry(rdPuppet* puppet, rdThing* thing) { memset(puppet, 0, sizeof(*puppet)); puppet->renderData = thing; return 1; }
int rdPuppet_FadeOutTrack(rdPuppet* puppet, int track, flex_t speed) { (void)puppet; (void)track; (void)speed; CHECK(0); return 0; }
int rdPuppet_FadeInTrack(rdPuppet* puppet, int track, flex_t speed) { (void)puppet; (void)track; (void)speed; CHECK(0); return 0; }
void sithPuppet_SetArmedMode(SithThing* thing, int mode) { (void)thing; (void)mode; }
void sithPuppet_SetMoveMode(SithThing* thing, int mode) { (void)thing; (void)mode; }
SithThing* sithThing_GetThingByIndex(int i) { return i >= 0 && i < NUM_THINGS ? &g_games[g_is].things[i] : NULL; }
int rdPuppet_UpdateTracks(rdPuppet* puppet, flex_t dt)
{
    if (!puppet->aTracks[0].status) return 0;
    CHECK(!puppet->aTracks[1].status); // never two at once
    puppet->aTracks[0].field_120 += dt;
    if (puppet->aTracks[0].field_120 > 3) puppet->aTracks[0].status = 0;
    return puppet->aTracks[0].status != 0;
}
void rdPuppet_BuildJointMatrices(rdThing* thing, rdMatrix34* at)
{
    const int i = (int)(thing->paJointMatrices - g_games[g_is].joints);
    const flex_t t = thing->puppet->aTracks[0].field_120;
    const rdVector3 way = {i == SHIP ? t : 0, 0, i == SHIP ? t * t / 2 : 0};
    *thing->paJointMatrices = *at;
    rdMatrix_TransformVector34(&thing->paJointMatrices->scale, &way, at);
}

// What the script's call is given, the last first.
static int g_ints[2], g_numInts;
static SithThing* g_cogThing;
int sithCogExec_PopInt(sithCog* cog) { (void)cog; CHECK(g_numInts > 0); return g_ints[--g_numInts]; }
rdKeyframe* sithCogExec_PopKeyframe(sithCog* cog) { (void)cog; return &g_key; }
SithThing* sithCogExec_PopThing(sithCog* cog) { (void)cog; return g_cogThing; }
static int g_track;
void sithCogExec_PushInt(sithCog* cog, int v) { (void)cog; g_track = v; }

static SithMessage g_mail[NUM_THINGS];
static int g_numMail;
static int g_to = -1;
int sithComm_SendMsgToPlayer(SithMessage* msg, int idTo, int outstream, int flags) { (void)outstream; (void)flags; CHECK(g_is == HOST && idTo == g_to && g_numMail < NUM_THINGS); g_mail[g_numMail++] = *msg; return 1; }
SithThing* sithThing_GetGuidThing(int guid) { return guid >= 0 && guid < NUM_THINGS ? &g_games[g_is].things[guid] : NULL; }

static SithThing* thing_of(int game, int i);
static void send_ship_to_joiner(int idTo)
{
    // The join loop now sends the key with its puppet, also tested by join_sync_test.
    if (sithNet_isServer && sithMulti_IsCoop())
        sithDSS_PuppetStatus(thing_of(HOST, SHIP), idTo, 1);
}

void rdPuppet_SetCallback(rdPuppet* p, int n, rdPuppetTrackCallback_t f) { p->aTracks[n].callback = f; }
void sithPuppet_DefaultCallback(SithThing* p, int32_t n, uint32_t m) {}
int jkCoopStart_IsCatchingUp(void) { return 0; }
int jkCoopShow_IsHumming(const SithThing* t) { return 0; }

#include "keys.inc"

static SithThing* thing_of(int game, int i) { return &g_games[game].things[i]; }
static flex_t apart(const rdVector3* a, const rdVector3* b) { return fmaxf(fabsf(a->x - b->x), fmaxf(fabsf(a->y - b->y), fabsf(a->z - b->z))); }
static const rdVector3 g_start[NUM_THINGS] = {{9, -11, 1}, {-4, 6, 2}, {3, 5, 0}, {7, 7, 0}};
static void new_level(void)
{
    g_numMail = g_reported = 0;
    for (int game = 0; game < NUM_GAMES; ++game)
    {
        Game* g = &g_games[game];
        memset(g, 0, sizeof(*g));
        g->world.aThings = g->things;
        g->world.numThings = g->world.numThingsLoaded = NUM_THINGS - 1;
        g->stops[0].pos = g_start[LIFT];
        g->stops[1].pos = (rdVector3){3, 5, 4};
        for (int i = 0; i < NUM_THINGS; ++i)
        {
            SithThing* t = &g->things[i];
            rdVector3 rot = {0, (flex_t)(20 * i), 0};
            t->guid = t->idx = i;
            t->type = i == ENEMY ? SITH_THING_ACTOR : SITH_THING_COG;
            t->moveType = i == ENEMY ? SITH_MT_PHYSICS : SITH_MT_PATH;
            t->flags = SITH_TF_CAPTURED | (game == GUEST ? SITH_TF_INVULN : 0);
            t->position = g_start[i];
            rdMatrix_BuildRotate34(&t->orient, &rot);
            t->pPuppetClass = &g_class;
            t->puppet = &g->states[i];
            t->renderData.puppet = &g->puppets[i];
            t->renderData.model3 = &g_model;
            t->renderData.paJointMatrices = &g->joints[i];
            if (i == LIFT) { t->trackParams.aFrames = g->stops; t->trackParams.sizeFrames = t->trackParams.loadedFrames = 2; }
        }
    }
}
static void tick(int game)
{
    be(game);
    for (int i = 0; i < NUM_THINGS; ++i)
    {
        SithThing* t = thing_of(game, i);
        if (t->moveType == SITH_MT_PATH) sithTrackThing_Tick(t, DT);
        sithPuppet_UpdatePuppet(t, DT);
    }
}
static void play(int game, int i)
{
    be(game);
    g_cog.trigId = game == HOST ? SITH_MESSAGE_ACTIVATE : SITH_MESSAGE_STARTUP; // the only scripts that a guest's game runs
    g_cogThing = thing_of(game, i);
    g_ints[0] = 2; g_ints[1] = 0x14; g_numInts = 2; // the priority and the flags
    sithCogFunctionThing_PlayKey(&g_cog);
    CHECK(g_numInts == 0);
}

// The host's game first, and the other the same a few frames later.
static void run(void)
{
    static rdVector3 was[NUM_THINGS][256];
    new_level();
    for (int game = 0; game < NUM_GAMES; ++game) { be(game); sithTrackThing_MoveToFrame(thing_of(game, LIFT), 1, (flex_t)0.5); }
    for (int n = 0; n < 20; ++n) { tick(HOST); if (n >= LATE) tick(GUEST); }
    for (int i = 0; i < NUM_THINGS; ++i) play(HOST, i);
    CHECK(g_numMail == NUM_THINGS);
    const rdVector3 lift = thing_of(HOST, LIFT)->position;
    for (int n = 0; n < 120; ++n)
    {
        for (int i = 0; i < NUM_THINGS; ++i) was[i][n] = thing_of(HOST, i)->position;
        if (n == LATE)
        {
            be(GUEST);
            // What walks or falls has something else where the others keep their way.
            SithThing* enemy = thing_of(GUEST, ENEMY);
            enemy->physicsParams.mass = 5;
            enemy->physicsParams.vel = (rdVector3){1, 2, 3};
            const SithThing before = *enemy;
            for (int k = 0; k < g_numMail; ++k) CHECK(sithDSSThing_ProcessPlayKey(&g_mail[k]) == 1);
            CHECK(!memcmp(&enemy->physicsParams, &before.physicsParams, sizeof(before.physicsParams)));
            for (int i = 0; i < NUM_THINGS; ++i) CHECK(thing_of(GUEST, i)->renderData.puppet->aTracks[0].field_130 == 0x10001); // the host's number for it
        }
        if (n >= LATE) for (int i = 0; i < NUM_THINGS; ++i) CHECK(apart(&thing_of(GUEST, i)->position, &was[i][n - LATE]) < (flex_t)0.001);
        tick(HOST);
        tick(GUEST);
    }
    CHECK(apart(&thing_of(HOST, PISTON)->position, &g_start[PISTON]) == 0 && apart(&thing_of(HOST, ENEMY)->position, &g_start[ENEMY]) == 0);
    CHECK(thing_of(HOST, SHIP)->position.z > g_start[SHIP].z + 4 && apart(&thing_of(HOST, SHIP)->position, &g_start[SHIP]) < 6);
    CHECK(apart(&thing_of(HOST, LIFT)->position, &lift) == 0 && lift.z > (flex_t)0.5 && lift.z < 2); // its key stopped it on its way, for good
    CHECK(!g_reported); // only the host's things set off the level's scripts
}

// What a joiner's things are when all of them have been sent: where the host's are.
static void send_things(void)
{
    be(GUEST);
    for (int i = 0; i < NUM_THINGS; ++i)
    {
        SithThing *t = thing_of(GUEST, i), *h = thing_of(HOST, i);
        t->position = h->position;
        if (t->moveType == SITH_MT_PATH) t->trackParams.curOrient = h->trackParams.curOrient;
    }
}
// Somebody comes while the ship is taking off, in a campaign: they see the rest of it.
static void come_late(void)
{
    static rdVector3 was[256];
    g_campaign = 1;
    new_level();
    play(HOST, SHIP);
    play(HOST, ENEMY); // the joiner heard of the enemies' keys with the enemies
    for (int n = 0; n < 20; ++n) tick(HOST);
    CHECK(apart(&thing_of(HOST, SHIP)->position, &g_start[SHIP]) > 1);
    send_things();
    be(HOST);
    g_numMail = 0;
    g_to = 7;
    send_ship_to_joiner(7);
    g_to = -1;
    CHECK(g_numMail == 1); // the ship's and no others
    be(GUEST);
    CHECK(sithDSS_ProcessPuppetStatus(&g_mail[0]) == 1);
    for (int n = 0; n < 10; ++n) { tick(HOST); tick(GUEST); CHECK(apart(&thing_of(GUEST, SHIP)->position, &thing_of(HOST, SHIP)->position) < (flex_t)0.001); }
    // The host's script stops it half way, by the number that its own game gave the key.
    be(HOST);
    g_numMail = 0;
    const int number = thing_of(HOST, SHIP)->renderData.puppet->aTracks[0].field_130;
    CHECK(sithPuppet_StopKey(thing_of(HOST, SHIP)->renderData.puppet, 0, 0));
    sithDSSThing_StopKey(thing_of(HOST, SHIP), number, 0, -1, 1);
    be(GUEST);
    CHECK(sithDSSThing_ProcessStopKey(&g_mail[0]) == 1);
    for (int n = 0; n < 10; ++n) { tick(HOST); tick(GUEST); CHECK(apart(&thing_of(GUEST, SHIP)->position, &thing_of(HOST, SHIP)->position) < (flex_t)0.001); }

    // An enemy's key came with the enemy, and the host's script stops it by its number as well.
    be(HOST);
    g_numMail = 0;
    g_to = 7;
    sithDSS_PuppetStatus(thing_of(HOST, ENEMY), 7, 1);
    g_to = -1;
    be(GUEST);
    CHECK(sithDSS_ProcessPuppetStatus(&g_mail[0]) == 1);
    const rdPuppetTrack* track = &thing_of(GUEST, ENEMY)->renderData.puppet->aTracks[0];
    CHECK(track->status && track->keyframe == &g_key);
    be(HOST);
    g_numMail = 0;
    sithDSSThing_StopKey(thing_of(HOST, ENEMY), thing_of(HOST, ENEMY)->renderData.puppet->aTracks[0].field_130, 0, -1, 1);
    be(GUEST);
    CHECK(sithDSSThing_ProcessStopKey(&g_mail[0]) == 1 && !track->status);

    // The guest runs its startup key first, then receives the held host
    // snapshot. There must be just one active track at the host's time.
    new_level();
    play(HOST, SHIP);
    for (int n = 0; n < 20; ++n) { was[n] = thing_of(HOST, SHIP)->position; tick(HOST); }
    be(HOST);
    g_numMail = 0;
    g_to = 7;
    send_ship_to_joiner(7);
    g_to = -1;
    be(GUEST);
    for (int n = 0; n < 6; ++n) tick(GUEST);
    play(GUEST, SHIP);
    CHECK(g_track == 0);
    for (int n = 1; n < 6; ++n) { tick(GUEST); CHECK(apart(&thing_of(GUEST, SHIP)->position, &was[n]) < (flex_t)0.001); }
    send_things();
    be(GUEST);
    CHECK(g_numMail == 1 && sithDSS_ProcessPuppetStatus(&g_mail[0]) == 1);
    CHECK(thing_of(GUEST, SHIP)->renderData.puppet->aTracks[0].status);
    for (int k = 1; k < 4; ++k) CHECK(!thing_of(GUEST, SHIP)->renderData.puppet->aTracks[k].status);
    for (int n = 0; n < 15; ++n) { tick(HOST); tick(GUEST); CHECK(apart(&thing_of(GUEST, SHIP)->position, &thing_of(HOST, SHIP)->position) < (flex_t)0.001); }

    // A host who goes on from a saved game stops the key by the same number as before, and the guests' with it.
    new_level();
    play(HOST, SHIP);
    for (int n = 0; n < 5; ++n) tick(HOST);
    g_numMail = 0;
    g_to = 0;
    sithDSS_PuppetStatus(thing_of(HOST, SHIP), 0, 4);
    g_to = -1;
    const flex_t howFar = thing_of(HOST, SHIP)->renderData.puppet->aTracks[0].field_120;
    memset(thing_of(HOST, SHIP)->renderData.puppet->aTracks, 0, sizeof(rdPuppetTrack));
    CHECK(sithDSS_ProcessPuppetStatus(&g_mail[0]) == 1);
    CHECK(thing_of(HOST, SHIP)->renderData.puppet->aTracks[0].field_130 == number && thing_of(HOST, SHIP)->renderData.puppet->aTracks[0].field_120 == howFar);

    // Nobody else is told, and nobody but the host tells.
    g_numMail = 0;
    be(GUEST);
    send_ship_to_joiner(7);
    g_campaign = 0;
    be(HOST);
    send_ship_to_joiner(7);
    CHECK(!g_numMail);
}

int main(void)
{
    for (Main_bMotsCompat = 0; Main_bMotsCompat < 2; ++Main_bMotsCompat) { g_who = Main_bMotsCompat ? "Mysteries of the Sith" : "Jedi Knight"; run(); come_late(); }
    printf("co-op keys on movers: %d checks passed\n", g_checks);
    return 0;
}
