// Things that turn, in Jedi Knight and in Mysteries of the Sith.
//
// A thing on its way from one stop to another turns from the first one's angles in
// Mysteries of the Sith. A door that swings about a post (RotatePivot) and a fan that
// goes round for good (Rotate) have no such stop, and must turn as in Jedi Knight.
// Run by run_mots_play_test.py, with the engine's own sithTrackThing.c.
#include "World/sithTrackThing.h"
#include "World/sithSoundClass.h"
#include "Engine/sithCollision.h"
#include "Cog/sithCog.h"
#include "General/stdMath.h"
#include "General/stdConffile.h"
#include "Primitives/rdMatrix.h"
#include "Primitives/rdVector.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int32_t Main_bMotsCompat;
static int g_checks, g_arrived;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { fprintf(stderr, "FAIL mots_turning_test line %d (%s): %s\n", __LINE__, Main_bMotsCompat ? "Mysteries of the Sith" : "Jedi Knight", #cond); exit(1); } } while (0)

// What the engine's code asks for.
int sithNet_isServer;
int jkCoopStart_IsCatchingUp(void) { return 0; }
int jkCoopShow_IsHumming(const SithThing *t) { (void)t; return 0; }
int sithMulti_IsCoop(void) { return 0; } // every kind of game has this
static void* host_alloc(uint32_t n) { return malloc(n); }
static HostServices g_services = {.alloc = host_alloc, .free = free};
HostServices* pSithHS = &g_services;
int jk_printf(const char* f, ...) { (void)f; return 0; }
void stdPlatform_Memcpy32(void* to, const void* from, uint32_t n) { memcpy(to, from, n); }
void sithSoundClass_PlayModeFirst(SithThing* thing, uint32_t mode) { (void)thing; (void)mode; }
void sithSoundClass_StopMode(SithThing* thing, unsigned int mode) { (void)thing; (void)mode; }
void sithCog_ThingSendMessage(SithThing* thing, SithThing* source, int32_t event) { (void)thing; (void)source; g_arrived += event == SITH_MESSAGE_ARRIVED; }
flex_t sithCollision_MoveThing(SithThing* thing, rdVector3* dir, flex_t dist, int flags) { (void)flags; rdVector_ScaleAdd3Acc(&thing->position, dir, dist); return dist; }
void sithCollision_sub_4E77A0(SithThing* thing, rdMatrix34* orient) { rdVector_Zero3(&orient->scale); thing->orient = *orient; }
void* _memcpy(void* to, const void* from, size_t n) { return memcpy(to, from, n); }
void* _memset(void* to, int v, size_t n) { return memset(to, v, n); }
int _atoi(const char* s) { return atoi(s); }
int _sscanf(const char* s, const char* f, ...) { (void)s; (void)f; CHECK(0); return 0; }

static float apart(const rdVector3* a, const rdVector3* b) { return sqrtf((a->x - b->x) * (a->x - b->x) + (a->y - b->y) * (a->y - b->y) + (a->z - b->z) * (a->z - b->z)); }
// Which way the thing points, against pitch, yaw and roll.
static void points(const SithThing* t, float pitch, float yaw, float roll)
{
    rdMatrix34 m;
    rdVector3 rot = {pitch, yaw, roll};
    rdMatrix_BuildRotate34(&m, &rot);
    CHECK(apart(&t->orient.rvec, &m.rvec) < 0.005f && apart(&t->orient.lvec, &m.lvec) < 0.005f && apart(&t->orient.uvec, &m.uvec) < 0.005f);
}
static void is_at(const SithThing* t, float x, float y, float z) { rdVector3 p = {x, y, z}; CHECK(apart(&t->position, &p) < 0.002f); }

static SithThing g_thing;
// Its stops are the only memory the thing may read.
static SithThing* a_thing(float x, float y, float yaw, int stops, const SithPathFrame* at)
{
    SithThing* t = &g_thing;
    free(t->trackParams.aFrames);
    memset(t, 0, sizeof(*t));
    t->moveType = SITH_MT_PATH;
    t->flags = SITH_TF_CAPTURED;
    t->position = (rdVector3){x, y, 0};
    rdVector3 rot = {0, yaw, 0};
    rdMatrix_BuildRotate34(&t->orient, &rot);
    if (stops) { t->trackParams.aFrames = malloc(stops * sizeof(SithPathFrame)); memcpy(t->trackParams.aFrames, at, stops * sizeof(SithPathFrame)); }
    t->trackParams.sizeFrames = t->trackParams.loadedFrames = stops;
    g_arrived = 0;
    return t;
}
static void run(SithThing* t, float s) { for (int i = 0; i < (int)(s * 64 + 0.5f); ++i) sithTrackThing_Tick(t, (flex_t)(1.0 / 64)); }

// A door half a unit from its post swings a quarter turn in two seconds, and back.
static void a_door(void)
{
    const SithPathFrame post = {.pos = {2, 3, 0}, .rot = {0, 90, 0}};
    SithThing* t = a_thing(2.5f, 3, 0, 1, &post);
    for (int way = 1; way >= -1; way -= 2)
    {
        rdVector3 centre = post.pos, turn = {0, (flex_t)(way * 90.0), 0};
        sithTrackThing_RotatePivot(t, &centre, &turn, 2);
        const float from = way > 0 ? 0 : 90;
        for (int i = 1; i <= 128; ++i)
        {
            sithTrackThing_Tick(t, (flex_t)(1.0 / 64));
            const float yaw = from + way * 90.0f * i / 128, a = yaw * 3.14159265f / 180;
            is_at(t, 2 + 0.5f * cosf(a), 3 + 0.5f * sinf(a), 0);
            points(t, 0, yaw, 0);
        }
        CHECK(!(t->trackParams.flags & 3) && g_arrived == (way > 0 ? 1 : 2));
    }
    // Then a script sends it to a stop, as if it had never swung.
    sithTrackThing_MoveToFrame(t, 0, 1);
    run(t, 2);
    is_at(t, 2, 3, 0);
    points(t, 0, 90, 0);
    CHECK(!(t->trackParams.flags & 3) && g_arrived == 3);
}

// A fan, with stops of its own and without. It goes on after a full turn, and where it is it stays.
static void a_fan(void)
{
    const SithPathFrame here = {.pos = {1, 1, 0}, .rot = {0, 0, 0}};
    for (int stops = 0; stops < 2; ++stops)
    {
        SithThing* t = a_thing(1, 1, 30, stops, &here);
        rdVector3 speed = {0, 45, 0};
        sithTrackThing_Rotate(t, &speed);
        for (int i = 1; i <= 6; ++i)
        {
            run(t, 1);
            is_at(t, 1, 1, 0);
            points(t, 0, 30 + 45.0f * i, 0);
        }
        CHECK(t->trackParams.flags & 2);
    }
}

// From stop to stop it is as it was: straight from one stop's angles to the next one's in Mysteries of the Sith.
static void from_stop_to_stop(void)
{
    const SithPathFrame stops[2] = {{.pos = {0, 0, 0}, .rot = {0, 90, 0}}, {.pos = {0, 2, 0}, .rot = {60, 90, 0}}};
    SithThing* t = a_thing(0, 0, 90, 2, stops);
    sithTrackThing_MoveToFrame(t, 1, 1);
    run(t, 1);
    is_at(t, 0, 1, 0);
    if (Main_bMotsCompat) points(t, 30, 90, 0);
    run(t, 1.5f);
    is_at(t, 0, 2, 0);
    points(t, 60, 90, 0);
    CHECK(g_arrived == 1 && t->curframe == 1);
}

int main(void)
{
    for (Main_bMotsCompat = 0; Main_bMotsCompat < 2; ++Main_bMotsCompat) { a_door(); a_fan(); from_stop_to_stop(); }
    free(g_thing.trackParams.aFrames);
    printf("Mysteries of the Sith turning: %d checks passed\n", g_checks);
    return 0;
}
