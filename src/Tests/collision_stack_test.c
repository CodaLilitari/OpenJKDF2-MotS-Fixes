/* Bounded, asset-free ASan/UBSan test of extracted production collision stack
 * operations from src/Engine/sithCollision.c.
 *
 * Exercises both SITHCOLLISION_MAX_STACK == 16 (standalone desktop/WASM/mobile)
 * and SITHCOLLISION_MAX_STACK == 4 (legacy mmap / retro homebrew) including:
 * - Full-depth nested SearchForCollisions + PopStack + DecreaseStackLevel
 * - Overflow past SITHCOLLISION_MAX_STACK with ASan redzones on all 4 globals
 * - Simulated infinite synchronous saber-deflection ping-pong via MoveThing
 * - Fail-closed HasLOS / CheckPathClear and safe fallback on FindSectorInRadius,
 *   RaycastFromCamera, RaycastSector, PopStack, PopClosest, SearchForThing/Surface
 * - Underflow protection on extra DecreaseStackLevel calls and NULL pStartSector
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "engine_config.h"

#if defined(NO_JK_MMAP) && !defined(TARGET_RETRO_HOMEBREW)
_Static_assert(SITHCOLLISION_MAX_STACK == 16, "standalone desktop builds must use 16 collision stack slots");
#else
_Static_assert(SITHCOLLISION_MAX_STACK == 4, "mmap and retro-homebrew builds must keep 4 collision stack slots");
#endif

typedef float flex_t;
typedef double flex_d_t;

typedef struct rdVector3 {
    flex_t x, y, z;
} rdVector3;

typedef struct rdMatrix34 {
    rdVector3 rvec, lvec, uvec, scale;
} rdMatrix34;

typedef struct rdFace {
    rdVector3 normal;
    int *vertexPosIdx;
} rdFace;

typedef struct rdMesh {
    rdVector3 *aVertices;
} rdMesh;

typedef struct SithThing SithThing;
typedef struct SithSurface SithSurface;
typedef struct SithSector SithSector;
typedef struct SithCollision SithCollision;

typedef struct SithSurfaceAdjoin {
    uint32_t flags;
    SithSector *sector;
    struct SithSurfaceAdjoin *next;
} SithSurfaceAdjoin;

typedef struct SithSurfaceInfo {
    rdFace face;
    uint32_t lastTouchedMs;
} SithSurfaceInfo;

struct SithSurface {
    uint32_t flags;
    SithSurfaceAdjoin *pAdjoin;
    SithSurfaceInfo surfaceInfo;
};

struct SithSector {
    int numSurfaces;
    SithSurface *surfaces;
    SithSurfaceAdjoin *adjoins;
    SithThing *pFirstThingInSector;
};

typedef struct SithPhysicsParams {
    uint32_t flags;
    rdVector3 vel;
    rdVector3 gravityForce;
} SithPhysicsParams;

typedef struct SithActorParams {
    uint32_t flags;
} SithActorParams;

typedef struct SithItemParams {
    uint32_t flags;
    SithSector *sector;
    rdVector3 position;
} SithItemParams;

struct SithThing {
    uint32_t flags;
    uint32_t type;
    uint32_t moveType;
    uint32_t collide;
    uint32_t signature;
    uint32_t parentSignature;
    uint32_t guid;
    uint32_t attach_flags;
    uint32_t msecLifeLeft;
    flex_t moveSize;
    SithSector *sector;
    rdVector3 position;
    rdMatrix34 orient;
    rdVector3 field_4C;
    rdVector3 field_268;
    SithThing *pParent;
    SithThing *pNextThingInSector;
    SithThing *attachedThing;
    SithThing *pAttachedThing;
    SithThing *pNextAttachedThing;
    SithSurfaceInfo *attachedSufaceInfo;
    SithPhysicsParams physicsParams;
    SithActorParams actorParams;
    SithItemParams itemParams;
};

struct SithCollision {
    uint32_t type;
    SithThing *pThingCollided;
    SithSurface *surface;
    rdFace *face;
    rdMesh *pMeshCollided;
    rdVector3 hitNorm;
    flex_t distance;
    uint32_t bEnumerated;
};

typedef struct sithCollisionSectorEntry {
    SithSector *aSectors[64];
} sithCollisionSectorEntry;

typedef struct sithCollisionSearchResult {
    SithCollision collisions[128];
} sithCollisionSearchResult;

typedef int (*sithCollision_collisionHandler_t)(SithThing *, SithThing *, SithCollision *, int);
typedef int (*sithCollision_searchHandler_t)(SithThing *, SithThing *);
typedef int (*sithCollisionHitHandler_t)(SithThing *, SithSurface *, SithCollision *);

typedef struct SithCollideResult {
    sithCollision_collisionHandler_t handler;
    sithCollision_searchHandler_t pUnknownFunc;
    int bDifferentTypHandler;
} SithCollideResult;

typedef struct SithWorld {
    int numSectors;
    SithSector *aSectors;
    rdVector3 *aVertices;
} SithWorld;

typedef struct SithCamera {
    SithSector *sector;
    rdVector3 lookPos;
    rdVector3 offset;
    rdMatrix34 orient;
} SithCamera;

static unsigned g_checks;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { \
    fprintf(stderr, "FAIL collision_stack_test line %d: %s\n", __LINE__, #cond); \
    exit(1); } } while (0)
#define SITH_ASSERTREL(cond) CHECK(cond)
#define _memcmp memcmp

/* Surface/adjoin flags from src/World/sithSurface.h */
#ifndef SITH_SURFACE_FLOOR
#define SITH_SURFACE_FLOOR (0x1)
#define SITH_SURFACE_COG_LINKED (0x2)
#define SITH_SURFACE_HAS_COLLISION (0x4)
#define SITHSURF_ADJOIN_VISIBLE (0x1)
#define SITHSURF_ADJOIN_ALLOW_MOVEMENT (0x2)
#define SITHSURF_ADJOIN_ALLOW_AI_ONLY (0x10)
#endif

