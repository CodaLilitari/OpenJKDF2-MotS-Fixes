/* Asset-free host test of the blade position the saber collision uses
 * (jkSaber_UpdateCollision, src/Gameplay/jkSaber.c).
 *
 * run_saber_pose_test.py extracts the production body into actual_saber.inc
 * and compiles it here. The stand-ins keep the one rule that matters: the
 * model poses itself once per drawn frame (rdModel3_GetMeshMatrix) unless
 * somebody asks for a fresh pose, and the animation moves on every step. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define QOL_IMPROVEMENTS
typedef float flex_t;
typedef struct rdVector3 { flex_t x, y, z; } rdVector3;
typedef struct rdMatrix34 { rdVector3 rvec, lvec, uvec, scale; } rdMatrix34;
typedef struct rdThing { uint32_t rdFrameNum; } rdThing;
typedef struct jkSaberCollide { int field_1A4; int numDamagedThings; int numDamagedSurfaces; } jkSaberCollide;
typedef struct jkPlayerInfo
{
    struct { flex_t length; } polyline;
    jkSaberCollide saberCollideInfo;
    int bHasLastJointMat;
    rdMatrix34 lastSaberJointMat, lastSecondarySaberJointMat;
} jkPlayerInfo;
typedef struct SithThing
{
    int jkFlags;
    rdMatrix34 orient;
    rdVector3 position;
    rdThing renderData;
    struct { rdVector3 saberBladePos; } actorParams;
    jkPlayerInfo* playerInfo;
} SithThing;

enum { JKFLAG_SABERDAMAGE = 0x2, JKFLAG_40 = 0x40 };
enum { GUI_GAMEPLAY = 5, GUI_ESCAPE_MENU = 6 };

static uint32_t rdroid_frameTrue = 1;
static flex_t sithTime_g_frameTimeFlex, sithTime_g_fps;
static int g_guiState = GUI_GAMEPLAY;
static int g_flourish;

/* The swing: the blade turns at a steady rate, so its angle tells the time it
 * was posed at. */
static flex_t g_now, g_posedAt, g_testedAt;
static int g_numPoses, g_numTests, g_testedJoint;
static const flex_t TURN_RATE = 25.0f; /* radians a second, as in a quick cut */

static void rdMatrix_Copy34(rdMatrix34* d, const rdMatrix34* s) { *d = *s; }
static void rdVector_Copy3(rdVector3* d, const rdVector3* s) { *d = *s; }
static void rdVector_Sub3(rdVector3* d, const rdVector3* a, const rdVector3* b)
{ d->x = a->x - b->x; d->y = a->y - b->y; d->z = a->z - b->z; }
static void rdVector_ScaleAdd3Acc(rdVector3* d, const rdVector3* s, flex_t k)
{ d->x += s->x * k; d->y += s->y * k; d->z += s->z * k; }

static int jkSmack_GetCurrentGuiState(void) { return g_guiState; }
static int jkRoleplay_IsFlourishTrack(SithThing* thing) { (void)thing; return g_flourish; }

static void rdPuppet_BuildJointMatrices(rdThing* thing, rdMatrix34* placement)
{
    (void)placement;
    g_posedAt = g_now;
    g_numPoses++;
    thing->rdFrameNum = rdroid_frameTrue;
}
static int rdModel3_GetMeshMatrix(rdThing* thing, rdMatrix34* placement, uint32_t node, rdMatrix34* out)
{
    if (thing->rdFrameNum != rdroid_frameTrue)
        rdPuppet_BuildJointMatrices(thing, placement);
    memset(out, 0, sizeof(*out));
    out->scale.x = (flex_t)node; /* distinguish the hands at the collision test */
    out->lvec.x = cosf(g_posedAt * TURN_RATE);
    out->lvec.y = sinf(g_posedAt * TURN_RATE);
    return 1;
}
static rdMatrix34* jkPlayer_JointMatrix(SithThing* thing, int joint, rdMatrix34* out)
{ (void)thing; (void)joint; return out; }
static rdMatrix34* jkPlayer_GripMatrix(SithThing* thing, int joint, rdMatrix34* mat, rdMatrix34* out)
{ (void)thing; (void)joint; (void)out; return mat; }
static void jkSaber_UpdateCollision2(SithThing* thing, rdVector3* pos, rdVector3* dir, jkSaberCollide* info)
{
    (void)thing;
    (void)info;
    g_testedJoint = (int)pos->x;
    g_testedAt = atan2f(dir->y, dir->x) / TURN_RATE;
    g_numTests++;
}

