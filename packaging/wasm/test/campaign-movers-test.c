// Lifts, doors, water and whatever else goes from stop to stop, in a campaign.
//
// The host's scripts move them, and each guest's game moves its own copy along. The copy
// must come out where the host's is and stay on its way there, however late the messages
// are, and what it does must not set off the level's scripts once more. Here are two games,
// with the engine's own code for the scripts' calls, the messages and the moving. Run by
// campaign-movers-test.sh, which cuts some of that out of the sources.
#include "Dss/sithMulti.h"
#include "Dss/sithDSS.h"
#include "Dss/sithDSSThing.h"
#include "World/sithThing.h"
#include "World/sithTrackThing.h"
#include "World/sithSector.h"
#include "World/sithSurface.h"
#include "World/sithSoundClass.h"
#include "World/sithTemplate.h"
#include "World/sithModel.h"
#include "Engine/sithCollision.h"
#include "Engine/sithPhysics.h"
#include "Cog/sithCog.h"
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
#define CHECK(cond) do { ++g_checks; if (!(cond)) { fprintf(stderr, "FAIL campaign-movers-test line %d (%s): %s\n", __LINE__, g_who, #cond); exit(1); } } while (0)
#undef SITH_ASSERTREL
#define SITH_ASSERTREL(cond) ((void)0)

enum { HOST, GUEST, NUM_GAMES };
enum { WATER, LIFT, GATE, CRATE, PLAYER, DROPPED, NUM_THINGS };
enum { STOPS = 10, LATE = 4 };
#define DT ((flex_t)0.0625) // the lift's way comes out exactly with this, as most do in the levels

// One of the two games.
typedef struct Game { SithWorld world; SithThing things[NUM_THINGS]; SithSector sector; uint32_t tick; } Game;
static Game g_games[NUM_GAMES];
static int g_is;
static SithThing g_template = {.idx = 1};
static sithCog g_cog = {.trigId = SITH_MESSAGE_ACTIVATE};
static int g_campaign, g_multi;

SithWorld* sithWorld_g_pCurrentWorld;
SithThing* sithPlayer_g_pLocalPlayerThing;
SithPlayer jkPlayer_playerInfos[32];
int sithNet_isMulti, sithNet_isServer, sithComm_version = 6, g_submodeFlags = 8, playerThingIdx;
int32_t Main_bMotsCompat;
int sithMessage_g_outputstream = 1;
uint32_t jkPlayer_currentTickIdx, sithTime_g_msecGameTime = 7000;
static void* s_keptSurfaces; // while the level's scripts start it (jkCoop_KeepLevel)
static SithCamera g_camera;
SithCamera* sithCamera_g_pCurCamera = &g_camera;
jkPlayerMpcInfo jkGuiMultiplayer_mpcInfo;
SithMessage sithComm_netMsgTmp;
static void* host_alloc(uint32_t n) { return malloc(n); }
static HostServices g_services = {.alloc = host_alloc, .free = free};
HostServices* pSithHS = &g_services;

int sithMulti_IsCoop(void) { return g_multi && g_campaign; }
int jkCoop_IsActive(void) { return sithMulti_IsCoop(); }
static void be(int game)
{
    g_is = game;
    sithWorld_g_pCurrentWorld = &g_games[game].world;
    g_camera.pPrimaryFocusThing = sithPlayer_g_pLocalPlayerThing = &g_games[game].things[PLAYER];
    sithNet_isMulti = g_multi;
    sithNet_isServer = game == HOST;
    jkPlayer_currentTickIdx = g_games[game].tick;
}

// What one game sends the other, in order, a while later. Not every message takes as long.
typedef struct Mail { SithMessage msg; int from, due, isEvent, thing, event; } Mail;
static Mail g_mail[1024];
static int g_numMail, g_nextMail, g_now, g_told, g_ran;
static Mail* post(void)
{
    CHECK(g_numMail < 1024);
    Mail* m = &g_mail[g_numMail];
    m->from = g_is;
    m->due = g_now + LATE + (g_numMail * 7) % 5;
    if (g_numMail && m->due < g_mail[g_numMail - 1].due) m->due = g_mail[g_numMail - 1].due;
    ++g_numMail;
    return m;
}
int sithComm_SendMsgToPlayer(SithMessage* msg, int idTo, int outstream, int flags) { (void)idTo; (void)outstream; (void)flags; Mail* m = post(); m->msg = *msg; m->isEvent = 0; return 1; }

// The level's scripts. They run in the host's game, and what a guest's game reports sets them off as well.
static void (*g_script)(SithThing* thing, int event);
static void run_script(SithThing* thing, int event) { ++g_ran; if (g_script) g_script(thing, event); }
void sithCog_ThingSendMessage(SithThing* thing, SithThing* source, int32_t event)
{
    (void)source;
    if (g_is == HOST) { run_script(thing, event); return; }
    ++g_told;
    Mail* m = post();
    m->isEvent = 1;
    m->thing = thing->guid;
    m->event = event;
}

// What a script's call is given, the last first.
static flex_t g_cogFlex;
static int g_cogInt;
static SithThing* g_cogThing;
flex_t sithCogExec_PopFlex(sithCog* cog) { (void)cog; return g_cogFlex; }
int sithCogExec_PopInt(sithCog* cog) { (void)cog; return g_cogInt; }
SithThing* sithCogExec_PopThing(sithCog* cog) { (void)cog; return g_cogThing; }
static SithThing* thing_of(int game, int i) { return &g_games[game].things[i]; }
static void call_here(sithCog* cog, void (*verb)(sithCog*), int thing, int frame, flex_t speed) { g_cogThing = thing_of(g_is, thing); g_cogInt = frame; g_cogFlex = speed; verb(cog); }
static void call(void (*verb)(sithCog*), int thing, int frame, flex_t speed) { CHECK(g_is == HOST); call_here(&g_cog, verb, thing, frame, speed); }