/* Real globals with ASan redzones on both boundaries */
int sithCollision_aNumSearchedSectors[SITHCOLLISION_MAX_STACK];
sithCollisionSearchResult sithCollision_aCollisions[SITHCOLLISION_MAX_STACK];
int sithCollision_aNumStackCollisions[SITHCOLLISION_MAX_STACK];
sithCollisionSectorEntry sithCollision_apSearchedSectors[SITHCOLLISION_MAX_STACK];
int sithCollision_searchStackIdx = -1;
SithCollideResult sithCollision_collisionHandlers[144];
sithCollisionHitHandler_t sithCollision_aThingSurfaceCollideResults[12];
int sithCollision_dword_8B4BE4;
int sithCollision_bDebugCollide;
static int sithCollision_initted = 1;

uint32_t g_debugmodeFlags;
SithThing *sithPlayer_g_pLocalPlayerThing;
int sithPlayer_bNoClippingRend;
SithWorld *sithWorld_g_pCurrentWorld;
SithCamera *sithCamera_g_pCurCamera;
flex_t sithTime_g_frameTimeFlex = 0.02f;
int sithNet_isMulti;
int sithNet_isServer = 1;
void *sithMessage_g_outputstream;
int playerThingIdx = -1;

static int g_nullSectorWarnings;
static void jk_printf(const char *fmt, ...)
{
    (void)fmt;
    ++g_nullSectorWarnings;
}

static flex_t stdMath_ClipNearZero(flex_t v) { return fabsf(v) < 1e-6f ? 0.0f : v; }
static void rdVector_Copy3(rdVector3 *dst, const rdVector3 *src) { *dst = *src; }
static void rdVector_Zero3(rdVector3 *dst) { dst->x = dst->y = dst->z = 0.0f; }
static int rdVector_IsZero3(const rdVector3 *v) { return v->x == 0.0f && v->y == 0.0f && v->z == 0.0f; }
static void rdVector_Sub3(rdVector3 *out, const rdVector3 *a, const rdVector3 *b)
{
    out->x = a->x - b->x; out->y = a->y - b->y; out->z = a->z - b->z;
}
static void rdVector_Add3Acc(rdVector3 *a, const rdVector3 *b)
{
    a->x += b->x; a->y += b->y; a->z += b->z;
}
static void rdVector_Scale3(rdVector3 *out, const rdVector3 *a, flex_t s)
{
    out->x = a->x * s; out->y = a->y * s; out->z = a->z * s;
}
static void rdVector_ScaleAdd3Acc(rdVector3 *a, const rdVector3 *b, flex_t s)
{
    a->x += b->x * s; a->y += b->y * s; a->z += b->z * s;
}
static flex_t rdVector_Dot3(const rdVector3 *a, const rdVector3 *b)
{
    return a->x * b->x + a->y * b->y + a->z * b->z;
}
static flex_t rdVector_Normalize3Acc(rdVector3 *v)
{
    flex_t len = sqrtf(v->x * v->x + v->y * v->y + v->z * v->z);
    if (len > 0.0f) { v->x /= len; v->y /= len; v->z /= len; }
    return len;
}
static flex_t rdVector_Normalize3(rdVector3 *out, const rdVector3 *in)
{
    *out = *in;
    return rdVector_Normalize3Acc(out);
}
static void rdMatrix_TransformVector34(rdVector3 *out, const rdVector3 *in, const rdMatrix34 *m)
{
    (void)m;
    *out = *in;
}
static void rdMatrix_TransformPoint34Acc(rdVector3 *v, const rdMatrix34 *m)
{
    (void)m;
    (void)v;
}
static flex_t rdMath_DistancePointToPlane(const rdVector3 *p, const rdVector3 *n, const rdVector3 *v0)
{
    rdVector3 d;
    rdVector_Sub3(&d, p, v0);
    return rdVector_Dot3(&d, n);
}