void jkSaber_UpdateCollision(SithThing *player, int joint, int bSecondary);
#include "actual_saber.inc"

static int g_failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); g_failures++; } } while (0)

static SithThing g_player;
static jkPlayerInfo g_info;

static void reset(int bLive)
{
    memset(&g_player, 0, sizeof(g_player));
    memset(&g_info, 0, sizeof(g_info));
    g_player.playerInfo = &g_info;
    g_player.jkFlags = bLive ? JKFLAG_SABERDAMAGE : 0;
    g_info.saberCollideInfo.field_1A4 = bLive;
    g_guiState = GUI_GAMEPLAY;
    g_flourish = 0;
    g_now = g_posedAt = g_testedAt = 0.0f;
    g_numPoses = g_numTests = 0;
    g_testedJoint = -1;
    rdroid_frameTrue++;
    g_player.renderData.rdFrameNum = rdroid_frameTrue - 1;
}

/* Steps of 1/150 s for a tenth of a second, stepsPerFrame of them to every
 * drawn frame. Returns the furthest the tested blade lagged behind. */
static flex_t swing(int stepsPerFrame)
{
    flex_t worst = 0.0f;
    sithTime_g_frameTimeFlex = 1.0f / 150.0f;
    sithTime_g_fps = 150.0f;
    for (int i = 0; i < 15; i++)
    {
        if (i && (i % stepsPerFrame) == 0) rdroid_frameTrue++;
        g_now = i * sithTime_g_frameTimeFlex;
        jkSaber_UpdateCollision(&g_player, 12, 0);
        if (g_numTests && fabsf(g_now - g_testedAt) > worst) worst = fabsf(g_now - g_testedAt);
    }
    return worst;
}

int main(void)
{
    /* one step to a frame: every step always had its own pose */
    reset(1);
    CHECK(swing(1) < 0.0005f);
    CHECK(g_numTests == 15);

    /* seven steps to a frame, as on a machine that draws about 20 frames a
     * second: the blade must still be tested where the swing is */
    reset(1);
    flex_t lag = swing(7);
    CHECK(lag < 0.0005f);
    CHECK(g_numTests == 15);

    /* no swing: nothing is tested, and the body is posed once per drawn frame only */
    reset(0);
    swing(7);
    CHECK(g_numTests == 0);
    CHECK(g_numPoses == 3);

    /* the flag that an animation sets does not count until a script starts a cut */
    reset(1);
    g_info.saberCollideInfo.field_1A4 = 0;
    swing(7);
    CHECK(g_numTests == 0);
    CHECK(g_numPoses == 3);

    /* Nor does the script alone start a cut before the animation marker. */
    reset(0);
    g_info.saberCollideInfo.field_1A4 = 1;
    swing(7);
    CHECK(g_numTests == 0);
    CHECK(g_numPoses == 3);

    /* UpdateLength tests the primary hand first. Both blades must use the
     * current pose, even when several steps share a drawn frame. */
    reset(1);
    sithTime_g_frameTimeFlex = 1.0f / 150.0f;
    sithTime_g_fps = 150.0f;
    for (int i = 0; i < 15; i++)
    {
        if (i && i % 7 == 0) rdroid_frameTrue++;
        g_now = i * sithTime_g_frameTimeFlex;
        jkSaber_UpdateCollision(&g_player, 12, 0);
        CHECK(g_testedJoint == 12);
        CHECK(fabsf(g_now - g_testedAt) < 0.0005f);
        jkSaber_UpdateCollision(&g_player, 6, 1);
        CHECK(g_testedJoint == 6);
        CHECK(fabsf(g_now - g_testedAt) < 0.0005f);
        CHECK(g_numTests == 2 * (i + 1));
        CHECK(g_numPoses == i + 1);
    }

    /* a flourish shows the blade but never cuts */
    reset(1);
    g_flourish = 1;
    swing(7);
    CHECK(g_numTests == 0);

    /* nothing is drawn behind the escape menu, so the pose is made there every step, as before */
    reset(0);
    g_guiState = GUI_ESCAPE_MENU;
    swing(7);
    CHECK(g_numPoses == 15);

    if (g_failures) return 1;
    puts("PASS saber pose: the blade is tested where the swing is, whatever the frame rate");
    return 0;
}