// The rest of what the engine's code asks for.
#define stdPlatform_Printf(...) ((void)0)
int jk_printf(const char* f, ...) { (void)f; return 0; }
void stdPlatform_Memcpy32(void* to, const void* from, uint32_t n) { memcpy(to, from, n); }
void sithSoundClass_PlayModeFirst(SithThing* thing, uint32_t mode) { (void)thing; (void)mode; }
void sithSoundClass_StopMode(SithThing* thing, unsigned int mode) { (void)thing; (void)mode; }
void sithPhysics_ResetThingMovement(SithThing* thing) { (void)thing; }
flex_t sithCollision_MoveThing(SithThing* thing, rdVector3* dir, flex_t dist, int flags)
{
    (void)flags;
    CHECK(fabsf(rdVector_Dot3(dir, dir) - 1) < (flex_t)0.01); // it goes somewhere
    rdVector_ScaleAdd3Acc(&thing->position, dir, dist);
    for (SithThing* on = thing->pAttachedThing; on; on = on->pNextAttachedThing) sithCollision_MoveThing(on, dir, dist, flags);
    return dist;
}
void sithCollision_sub_4E77A0(SithThing* thing, rdMatrix34* orient) { rdVector_Zero3(&orient->scale); thing->orient = *orient; }
SithSector* sithSector_GetPtrFromIdx(int i) { return i == 0 ? &g_games[g_is].sector : NULL; }
void sithThing_SetSector(SithThing* thing, SithSector* sector, int bNoNotify) { (void)bNoNotify; thing->sector = sector; }
void sithThing_RemoveThing(SithThing* thing)
{
    sithThing_DetachThing(thing);
    if (thing->moveType == SITH_MT_PATH) free(thing->trackParams.aFrames);
    int i = thing->idx;
    memset(thing, 0, sizeof(*thing));
    thing->idx = i;
}
void sithCollision_FallHurt(SithThing* thing, flex_t speed) { (void)thing; (void)speed; CHECK(0); }
sithPlayingSound* sithSoundClass_PlayModeRandom(SithThing* thing, uint32_t mode) { (void)thing; (void)mode; CHECK(0); return NULL; }
void sithCog_SurfaceSendMessage(SithSurface* surface, SithThing* thing, int32_t event) { (void)surface; (void)thing; (void)event; CHECK(0); }
void sithSurface_DetachThing(SithSurface* surface, rdVector3* vel) { (void)surface; (void)vel; CHECK(0); }
SithSurface* sithSurface_sub_4E63B0(int i) { (void)i; CHECK(0); return NULL; }
void sithThing_AttachThingToSurface(SithThing* thing, SithSurface* surface, int bQuiet) { (void)thing; (void)surface; (void)bQuiet; CHECK(0); }
int sithDuelCombat_AllowsCollision(const SithThing* a, const SithThing* b) { (void)a; (void)b; return 1; }
void stdPlatform_Memzero32(void* to, uint32_t n) { memset(to, 0, n); }
int stdComm_WSRelay_SendOwnPos(SithThing* thing, int idTo, int flags) { (void)thing; (void)idTo; (void)flags; return 0; }
int stdComm_WSRelay_TakeMotion(SithThing* thing, SithMessage* msg) { (void)thing; (void)msg; return 0; }
void stdComm_WSRelay_NotePos(SithThing* thing, int from) { (void)thing; (void)from; }
void sithActor_SetHeadPYR(SithThing* thing, const rdVector3* angles) { (void)thing; (void)angles; }
void sithPuppet_SetNetVelocity(SithThing* thing, const rdVector3* vel) { (void)thing; (void)vel; }
void sithPhysics_FindFloor(SithThing* thing, int bQuiet) { (void)thing; CHECK(bQuiet); } // campaign-bodies-test
int jkCoop_IsLeftToFall(const SithThing* thing) { return thing->type == SITH_THING_ITEM; }
#undef SITHINTERP_COOP
int sithThing_Reset(SithThing* thing) { int i = thing->idx; memset(thing, 0, sizeof(*thing)); thing->idx = i; return 1; }
SithThing* sithTemplate_GetTemplateByIndex(int i) { (void)i; return &g_template; }
static rdModel3 g_model; // of three faces, which a thing can stand on
static void look_at(SithThing* thing) { if (thing->moveType == SITH_MT_PATH) { thing->renderData.type = RD_THING_MODEL3; thing->renderData.model3 = &g_model; } }
SithThing* sithThing_SetThingBasedOn(SithThing* thing, SithThing* tmpl) { thing->pTemplate = tmpl; thing->moveType = thing->idx == PLAYER || thing->idx == DROPPED ? SITH_MT_PHYSICS : SITH_MT_PATH; look_at(thing); return thing; }
void sithThing_Initialize(SithThing* thing) { (void)thing; }
int sithThing_SetThingModel(SithThing* thing, rdModel3* model) { (void)thing; (void)model; return 1; }
rdModel3* sithModel_Load(const char* name, int a) { (void)name; (void)a; return NULL; }
sithCog* sithCog_GetCogByIndex(int i) { return i == g_cog.idx ? &g_cog : NULL; }
static int sithDSSThing_DuelOwner(SithThing* thing, SithMessage* msg) { (void)thing; (void)msg; return 1; }
#undef sithInterp_Snap
#define sithInterp_Snap(thing) ((void)(thing))
void* _memcpy(void* to, const void* from, size_t n) { return memcpy(to, from, n); }
void* _memset(void* to, int v, size_t n) { return memset(to, v, n); }
int _atoi(const char* s) { return atoi(s); }
int _sscanf(const char* s, const char* f, ...) { (void)s; (void)f; CHECK(0); return 0; }
char* _strncpy(char* to, const char* from, size_t n) { for (size_t i = 0; i < n; ++i) if (!(to[i] = from[i])) break; return to; }