static int g_forceHitThing;
static int g_sphereInSector = 1;

static int sithIntersect_CheckSphereThingIntersection(SithThing *a, const rdVector3 *start,
    const rdVector3 *norm, flex_t dist, flex_t radius, SithThing *b, int flags,
    flex_t *outDist, rdMesh **outMesh, rdFace **outFace, rdVector3 *outNorm)
{
    (void)a; (void)start; (void)norm; (void)radius; (void)b; (void)flags;
    if (!g_forceHitThing) return 0;
    *outDist = dist * 0.5f;
    *outMesh = NULL;
    *outFace = NULL;
    outNorm->x = 0.0f; outNorm->y = -1.0f; outNorm->z = 0.0f;
    return SITHCOLLISION_THINGTOUCH;
}

static int sithIntersect_IsSphereInSectorBox(const rdVector3 *p, flex_t r, const SithSector *s)
{
    (void)p; (void)r; (void)s;
    return 1;
}

static int sithIntersect_IsSphereInSector(const rdVector3 *p, flex_t r, const SithSector *s)
{
    (void)p; (void)r; (void)s;
    return g_sphereInSector;
}

static int sithIntersect_CheckSphereFaceIntersection(const rdVector3 *start, const rdVector3 *norm,
    flex_t dist, flex_t radius, const SithSurfaceInfo *si, const rdVector3 *verts,
    flex_t *outDist, int flags)
{
    (void)start; (void)norm; (void)dist; (void)radius; (void)si; (void)verts; (void)outDist; (void)flags;
    return 0;
}

static int sithIntersect_CheckSphereFaceIntersectionEx(const rdVector3 *start, const rdVector3 *norm,
    flex_t dist, flex_t radius, const rdFace *face, const rdVector3 *verts,
    flex_t *outDist, rdVector3 *outNorm, int flags)
{
    (void)start; (void)norm; (void)dist; (void)radius; (void)face; (void)verts; (void)outDist; (void)outNorm; (void)flags;
    return 0;
}

// Added: These standalone stack tests run without a campaign or teammate filtering.
static int sithMulti_IsCoop(void) { return 0; }
static int jkCoop_AllowsContact(SithThing *thing, SithThing *other, int searchFlags)
{
    (void)thing; (void)other; (void)searchFlags;
    return 1;
}

static int sithThing_ValidateThingPointer(const SithThing *t) { return t != NULL; }
static void sithThing_DamageThing(SithThing *a, SithThing *b, flex_t d, int t)
{
    (void)a; (void)b; (void)d; (void)t;
}
static void sithThing_SetSector(SithThing *t, SithSector *s, int f)
{
    (void)f;
    t->sector = s;
}
static void sithThing_ExitSector(SithThing *t) { t->sector = NULL; }
static void sithThing_SetPositionAndOrient(SithThing *t, const rdVector3 *p, const rdMatrix34 *o)
{
    t->position = *p;
    t->orient = *o;
}
static void sithThing_DestroyThing(SithThing *t) { t->flags |= SITH_TF_DESTROYED; }
static void sithDSSThing_DestroyThing(uint32_t g, int d) { (void)g; (void)d; }
static void sithCog_SurfaceSendMessage(SithSurface *s, SithThing *t, int m) { (void)s; (void)t; (void)m; }
static int sithCollision_HandleThingHitSurface(SithThing *t, SithSurface *s, SithCollision *c)
{
    (void)t; (void)s; (void)c;
    return 0;
}
static void sithPhysics_ResetThingMovement(SithThing *t) { rdVector_Zero3(&t->physicsParams.vel); }
static void sithPhysics_FindFloor(SithThing *t, int f) { (void)t; (void)f; }