#include "movers.inc"

// A way that turns at every stop, so that a shortcut shows. The lift's goes straight up.
static rdVector3 stop_at(int i) { return (rdVector3){(i & 1) ? (flex_t)0.3 : 0, 0, (flex_t)(0.2 * i)}; }
static rdVector3 lift_at(int i) { return (rdVector3){0, 0, (flex_t)(0.5 * i)}; }
static void new_level(int campaign, int multi)
{
    static const int stops[NUM_THINGS] = {STOPS, 2, 1, 2};
    g_campaign = campaign;
    g_multi = multi;
    g_numMail = g_nextMail = g_now = g_told = g_ran = 0;
    g_script = NULL;
    sithMessage_g_outputstream = multi;
    g_cog.idx = 5;
    for (int game = 0; game < NUM_GAMES; ++game)
    {
        Game* g = &g_games[game];
        for (int i = 0; i < NUM_THINGS; ++i) if (g->things[i].moveType == SITH_MT_PATH) free(g->things[i].trackParams.aFrames);
        memset(g, 0, sizeof(*g));
        g->world.aThings = g->things;
        g->world.numThingsLoaded = NUM_THINGS;
        g->world.numThings = NUM_THINGS - 1;
        g->tick = 1 + 40 * game; // each game counts its own
        for (int i = 0; i < NUM_THINGS; ++i)
        {
            SithThing* t = &g->things[i];
            t->idx = i;
            t->guid = i == DROPPED ? 0x10000 | i : i; // made by the host, later on
            t->type = i == PLAYER ? SITH_THING_PLAYER : i == DROPPED ? SITH_THING_ITEM : SITH_THING_COG;
            t->moveType = i == PLAYER || i == DROPPED ? SITH_MT_PHYSICS : SITH_MT_PATH;
            t->pTemplate = &g_template;
            t->sector = &g->sector;
            t->pCog = &g_cog;
            t->flags = SITH_TF_CAPTURED;
            // As sithMulti_RemoveAllActorsFromWorld leaves them.
            if (multi && game == GUEST) t->flags |= SITH_TF_INVULN;
            rdMatrix_Identity34(&t->orient);
            if (t->moveType != SITH_MT_PATH) continue;
            look_at(t);
            t->trackParams.sizeFrames = t->trackParams.loadedFrames = stops[i];
            t->trackParams.aFrames = calloc(stops[i], sizeof(SithPathFrame));
            for (int k = 0; k < stops[i]; ++k) t->trackParams.aFrames[k].pos = i == LIFT ? lift_at(k) : stop_at(k);
            t->position = stop_at(0);
        }
        // A gate that turns by a post beside it.
        g->things[GATE].position.x = 1;
        g->things[GATE].trackParams.aFrames[0] = (SithPathFrame){.pos = {0, 0, 0}, .rot = {0, 75, 0}};
    }
    be(HOST);
}
// As the level's start leaves a guest's things: the host has sent all of them.
static void send_things(void)
{
    be(HOST);
    g_numMail = g_nextMail = 0;
    for (int i = 0; i < NUM_THINGS; ++i) sithDSSThing_FullDescription(thing_of(HOST, i), 7, 1);
    be(GUEST);
    g_submodeFlags = 8;
    for (; g_nextMail < g_numMail; ++g_nextMail) CHECK(sithDSSThing_ProcessFullDescription(&g_mail[g_nextMail].msg) == 1);
    be(HOST);
}

static flex_t apart(int i)
{
    const SithThing *a = thing_of(HOST, i), *b = thing_of(GUEST, i);
    flex_t most = 0;
    for (int k = 0; k < 3; ++k) most = fmaxf(most, fabsf((&a->position.x)[k] - (&b->position.x)[k]));
    for (int k = 0; k < 9; ++k) most = fmaxf(most, fabsf((&a->orient.rvec.x)[k] - (&b->orient.rvec.x)[k]));
    return most;
}
static int same_stops(int i) { const SithThing *a = thing_of(HOST, i), *b = thing_of(GUEST, i); return a->curframe == b->curframe && a->goalframe == b->goalframe && a->trackParams.flags == b->trackParams.flags; }
static int at_rest(int i) { return !(thing_of(HOST, i)->trackParams.flags & 3) && !(thing_of(GUEST, i)->trackParams.flags & 3); }
// Where the host's things have been, and how far a guest's copy is from the line of that.
static rdVector3 g_track[PLAYER][2048];
static void track(void) { CHECK(g_now < 2048); for (int i = 0; i < PLAYER; ++i) g_track[i][g_now] = thing_of(HOST, i)->position; }
static flex_t off_track(int i, const rdVector3* p)
{
    flex_t least = 99;
    for (int k = 0; k <= g_now; ++k)
    {
        rdVector3 a = g_track[i][k], ab, ap;
        rdVector_Sub3(&ab, &g_track[i][k < g_now ? k + 1 : k], &a);
        rdVector_Sub3(&ap, p, &a);
        flex_t len = rdVector_Dot3(&ab, &ab), s = len > 0 ? fmaxf(0, fminf(1, rdVector_Dot3(&ap, &ab) / len)) : 0;
        rdVector_ScaleAdd3Acc(&ap, &ab, -s);
        least = fminf(least, rdVector_Dot3(&ap, &ap));
    }
    return sqrtf(least);
}