/* Forward declarations for extracted production bodies */
SithCollision *sithCollision_PopStack(void);
flex_t sithCollision_SearchForCollisions(SithSector *pStartSector, SithThing *pThing,
    const rdVector3 *startPos, const rdVector3 *moveNorm, flex_t moveDist, flex_t radius, int searchFlags);
void sithCollision_DecreaseStackLevel(void);
flex_t sithCollision_SearchForThingCollisions(SithSector *pSector, SithThing *pThing,
    const rdVector3 *startPos, const rdVector3 *moveNorm, flex_t moveDist, flex_t radius, int searchFlags);
void sithCollision_SearchForSurfaceCollisions(SithSector *pSector, const rdVector3 *startPos,
    const rdVector3 *moveNorm, flex_t moveDist, flex_t radius, int colflags);

#include "collision_operations.inc"

/* Test fixture state for recursive saber-deflection ping-pong */
static SithSector g_sector;
static SithThing g_boltPool[SITHCOLLISION_MAX_STACK + 8];
static SithThing g_rbotA, g_rbotB;
static int g_deflectCount;
static int g_maxDepthSeen;
static int g_blockedAtCapCount;

static int recursiveDeflectHandler(SithThing *pBolt, SithThing *pTarget, SithCollision *pCol, int bSwapped)
{
    (void)pCol; (void)bSwapped;
    CHECK(sithCollision_searchStackIdx >= 0 && sithCollision_searchStackIdx < SITHCOLLISION_MAX_STACK);
    if (sithCollision_searchStackIdx > g_maxDepthSeen)
        g_maxDepthSeen = sithCollision_searchStackIdx;

    /* Like sithWeapon_ThingCollisionHandler on impact/deflection, stop the
     * incoming bolt's remaining move step before firing the reflected bolt. */
    rdVector_Zero3(&pBolt->field_268);

    if (g_deflectCount >= SITHCOLLISION_MAX_STACK + 4)
        return 1;

    int nextIdx = g_deflectCount++;
    SithThing *nextBolt = &g_boltPool[nextIdx];
    memset(nextBolt, 0, sizeof(*nextBolt));
    nextBolt->type = SITH_THING_WEAPON;
    nextBolt->moveType = SITH_MT_PHYSICS;
    nextBolt->collide = SITH_COLLIDE_SPHERE;
    nextBolt->moveSize = 0.01f;
    nextBolt->sector = &g_sector;
    nextBolt->position = pTarget->position;

    rdVector3 dir = {0.0f, 1.0f, 0.0f};
    rdVector3 startPos = nextBolt->position;
    flex_t moved = sithCollision_MoveThing(nextBolt, &dir, 0.163f, 0);
    if (sithCollision_searchStackIdx + 1 >= SITHCOLLISION_MAX_STACK) {
        /* At the stack ceiling, MoveThing must refuse movement and leave the
         * newly deflected bolt safely at its start position. */
        CHECK(moved == 0.0f);
        CHECK(nextBolt->position.x == startPos.x &&
              nextBolt->position.y == startPos.y &&
              nextBolt->position.z == startPos.z);
        ++g_blockedAtCapCount;

        /* Exercise every stack-consuming query at the ceiling too! */
        CHECK(sithCollision_HasLOS(&g_rbotA, &g_rbotB, 0) == 0);
        CHECK(sithCollision_CheckPathClear(&g_sector, &g_rbotA.position, &g_rbotB.position, 0.0f) == 0);
        rdVector3 endPos = g_rbotB.position;
        g_sphereInSector = 0;
        CHECK(sithCollision_FindSectorInRadius(&g_sector, &g_rbotA.position, &endPos, 0.0f) == &g_sector);
        g_sphereInSector = 1;
        uint32_t hitType = 0xDEADBEEFu;
        CHECK(sithCollision_RaycastSector(&g_sector, &g_rbotA.position, &dir, 10.0f, 0.0f, &hitType) == NULL);
        CHECK(hitType == 0xDEADBEEFu);
        rdVector3 camQuery = {0.0f, 0.0f, 0.0f};
        CHECK(sithCollision_RaycastFromCamera(&camQuery) == NULL);
    }
    return 1;
}

int main(void)
{
    SithWorld world;
    memset(&world, 0, sizeof(world));
    world.numSectors = 1;
    world.aSectors = &g_sector;
    sithWorld_g_pCurrentWorld = &world;

    SithCamera cam;
    memset(&cam, 0, sizeof(cam));
    cam.sector = &g_sector;
    sithCamera_g_pCurCamera = &cam;

    memset(&g_sector, 0, sizeof(g_sector));
    memset(&g_rbotA, 0, sizeof(g_rbotA));
    memset(&g_rbotB, 0, sizeof(g_rbotB));
    g_rbotA.type = SITH_THING_ACTOR;
    g_rbotA.collide = SITH_COLLIDE_SPHERE;
    g_rbotA.sector = &g_sector;
    g_rbotA.position.x = 0.0f; g_rbotA.position.y = 0.0f; g_rbotA.position.z = 0.0f;
    g_rbotA.pNextThingInSector = &g_rbotB;

    g_rbotB.type = SITH_THING_ACTOR;
    g_rbotB.collide = SITH_COLLIDE_SPHERE;
    g_rbotB.sector = &g_sector;
    g_rbotB.position.x = 0.0f; g_rbotB.position.y = 0.1f; g_rbotB.position.z = 0.0f;
    g_sector.pFirstThingInSector = &g_rbotA;

    /* 1. Underflow safety when stack is already empty (-1) */
    CHECK(sithCollision_searchStackIdx == -1);
    sithCollision_DecreaseStackLevel();
    sithCollision_DecreaseStackLevel();
    CHECK(sithCollision_searchStackIdx == -1);
    CHECK(sithCollision_PopStack() == NULL);
    CHECK(sithCollision_PopClosest() == NULL);

    rdVector3 origin = {0.0f, 0.0f, 0.0f};
    rdVector3 dir = {0.0f, 1.0f, 0.0f};
    CHECK(sithCollision_SearchForThingCollisions(&g_sector, NULL, &origin, &dir, 1.0f, 0.0f, 0) == 1.0f);
    sithCollision_SearchForSurfaceCollisions(&g_sector, &origin, &dir, 1.0f, 0.0f, 0);

    /* 2. Fill all valid slots [0 .. MAX-1], overflow 6 extra levels, verify
     *    zero OOB accesses under ASan and clean unwind back to -1. */
    g_forceHitThing = 1;
    const int extraOverflow = 6;
    for (int d = 0; d < SITHCOLLISION_MAX_STACK + extraOverflow; ++d) {
        flex_t dist = sithCollision_SearchForCollisions(&g_sector, NULL, &origin, &dir, 1.0f, 0.0f, 0);
        CHECK(sithCollision_searchStackIdx == d);
        if (d < SITHCOLLISION_MAX_STACK) {
            CHECK(dist == 1.0f);
            CHECK(sithCollision_aNumStackCollisions[d] == 2);
            CHECK(sithCollision_PopClosest() != NULL);
        } else {
            CHECK(dist == 0.0f);
            CHECK(sithCollision_PopStack() == NULL);
            CHECK(sithCollision_PopClosest() == NULL);
            CHECK(sithCollision_SearchForThingCollisions(&g_sector, NULL, &origin, &dir, 2.5f, 0.0f, 0) == 2.5f);
            sithCollision_SearchForSurfaceCollisions(&g_sector, &origin, &dir, 2.5f, 0.0f, 0);
        }
    }

    /* Direct-indexing helpers and NULL pStartSector at overflow depth must fail closed & balance stack */
    int depthBefore = sithCollision_searchStackIdx;
    int nullWarnBefore = g_nullSectorWarnings;
    CHECK(sithCollision_SearchForCollisions(NULL, NULL, &origin, &dir, 1.0f, 0.0f, 0) == 0.0f);
    CHECK(sithCollision_searchStackIdx == depthBefore + 1);
    sithCollision_DecreaseStackLevel();
    CHECK(sithCollision_searchStackIdx == depthBefore);
    CHECK(g_nullSectorWarnings == nullWarnBefore);
    CHECK(sithCollision_HasLOS(&g_rbotA, &g_rbotB, 0) == 0);
    CHECK(sithCollision_searchStackIdx == depthBefore);
    CHECK(sithCollision_CheckPathClear(&g_sector, &g_rbotA.position, &g_rbotB.position, 0.0f) == 0);
    CHECK(sithCollision_searchStackIdx == depthBefore);
    rdVector3 endPos = g_rbotB.position;
    g_sphereInSector = 0;
    CHECK(sithCollision_FindSectorInRadius(&g_sector, &g_rbotA.position, &endPos, 0.0f) == &g_sector);
    g_sphereInSector = 1;
    CHECK(sithCollision_searchStackIdx == depthBefore);
    uint32_t hitType = 77u;
    CHECK(sithCollision_RaycastSector(&g_sector, &origin, &dir, 5.0f, 0.0f, &hitType) == NULL);
    CHECK(hitType == 77u);
    CHECK(sithCollision_searchStackIdx == depthBefore);
    CHECK(sithCollision_RaycastFromCamera(&origin) == NULL);
    CHECK(sithCollision_searchStackIdx == depthBefore);

    /* Unwind overflow slots, then verify every valid frame [MAX-1 .. 0] stayed intact */
    for (int d = SITHCOLLISION_MAX_STACK + extraOverflow - 1; d >= SITHCOLLISION_MAX_STACK; --d) {
        CHECK(sithCollision_searchStackIdx == d);
        sithCollision_DecreaseStackLevel();
    }
    for (int d = SITHCOLLISION_MAX_STACK - 1; d >= 0; --d) {
        CHECK(sithCollision_searchStackIdx == d);
        SithCollision *c1 = sithCollision_PopStack();
        SithCollision *c2 = sithCollision_PopStack();
        SithCollision *c3 = sithCollision_PopStack();
        CHECK(c1 != NULL && c2 != NULL && c3 == NULL);
        sithCollision_DecreaseStackLevel();
    }
    CHECK(sithCollision_searchStackIdx == -1);

    /* 3. NULL pStartSector at valid depth and at overflow depth */
    CHECK(sithCollision_SearchForCollisions(NULL, NULL, &origin, &dir, 1.0f, 0.0f, 0) == 0.0f);
    CHECK(sithCollision_searchStackIdx == 0);
    CHECK(sithCollision_PopStack() == NULL);
    sithCollision_DecreaseStackLevel();
    CHECK(sithCollision_searchStackIdx == -1);
    CHECK(g_nullSectorWarnings == 1);

    /* 4. Normal HasLOS & CheckPathClear at depth 0 work when not overflowed */
    g_forceHitThing = 0;
    CHECK(sithCollision_HasLOS(&g_rbotA, &g_rbotB, 0) == 1);
    CHECK(sithCollision_CheckPathClear(&g_sector, &g_rbotA.position, &g_rbotB.position, 0.0f) == 1);
    CHECK(sithCollision_searchStackIdx == -1);

    /* 5. Recursive saber-deflection ping-pong inside sithCollision_MoveThing */
    memset(sithCollision_collisionHandlers, 0, sizeof(sithCollision_collisionHandlers));
    sithCollision_collisionHandlers[12 * SITH_THING_WEAPON + SITH_THING_ACTOR].handler = recursiveDeflectHandler;
    g_forceHitThing = 1;
    g_deflectCount = 0;
    g_maxDepthSeen = -1;
    g_blockedAtCapCount = 0;

    SithThing initialBolt;
    memset(&initialBolt, 0, sizeof(initialBolt));
    initialBolt.type = SITH_THING_WEAPON;
    initialBolt.moveType = SITH_MT_PHYSICS;
    initialBolt.collide = SITH_COLLIDE_SPHERE;
    initialBolt.moveSize = 0.01f;
    initialBolt.sector = &g_sector;

    sithCollision_MoveThing(&initialBolt, &dir, 0.5f, 0);
    CHECK(sithCollision_searchStackIdx == -1);
    CHECK(g_maxDepthSeen == SITHCOLLISION_MAX_STACK - 1);
    CHECK(g_blockedAtCapCount == 1);
    CHECK(g_deflectCount == SITHCOLLISION_MAX_STACK);

    printf("OK max_stack=%d checks=%u max_depth=%d blocked_at_cap=%d\n",
           SITHCOLLISION_MAX_STACK, g_checks, g_maxDepthSeen, g_blockedAtCapCount);
    return 0;
}