// Both games go on for a while. The guest's own frames can come short for some of it.
static int g_guestSkips;
static flex_t g_within = (flex_t)0.002;
static void run(int ticks)
{
    if (!g_now) track();
    for (int n = 0; n < ticks; ++n)
    {
        ++g_now;
        for (int game = 0; game < NUM_GAMES; ++game)
        {
            be(game);
            for (; g_nextMail < g_numMail && g_mail[g_nextMail].due <= g_now && g_mail[g_nextMail].from != game; ++g_nextMail)
            {
                Mail* m = &g_mail[g_nextMail];
                if (m->isEvent) run_script(thing_of(game, m->thing), m->event);
                else CHECK(m->msg.netMsg.cogMsgId == DSS_PATHMOVE && sithDSSThing_ProcessPathMove(&m->msg) == 1);
            }
            if (game == GUEST && g_guestSkips && g_now % g_guestSkips) continue;
            for (int i = 0; i < PLAYER; ++i)
            {
                sithTrackThing_Tick(thing_of(game, i), DT);
                if (i == GATE) CHECK(thing_of(game, i)->position.y > (flex_t)-0.01 && thing_of(game, i)->position.x > (flex_t)0.25); // no further than 75 degrees, to one side
            }
            ++g_games[game].tick;
            if (game == HOST) track();
            else if (sithMulti_IsCoop()) for (int i = 0; i < GATE; ++i) CHECK(off_track(i, &thing_of(GUEST, i)->position) < g_within);
        }
    }
    be(HOST);
}
static void settle(int i) { for (int n = 0; n < 400 && (!at_rest(i) || g_nextMail < g_numMail); ++n) run(1); CHECK(at_rest(i) && g_nextMail == g_numMail); }

// Each arrival sends the water on to the next stop.
static void water_rises(SithThing* t, int event) { CHECK(event == SITH_MESSAGE_ARRIVED); if (t->curframe + 1 < STOPS) call(sithCogFunctionThing_MoveToFrame, WATER, t->curframe + 1, 5); }
static void test_from_stop_to_stop(void)
{
    g_who = "from stop to stop";
    for (int slow = 0; slow <= 3; slow += 3)
    {
        new_level(1, 1);
        send_things();
        g_script = water_rises;
        g_guestSkips = slow;
        call(sithCogFunctionThing_MoveToFrame, WATER, 1, 5);
        flex_t height = 0;
        for (int n = 0; n < 400; ++n) { run(1); CHECK(thing_of(GUEST, WATER)->position.z >= height - (flex_t)0.001); height = thing_of(GUEST, WATER)->position.z; }
        g_guestSkips = 0;
        settle(WATER);
        CHECK(g_told == 0 && g_ran == STOPS - 1); // once a stop, whoever else is there
        CHECK(apart(WATER) < (flex_t)0.001 && same_stops(WATER) && thing_of(HOST, WATER)->curframe == STOPS - 1);
    }
    puts("PASS the water rises once from stop to stop, in both games");
}

static void test_there_and_back(void)
{
    g_who = "there and back";
    // All the way, and back before a guest whose game is slow has seen the end of it.
    new_level(1, 1);
    send_things();
    g_guestSkips = 3;
    call(sithCogFunctionThing_MoveToFrame, WATER, STOPS - 1, 5);
    while (thing_of(HOST, WATER)->trackParams.flags & 3) run(1);
    CHECK(thing_of(GUEST, WATER)->curframe < STOPS - 3);
    g_guestSkips = 0;
    call(sithCogFunctionThing_MoveToFrame, WATER, 0, 5);
    settle(WATER);
    CHECK(apart(WATER) < (flex_t)0.001 && same_stops(WATER) && thing_of(HOST, WATER)->curframe == 0);

    // Turned round between two stops, over and over, and halted there. Until a guest hears of it, its copy goes on.
    g_within = 3 * (flex_t)0.1 * DT * (LATE + 5);
    for (int back = 0; back < STOPS; ++back)
    {
        new_level(1, 1);
        send_things();
        call(sithCogFunctionThing_MoveToFrame, WATER, STOPS - 1, 3);
        run(23);
        CHECK(thing_of(HOST, WATER)->trackParams.flags & 1);
        for (int n = 0; n < 4; ++n) { call(sithCogFunctionThing_MoveToFrame, WATER, n & 1 ? STOPS - 1 : back, 3); run(3 + n); }
        settle(WATER);
        CHECK(apart(WATER) < (flex_t)0.001 && same_stops(WATER) && thing_of(HOST, WATER)->curframe == STOPS - 1);
        call(sithCogFunctionThing_MoveToFrame, WATER, back, 3);
        run(9);
        call(sithCogFunctionThing_StopThing, WATER, 0, 0);
        settle(WATER);
        CHECK(apart(WATER) < (flex_t)0.001 && same_stops(WATER));
        call(sithCogFunctionThing_MoveToFrame, WATER, 0, 3);
        settle(WATER);
        CHECK(apart(WATER) < (flex_t)0.001 && same_stops(WATER) && thing_of(HOST, WATER)->curframe == 0);
    }
    g_within = (flex_t)0.002;
    // Sent again to where it is about to be, or has just come. Or where it isn't quite.
    for (int early = 0; early < 24; ++early)
    {
        new_level(1, 1);
        send_things();
        call(sithCogFunctionThing_MoveToFrame, WATER, 6, 5);
        while (thing_of(HOST, WATER)->field_258 != 6) run(1);
        run(early);
        if (early > 15) thing_of(HOST, WATER)->position.z += (flex_t)0.0001;
        call(sithCogFunctionThing_MoveToFrame, WATER, 6, 5);
        run(LATE + 5);
        for (int n = 0; n < 40; ++n) { run(1); for (int game = 0; game < NUM_GAMES; ++game) CHECK(thing_of(game, WATER)->position.z > stop_at(5).z); }
        CHECK(at_rest(WATER) && apart(WATER) < (flex_t)0.001 && same_stops(WATER));
    }
    puts("PASS a guest's copy goes on from where the host's is and keeps to the way");
}

// The lift is down already, so it arrives as it is sent down. The script sends it up, and that's where it stays.
static void lift_goes_up(SithThing* t, int event) { (void)event; if (t->curframe == 0) call(sithCogFunctionThing_MoveToFrame, LIFT, 1, 5); }
static void crate_stays(SithThing* t, int event) { (void)event; if (t->position.z < (flex_t)0.15) call(sithCogFunctionThing_MoveToFrame, CRATE, 1, 5); }
static void test_there_already(void)
{
    g_who = "there already";
    new_level(1, 1);
    send_things();
    g_script = lift_goes_up;
    call(sithCogFunctionThing_MoveToFrame, LIFT, 0, 5);
    settle(LIFT);
    CHECK(thing_of(HOST, LIFT)->curframe == 1 && same_stops(LIFT) && apart(LIFT) < (flex_t)0.001 && g_told == 0 && g_ran == 2);
    // The same with something that is halted.
    g_script = crate_stays;
    call(sithCogFunctionThing_StopThing, CRATE, 0, 0);
    settle(CRATE);
    CHECK(thing_of(HOST, CRATE)->curframe == 1 && same_stops(CRATE) && apart(CRATE) < (flex_t)0.001);
    // It is up, and is sent up again before a guest's is there. That one is up at once, and rests.
    g_script = NULL;
    for (int late = 0; late < LATE; ++late)
    {
        new_level(1, 1);
        send_things();
        call(sithCogFunctionThing_MoveToFrame, LIFT, 1, 5);
        while (!at_rest(LIFT) && (thing_of(HOST, LIFT)->trackParams.flags & 3)) run(1);
        CHECK(thing_of(HOST, LIFT)->position.z == lift_at(1).z);
        run(late);
        CHECK(thing_of(GUEST, LIFT)->trackParams.flags & 1);
        call(sithCogFunctionThing_MoveToFrame, LIFT, 1, 5);
        be(GUEST);
        CHECK(sithDSSThing_ProcessPathMove(&g_mail[g_numMail - 1].msg) == 1);
        CHECK(at_rest(LIFT) && same_stops(LIFT) && apart(LIFT) == 0);
    }
    puts("PASS what a script does as something arrives at once reaches a guest in that order");
}

// Straight to a stop, without the ones between.
static void test_straight(void)
{
    g_who = "straight there";
    new_level(1, 1);
    send_things();
    call(sithCogFunctionThing_MoveToFrame, LIFT, 1, 5);
    settle(LIFT);
    call(sithCogFunctionThing_SkipToFrame, LIFT, 0, 5);
    settle(LIFT);
    CHECK(fabsf(thing_of(HOST, LIFT)->position.z) < (flex_t)0.001 && apart(LIFT) < (flex_t)0.001 && same_stops(LIFT));
    // On its way up, while a slow guest's copy is still far below. Up there it goes by the stop it was about to reach.
    call(sithCogFunctionThing_MoveToFrame, WATER, STOPS - 1, 5);
    g_guestSkips = 3;
    run(70);
    g_guestSkips = 0;
    CHECK(thing_of(GUEST, WATER)->field_258 < thing_of(HOST, WATER)->field_258);
    call(sithCogFunctionThing_SkipToFrame, WATER, STOPS - 1, 5);
    int side[NUM_GAMES] = {0};
    for (int n = 0; n < 60; ++n) { run(1); for (int game = 0; game < NUM_GAMES; ++game) side[game] += thing_of(game, WATER)->position.x < (flex_t)0.05; }
    CHECK(side[HOST] < 8 && side[GUEST] < 8 + LATE + 5); // no more turns
    settle(WATER);
    CHECK(fabsf(thing_of(HOST, WATER)->position.z - stop_at(STOPS - 1).z) < (flex_t)0.001 && apart(WATER) < (flex_t)0.001 && same_stops(WATER));
    puts("PASS a thing that skips its stops does so in both games");
}

// A gate swings to and fro. Each turn starts as the last one ends, and nothing puts it right afterwards.
static int g_swings;
static void gate_swings(SithThing* t, int event) { (void)t; (void)event; if (g_swings++ < 40) call(sithCogFunctionThing_RotatePivot, GATE, 0, g_swings & 1 ? -1 : 1); }
static void test_swinging(void)
{
    g_who = "a gate that swings";
    new_level(1, 1);
    send_things();
    g_swings = 0;
    g_script = gate_swings;
    call(sithCogFunctionThing_RotatePivot, GATE, 0, 1);
    run(12);
    CHECK(thing_of(GUEST, GATE)->position.y != 0 && apart(GATE) > 0);
    // A slow game never gets to the end of a turn.
    g_guestSkips = 3;
    run(400);
    g_guestSkips = 0;
    run(400);
    settle(GATE);
    CHECK(g_swings == 41 && g_told == 0 && same_stops(GATE));
    CHECK(apart(GATE) < (flex_t)0.01);
    // It is where one turn leads: 75 degrees round the post.
    CHECK(fabsf(thing_of(HOST, GATE)->position.x - cosf(75 * (flex_t)M_PI / 180)) < (flex_t)0.01 && fabsf(fabsf(thing_of(HOST, GATE)->position.y) - sinf(75 * (flex_t)M_PI / 180)) < (flex_t)0.01);
    puts("PASS a gate that swings to and fro stays the same in both games");
}

// A script that every game runs from the level's start goes on by itself after its first wait, such
// as that of a lift that never rests. In a campaign only the host's moves anything from then on.
static void test_goes_on(void)
{
    static void (*const verbs[])(sithCog*) = {sithCogFunctionThing_MoveToFrame, sithCogFunctionThing_SkipToFrame, sithCogFunctionThing_StopThing, sithCogFunctionThing_RotatePivot};
    static sithCog cog, cogs[NUM_GAMES]; // each has a large stack of its own
    g_who = "from the level's start on";
    for (int kind = 0; kind < 4; ++kind) // campaign, single player, an ordinary match, and a campaign's script that is each game's own
        for (int own = SITH_COG_LOCAL; own <= SITHCOG_NOSYNC; own += SITHCOG_NOSYNC - SITH_COG_LOCAL)
            for (int v = 0; v < 4; ++v)
            {
                const int thing = v == 3 ? GATE : WATER, campaign = kind == 0;
                cog.trigId = SITH_MESSAGE_STARTUP;
                cog.flags = kind == 3 ? own : 0;
                new_level(kind == 0 || kind == 3, kind != 1);
                for (int starting = 1; starting >= 0; --starting)
                    for (int game = 0; game < (kind == 1 ? 1 : NUM_GAMES); ++game)
                    {
                        be(game);
                        s_keptSurfaces = starting && sithMulti_IsCoop() ? &cog : NULL;
                        if (v == 2) thing_of(game, thing)->trackParams.flags = 5;
                        const SithThing was = *thing_of(game, thing);
                        g_numMail = cog.script_running = cog.msecTimerTimeout = 0;
                        call_here(&cog, verbs[v], thing, v < 2, starting + 1);
                        const int left = campaign && !starting && game == GUEST;
                        CHECK((memcmp(&was, thing_of(game, thing), sizeof(was)) == 0) == left);
                        CHECK(g_numMail == (campaign && !starting && game == HOST));
                        CHECK(cog.script_running == (left ? 2 : 0) && cog.msecTimerTimeout == (left ? 7100 : 0));
                    }
            }
    s_keptSurfaces = NULL;
    // What else a guest's own script is told, it still does.
    new_level(1, 1);
    be(GUEST);
    cog.trigId = SITH_MESSAGE_LOADING;
    cog.flags = 0;
    call_here(&cog, sithCogFunctionThing_MoveToFrame, WATER, 1, 1);
    CHECK(thing_of(GUEST, WATER)->trackParams.flags & 1);
    // Nor does it wait for the host while a scene plays, with the camera on something else or as
    // Mysteries of the Sith has it. And the host doesn't send what moves in its own.
    for (int scene = 0; scene < 3; ++scene)
        for (int game = 0; game < NUM_GAMES; ++game)
        {
            new_level(1, 1);
            be(game);
            cog.trigId = SITH_MESSAGE_STARTUP;
            cog.script_running = 0;
            if (scene == 1) g_camera.pPrimaryFocusThing = thing_of(game, CRATE);
            jkGuiMultiplayer_mpcInfo.pCutsceneCog = scene == 2 ? &cog : NULL;
            call_here(&cog, sithCogFunctionThing_MoveToFrame, WATER, 1, 1);
            CHECK((thing_of(game, WATER)->trackParams.flags & 1) == (scene || game == HOST) && g_numMail == (!scene && game == HOST) && cog.script_running == (scene || game == HOST ? 0 : 2));
        }
    jkGuiMultiplayer_mpcInfo.pCutsceneCog = NULL;
    // A lift that never rests, in both games.
    new_level(1, 1);
    send_things();
    cogs[HOST].trigId = cogs[GUEST].trigId = SITH_MESSAGE_STARTUP;
    int ways = 0;
    for (int n = 0; n < 600; ++n)
    {
        for (int game = 0; game < NUM_GAMES; ++game)
        {
            be(game);
            if ((n + 13 * game) % 25 == 0) call_here(&cogs[game], sithCogFunctionThing_MoveToFrame, LIFT, (n / 25 + game) & 1, 5);
        }
        run(1);
        if (thing_of(GUEST, LIFT)->position.z != lift_at(0).z && thing_of(GUEST, LIFT)->position.z != lift_at(1).z) ++ways;
    }
    settle(LIFT);
    CHECK(ways > 200 && same_stops(LIFT) && apart(LIFT) < (flex_t)0.001 && g_told == 0);
    puts("PASS what goes on by itself from the level's start goes by the host's game");
}

// A door that stands on end, turned to either side, slides without turning. In every kind of game.
static void test_on_end(void)
{
    g_who = "a door on end";
    for (int kind = 0; kind < 3; ++kind)
        for (int roll = -150; roll <= 180; roll += 30)
            for (int nose = -90; nose <= 90; nose += 180)
            {
                const rdVector3 rot = {nose, 0, roll};
                rdMatrix34 want;
                rdMatrix_BuildRotate34(&want, &rot);
                new_level(kind == 0, kind != 2);
                for (int game = 0; game < NUM_GAMES; ++game)
                {
                    thing_of(game, CRATE)->orient = want;
                    for (int k = 0; k < 2; ++k) thing_of(game, CRATE)->trackParams.aFrames[k].rot = rot;
                }
                call(sithCogFunctionThing_MoveToFrame, CRATE, 1, 5);
                for (int n = 0; n < 30; ++n)
                {
                    run(1);
                    for (int game = 0; game < NUM_GAMES; ++game)
                        for (int i = 0; i < 9; ++i) CHECK(fabsf((&thing_of(game, CRATE)->orient.rvec.x)[i] - (&want.rvec.x)[i]) < (flex_t)0.01);
                }
                CHECK(thing_of(HOST, CRATE)->curframe == 1 && thing_of(GUEST, CRATE)->curframe == (kind != 2));
            }
    puts("PASS a door on end slides without turning, in every kind of game");
}

// What the host sends a joiner is the host's, but for the players.
static void test_joiner(void)
{
    g_who = "a joiner";
    for (int campaign = 1; campaign >= 0; --campaign)
    {
        new_level(campaign, 1);
        call(sithCogFunctionThing_MoveToFrame, WATER, STOPS - 1, 5);
        run(30);
        send_things();
        for (int i = 0; i < NUM_THINGS; ++i)
        {
            CHECK(thing_of(HOST, i)->flags == SITH_TF_CAPTURED);
            CHECK(thing_of(GUEST, i)->flags == (campaign && i != PLAYER ? SITH_TF_CAPTURED | SITH_TF_INVULN : SITH_TF_CAPTURED));
            CHECK(thing_of(GUEST, i)->guid == thing_of(HOST, i)->guid && apart(i) == 0);
        }
        CHECK((thing_of(GUEST, WATER)->trackParams.flags & 5) == 5 && same_stops(WATER));
        run(1);
        settle(WATER);
        CHECK(apart(WATER) < (flex_t)0.001 && thing_of(GUEST, WATER)->curframe == STOPS - 1);
        CHECK(g_told == !campaign);
    }
    puts("PASS a joiner's copies of what the host has are the host's, and keep quiet");
}

// Who and what stands on a lift, or is held to it by a script, in the host's game does so in a guest's as well, and
// goes along with it. What stands on one there has done so since the level was loaded, or not.
static rdFace g_faces[3];
static rdVector3 g_corners[3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
static int g_corner[3] = {0, 1, 2};
static rdMesh g_mesh;
static int stands_on(int game, int i)
{
    const SithThing *t = thing_of(game, i), *on = t->attach_flags & (SITH_ATTACH_THING | SITH_ATTACH_THINGFACE) ? t->attachedThing : NULL;
    int known = 0;
    for (int k = 0; k < NUM_THINGS; ++k)
        for (const SithThing *was = NULL, *other = thing_of(game, k)->pAttachedThing; other; was = other, other = other->pNextAttachedThing)
        {
            CHECK(other->pPrevAttachedThing == was);
            if (other == t) { CHECK(thing_of(game, k) == on); ++known; }
        }
    CHECK(known == !!on);
    return on ? (int)(on - g_games[game].things) : -1;
}
static void stand(int game, int i, int on, int face)
{
    be(game);
    if (on < 0) return;
    if (i == CRATE || i == GATE) sithThing_AttachThingToThing(thing_of(game, i), thing_of(game, on));
    else sithThing_AttachThingToThingFace(thing_of(game, i), thing_of(game, on), &g_faces[face], g_corners, 1);
}
static void they_come_in(void) // as sithMulti_Update has it: what goes from stop to stop, and what was made since, goes whole
{
    be(HOST);
    g_numMail = 0;
    for (int i = 0; i < NUM_THINGS; ++i)
    {
        SithThing* t = thing_of(HOST, i);
        if (t->moveType == SITH_MT_PATH || (t->guid & 0xFFFF0000) != 0) sithDSSThing_FullDescription(t, 7, 1);
        sithDSSThing_Pos(t, 7, 0);
    }
    jkCoop_SendAttachedTo(7);
    be(GUEST);
    g_submodeFlags = 8;
    for (int n = 0; n < g_numMail; ++n)
    {
        SithMessage* msg = &g_mail[n].msg;
        switch (msg->netMsg.cogMsgId)
        {
            case DSS_THINGFULLDESC: CHECK(sithDSSThing_ProcessFullDescription(msg)); break;
            case DSS_THINGPOS: CHECK(sithDSSThing_ProcessPos(msg)); break;
            case DSS_SYNCTHINGATTACHMENT: CHECK(sithDSSThing_ProcessAttachment(msg)); break;
            default: CHECK(0); // a script would hear of it once more
        }
    }
    g_nextMail = g_numMail;
    be(HOST);
}
static void test_on_a_lift(void)
{
    g_who = "on a lift";
    for (int i = 0; i < 3; ++i) g_faces[i].vertexPosIdx = &g_corner[i];
    g_mesh = (rdMesh){.faces = g_faces, .numFaces = 3, .aVertices = g_corners};
    g_model.numGeos = 1;
    g_model.aGeos[0] = (rdGeoset){.numMeshes = 1, .aMeshes = &g_mesh};
    static const int ons[] = {-1, LIFT, CRATE};
    for (int moving = 0; moving < 2; ++moving)
        for (int here = 0; here < 27; ++here)
            for (int there = 0; there < 27; ++there)
            {
                new_level(1, 1);
                const int state[NUM_GAMES] = {here, there};
                for (int game = 0; game < NUM_GAMES; ++game)
                {
                    stand(game, CRATE, state[game] / 9 ? LIFT : -1, 0); // by a script
                    if (state[game] / 9 == 2) thing_of(game, CRATE)->attach_flags |= SITH_ATTACH_NOMOVE;
                    stand(game, PLAYER, ons[state[game] / 3 % 3], state[game] % 3);
                    stand(game, DROPPED, ons[state[game] % 3], 2 - game);
                }
                thing_of(GUEST, PLAYER)->position.y = 2; // the host's have been about since
                be(HOST);
                if (moving) call(sithCogFunctionThing_MoveToFrame, LIFT, 1, 5);
                for (int n = 0; n < 5; ++n) sithTrackThing_Tick(thing_of(HOST, LIFT), DT);
                thing_of(HOST, PLAYER)->physicsParams.vel.x = (flex_t)0.25;
                they_come_in();
                for (int i = 0; i < NUM_THINGS; ++i)
                {
                    const SithThing *h = thing_of(HOST, i), *g = thing_of(GUEST, i);
                    CHECK(stands_on(HOST, i) == stands_on(GUEST, i) && h->attach_flags == g->attach_flags);
                    CHECK(!(h->attach_flags & SITH_ATTACH_THINGFACE) || h->attachedSufaceInfo == g->attachedSufaceInfo);
                    CHECK(apart(i) < (flex_t)0.001);
                    if (h->moveType == SITH_MT_PHYSICS) CHECK(rdVector_Dist3(&h->physicsParams.vel, &g->physicsParams.vel) < (flex_t)0.001);
                }
                for (int up = 1; up >= 0; --up)
                {
                    if (!moving || !up) call(sithCogFunctionThing_MoveToFrame, LIFT, up, 5);
                    settle(LIFT);
                    CHECK(thing_of(HOST, LIFT)->position.z == lift_at(up).z);
                    for (int i = 0; i < NUM_THINGS; ++i) CHECK(apart(i) < (flex_t)0.001);
                }
            }
    // Only a campaign's host says so.
    for (int kind = 0; kind < 3; ++kind)
    {
        new_level(kind != 1, kind != 2);
        for (int game = 0; game < NUM_GAMES; ++game) stand(game, PLAYER, LIFT, 1);
        be(kind == 0 ? GUEST : HOST);
        g_numMail = 0;
        jkCoop_SendAttachedTo(7);
        CHECK(!g_numMail);
    }
    be(HOST);
    puts("PASS who and what stands on a lift goes along with it in a guest's game");
}

// A guest's copy is between the stops that the host's is between, if the thing has them.
static void test_stops(void)
{
    static const int16_t bad[][2] = {{STOPS, 1}, {1, STOPS}, {-2, 0}, {0, -1}, {32767, 32767}, {-32768, -32768}};
    g_who = "stops";
    for (int at = -1; at < STOPS; ++at)
        for (int next = 0; next < STOPS; ++next)
        {
            new_level(1, 1);
            thing_of(HOST, WATER)->curframe = at;
            thing_of(HOST, WATER)->field_258 = next;
            thing_of(GUEST, WATER)->curframe = thing_of(GUEST, WATER)->field_258 = (next + 5) % STOPS;
            call(sithCogFunctionThing_SkipToFrame, WATER, 0, 5);
            be(GUEST);
            CHECK(g_numMail == 1 && sithDSSThing_ProcessPathMove(&g_mail[0].msg) == 1);
            CHECK(thing_of(GUEST, WATER)->curframe == at && (int)thing_of(GUEST, WATER)->field_258 == next);
        }
    for (size_t n = 0; n < sizeof(bad) / sizeof(bad[0]); ++n)
        for (int skip = 0; skip < 2; ++skip)
        {
            new_level(1, 1);
            send_things();
            g_numMail = g_nextMail = 0;
            call(skip ? sithCogFunctionThing_SkipToFrame : sithCogFunctionThing_MoveToFrame, WATER, 1, 5);
            CHECK(g_numMail == 1);
            memcpy((char*)g_mail[0].msg.pktData + g_mail[0].msg.netMsg.msg_size - 4, bad[n], 4);
            be(GUEST);
            SithMessage m = g_mail[0].msg;
            CHECK(sithDSSThing_ProcessPathMove(&m) == 1 && thing_of(GUEST, WATER)->curframe == 0 && thing_of(GUEST, WATER)->field_258 == !skip);
            settle(WATER);
            CHECK(apart(WATER) < (flex_t)0.001 && same_stops(WATER));
        }
    puts("PASS a guest's copy is between the same stops, and those that a thing doesn't have are left alone");
}

// Every other game: the same messages in the same order as always, and the same moves.
static void test_other_games(void)
{
    g_who = "other games";
    new_level(0, 1);
    g_script = lift_goes_up;
    call(sithCogFunctionThing_MoveToFrame, LIFT, 0, 5);
    int16_t frame[2];
    CHECK(g_numMail == 2);
    for (int i = 0; i < 2; ++i)
    {
        CHECK(g_mail[i].msg.netMsg.msg_size == 4 + 4 + 4 + 2 + 12 + 12 + 2 + 4);
        memcpy(&frame[i], (char*)g_mail[i].msg.pktData + 38, sizeof(frame[i]));
    }
    CHECK(frame[0] == 1 && frame[1] == 0);
    g_script = NULL;
    g_numMail = 0;
    call(sithCogFunctionThing_StopThing, WATER, 0, 0);
    call(sithCogFunctionThing_SkipToFrame, CRATE, 1, 5);
    CHECK(g_numMail == 2);
    call(sithCogFunctionThing_RotatePivot, GATE, 0, 1);
    CHECK(g_numMail == 2);
    // Extra bytes, or a turn, mean nothing there.
    new_level(1, 1);
    call(sithCogFunctionThing_MoveToFrame, WATER, 3, 5);
    call(sithCogFunctionThing_RotatePivot, GATE, 0, 1);
    CHECK(g_numMail == 2);
    g_campaign = 0;
    be(GUEST);
    thing_of(GUEST, WATER)->curframe = 1;
    thing_of(GUEST, WATER)->position = stop_at(1);
    CHECK(sithDSSThing_ProcessPathMove(&g_mail[0].msg) == 1 && thing_of(GUEST, WATER)->curframe == 1 && thing_of(GUEST, WATER)->field_258 == 2);
    CHECK(sithDSSThing_ProcessPathMove(&g_mail[1].msg) == 1 && !thing_of(GUEST, GATE)->trackParams.flags);

    new_level(0, 0); // single player
    g_script = water_rises;
    call(sithCogFunctionThing_MoveToFrame, WATER, 1, 5);
    run(400);
    CHECK(g_numMail == 0 && g_ran == STOPS - 1 && thing_of(HOST, WATER)->curframe == STOPS - 1);
    puts("PASS other games send and take what they always have");
}

int main(void)
{
    test_from_stop_to_stop();
    test_there_and_back();
    test_there_already();
    test_straight();
    test_swinging();
    test_goes_on();
    test_on_end();
    test_joiner();
    test_on_a_lift();
    test_stops();
    test_other_games();
    new_level(1, 1);
    for (int g = 0; g < NUM_GAMES; ++g) for (int i = 0; i < PLAYER; ++i) free(g_games[g].things[i].trackParams.aFrames);
    printf("campaign movers: %d checks passed\n", g_checks);
    return 0;
}
