/* Offline level survey for the campaign pilot (agent builds only).
 *
 * Runs once in a private mapping session, writes a navigation file and quits.
 * It moves this session's own player through the real collision and physics
 * code to learn where a player can stand, walk, drop, jump, climb and swim.
 * It is never active while a campaign is being played. See
 * docs/CAMPAIGN_PILOT.md. */
#include "Main/stdAgentPilot.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "SDL2_helper.h"

#include "Engine/sithCollision.h"
#include "Engine/sithPhysics.h"
#include "Gameplay/sithPlayer.h"
#include "Gameplay/sithPlayerActions.h"
#include "Primitives/rdMatrix.h"
#include "Primitives/rdVector.h"
#include "World/jkPlayer.h"
#include "World/sithSector.h"
#include "World/sithThing.h"
#include "World/sithTrackThing.h"
#include "World/sithWorld.h"
#include "jk.h"

#define G PILOT_GRID
/* Level planes often sit on round numbers. Keep the grid off them. */
#define OX 0.0137f
#define OY 0.0091f
#define OZ 0.0333f
#define HASH (1 << 19)
/* The very step the engine takes while a level is played: the last centimetre of
   a jump depends on it. */
static float SIM_DT = 1.0f / 150.0f;
static int steps_in(float sec) { return (int)lroundf(sec / SIM_DT); }

static PilotNode* nodes;
static int numNodes, capNodes;
static int* hashHead;
static int* hashNext;
static PilotLink* links;
static int numLinks, capLinks;
static float standH, moveR, thrust;
static SithWorld* W;
static SithThing* me;
static long numSweeps, numSims;

static const int DX[8] = {0, 1, 1, 1, 0, -1, -1, -1};
static const int DY[8] = {1, 1, 0, -1, -1, -1, 0, 1};

static int sec_index(const SithSector* s) { return s ? (int)(s - W->aSectors) : -1; }

/* What the last sweep ran into. Players and creatures are never obstacles here. */
SithThing* pilot_hitThing;
SithSurface* pilot_hitSurface;

/* Free distance for a sphere moving from p, stopping at world or mesh hits. */
static float sweep(SithSector* s, const rdVector3* p, const rdVector3* dir, float dist, float radius)
{
    ++numSweeps;
    pilot_hitThing = NULL; pilot_hitSurface = NULL;
    if (dist <= 0) return 0;
    float best = dist;
    sithCollision_SearchForCollisions(s, me, p, dir, dist, radius, RAYCAST_200 | RAYCAST_800);
    for (SithCollision* c = sithCollision_PopStack(); c; c = sithCollision_PopStack()) {
        if (!(c->type & (SITHCOLLISION_WORLD | SITHCOLLISION_THING))) continue;
        if (c->type & (SITHCOLLISION_ADJOINCROSS | SITHCOLLISION_ADJOINTOUCH)) continue;
        if (rdVector_Dot3(&c->hitNorm, dir) >= 0) continue;
        if ((c->type & SITHCOLLISION_THING) && c->pThingCollided
            && c->pThingCollided->type != SITH_THING_COG && c->pThingCollided->type != SITH_THING_FREE) continue;
        best = c->distance;
        pilot_hitThing = (c->type & SITHCOLLISION_THING) ? c->pThingCollided : NULL;
        pilot_hitSurface = (c->type & SITHCOLLISION_WORLD) ? c->surface : NULL;
        break;
    }
    sithCollision_DecreaseStackLevel();
    return best;
}

/* The engine's own floor search (sithPhysics_FindFloor), without attaching. */
static int probe_floor(SithSector* s, const rdVector3* p, float range, float* z, SithThing** thing, SithSurface** surf)
{
    rdVector3 down = {0, 0, -1};
    int found = 0;
    ++numSweeps;
    sithCollision_SearchForCollisions(s, 0, p, &down, range, 0.0, RAYCAST_10 | RAYCAST_2000 | RAYCAST_800 | RAYCAST_2);
    for (SithCollision* c = sithCollision_PopStack(); c; c = sithCollision_PopStack()) {
        if (c->type & SITHCOLLISION_WORLD) {
            *z = p->z - c->distance;
            if (thing) *thing = NULL;
            if (surf) *surf = c->surface;
            found = 1;
            break;
        }
        if (c->type & SITHCOLLISION_THING) {
            rdVector3 n;
            if (!c->face || !c->pMeshCollided || c->pThingCollided == me) continue;
            rdMatrix_TransformVector34(&n, &c->face->normal, &c->pThingCollided->orient);
            if (n.z < 0.6f) continue;
            *z = p->z - c->distance;
            if (thing) *thing = c->pThingCollided;
            if (surf) *surf = NULL;
            found = 1;
            break;
        }
    }
    sithCollision_DecreaseStackLevel();
    return found;
}

static SithSector* sector_at(SithSector* s, const rdVector3* from, rdVector3* to)
{
    return sithCollision_FindSectorInRadius(s, from, to, 0.0);
}

/* A sweep can start already touching a wall and miss it. Water nodes are only
   kept where a swimmer really fits inside the sector. */
static int fits(const SithSector* s, const rdVector3* p, float wall)
{
    for (uint32_t i = 0; i < s->numSurfaces; ++i) {
        const SithSurface* f = &s->surfaces[i];
        const float margin = f->pAdjoin && (f->pAdjoin->flags & SITHSURF_ADJOIN_ALLOW_MOVEMENT) ? -0.01f : wall;
        const rdVector3* v = &W->aVertices[f->surfaceInfo.face.vertexPosIdx[0]];
        const rdVector3* n = &f->surfaceInfo.face.normal;
        if ((p->x - v->x) * n->x + (p->y - v->y) * n->y + (p->z - v->z) * n->z < margin) return 0;
    }
    return 1;
}

/* The same against the walls themselves instead of their planes: an opening in
   the shaft of a lift lies in one plane with the wall below it. */
static int clear_of_walls(const SithSector* s, const rdVector3* p, float r)
{
    for (uint32_t i = 0; i < s->numSurfaces; ++i) {
        const SithSurface* f = &s->surfaces[i]; const rdFace* face = &f->surfaceInfo.face; const rdVector3* n = &face->normal;
        if (f->pAdjoin && (f->pAdjoin->flags & SITHSURF_ADJOIN_ALLOW_MOVEMENT)) continue;
        const rdVector3* v = &W->aVertices[face->vertexPosIdx[0]];
        const float d = (p->x - v->x) * n->x + (p->y - v->y) * n->y + (p->z - v->z) * n->z;
        if (d >= r) continue;
        rdVector3 mid = {0, 0, 0};
        for (uint32_t k = 0; k < face->numVertices; ++k) rdVector_Add3Acc(&mid, &W->aVertices[face->vertexPosIdx[k]]);
        rdVector_Scale3Acc(&mid, 1.0f / face->numVertices);
        const float reach = d > 0 ? sqrtf(r * r - d * d) : r;
        int beside = 0;
        for (uint32_t k = 0; k < face->numVertices && !beside; ++k) {
            const rdVector3 *a = &W->aVertices[face->vertexPosIdx[k]], *b = &W->aVertices[face->vertexPosIdx[(k + 1) % face->numVertices]];
            rdVector3 e, in; rdVector_Sub3(&e, b, a); rdVector_Cross3(&in, n, &e);
            const float len = rdVector_Len3(&in); if (len < 1e-5f) continue;
            const float m = ((mid.x - a->x) * in.x + (mid.y - a->y) * in.y + (mid.z - a->z) * in.z) / len;
            const float q = ((p->x - a->x) * in.x + (p->y - a->y) * in.y + (p->z - a->z) * in.z) / len;
            beside = (m < 0 ? -q : q) < -reach;
        }
        if (!beside) return 0;
    }
    return 1;
}

static unsigned hash_key(int ix, int iy) { return ((unsigned)(ix * 73856093) ^ (unsigned)(iy * 19349663)) & (HASH - 1); }

/* Rooms may overlap in space without being connected there. A spot is the same
   as a known one only in the same room or right at the opening between two. */
static int same_place(int sec, const rdVector3* p, const PilotNode* n)
{
    if (sec < 0 || sec == n->sec) return 1;
    const SithSector* s = &W->aSectors[sec];
    for (uint32_t i = 0; i < s->numSurfaces; ++i) {
        const SithSurfaceAdjoin* a = s->surfaces[i].pAdjoin;
        if (a && a->sector == &W->aSectors[n->sec]) return fits(&W->aSectors[n->sec], p, -0.02f);
    }
    return 0;
}

static int find_kind(int ix, int iy, float z, int mover, int frame, float tol, int water, int sec)
{
    const rdVector3 p = {ix * G + OX, iy * G + OY, z};
    int best = -1; float bd = tol;
    for (int i = hashHead[hash_key(ix, iy)]; i >= 0; i = hashNext[i]) {
        const PilotNode* n = &nodes[i];
        if (n->ix != ix || n->iy != iy || n->mover != mover || n->frame != frame || (n->flags & PILOT_NODE_WATER) != water) continue;
        float d = fabsf(n->p.z - z);
        if (d < bd && same_place(sec, &p, n)) { bd = d; best = i; }
    }
    return best;
}
static int find_node(int ix, int iy, float z, int mover, int frame, float tol, int sec) { return find_kind(ix, iy, z, mover, frame, tol, 0, sec); }

/* OPENJKDF2_PILOT_BOX="x0 y0 x1 y1": only map this part, to try something out quickly. */
static int outside(float x, float y)
{
    static int boxed = -1; static float b[4];
    if (boxed < 0) { const char* e = getenv("OPENJKDF2_PILOT_BOX"); boxed = e && sscanf(e, "%f %f %f %f", &b[0], &b[1], &b[2], &b[3]) == 4; }
    return boxed && (x < b[0] || y < b[1] || x > b[2] || y > b[3]);
}

static int add_node(int ix, int iy, float z, int sec, int mover, int frame, int flags)
{
    if (outside(ix * G + OX, iy * G + OY)) return -1;
    int k = find_kind(ix, iy, z, mover, frame, 0.045f, flags & PILOT_NODE_WATER, mover >= 0 ? -1 : sec);
    if (k >= 0) return k;
    if (numNodes == capNodes) {
        if (capNodes >= 1500000) return -1;
        capNodes = capNodes ? capNodes * 2 : 65536;
        nodes = realloc(nodes, capNodes * sizeof(*nodes));
        hashNext = realloc(hashNext, capNodes * sizeof(*hashNext));
    }
    PilotNode* n = &nodes[numNodes];
    memset(n, 0, sizeof(*n));
    n->ix = ix; n->iy = iy; n->p.x = ix * G + OX; n->p.y = iy * G + OY; n->p.z = z;
    n->sec = sec; n->mover = mover; n->frame = frame; n->flags = flags;
    for (int d = 0; d < 8; ++d) n->nbr[d] = -1;
    unsigned h = hash_key(ix, iy);
    hashNext[numNodes] = hashHead[h];
    hashHead[h] = numNodes;
    return numNodes++;
}

/* The same, for a spot a little off the grid line. */
static int add_node_at(int ix, int iy, const rdVector3* p, int sec, int flags)
{
    int before = numNodes, k = add_node(ix, iy, p->z, sec, -1, 0, flags);
    if (k >= 0 && numNodes > before) { nodes[k].p.x = p->x; nodes[k].p.y = p->y; }
    return k;
}

static void add_link(int from, int to, int type, float cost, float yaw, float runway, float forward, float harm, const rdVector3* land)
{
    if (from < 0 || to < 0 || from == to) return;
    if (numLinks == capLinks) { capLinks = capLinks ? capLinks * 2 : 8192; links = realloc(links, capLinks * sizeof(*links)); }
    PilotLink* l = &links[numLinks++];
    memset(l, 0, sizeof(*l));
    l->from = from; l->to = to; l->type = type; l->cost = cost; l->yaw = yaw; l->runway = runway; l->forward = forward; l->harm = harm;
    if (land) { l->land.x = land->x; l->land.y = land->y; l->land.z = land->z; l->touch = l->land; }
}
/* The path of the motion being tried, one point per physics step. */
#define TRACK 600
static PilotVec track[TRACK]; static int trackN;
static void track_point(const rdVector3* p) { if (trackN < TRACK) { track[trackN].x = p->x; track[trackN].y = p->y; track[trackN++].z = p->z; } }
typedef struct { PilotVec p[PILOT_WAY]; } Way;
static Way track_way(void)
{
    Way w; memset(&w, 0, sizeof(w));
    for (int k = 0; k < PILOT_WAY && trackN > 0; ++k) w.p[k] = track[k * (trackN - 1) / (PILOT_WAY - 1)];
    return w;
}
static void set_way(const rdVector3* touch, const Way* w)
{
    PilotLink* l = &links[numLinks - 1];
    l->touch.x = touch->x; l->touch.y = touch->y; l->touch.z = touch->z;
    memcpy(l->way, w->p, sizeof(l->way));
}

enum { STEP_OK, STEP_BLOCKED, STEP_LEDGE, STEP_WATER, STEP_DEATH, STEP_CROUCH };

/* Big open sectors use a wider grid so outdoor maps stay a sensible size. */
static uint8_t *secStep, *secTight;
static void measure_sectors(void)
{
    secStep = calloc(W->numSectors, 1); secTight = calloc(W->numSectors, 1);
    for (int i = 0; i < W->numSectors; ++i) {
        const SithSector* s = &W->aSectors[i];
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
        for (uint32_t k = 0; k < s->numVertices; ++k) {
            const rdVector3* v = &W->aVertices[s->aVertIdxs[k]];
            if (v->x < x0) x0 = v->x; if (v->x > x1) x1 = v->x;
            if (v->y < y0) y0 = v->y; if (v->y > y1) y1 = v->y;
            if (v->z < z0) z0 = v->z; if (v->z > z1) z1 = v->z;
        }
        secTight[i] = x1 - x0 < 0.45f || y1 - y0 < 0.45f || z1 - z0 < 0.3f;
        /* A slanting duct is as narrow as the space between its walls. */
        for (uint32_t k = 0; k < W->aSectors[i].numSurfaces && !secTight[i]; ++k) {
            const rdFace* f = &W->aSectors[i].surfaces[k].surfaceInfo.face; float deep = 0;
            for (uint32_t v = 0; v < W->aSectors[i].numVertices; ++v) {
                rdVector3 d; rdVector_Sub3(&d, &W->aVertices[W->aSectors[i].aVertIdxs[v]], &W->aVertices[f->vertexPosIdx[0]]);
                if (rdVector_Dot3(&d, &f->normal) > deep) deep = rdVector_Dot3(&d, &f->normal);
            }
            if (deep < (fabsf(f->normal.z) > 0.7f ? 0.3f : 0.4f)) secTight[i] = 1;
        }
        float w = x1 - x0 < y1 - y0 ? x1 - x0 : y1 - y0;
        secStep[i] = w > 6 ? 8 : w > 3.2f ? 4 : w > 1.6f ? 2 : 1;
    }
}

static int floor_div(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

/* Next grid line in a direction, for the grid width used in this sector. */
static int next_line(int i, int d, int st)
{
    if (!d) return i;
    return d > 0 ? (floor_div(i, st) + 1) * st : -(floor_div(-i, st) + 1) * st;
}

static int walk_unit(const rdVector3* p, SithSector* s, float dx, float dy, float h, rdVector3* q, SithSector** qs, SithThing** floorThing);

/* A walking step of any length, checked every grid width along the way. */
static int walk_step(const rdVector3* p, SithSector* s, float dx, float dy, float h, rdVector3* q, SithSector** qs, SithThing** floorThing)
{
    int n = (int)ceilf(sqrtf(dx * dx + dy * dy) / 0.0725f);
    if (n <= 1) return walk_unit(p, s, dx, dy, h, q, qs, floorThing);
    rdVector3 a = *p; SithSector* as = s; int r = 0;
    for (int k = 0; k < n; ++k) {
        r = walk_unit(&a, as, dx / n, dy / n, h, q, qs, floorThing);
        if (r != STEP_OK) return k ? STEP_BLOCKED : r;
        a = *q; as = *qs;
    }
    return r;
}

/* One short walking step at standing height h. Fills q and qs when it works. */
static int walk_unit(const rdVector3* p, SithSector* s, float dx, float dy, float h, rdVector3* q, SithSector** qs, SithThing** floorThing)
{
    float dist = sqrtf(dx * dx + dy * dy), z, rise = 0;
    rdVector3 dir = {dx / dist, dy / dist, 0};
    if (sweep(s, p, &dir, dist, moveR) < dist - 0.0005f) {
        /* Up a steep ramp a player rises a little with every tick. */
        if (!pilot_hitSurface || pilot_hitSurface->surfaceInfo.face.normal.z < 0.5f) return STEP_BLOCKED;
        if (dist >= 0.018f) {
            rdVector3 m; SithSector* ms;
            int r = walk_unit(p, s, dx / 2, dy / 2, h, &m, &ms, floorThing);
            return r != STEP_OK ? r : walk_unit(&m, ms, dx / 2, dy / 2, h, q, qs, floorThing);
        }
        /* And he moves along a ramp, not level: a crouching one touches the foot of the ramp before
           it is under him, and at its top the edge of the floor beyond. */
        const rdVector3* n = &pilot_hitSurface->surfaceInfo.face.normal;
        rdVector3 from = *p, off;
        rise = -((float)n->x * dx + (float)n->y * dy) / (float)n->z;
        rdVector_Sub3(&off, p, &W->aVertices[pilot_hitSurface->surfaceInfo.face.vertexPosIdx[0]]);
        const float lift = (moveR + 0.0015f - (float)rdVector_Dot3(&off, n)) / (float)n->z;
        if (rise > 0.001f && lift > 0) {
            const rdVector3 up = {0, 0, 1};
            if (lift > 0.03f || sweep(s, p, &up, lift, moveR) < lift - 0.0005f) return STEP_BLOCKED;
            from.z += lift;
        }
        SithSurface* ramp = NULL; SithThing* under = NULL;
        if (!probe_floor(s, p, h * 2, &z, &under, &ramp)) return STEP_BLOCKED;
        if (ramp && ramp->surfaceInfo.face.normal.z > 0.5f) {
            const rdVector3* m = &ramp->surfaceInfo.face.normal;
            const float r = -((float)m->x * dx + (float)m->y * dy) / (float)m->z;
            if (r > rise) rise = r;
        }
        if (rise < 0.001f) return STEP_BLOCKED;
        const float way = sqrtf(dist * dist + rise * rise);
        const rdVector3 along = {dx / way, dy / way, rise / way};
        if (sweep(s, &from, &along, way, moveR) < way - 0.0005f) return STEP_BLOCKED;
        rise += from.z - p->z;
    }
    q->x = p->x + dx; q->y = p->y + dy; q->z = p->z + rise;
    *qs = sector_at(s, p, q);
    if (!*qs) return STEP_BLOCKED;
    if ((*qs)->flags & SITH_SECTOR_UNDERWATER) return STEP_WATER;
    SithSurface* floor = NULL;
    if (!probe_floor(*qs, q, h * 2, &z, floorThing, &floor)) {
        /* Shallow water right below counts as water, not as a ledge. */
        rdVector3 d = {q->x, q->y, q->z - h};
        SithSector* b = sector_at(*qs, q, &d);
        if (b && (b->flags & SITH_SECTOR_UNDERWATER)) {
            /* Unless that is only a crack between two banks, too narrow to fall through. */
            rdVector3 dn = {0, 0, -1};
            if (sweep(*qs, q, &dn, h, moveR * 0.9f) < h - 0.01f) return STEP_BLOCKED;
            *q = d; *qs = b; return STEP_WATER;
        }
        return ((*qs)->flags & SITH_SECTOR_FALLDEATH) || (b && (b->flags & SITH_SECTOR_FALLDEATH)) ? STEP_DEATH : STEP_LEDGE;
    }
    float nz = z + h;
    /* Crouched, the engine keeps the body clear of the slope, not of the point below. */
    if (h < standH - 0.001f && floor && floor->surfaceInfo.face.normal.z > 0.5f) nz = z + h / floor->surfaceInfo.face.normal.z;
    if (nz > q->z + 0.002f) {
        rdVector3 up = {0, 0, 1};
        if (sweep(*qs, q, &up, nz - q->z, moveR * 0.98f) < nz - q->z - 0.0005f) return STEP_BLOCKED;
    }
    rdVector3 r = {q->x, q->y, nz};
    SithSector* rs = sector_at(*qs, q, &r);
    if (!rs) return STEP_BLOCKED;
    *q = r; *qs = rs;
    if (rs->flags & SITH_SECTOR_UNDERWATER) return STEP_WATER;
    return STEP_OK;
}

static int* queue;
static int qHead, qTail, qCap;
static void push_queue(int n)
{
    if (qTail == qCap) { qCap = qCap ? qCap * 2 : 65536; queue = realloc(queue, qCap * sizeof(int)); }
    queue[qTail++] = n;
}

/* The nearest place on the water grid that a swimmer at p gets to. */
static int water_node(const rdVector3* p, SithSector* s0)
{
    const int cx = (int)lroundf((p->x - OX) / (2 * G)) * 2, cy = (int)lroundf((p->y - OY) / (2 * G)) * 2, cz = (int)lroundf((p->z - OZ) / 0.1f);
    float tried = -1;
    for (int n = 0; n < 27; ++n) {
        /* Nearest first. Just under the surface the closest grid level is often above it. */
        int bx = 0, by = 0, bz = 0; float bd = 1e9f;
        for (int k = 0; k < 27; ++k) {
            const int ix = cx + 2 * (k % 3 - 1), iy = cy + 2 * (k / 3 % 3 - 1), iz = cz + k / 9 - 1;
            const float dx = ix * G + OX - p->x, dy = iy * G + OY - p->y, dz = iz * 0.1f + OZ - p->z, d = sqrtf(dx * dx + dy * dy + dz * dz) + k * 1e-6f;
            if (d > tried && d < bd) { bd = d; bx = ix; by = iy; bz = iz; }
        }
        if (bd > 0.17f) return -1;
        tried = bd;
        const rdVector3 c = {bx * G + OX, by * G + OY, bz * 0.1f + OZ};
        rdVector3 d; rdVector_Sub3(&d, &c, p);
        const float len = rdVector_Normalize3Acc(&d);
        SithSector* s = s0;
        if (len > 0.001f) {
            if (sweep(s0, p, &d, len, moveR) < len - 0.001f) continue;
            rdVector3 q = c;
            s = sector_at(s0, p, &q);
        }
        if (!s || !(s->flags & SITH_SECTOR_UNDERWATER) || !fits(s, &c, moveR * 0.7f)) continue;
        const int before = numNodes, k = add_node(bx, by, c.z, sec_index(s), -1, 0, PILOT_NODE_WATER);
        if (k >= 0 && numNodes > before) push_queue(k);
        return k;
    }
    return -1;
}

/* Half a step off the grid, for pipes and shafts the grid misses. */
static int half_z(float z) { return (int)lroundf((z - OZ) / 0.05f) & 1; }
static void expand_water(int i)
{
    static const int D[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const int half[3] = {nodes[i].ix & 1, nodes[i].iy & 1, half_z(nodes[i].p.z)}, odd = half[0] | half[1] | half[2];
    const int st = secStep[nodes[i].sec], w = odd ? 1 : st >= 8 ? 4 : st >= 4 ? 2 : 1;
    const int at[3] = {floor_div(nodes[i].ix, 2), floor_div(nodes[i].iy, 2), (int)lroundf((nodes[i].p.z - OZ) / 0.1f)};
    int off[3], loose = 0;
    for (int k = 0; k < 3; ++k) loose += off[k] = floor_div(at[k], w) * w != at[k];
    for (int o = 0; o < 6; ++o) {
        const int d = (o + 4) % 6; /* upwards first: whether this is the surface matters for the rest */
        /* First get back onto the wide grid. The layer right under the surface is
           followed too: it leads onto shelves and into shallows. */
        if (loose && !off[d / 2] && !(loose == off[2] && nodes[i].flags & PILOT_NODE_SURFACE)) continue;
        const int step = abs(next_line(at[d / 2], d & 1 ? -1 : 1, w) - at[d / 2]);
        /* The full step, a short one, and where it is tight half a one. Between
           two grid lines the nearer line comes first. */
        for (int t = half[d / 2] ? -1 : 0; t < 3; ++t) {
            if (t == 0 && step <= 1) continue;
            const int halves = t < 0 ? 1 : t == 0 ? 2 * step : t == 1 ? 2 : 1;
            if (t == 1 && odd && (nodes[i].pad[0] > 14)) continue;
            const float len = 0.05f * halves;
            rdVector3 p = nodes[i].p, dir = {D[d][0], D[d][1], D[d][2]};
            SithSector* s = &W->aSectors[nodes[i].sec];
            if (sweep(s, &p, &dir, len, moveR) < len - 0.0005f) continue;
            rdVector3 q = {p.x + dir.x * len, p.y + dir.y * len, p.z + dir.z * len};
            SithSector* e = sector_at(s, &p, &q);
            if (e && !fits(e, &q, -0.01f)) e = sithSector_FindSectorAtPos(W, &q);
            if (!e) continue;
            if (!(e->flags & SITH_SECTOR_UNDERWATER)) {
                if (t <= 0) continue; /* a shorter step may still be under water */
                if (d == 4) nodes[i].flags |= PILOT_NODE_SURFACE;
                if (t == 1 && d == 4 && secTight[nodes[i].sec]) continue;
                break;
            }
            if (t == 2 && !secTight[nodes[i].sec] && !secTight[sec_index(e)]) break;
            if (!fits(e, &q, moveR * 0.7f)) continue;
            const int before = numNodes, k = add_node(nodes[i].ix + D[d][0] * halves, nodes[i].iy + D[d][1] * halves, q.z, sec_index(e), -1, 0, PILOT_NODE_WATER);
            if (k < 0) break;
            if (numNodes > before) {
                nodes[k].pad[0] = (nodes[k].ix & 1) | (nodes[k].iy & 1) | half_z(q.z) ? nodes[i].pad[0] + 1 : 0;
                push_queue(k);
            }
            nodes[i].nbr[d] = k;
            break;
        }
    }
}

static void expand(int i)
{
    if (nodes[i].flags & PILOT_NODE_WATER) { expand_water(i); return; }
    const float h = (nodes[i].flags & PILOT_NODE_CROUCH) ? moveR + 0.01f : standH;
    const int st = secStep[nodes[i].sec], ix = nodes[i].ix, iy = nodes[i].iy;
    const int aligned = floor_div(ix, st) * st == ix && floor_div(iy, st) * st == iy;
    for (int d = 0; d < 8; ++d) {
        rdVector3 p = nodes[i].p, q; SithSector* qs; SithThing* ft = NULL;
        SithSector* s = &W->aSectors[nodes[i].sec];
        int tx = next_line(ix, DX[d], st), ty = next_line(iy, DY[d], st);
        if (!aligned && (floor_div(tx, st) * st != tx || floor_div(ty, st) * st != ty)) continue;
        float sx = tx * G + OX - p.x, sy = ty * G + OY - p.y;
        int r = walk_step(&p, s, sx, sy, h, &q, &qs, &ft);
        if (st > 1 && r != STEP_OK && r != STEP_WATER) {
            /* Near an edge or wall, fall back to the fine grid. */
            tx = ix + DX[d]; ty = iy + DY[d]; sx = tx * G + OX - p.x; sy = ty * G + OY - p.y; ft = NULL;
            r = walk_step(&p, s, sx, sy, h, &q, &qs, &ft);
        }
        int flags = nodes[i].flags & PILOT_NODE_CROUCH;
        if (r == STEP_BLOCKED && !(d & 1)) {
            /* Would crouching fit? Try the same step at crouch height. */
            rdVector3 c = p; c.z = p.z - h + moveR + 0.01f;
            SithSector* cs = sector_at(s, &p, &c);
            if (!flags && cs && walk_step(&c, cs, sx, sy, moveR + 0.01f, &q, &qs, &ft) == STEP_OK) {
                /* Only useful if standing really is impossible there. */
                rdVector3 up = {0, 0, 1};
                if (sweep(qs, &q, &up, standH - moveR - 0.01f, moveR) < standH - moveR - 0.011f) {
                    r = STEP_OK; flags = PILOT_NODE_CROUCH;
                }
            }
        }
        int slid = 0;
        if (r == STEP_BLOCKED && !(d & 1)) {
            /* Pushing at an opening that is barely wide enough slides a player
               into it. Try the same step a little to either side of the grid
               line. The offset is always from the line, so it cannot add up. */
            static const float SIDE[] = {0.0125f, -0.0125f, 0.025f, -0.025f};
            const int gx = ix + DX[d], gy = iy + DY[d];
            /* Or stop just short of the next grid line, right at the wall. */
            {
                rdVector3 dir = {DX[d], DY[d], 0};
                float full = DX[d] ? fabsf(gx * G + OX - p.x) : fabsf(gy * G + OY - p.y), f = sweep(s, &p, &dir, full, moveR) - 0.001f;
                if (f > full - 0.026f && f > 0.02f && walk_step(&p, s, DX[d] * f, DY[d] * f, h, &q, &qs, &ft) == STEP_OK) { r = STEP_OK; slid = 1; tx = gx; ty = gy; }
            }
            for (int k = 0; k < 4 && !slid; ++k) {
                const float lineX = ix * G + OX, lineY = iy * G + OY;
                rdVector3 from = p;
                if (DX[d]) from.y = lineY + SIDE[k]; else from.x = lineX + SIDE[k];
                rdVector3 side = {from.x - p.x, from.y - p.y, 0};
                float w = rdVector_Len3(&side);
                if (w < 0.004f) continue;
                rdVector_Scale3Acc(&side, 1 / w);
                if (sweep(s, &p, &side, w, moveR) < w - 0.0005f) continue;
                SithSector* fs = sector_at(s, &p, &from);
                float qx = DX[d] ? gx * G + OX : from.x, qy = DX[d] ? from.y : gy * G + OY;
                if (!fs || walk_step(&from, fs, qx - from.x, qy - from.y, h, &q, &qs, &ft) != STEP_OK) continue;
                r = STEP_OK; slid = 1; tx = gx; ty = gy;
            }
        }
        if (r == STEP_OK && (flags & PILOT_NODE_CROUCH) && (nodes[i].flags & PILOT_NODE_CROUCH)) {
            rdVector3 up = {0, 0, 1};
            if (sweep(qs, &q, &up, standH - moveR - 0.01f, moveR) >= standH - moveR - 0.011f) {
                flags = 0;
                rdVector3 t = q; t.z += standH - moveR - 0.01f;
                SithSector* ts = sector_at(qs, &q, &t);
                if (ts) { q = t; qs = ts; }
            }
        }
        if (r == STEP_OK) {
            int before = numNodes;
            const int offGrid = slid || fabsf(q.x - (tx * G + OX)) > 0.002f || fabsf(q.y - (ty * G + OY)) > 0.002f;
            int k = offGrid ? add_node_at(tx, ty, &q, sec_index(qs), flags) : add_node(tx, ty, q.z, sec_index(qs), -1, 0, flags);
            if (k < 0) continue;
            if (numNodes > before) push_queue(k);
            nodes[i].nbr[d] = k;
        } else if (r == STEP_LEDGE) nodes[i].ledge |= 1 << d;
        else if (r == STEP_BLOCKED) nodes[i].wall |= 1 << d;
        else if (r == STEP_WATER) {
            int k = water_node(&q, qs);
            if (k >= 0) add_link(i, k, PILOT_LINK_ENTERWATER, 0.3f, 0, 0, 1, 0, &q);
            nodes[i].flags |= PILOT_NODE_SHORE;
        } else if (r == STEP_DEATH) { nodes[i].flags |= PILOT_NODE_NEARDEATH; nodes[i].ledge |= 1 << d; }
    }
}

/* ---- pipes and shafts under water ---- */

/* Barely wider than a swimmer, they lie between the grid lines. Their openings
   and middles become places of their own, joined wherever a straight swim fits. */
static void to_the_middle(rdVector3* p, SithSector** s)
{
    enum { REACH = 15 }; /* hundredths */
    for (int turn = 0; turn < 24; ++turn) {
        rdVector3 push = {0, 0, 0}; float most = 0;
        for (int d = 0; d < 26; ++d) {
            const int k = d < 13 ? d : d + 1; /* all neighbours of a cube but its middle */
            rdVector3 dir = {k % 3 - 1, k / 3 % 3 - 1, k / 9 - 1};
            rdVector_Normalize3Acc(&dir);
            const float free = sweep(*s, p, &dir, REACH * 0.01f, 0.01f), miss = REACH * 0.01f - free;
            if (miss <= 0) continue;
            rdVector_ScaleAdd3Acc(&push, &dir, -miss);
            if (miss > most) most = miss;
        }
        const float len = rdVector_Len3(&push);
        if (len < 0.004f) return;
        const float step = len * 0.12f < 0.012f ? len * 0.12f : 0.012f;
        rdVector3 q = *p; rdVector_ScaleAdd3Acc(&q, &push, step / len);
        SithSector* t = sector_at(*s, p, &q);
        if (!t || !(t->flags & SITH_SECTOR_UNDERWATER)) return;
        *p = q; *s = t;
    }
}
static int firstFree;
static int free_node(const rdVector3* p, SithSector* s)
{
    if (!s || !(s->flags & SITH_SECTOR_UNDERWATER)) return -1;
    for (int k = firstFree; k < numNodes; ++k) if (fabsf(nodes[k].p.x - p->x) < 0.03f && fabsf(nodes[k].p.y - p->y) < 0.03f && fabsf(nodes[k].p.z - p->z) < 0.03f) return k;
    if (numNodes == capNodes) return -1; /* room is made by add_node */
    PilotNode* n = &nodes[numNodes];
    memset(n, 0, sizeof(*n));
    n->ix = (int)lroundf((p->x - OX) / G); n->iy = (int)lroundf((p->y - OY) / G); n->p = *p;
    n->sec = sec_index(s); n->mover = -1; n->flags = PILOT_NODE_WATER;
    for (int d = 0; d < 8; ++d) n->nbr[d] = -1;
    rdVector3 up = {0, 0, 1}, q = {p->x, p->y, p->z + 0.12f};
    if (sweep(s, p, &up, 0.12f, moveR) > 0.119f) { SithSector* a = sector_at(s, p, &q); if (a && !(a->flags & SITH_SECTOR_UNDERWATER)) n->flags |= PILOT_NODE_SURFACE; }
    unsigned h = hash_key(n->ix, n->iy);
    hashNext[numNodes] = hashHead[h]; hashHead[h] = numNodes;
    return numNodes++;
}
static int swims(int a, int b)
{
    rdVector3 d; rdVector_Sub3(&d, &nodes[b].p, &nodes[a].p);
    const float len = rdVector_Normalize3Acc(&d);
    return len > 0.004f && sweep(&W->aSectors[nodes[a].sec], &nodes[a].p, &d, len, moveR * 0.97f) > len - 0.002f;
}
static void join(int a, int b)
{
    const float len = sqrtf(rdVector_DistSquared3(&nodes[a].p, &nodes[b].p));
    if (swims(a, b)) add_link(a, b, PILOT_LINK_SWIM, len / 0.75f, 0, 0, 1, 0, &nodes[b].p);
    if (swims(b, a)) add_link(b, a, PILOT_LINK_SWIM, len / 0.75f, 0, 0, 1, 0, &nodes[a].p);
}
static int by_distance(const void* a, const void* b) { const float x = *(const float*)a, y = *(const float*)b; return x < y ? -1 : x > y; }
static void tight_water(const uint8_t* only)
{
    const int first = firstFree = numNodes;
    for (int i = 0; i < W->numSectors; ++i) {
        SithSector* s = &W->aSectors[i];
        if (!(s->flags & SITH_SECTOR_UNDERWATER) || !secTight[i] || (only && !only[i]) || numNodes + 600 >= capNodes) continue;
        rdVector3 c = {0, 0, 0};
        for (uint32_t k = 0; k < s->numVertices; ++k) rdVector_Add3Acc(&c, &W->aVertices[s->aVertIdxs[k]]);
        rdVector_Scale3Acc(&c, 1.0f / s->numVertices);
        SithSector* t = s; to_the_middle(&c, &t); free_node(&c, t);
        for (uint32_t k = 0; k < s->numSurfaces; ++k) {
            const SithSurface* f = &s->surfaces[k];
            if (!f->pAdjoin || !(f->pAdjoin->flags & SITHSURF_ADJOIN_ALLOW_MOVEMENT)) continue;
            const rdFace* g = &f->surfaceInfo.face; rdVector3 m = {0, 0, 0};
            for (uint32_t v = 0; v < g->numVertices; ++v) rdVector_Add3Acc(&m, &W->aVertices[g->vertexPosIdx[v]]);
            rdVector_Scale3Acc(&m, 1.0f / g->numVertices);
            rdVector_ScaleAdd3Acc(&m, &g->normal, 0.004f); /* just inside */
            t = s; to_the_middle(&m, &t); free_node(&m, t);
        }
    }
    /* From each of them as far as a straight swim goes, this way and that. */
    const int middles = numNodes;
    for (int i = first; i < middles; ++i)
        for (int d = 0; d < 26 && numNodes + 60 < capNodes; ++d) {
            const int k = d < 13 ? d : d + 1;
            rdVector3 dir = {k % 3 - 1, k / 3 % 3 - 1, k / 9 - 1}, p = nodes[i].p;
            rdVector_Normalize3Acc(&dir);
            SithSector* s = &W->aSectors[nodes[i].sec];
            const float far = sweep(s, &p, &dir, 1.2f, moveR * 0.99f) - 0.002f;
            if (far < 0.03f) continue;
            for (int half = 0; half < 2; ++half) {
                const float at = half ? far / 2 : far;
                if (half && far < 0.12f) break;
                rdVector3 q = p; rdVector_ScaleAdd3Acc(&q, &dir, at);
                const int e = free_node(&q, sector_at(s, &p, &q));
                if (e >= middles && at > 0.3f) join(i, e);
            }
        }
    /* A duct runs along the edges between its walls, whatever way it slants. */
    for (int i = first; i < middles; ++i) {
        SithSector* s = &W->aSectors[nodes[i].sec];
        rdVector3 seen[24]; int numSeen = 0;
        for (uint32_t a = 0; a < s->numSurfaces && a < 24; ++a) for (uint32_t b = a + 1; b < s->numSurfaces && b < 24 && numSeen < 24; ++b) {
            rdVector3 ax; rdVector_Cross3(&ax, &s->surfaces[a].surfaceInfo.face.normal, &s->surfaces[b].surfaceInfo.face.normal);
            if (rdVector_Normalize3Acc(&ax) < 0.2f) continue;
            int known = 0;
            for (int q = 0; q < numSeen; ++q) if (fabsf(rdVector_Dot3(&ax, &seen[q])) > 0.996f) known = 1;
            if (known) continue;
            seen[numSeen++] = ax;
            for (int way = -1; way <= 1; way += 2) {
                rdVector3 dir = ax, p = nodes[i].p; rdVector_Scale3Acc(&dir, way);
                const float far = sweep(s, &p, &dir, 4.0f, moveR * 0.99f) - 0.002f;
                if (far < 0.15f) continue;
                int prev = i; SithSector* t = s;
                for (float at = 0; at < far && numNodes + 60 < capNodes;) {
                    at = at + 0.25f < far - 0.05f ? at + 0.25f : far;
                    rdVector3 q = nodes[i].p; rdVector_ScaleAdd3Acc(&q, &dir, at);
                    t = sector_at(t, &p, &q); p = q;
                    const int e = free_node(&q, t);
                    if (e < 0) break;
                    if (e != prev) join(prev, e);
                    prev = e;
                }
            }
        }
    }
    /* Joined with the nearest place in every direction, so that a wide room with
       many openings does not end up with everything tied to everything. */
    for (int i = first; i < numNodes; ++i) {
        static struct { float d; int k; } c[4096]; int n = 0; uint32_t taken[2] = {0, 0};
        for (int ax = -7; ax <= 7; ++ax) for (int ay = -7; ay <= 7; ++ay)
            for (int k = hashHead[hash_key(nodes[i].ix + ax, nodes[i].iy + ay)]; k >= 0 && n < 4096; k = hashNext[k]) {
                if (nodes[k].ix != nodes[i].ix + ax || nodes[k].iy != nodes[i].iy + ay || !(nodes[k].flags & PILOT_NODE_WATER) || k == i) continue;
                const float d = rdVector_DistSquared3(&nodes[k].p, &nodes[i].p);
                const int st = secStep[nodes[k].sec]; const float far = k >= first ? 0.3f : st >= 8 ? 0.36f : st >= 4 ? 0.25f : 0.175f;
                if (d < far * far) { c[n].d = d; c[n++].k = k; }
            }
        qsort(c, n, sizeof(c[0]), by_distance);
        for (int q = 0; q < n; ++q) {
            const int grid = c[q].k < first;
            rdVector3 d; rdVector_Sub3(&d, &nodes[c[q].k].p, &nodes[i].p); rdVector_Normalize3Acc(&d);
            int best = 0; float bd = -2;
            for (int k = 0; k < 27; ++k) { rdVector3 e = {k % 3 - 1, k / 3 % 3 - 1, k / 9 - 1}; if (k == 13) continue; rdVector_Normalize3Acc(&e); if (rdVector_Dot3(&d, &e) > bd) { bd = rdVector_Dot3(&d, &e); best = k; } }
            if (taken[grid] & (1u << best) || !swims(i, c[q].k)) continue;
            taken[grid] |= 1u << best;
            join(i, c[q].k);
        }
    }
    /* Stepping into a shaft's mouth from the floor around it. */
    int mouths = 0;
    for (int i = first; i < numNodes; ++i) {
        if (!(nodes[i].flags & PILOT_NODE_SURFACE)) continue;
        for (int ax = -6; ax <= 6; ++ax) for (int ay = -6; ay <= 6; ++ay)
            for (int k = hashHead[hash_key(nodes[i].ix + ax, nodes[i].iy + ay)]; k >= 0; k = hashNext[k]) {
                const PilotNode* w = &nodes[k];
                if (w->ix != nodes[i].ix + ax || w->iy != nodes[i].iy + ay || w->flags & PILOT_NODE_WATER || w->mover >= 0) continue;
                const float down = w->p.z - nodes[i].p.z;
                if (down < 0 || down > 0.4f) continue;
                rdVector3 p = w->p, over = {nodes[i].p.x, nodes[i].p.y, w->p.z}, d;
                rdVector_Sub3(&d, &over, &p);
                const float len = rdVector_Normalize3Acc(&d);
                SithSector* s = &W->aSectors[w->sec];
                if (len > 0.002f) {
                    if (sweep(s, &p, &d, len, moveR * 0.97f) < len - 0.002f) continue;
                    s = sector_at(s, &p, &over);
                    if (!s) continue;
                }
                rdVector3 dn = {0, 0, -1};
                if (sweep(s, &over, &dn, down, moveR * 0.97f) < down - 0.01f) continue;
                add_link(k, i, PILOT_LINK_ENTERWATER, 0.4f + len, 0, 0, 1, 0, &nodes[i].p); ++mouths;
            }
    }
    if (numNodes > first) printf("survey: %d places in pipes, %d ways in\n", numNodes - first, mouths);
}

static void drain(void) { while (qHead < qTail) expand(queue[qHead++]); }

/* Seed the flood from any point: a thing's position or a landing spot. */
static int seed_at(const rdVector3* p0, SithSector* s)
{
    rdVector3 p = *p0; float z; int first = -1;
    if (!s) return -1;
    if (s->flags & SITH_SECTOR_UNDERWATER) return water_node(&p, s);
    if (!probe_floor(s, &p, 0.6f, &z, NULL, NULL)) return -1;
    rdVector3 q = {p.x, p.y, z + standH};
    SithSector* qs = sector_at(s, &p, &q);
    if (!qs || (qs->flags & SITH_SECTOR_UNDERWATER)) return -1;
    int cx = (int)floorf((p.x - OX) / G), cy = (int)floorf((p.y - OY) / G);
    float bd = 1e9f;
    for (int ax = -1; ax <= 2; ++ax) for (int ay = -1; ay <= 2; ++ay) {
        float dx = (cx + ax) * G + OX - q.x, dy = (cy + ay) * G + OY - q.y, d = sqrtf(dx * dx + dy * dy);
        rdVector3 r = q; SithSector* rs = qs;
        if (d > 0.0005f && walk_step(&q, qs, dx, dy, standH, &r, &rs, NULL) != STEP_OK) continue;
        int before = numNodes, n = add_node(cx + ax, cy + ay, r.z, sec_index(rs), -1, 0, 0);
        if (n < 0) continue;
        if (numNodes > before) push_queue(n);
        if (d < bd) { bd = d; first = n; }
    }
    return first;
}

/* ---- motion trials with the engine's own physics ---- */

static int room_around(SithSector* s, const rdVector3* p), loose_place(const rdVector3* p, SithSector* s, int flags); static void next_place(int a, int b);
static uint32_t bodyFlags; /* as the living player has them */
static void place(const rdVector3* p, SithSector* s, float yawDeg, float speed)
{
    rdVector3 pyr = {0, yawDeg, 0};
    sithThing_DetachThing(me);
    rdMatrix_BuildRotate34(&me->orient, &pyr);
    rdVector_Zero3(&me->orient.scale);
    me->position = *p;
    if (me->sector != s) sithThing_SetSector(me, s, 0);
    sithPhysics_ResetThingMovement(me);
    /* All of them, since a fatal trial leaves him with the loose limbs of the dead. */
    if (!bodyFlags) bodyFlags = me->physicsParams.flags & ~(SITH_PF_CROUCHING | SITH_PF_ONWATERSURFACE);
    me->physicsParams.flags = bodyFlags;
    me->physicsParams.physicsRolloverFrames = 0;
    float a = yawDeg * 0.0174532925f;
    me->physicsParams.vel.x = -sinf(a) * speed;
    me->physicsParams.vel.y = cosf(a) * speed;
    me->actorParams.health = 100;
    me->flags &= ~(SITH_TF_DEAD | SITH_TF_DESTROYED);
    sithPhysics_FindFloor(me, 1);
}

/* Standing on level ground, not leaning on the edge of something. */
int pilot_feet_down(void)
{
    float z;
    return me->attach_flags && me->sector && probe_floor(me->sector, &me->position, standH * 2.2f, &z, NULL, NULL) && fabsf(z + standH - me->position.z) < 0.04f;
}

/* The nearest place on a beam along a wall, if he stands on one. */
static int rim_near(const rdVector3* p, float reach)
{
    const int cx = (int)lroundf((p->x - OX) / G), cy = (int)lroundf((p->y - OY) / G); int best = -1; float bd = reach;
    for (int ax = -1; ax <= 1; ++ax) for (int ay = -1; ay <= 1; ++ay)
        for (int k = hashHead[hash_key(cx + ax, cy + ay)]; k >= 0; k = hashNext[k]) {
            if (!(nodes[k].flags & PILOT_NODE_RIM) || nodes[k].ix != cx + ax || nodes[k].iy != cy + ay || fabsf(nodes[k].p.z - p->z) > 0.03f) continue;
            const float d = hypotf(nodes[k].p.x - p->x, nodes[k].p.y - p->y);
            if (d < bd) { bd = d; best = k; }
        }
    return best;
}
static int landed_here(void) { return pilot_feet_down() || (me->attach_flags && rim_near(&me->position, 0.045f) >= 0); }

/* p is where it came to rest, touch where the feet first came down. */
typedef struct { int landed, water; float t, harm; rdVector3 p, touch; SithSector* s; } Trial;

/* Let go of the keys and skid to a stop. A landing that slides off again goes
   on falling, and counts where it finally comes to rest. */
static void coast(Trial* r)
{
    for (int k = 0, n = steps_in(1.8f), slow = steps_in(0.8f); k < n; ++k) {
        rdVector_Zero3(&me->physicsParams.acceleration);
        sithPhysics_UpdateThing(me, SIM_DT);
        sithThing_UpdateMove(me, SIM_DT);
        r->t += SIM_DT;
        if (!me->sector || me->actorParams.health <= 0) { r->landed = 0; return; }
        if ((me->sector->flags & SITH_SECTOR_FALLDEATH) && !me->attach_flags && me->physicsParams.vel.z < -2.9f) { r->landed = 0; return; }
        if (me->sector->flags & SITH_SECTOR_UNDERWATER) { r->water = 1; return; }
        if (me->attach_flags && (hypotf(me->physicsParams.vel.x, me->physicsParams.vel.y) < 0.1f || k > slow) && landed_here()) return;
    }
    if (!me->attach_flags) r->landed = 0;
}

/* The keys as the engine reads them. The run key only counts with the feet on
   the ground: sithControl_FreeCam ignores it in the air and in water. */
static void press_forward(float forward)
{
    if (!me->attach_flags && forward > 1) forward = 1;
    me->physicsParams.acceleration.x = 0;
    me->physicsParams.acceleration.y = thrust * forward;
    me->physicsParams.acceleration.z = 0;
}

/* Exactly what the pilot will do with the keys: start runway behind the
   take-off point, hold forward (1 walk, 2 run), optionally jump on crossing it,
   and keep holding until the feet are down again. */
enum { HOP_NONE, HOP_ONCE, HOP_REPEAT };
static float hopShift; /* leaving this much later than planned */
static int slopeRun;   /* the run-up may climb */
static Trial trial(const rdVector3* p, SithSector* s, float yaw, float runway, float forward, int hop, float maxT)
{
    Trial r = {0};
    ++numSims;
    const float a = yaw * 0.0174532925f, dx = -sinf(a), dy = cosf(a);
    rdVector3 from = *p; SithSector* fs = s;
    if (runway > 0) {
        if (walk_step(p, s, -dx * runway, -dy * runway, standH, &from, &fs, NULL) != STEP_OK) return r;
        if (fabsf(from.z - p->z) > 0.06f && !slopeRun) return r;
    }
    place(&from, fs, yaw, 0);
    trackN = 0; track_point(&me->position);
    int air = 0, hopped = 0, leaning = 0;
    const int again = steps_in(0.1f), lean = steps_in(0.4f), wet = steps_in(0.07f);
    float startZ = p->z;
    for (int k = 0; k * SIM_DT < maxT; ++k) {
        press_forward(forward);
        if (hop == HOP_REPEAT ? k % again == 0
            : hop == HOP_ONCE && !hopped && (me->position.x - p->x) * dx + (me->position.y - p->y) * dy >= -0.012f + hopShift) {
            sithPlayerActions_JumpWithVel(me, 1.0);
            hopped = 1;
        }
        /* Below the surface the jump key swims upward. */
        if (hop == HOP_REPEAT && !me->attach_flags && (me->sector->flags & SITH_SECTOR_UNDERWATER) && !(me->physicsParams.flags & SITH_PF_ONWATERSURFACE)) me->physicsParams.acceleration.z = me->actorParams.maxThrust * 0.5f;
        sithPhysics_UpdateThing(me, SIM_DT);
        sithThing_UpdateMove(me, SIM_DT);
        r.t = (k + 1) * SIM_DT;
        track_point(&me->position);
        if (!me->sector || me->actorParams.health <= 0) return r;
        /* The engine's own rule: a fast fall inside one of these sectors kills. */
        if ((me->sector->flags & SITH_SECTOR_FALLDEATH) && !me->attach_flags && me->physicsParams.vel.z < -2.9f) return r;
        if (me->position.z < startZ - 6.0f) return r;
        if (me->sector->flags & SITH_SECTOR_UNDERWATER) {
            if (k > wet && hop != HOP_REPEAT) { r.water = 1; r.landed = 1; break; }
            continue;
        }
        if (!me->attach_flags) air = 1;
        else if (air) { if (landed_here() || ++leaning > lean) { r.landed = 1; break; } }
        else if (hop == HOP_NONE && k * SIM_DT > 0.6f) return r; /* never left the floor */
    }
    r.touch = me->position;
    if (r.landed && !r.water) coast(&r);
    r.p = me->position; r.s = me->sector; r.harm = 100 - me->actorParams.health;
    return r;
}

static int node_near(const rdVector3* p, float zt, const SithSector* s)
{
    int cx = (int)lroundf((p->x - OX) / G), cy = (int)lroundf((p->y - OY) / G), best = -1; float bd = 0.16f;
    for (int ax = -2; ax <= 2; ++ax) for (int ay = -2; ay <= 2; ++ay) {
        int k = find_node(cx + ax, cy + ay, p->z, -1, 0, zt, s ? sec_index(s) : -1);
        if (k < 0) continue;
        float d = hypotf(nodes[k].p.x - p->x, nodes[k].p.y - p->y);
        if (d < bd) { bd = d; best = k; }
    }
    return best;
}

/* Is b reachable from a on foot within about lim units of walking? */
static int* seenStamp; static int seenCap, stamp;
static int walk_near(int a, int b, float lim)
{
    static int* q2; static float* d2; static int cap2;
    if (seenCap < numNodes) { seenStamp = realloc(seenStamp, capNodes * sizeof(int)); memset(seenStamp + seenCap, 0, (capNodes - seenCap) * sizeof(int)); seenCap = capNodes; }
    if (!cap2) { cap2 = 4096; q2 = malloc(cap2 * sizeof(int)); d2 = malloc(cap2 * sizeof(float)); }
    ++stamp;
    int h = 0, t = 0;
    q2[t] = a; d2[t++] = 0; seenStamp[a] = stamp;
    while (h < t) {
        int n = q2[h]; float d = d2[h++];
        if (n == b) return 1;
        if (d > lim) continue;
        for (int k = 0; k < 8; ++k) {
            int m = nodes[n].nbr[k];
            if (m < 0 || seenStamp[m] == stamp) continue;
            seenStamp[m] = stamp;
            if (t == cap2) return 1; /* wide open floor: no jump needed */
            q2[t] = m; d2[t++] = d + ((k & 1) ? G * 1.414f : G);
        }
    }
    return 0;
}

static float runSpeed;

/* The same motion from slightly different starts: how often does it miss? */
static int fromPerch; /* there is no floor under his middle to test from */
static float motion_risk(const rdVector3* p, SithSector* s, float yaw, float runway, float forward, int hop, const rdVector3* land)
{
    /* As far off as one is now and then, and farther off than one should ever be: that only decides between equals. */
    static const float OFF[8][4] = {{0.02f, 0, 0.6f, 0.02f}, {-0.02f, 0, -0.6f, -0.025f}, {0, 0.022f, 1.0f, -0.035f}, {0, -0.022f, -1.0f, 0.01f},
        {0.035f, 0, 1.6f, 0.01f}, {-0.035f, 0, -1.6f, -0.02f}, {0, 0.036f, -1.6f, -0.01f}, {0, -0.036f, 1.6f, -0.01f}};
    const float a = yaw * 0.0174532925f, dx = -sinf(a), dy = cosf(a);
    int tested[2] = {0, 0}, missed[2] = {0, 0};
    for (int k = 0; k < 8; ++k) {
        rdVector3 q; SithSector* qs;
        if (k == 4 && missed[0]) break;
        if (fromPerch) { q = *p; qs = s; }
        else if (walk_step(p, s, dx * OFF[k][0] + dy * OFF[k][1], dy * OFF[k][0] - dx * OFF[k][1], standH, &q, &qs, NULL) != STEP_OK) continue;
        hopShift = hop == HOP_ONCE ? OFF[k][3] : 0;
        Trial t = trial(&q, qs, yaw + OFF[k][2], runway, forward, hop, 2.6f);
        hopShift = 0;
        ++tested[k / 4];
        if (!t.landed || hypotf(t.p.x - land->x, t.p.y - land->y) > 0.2f || fabsf(t.p.z - land->z) > 0.1f) ++missed[k / 4];
    }
    if (!tested[0]) return 0.5f;
    return missed[0] ? (float)missed[0] / tested[0] : tested[1] ? 0.12f * missed[1] / tested[1] : 0.06f;
}

static int keep_trial(int i, int type, float yaw, float runway, float forward, int hop)
{
    rdVector3 p = nodes[i].p;
    SithSector* s = &W->aSectors[nodes[i].sec];
    Trial r = trial(&p, s, yaw, runway, forward, hop, 2.6f);
    if (!r.landed || !r.s || r.harm > 60) return 0;
    const Way way = track_way();
    int to;
    if (r.water) to = water_node(&r.p, r.s);
    else {
        rdVector3 q = r.p; float z;
        if (probe_floor(r.s, &q, standH * 2.2f, &z, NULL, NULL)) {
            q.z = z + standH;
            to = node_near(&q, 0.08f, r.s);
            if (to < 0) to = seed_at(&r.p, r.s);
        }
        else to = rim_near(&q, 0.045f);
    }
    if (to < 0 || to == i) return 0;
    float d = hypotf(nodes[to].p.x - p.x, nodes[to].p.y - p.y);
    if (!r.water && walk_near(i, to, 1.6f * d + 0.3f)) return 0;
    int same = -1;
    for (int k = numLinks - 1; k >= 0 && links[k].from == i && same < 0; --k)
        if (hypotf(links[k].land.x - r.p.x, links[k].land.y - r.p.y) < 0.12f && fabsf(links[k].land.z - r.p.z) < 0.1f) same = k;
    if (same >= 0 && links[same].risk < 0.01f) return 1;
    fromPerch = nodes[i].flags & PILOT_NODE_RIM && !runway;
    float risk = motion_risk(&p, s, yaw, runway, forward, hop, &r.p);
    fromPerch = 0;
    if (same >= 0) {
        /* Of two ways to the same place keep the more forgiving one. */
        if (risk < links[same].risk - 0.01f) links[same] = links[--numLinks]; else return 1;
    }
    add_link(i, to, type, r.t + 0.35f + runway * 0.5f + r.harm * 0.12f, yaw, runway, forward, r.harm, &r.p);
    set_way(&r.touch, &way);
    links[numLinks - 1].risk = risk;
    return 1;
}

/* A ledge along a wall that is narrower than a body is round: he stands on it leaning
   out over its edge. The ordinary search wants floor under the middle of him. */
static int stands_there(const rdVector3* p, SithSector* s, rdVector3* q, SithSector** qs)
{
    place(p, s, 0, 0);
    for (int k = 0, n = steps_in(0.5f); k < n; ++k) {
        rdVector_Zero3(&me->physicsParams.acceleration);
        sithPhysics_UpdateThing(me, SIM_DT); sithThing_UpdateMove(me, SIM_DT);
        if (!me->sector) return 0;
    }
    if (!me->attach_flags || fabsf(me->position.z - p->z) > 0.05f || hypotf(me->position.x - p->x, me->position.y - p->y) > 0.04f) return 0;
    *q = me->position; *qs = me->sector;
    return 1;
}
static void perch(int sec)
{
    const int first = numNodes; const SithSector* home = &W->aSectors[sec];
    for (uint32_t f = 0; f < home->numSurfaces; ++f) {
        const rdFace* face = &home->surfaces[f].surfaceInfo.face; const uint32_t n = face->numVertices;
        if (face->normal.z < 0.97f || home->surfaces[f].pAdjoin) continue;
        rdVector3 mid = {0, 0, 0};
        for (uint32_t v = 0; v < n; ++v) rdVector_Add3Acc(&mid, &W->aVertices[face->vertexPosIdx[v]]);
        rdVector_Scale3Acc(&mid, 1.0f / n);
        for (uint32_t v = 0; v < n; ++v) {
            const rdVector3 *a = &W->aVertices[face->vertexPosIdx[v]], *b = &W->aVertices[face->vertexPosIdx[(v + 1) % n]];
            rdVector3 dir; rdVector_Sub3(&dir, b, a); dir.z = 0;
            const float len = rdVector_Normalize3Acc(&dir);
            if (len < 0.15f) continue;
            float ox = dir.y, oy = -dir.x; /* away from the ledge */
            if ((mid.x - a->x) * ox + (mid.y - a->y) * oy > 0) { ox = -ox; oy = -oy; }
            int last = -1;
            for (float at = 0.03f; at < len; at += 0.05f) {
                int k = -1;
                for (float out = 0.004f; out < moveR - 0.01f && k < 0; out += 0.008f) {
                    rdVector3 p = {a->x + dir.x * at + ox * out, a->y + dir.y * at + oy * out, a->z + standH}, q; SithSector *s = sithSector_FindSectorAtPos(W, &p), *qs;
                    if (s && room_around(s, &p) && stands_there(&p, s, &q, &qs)) k = loose_place(&q, qs, PILOT_NODE_RIM);
                }
                if (last >= 0 && k >= 0 && k != last) { next_place(last, k); next_place(k, last); }
                last = k;
            }
        }
    }
    const int until = numNodes; int up = 0, on = 0;
    if (until > first) for (int i = 0; i < until; ++i) {
        if (nodes[i].mover >= 0 || nodes[i].flags & (PILOT_NODE_CROUCH | PILOT_NODE_WATER)) continue;
        SithSector* s = &W->aSectors[nodes[i].sec];
        const int there = i >= first; float d = 1e9f;
        if (!there) for (int k = first; k < until; ++k) { const float h = hypotf(nodes[k].p.x - nodes[i].p.x, nodes[k].p.y - nodes[i].p.y), z = nodes[k].p.z - nodes[i].p.z; if (z < 0.3f && z > -0.6f && h < d) d = h; }
        if (!there && d > 0.8f) continue;
        for (int h = 0; h < 36; ++h) for (int k = 0; k < 3; ++k) for (int v = 0; v < 4; ++v) {
            rdVector3 p = nodes[i].p; const int hop = v & 1 ? HOP_ONCE : HOP_NONE; const float forward = v & 2 ? 2 : 1, run = k * 0.1f;
            if (there && run > 0) continue;
            const Trial r = trial(&p, s, h * 10.0f, run, forward, hop, 2.6f);
            if (!r.landed || !r.s || r.water || r.harm > 60) continue;
            const int to = rim_near(&r.p, 0.045f);
            if (there ? to < first || to >= until : to >= first && to < until) { const int got = keep_trial(i, hop ? PILOT_LINK_JUMP : PILOT_LINK_DROP, h * 10.0f, run, forward, hop); if (there) on += got; else up += got; }
        }
    }
    printf("survey: %d places on the narrow ledges of room %d, %d ways up to them, %d on from there\n", until - first, sec, up, on);
}

/* Look harder for a way from one room into another: every heading and run-up, for
   an opening that has to be met just so. */
static void try_hard(int from, int to)
{
    static const float RUN[] = {0, 0.1f, 0.2f, 0.3f, 0.42f, 0.6f};
    int found = 0;
    for (int i = 0, n = numNodes; i < n; ++i) {
        if (nodes[i].sec != from || nodes[i].mover >= 0 || nodes[i].flags & (PILOT_NODE_CROUCH | PILOT_NODE_WATER)) continue;
        SithSector* s = &W->aSectors[from];
        for (int h = 0; h < 72; ++h) for (int k = 0; k < 6; ++k) for (int v = 0; v < 4; ++v) {
            rdVector3 p = nodes[i].p; const int hop = v & 1 ? HOP_ONCE : HOP_NONE; const float forward = v & 2 ? 2 : 1;
            if (!hop && RUN[k] > 0.45f) continue;
            const Trial r = trial(&p, s, h * 5.0f, RUN[k], forward, hop, 2.6f);
            if (r.landed && r.s && sec_index(r.s) == to && r.harm <= 60) found += keep_trial(i, hop ? PILOT_LINK_JUMP : PILOT_LINK_DROP, h * 5.0f, RUN[k], forward, hop);
        }
    }
    printf("survey: %d ways from room %d into room %d\n", found, from, to);
}

/* Walk at a low edge without jumping. A player's round body rolls over it. */
static Trial push_trial(const rdVector3* p, SithSector* s, float yaw, float forward)
{
    Trial r = {0};
    const float a = yaw * 0.0174532925f, dx = -sinf(a), dy = cosf(a);
    ++numSims;
    place(p, s, yaw, 0);
    trackN = 0; track_point(&me->position);
    for (int k = 0; k * SIM_DT < 1.6f; ++k) {
        press_forward(forward);
        sithPhysics_UpdateThing(me, SIM_DT);
        sithThing_UpdateMove(me, SIM_DT);
        r.t = (k + 1) * SIM_DT;
        track_point(&me->position);
        if (!me->sector || me->actorParams.health < 60 || (me->sector->flags & SITH_SECTOR_UNDERWATER)) return r;
        if ((me->sector->flags & SITH_SECTOR_FALLDEATH) && !me->attach_flags && me->physicsParams.vel.z < -2.9f) return r;
        const float along = (me->position.x - p->x) * dx + (me->position.y - p->y) * dy;
        if (along < 0.03f && k * SIM_DT > 0.7f) return r;
        if (along < 0.13f || !me->attach_flags) continue;
        r.landed = 1; r.touch = me->position;
        coast(&r);
        if (r.water) r.landed = 0;
        r.p = me->position; r.s = me->sector; r.harm = 100 - me->actorParams.health;
        return r;
    }
    return r;
}
static float push_risk(const rdVector3* p, SithSector* s, float yaw, float forward, const rdVector3* land)
{
    static const float OFF[4][2] = {{0.022f, 1.0f}, {-0.022f, -1.0f}, {0.012f, -1.5f}, {-0.012f, 1.5f}};
    const float a = yaw * 0.0174532925f, dx = -sinf(a), dy = cosf(a);
    int tested = 0, missed = 0;
    for (int k = 0; k < 4; ++k) {
        rdVector3 q; SithSector* qs;
        if (walk_step(p, s, dy * OFF[k][0], -dx * OFF[k][0], standH, &q, &qs, NULL) != STEP_OK) continue;
        Trial t = push_trial(&q, qs, yaw + OFF[k][1], forward);
        ++tested;
        if (!t.landed || hypotf(t.p.x - land->x, t.p.y - land->y) > 0.15f || fabsf(t.p.z - land->z) > 0.05f) ++missed;
    }
    return tested ? (float)missed / tested : 0.5f;
}
static int keep_push(int i, float yaw, float forward)
{
    rdVector3 p = nodes[i].p; SithSector* s = &W->aSectors[nodes[i].sec];
    Trial r = push_trial(&p, s, yaw, forward);
    if (!r.landed || !r.s) return 0;
    const Way way = track_way();
    rdVector3 q = r.p; float z;
    if (!probe_floor(r.s, &q, standH * 2.2f, &z, NULL, NULL)) return 0;
    q.z = z + standH;
    int to = node_near(&q, 0.08f, r.s);
    if (to < 0) to = seed_at(&q, r.s);
    if (to < 0 || to == i || walk_near(i, to, 0.5f)) return 0;
    float risk = push_risk(&p, s, yaw, forward, &r.p);
    add_link(i, to, PILOT_LINK_PUSH, r.t + 0.15f, yaw, 0, forward, r.harm, &r.p);
    set_way(&r.touch, &way);
    links[numLinks - 1].risk = risk;
    return risk < 0.3f;
}

/* How much straight floor is there behind this take-off point? */
static float find_runway_below(int i, float yaw, float most)
{
    static const float L[] = {0.9f, 0.45f, 0.3f, 0.18f};
    const float a = yaw * 0.0174532925f, dx = -sinf(a), dy = cosf(a);
    for (int k = 0; k < 4; ++k) {
        if (L[k] > most) continue;
        rdVector3 p = nodes[i].p, q; SithSector* qs;
        if (walk_step(&p, &W->aSectors[nodes[i].sec], -dx * L[k], -dy * L[k], standH, &q, &qs, NULL) == STEP_OK && fabsf(q.z - p.z) < 0.06f) return L[k];
    }
    return 0;
}

static float find_runway(int i, float yaw) { return find_runway_below(i, yaw, 0.5f); }

/* Is there an opening at some height a jump gets to beyond this wall: the top of
   an edge, or a window that a full jump would overshoot? */
static int opening_above(int i, int d, float* top, int* window)
{
    static const float AT[] = {0.30f, 0.24f, 0.18f, 0.12f, 0.06f};
    rdVector3 up = {0, 0, 1}, p = nodes[i].p;
    SithSector* s = &W->aSectors[nodes[i].sec];
    const float rise = sweep(s, &p, &up, 0.30f, moveR), len = (d & 1) ? 0.7071f : 1.0f;
    const rdVector3 dir = {DX[d] * len, DY[d] * len, 0};
    float z = p.z - standH; int open = 0;
    *window = 0;
    for (int k = 0; k < 5 && !open; ++k) {
        const float at = AT[k] < rise ? AT[k] : rise;
        if (at < 0.05f || (k && AT[k - 1] <= rise + 0.001f && at == rise)) continue;
        rdVector3 q = {p.x, p.y, p.z + at};
        SithSector* qs = sector_at(s, &p, &q);
        if (!qs) continue;
        float fwd = sweep(qs, &q, &dir, 0.22f, moveR);
        if (fwd < 0.05f) continue;
        rdVector3 t = {q.x + dir.x * fwd, q.y + dir.y * fwd, q.z};
        SithSector* ts = sector_at(qs, &q, &t);
        if (!ts) continue;
        if (!probe_floor(ts, &t, at + standH, &z, NULL, NULL)) z = p.z - standH;
        open = 1;
        *window = at < rise - 0.02f;
    }
    *top = z + standH - p.z;
    return open;
}

/* An edge near the limit of a jump, at an angle to the grid: straight at it,
   from every place on the line leading there. */
static void square_on(int i, int d)
{
    const float len = (d & 1) ? 0.7071f : 1.0f;
    const rdVector3 dir = {DX[d] * len, DY[d] * len, 0}, p = nodes[i].p;
    if (sweep(&W->aSectors[nodes[i].sec], &p, &dir, 0.22f, moveR) > 0.219f || !pilot_hitSurface) return;
    rdVector3 n = pilot_hitSurface->surfaceInfo.face.normal;
    if (fabsf(n.z) > 0.3f) return;
    const float yaw = atan2f(n.x, -n.y) * 57.29578f;
    const float off = fabsf(remainderf(yaw + d * 45.0f, 360));
    if (off < 6 || off > 50) return;
    int was = -1;
    for (int back = 0; back <= 8; ++back) {
        const rdVector3 q = {p.x + n.x * back * G, p.y + n.y * back * G, p.z};
        const int j = node_near(&q, 0.06f, NULL);
        if (j < 0) break;
        if (j == was || nodes[j].flags & (PILOT_NODE_WATER | PILOT_NODE_CROUCH)) continue;
        was = j;
        const float run = back > 1 ? find_runway(j, yaw) : 0;
        if ((run > 0 && keep_trial(j, PILOT_LINK_CLIMB, yaw, run, 2, HOP_ONCE)) || keep_trial(j, PILOT_LINK_CLIMB, yaw, 0, 2, HOP_ONCE)) return;
    }
}

/* Up a slope at a run and off it at the top: the climb adds to the jump. */
static void uphill_hops(int i)
{
    static const float RUN[] = {0.07f, 0.1f, 0.14f, 0.2f};
    SithSurface* f = NULL; SithSector* s = &W->aSectors[nodes[i].sec]; const rdVector3 p = nodes[i].p; float z;
    if (!nodes[i].wall || !probe_floor(s, &p, standH * 2.2f, &z, NULL, &f) || !f) return;
    const rdVector3 n = f->surfaceInfo.face.normal;
    if (n.z > 0.95f || n.z < 0.5f) return;
    const float len = hypotf(n.x, n.y), ux = -n.x / len, uy = -n.y / len;
    const int d = (int)lroundf(atan2f(ux, uy) / 0.785398f) & 7;
    if (!(nodes[i].wall & (1 << d))) return;
    slopeRun = 1;
    for (int a = 0; a < 16; ++a) {
        const float yaw = -a * 22.5f, r = yaw * 0.0174532925f;
        if (-sinf(r) * ux + cosf(r) * uy < 0.35f) continue;
        for (int k = 0; k < 4; ++k) keep_trial(i, PILOT_LINK_JUMP, yaw, RUN[k], 2, HOP_ONCE);
    }
    slopeRun = 0;
}

static void trials_for(int i)
{
    if (nodes[i].flags & (PILOT_NODE_WATER | PILOT_NODE_CROUCH)) return;
    if (nodes[i].flags & PILOT_NODE_TRIED) return;
    nodes[i].flags |= PILOT_NODE_TRIED;
    if (nodes[i].ledge || (nodes[i].flags & PILOT_NODE_NEARDEATH)) {
        for (int a = 0; a < 16; ++a) {
            int d = (a + 1) / 2 % 8; /* compass sector nearest this heading */
            unsigned near = nodes[i].ledge;
            if (!(near & (1u << d)) && !(near & (1u << (a / 2 % 8)))) continue;
            float yaw = -a * 22.5f;
            keep_trial(i, PILOT_LINK_DROP, yaw, 0, 1, HOP_NONE);
            keep_trial(i, PILOT_LINK_JUMP, yaw, 0, 1, HOP_ONCE);
            keep_trial(i, PILOT_LINK_JUMP, yaw, 0, 2, HOP_ONCE);
            float run = find_runway(i, yaw);
            if (run > 0) keep_trial(i, PILOT_LINK_JUMP, yaw, run, 2, HOP_ONCE);
            const float far = run > 0.44f ? find_runway_below(i, yaw, 1) : 0;
            if (far > 0.5f) keep_trial(i, PILOT_LINK_JUMP, yaw, far, 2, HOP_ONCE);
        }
    }
    if (nodes[i].wall && ((nodes[i].ix + nodes[i].iy) & 1) == 0) {
        for (int d = 0; d < 8; ++d) {
            if (!(nodes[i].wall & (1 << d))) continue;
            float yaw = -d * 45.0f, top; int window;
            if (!opening_above(i, d, &top, &window)) continue;
            {
                rdVector3 up = {0, 0, 1}, p = nodes[i].p;
                SithSector* s = &W->aSectors[nodes[i].sec];
                const float rise = sweep(s, &p, &up, 0.30f, moveR), len = (d & 1) ? 0.7071f : 1.0f;
                const rdVector3 dir = {DX[d] * len, DY[d] * len, 0};
                rdVector3 q = {p.x, p.y, p.z + 0.1f};
                SithSector* qs = rise > 0.1f ? sector_at(s, &p, &q) : NULL;
                if (qs && sweep(qs, &q, &dir, 0.1f, moveR) > 0.05f && (keep_push(i, yaw, 1) || keep_push(i, yaw, 2))) continue;
            }
            if (keep_trial(i, PILOT_LINK_CLIMB, yaw, 0, 2, HOP_ONCE) || keep_trial(i, PILOT_LINK_CLIMB, yaw, 0, 1, HOP_ONCE)) continue;
            /* A high edge takes a run-up, with the jump a little way out from it. */
            if (!window && (top < 0.18f || top > 0.36f)) continue;
            int j = i, done = 0;
            for (int back = 1; back <= 7 && !done; ++back) {
                j = nodes[j].nbr[(d + 4) & 7];
                if (j < 0 || nodes[j].flags & (PILOT_NODE_WATER | PILOT_NODE_CROUCH)) break;
                if (back < 2 && !window) continue;
                float run = find_runway(j, yaw);
                done = (run > 0 && keep_trial(j, PILOT_LINK_CLIMB, yaw, run, 2, HOP_ONCE)) || keep_trial(j, PILOT_LINK_CLIMB, yaw, 0, 2, HOP_ONCE)
                    || (window && run > 0 && keep_trial(j, PILOT_LINK_CLIMB, yaw, run, 1, HOP_ONCE));
            }
            if (!done) square_on(i, d);
        }
    }
    uphill_hops(i);
}

/* ---- beams along a wall ---- */

/* So narrow that a player's middle hangs over the edge. The grid asks for floor
   under the middle, the engine is content when the side of the body rests on
   something (the second search in sithPhysics_FindFloor). Such a beam becomes a
   string of places of its own. */
static int rests_on(SithSector* s, const rdVector3* p, const SithThing* t)
{
    const rdVector3 down = {0, 0, -1}; int found = 0;
    sithCollision_SearchForCollisions(s, 0, p, &down, standH * 2, moveR, RAYCAST_10 | RAYCAST_2000 | RAYCAST_800 | RAYCAST_2);
    for (SithCollision* c = sithCollision_PopStack(); c; c = sithCollision_PopStack()) {
        if (c->type & SITHCOLLISION_THING && c->pThingCollided == me) continue;
        found = c->type & SITHCOLLISION_THING && c->pThingCollided == t;
        break;
    }
    sithCollision_DecreaseStackLevel();
    return found;
}
static int room_around(SithSector* s, const rdVector3* p)
{
    for (int k = 0; k < 10; ++k) {
        const float a = k * 0.785398f; const rdVector3 d = {k < 8 ? cosf(a) : 0, k < 8 ? sinf(a) : 0, k < 8 ? 0 : k == 8 ? 1 : -1};
        if (sweep(s, p, &d, moveR * 0.95f, 0.004f) < moveR * 0.95f - 0.001f) return 0;
    }
    return 1;
}
static void next_place(int a, int b) /* one way */
{
    const int dx = nodes[b].ix - nodes[a].ix, dy = nodes[b].iy - nodes[a].iy, sx = (dx > 0) - (dx < 0), sy = (dy > 0) - (dy < 0);
    for (int d = 0; d < 8; ++d) if (DX[d] == sx && DY[d] == sy) nodes[a].nbr[d] = b;
}
/* Where the beam bends or something reaches into the way: carefully from one
   place to the other in the engine itself, keeping the steps taken. */
static int rim_walk(int a, int b)
{
    static rdVector3 at[400]; static SithSector* in[400]; int n = 0, done = 0;
    place(&nodes[a].p, &W->aSectors[nodes[a].sec], 0, 0);
    for (int k = 0, m = steps_in(2.5f); k < m && !done; ++k) {
        const float dx = nodes[b].p.x - me->position.x, dy = nodes[b].p.y - me->position.y, a0 = atan2f(-dx, dy);
        if (hypotf(dx, dy) < 0.03f && fabsf(nodes[b].p.z - me->position.z) < 0.04f) { done = 1; break; }
        rdVector3 pyr = {0, a0 * 57.29578f, 0};
        rdMatrix_BuildRotate34(&me->orient, &pyr); rdVector_Zero3(&me->orient.scale);
        const float v = -sinf(a0) * me->physicsParams.vel.x + cosf(a0) * me->physicsParams.vel.y;
        press_forward(v < 0.3f ? 1 : 0);
        sithPhysics_UpdateThing(me, SIM_DT); sithThing_UpdateMove(me, SIM_DT);
        if (!me->sector || !me->attach_flags) return 0;
        if (n < 400 && (!n || rdVector_DistSquared3(&at[n - 1], &me->position) > 0.0004f)) { at[n] = me->position; in[n++] = me->sector; }
    }
    if (!done) return 0;
    int last = a;
    for (int k = 0; k < n; ++k) {
        const int ix = (int)lroundf((at[k].x - OX) / G), iy = (int)lroundf((at[k].y - OY) / G);
        if ((ix == nodes[last].ix && iy == nodes[last].iy) || (ix == nodes[b].ix && iy == nodes[b].iy)) continue;
        const int before = numNodes, to = add_node_at(ix, iy, &at[k], sec_index(in[k]), PILOT_NODE_RIM);
        if (to < 0) return 0;
        if (numNodes > before) push_queue(to);
        next_place(last, to); last = to;
    }
    if (last != b) next_place(last, b);
    return 1;
}
static void rims(int count)
{
    int made = 0, beams = 0, ends[64][2], numEnds = 0;
    for (int i = 0; i < count; ++i) {
        SithThing* t = &W->aThings[i];
        if (!t->type || t->collide != SITH_COLLIDE_FACE || !t->sector || t->renderData.type != RD_THING_MODEL3 || !t->renderData.model3) continue;
        const rdGeoset* g = &t->renderData.model3->aGeos[0];
        for (uint32_t m = 0; m < g->numMeshes; ++m) for (int f = 0; f < g->aMeshes[m].numFaces; ++f) {
            const rdMesh* mesh = &g->aMeshes[m]; const rdFace* face = &mesh->faces[f]; rdVector3 n, v[4];
            rdMatrix_TransformVector34(&n, &face->normal, &t->orient);
            if (n.z < 0.985f || face->numVertices != 4) continue;
            for (int k = 0; k < 4; ++k) { rdMatrix_TransformVector34(&v[k], &mesh->aVertices[face->vertexPosIdx[k]], &t->orient); rdVector_Add3Acc(&v[k], &t->position); }
            const float a = sqrtf(rdVector_DistSquared3(&v[0], &v[1])), b = sqrtf(rdVector_DistSquared3(&v[1], &v[2])), wide = a < b ? a : b;
            if (wide > 0.1f || (a > b ? a : b) < 0.25f) continue;
            const int e = a < b ? 0 : 1; /* the two short sides, and the line between their middles */
            rdVector3 A = v[e], B = v[(e + 2) & 3], dir;
            rdVector_Add3Acc(&A, &v[e + 1]); rdVector_Scale3Acc(&A, 0.5f);
            rdVector_Add3Acc(&B, &v[(e + 3) & 3]); rdVector_Scale3Acc(&B, 0.5f);
            rdVector_Sub3(&dir, &B, &A);
            const float len = rdVector_Normalize3Acc(&dir);
            const rdVector3 lat = {-dir.y, dir.x, 0};
            int last = -1, some = 0, first = -1;
            for (float at = 0; at <= len + 0.001f; at += 0.04f) {
                rdVector3 mid = A, p; rdVector_ScaleAdd3Acc(&mid, &dir, at); mid.z += standH;
                SithSector* s = NULL; float best = 1;
                for (int side = -1; side <= 1; side += 2) for (float out = 0.14f; out > 0.08f; out -= 0.025f) {
                    rdVector3 from = mid, back = lat; rdVector_ScaleAdd3Acc(&from, &lat, side * out); rdVector_Scale3Acc(&back, -side);
                    SithSector* fs = sithSector_FindSectorAtPos(W, &from);
                    if (!fs || fs->flags & SITH_SECTOR_UNDERWATER || !room_around(fs, &from)) continue;
                    float off = out - sweep(fs, &from, &back, out, moveR);
                    if (off > 0.0005f) off += 0.002f;
                    if (off > wide / 2 + moveR - 0.008f || off >= best) continue;
                    rdVector3 q = mid; rdVector_ScaleAdd3Acc(&q, &lat, side * off);
                    SithSector* qs = sector_at(fs, &from, &q);
                    if (qs && rests_on(qs, &q, t)) { best = off; p = q; s = qs; }
                }
                if (!s) continue;
                const int before = numNodes, k = add_node_at((int)lroundf((p.x - OX) / G), (int)lroundf((p.y - OY) / G), &p, sec_index(s), best > wide / 2 - 0.002f ? PILOT_NODE_RIM : 0);
                if (k < 0) { last = -1; continue; }
                if (numNodes > before) { ++made; push_queue(k); }
                some = 1;
                if (first < 0) first = k;
                if (last >= 0 && last != k) {
                    rdVector3 go; rdVector_Sub3(&go, &p, &nodes[last].p);
                    const float far = rdVector_Normalize3Acc(&go);
                    if (far < 0.09f && sweep(&W->aSectors[nodes[last].sec], &nodes[last].p, &go, far, moveR * 0.95f) > far - 0.002f) { next_place(last, k); next_place(k, last); }
                    else { rim_walk(last, k); rim_walk(k, last); }
                }
                last = k;
            }
            beams += some;
            if (first >= 0 && numEnds < 64) { ends[numEnds][0] = first; ends[numEnds++][1] = last; }
        }
    }
    for (int a = 0; a < numEnds * 2; ++a) for (int b = 0; b < numEnds * 2; ++b) { /* and around the corner */
        const int p = ends[a / 2][a & 1], q = ends[b / 2][b & 1];
        if (a / 2 != b / 2 && p != q && fabsf(nodes[p].p.z - nodes[q].p.z) < 0.16f && hypotf(nodes[p].p.x - nodes[q].p.x, nodes[p].p.y - nodes[q].p.y) < 0.3f) rim_walk(p, q);
    }
    if (made) printf("survey: %d places on %d beams\n", made, beams);
}

/* From the water's surface, swim at a bank and hop out. */
static void water_exits(int sideways)
{
    int count = numNodes;
    for (int i = 0; i < count; ++i) {
        if (!(nodes[i].flags & PILOT_NODE_WATER) || (!sideways && !(nodes[i].flags & PILOT_NODE_SURFACE)) || !(W->aSectors[nodes[i].sec].flags & SITH_SECTOR_UNDERWATER)) continue;
        for (int a = 0; a < 8; ++a) {
            rdVector3 p = nodes[i].p;
            SithSector* s = &W->aSectors[nodes[i].sec];
            float len = (a & 1) ? 0.7071f : 1.0f;
            rdVector3 dir = {DX[a] * len, DY[a] * len, 0};
            const int open = sweep(s, &p, &dir, 0.14f, moveR) >= 0.1399f;
            if (open != sideways) continue; /* no bank that way */
            if (sideways) { /* out through the side of water that has a dry place next to it */
                rdVector3 q = {p.x + dir.x * 0.14f, p.y + dir.y * 0.14f, p.z};
                const SithSector* t = sector_at(s, &p, &q);
                if (!t || (t->flags & SITH_SECTOR_UNDERWATER)) continue;
            }
            Trial r = trial(&p, s, -a * 45.0f, 0, 2, HOP_REPEAT, 1.6f);
            if (!r.landed || r.water || !r.s) continue;
            rdVector3 q = r.p; float z;
            if (!probe_floor(r.s, &q, standH * 2.2f, &z, NULL, NULL)) continue;
            q.z = z + standH;
            int to = node_near(&q, 0.08f, r.s);
            if (to < 0) { to = seed_at(&r.p, r.s); drain(); }
            if (to >= 0) add_link(i, to, PILOT_LINK_EXITWATER, r.t + 0.6f, -a * 45.0f, 0, 2, r.harm, &r.p);
        }
    }
}

/* ---- openings hardly wider than a player ---- */

/* Fence rails and gaps between boards rarely line up with the grid. Try to walk
   or crawl straight through the middle of every narrow upright opening. */
static void squeezes(void)
{
    const float D = 0.17f;
    int found = 0;
    for (int i = 0; i < W->numSurfaces; ++i) {
        const SithSurface* f = &W->surfaces[i];
        if (!f->pAdjoin || !(f->pAdjoin->flags & SITHSURF_ADJOIN_ALLOW_MOVEMENT) || !f->pSector) continue;
        rdVector3 n = f->surfaceInfo.face.normal, c = {0, 0, 0};
        if (fabsf(n.z) > 0.3f) continue;
        const float l = hypotf(n.x, n.y); n.x /= l; n.y /= l; n.z = 0;
        const rdVector3 t = {-n.y, n.x, 0};
        float lo = 1e9f, hi = -1e9f, z0 = 1e9f, z1 = -1e9f;
        for (uint32_t v = 0; v < f->surfaceInfo.face.numVertices; ++v) {
            const rdVector3* p = &W->aVertices[f->surfaceInfo.face.vertexPosIdx[v]];
            const float d = p->x * t.x + p->y * t.y;
            if (d < lo) lo = d; if (d > hi) hi = d; if (p->z < z0) z0 = p->z; if (p->z > z1) z1 = p->z;
            c = *p;
        }
        if (hi - lo < moveR * 2 || hi - lo > 0.4f || z1 - z0 < moveR * 2) continue;
        const float mid = (lo + hi) / 2 - (c.x * t.x + c.y * t.y);
        c.x += t.x * mid + n.x * 0.004f; c.y += t.y * mid + n.y * 0.004f; c.z = (z0 + z1) / 2;
        if (!sithSector_FindSectorAtPos(W, &c)) continue;
        for (int low = 0; low < 2; ++low) { /* upright first, then crouched */
            const float h = low ? moveR + 0.01f : standH; float z;
            rdVector3 p0 = {c.x + n.x * D, c.y + n.y * D, c.z}, p1, was; SithSector *s0, *s1;
            s0 = sector_at((SithSector*)f->pSector, &c, &p0);
            if (!s0 || s0->flags & SITH_SECTOR_UNDERWATER || !probe_floor(s0, &p0, 0.5f, &z, NULL, NULL)) break;
            if (z + h > z1 - moveR + 0.02f || z < z0 - 0.06f) continue;
            was = p0; p0.z = z + h; s0 = sector_at(s0, &was, &p0);
            if (!s0) continue;
            const rdVector3 dir = {-n.x, -n.y, 0};
            if (sweep(s0, &p0, &dir, 2 * D, moveR) < 2 * D - 0.0005f) continue;
            p1.x = p0.x + dir.x * 2 * D; p1.y = p0.y + dir.y * 2 * D; p1.z = p0.z;
            s1 = sector_at(s0, &p0, &p1);
            if (!s1 || s1->flags & SITH_SECTOR_UNDERWATER || !probe_floor(s1, &p1, 0.5f, &z, NULL, NULL)) break;
            rdVector3 a0 = {p0.x, p0.y, p0.z - h + standH}, b0 = {p1.x, p1.y, z + standH};
            int a = node_near(&a0, 0.06f, sector_at(s0, &p0, &a0)), b = node_near(&b0, 0.06f, sector_at(s1, &p1, &b0));
            if (a < 0) { a = seed_at(&a0, sector_at(s0, &p0, &a0)); drain(); }
            if (b < 0) { b = seed_at(&b0, sector_at(s1, &p1, &b0)); drain(); }
            if (a < 0 || b < 0 || a == b || walk_near(a, b, 0.8f)) break;
            /* The engine has the last word. */
            const float yaw = atan2f(n.x, -n.y) * 57.29578f;
            place(&p0, s0, yaw, 0);
            float along = 0;
            for (int k = 0, m = steps_in(3); k < m && along < 2 * D - 0.03f; ++k) {
                if (low) me->physicsParams.flags |= SITH_PF_CROUCHING;
                press_forward(low ? 0.5f : 1);
                sithPhysics_UpdateThing(me, SIM_DT); sithThing_UpdateMove(me, SIM_DT);
                if (!me->sector) break;
                along = (me->position.x - p0.x) * dir.x + (me->position.y - p0.y) * dir.y;
            }
            me->physicsParams.flags &= ~SITH_PF_CROUCHING;
            if (along < 2 * D - 0.03f) continue;
            add_link(a, b, PILOT_LINK_SQUEEZE, low ? 1.6f : 1.0f, yaw, low, 1, 0, &p1);
            Way w;
            for (int k = 0; k < PILOT_WAY; ++k) { const float q = 2 * D * k / (PILOT_WAY - 1); w.p[k].x = p0.x + dir.x * q; w.p[k].y = p0.y + dir.y * q; w.p[k].z = p0.z; }
            set_way(&p1, &w);
            ++found;
            break;
        }
    }
    if (found) printf("survey: %d narrow openings\n", found);
}

/* Under a pipe or a beam: the grid stops a little short of the lowest point, a
   player on his knees does not. And a duct that slants leaves him a hair's
   breadth: the grid takes him for stuck, but upright he walks right up it. */
static void ducks(void)
{
    static int first; /* every place is looked at once */
    int found = 0; const int upTo = numNodes;
    for (int i = first; i < upTo; ++i) {
        if (nodes[i].mover >= 0 || !(nodes[i].flags & PILOT_NODE_CROUCH) || nodes[i].flags & PILOT_NODE_WATER) continue;
        for (int d = 0; d < 8; d += 2) for (int low = 1; low >= 0; --low) {
            if (nodes[i].nbr[d] >= 0) break;
            int k = -1, m = 2;
            for (; m <= 5 && k < 0; ++m) k = find_node(nodes[i].ix + DX[d] * m, nodes[i].iy + DY[d] * m, nodes[i].p.z, -1, 0, 0.08f + 0.045f * m, -1);
            const float far = k >= 0 ? G * (m - 1) : G * 4, yaw = -d * 45.0f;
            if (k >= 0 && walk_near(i, k, 0.8f)) break;
            rdVector3 p = nodes[i].p; SithSector* s = &W->aSectors[nodes[i].sec];
            if (!low) {
                const rdVector3 up = {0, 0, 1};
                const float room = sweep(s, &p, &up, standH - moveR - 0.01f, moveR) - 0.002f;
                if (room > 0) p.z += room;
            }
            place(&p, s, yaw, 0);
            float along = 0, best = 0; int still = 0;
            for (int q = 0, most = steps_in(3); q < most && along < far - 0.01f && still < steps_in(0.4f); ++q) {
                if (low) me->physicsParams.flags |= SITH_PF_CROUCHING;
                press_forward(low ? 0.5f : 1);
                sithPhysics_UpdateThing(me, SIM_DT); sithThing_UpdateMove(me, SIM_DT);
                if (!me->sector) break;
                along = (me->position.x - p.x) * DX[d] + (me->position.y - p.y) * DY[d];
                if (along > best + 0.001f) { best = along; still = 0; } else ++still;
            }
            me->physicsParams.flags &= ~SITH_PF_CROUCHING;
            if (!me->sector || !me->attach_flags || along < far - 0.015f || fabsf(me->position.z - p.z) > 0.1f + 0.9f * far) continue;
            if (k >= 0 && !same_place(sec_index(me->sector), &me->position, &nodes[k])) continue; /* another room in the same space */
            if (k < 0) {
                const rdVector3 at = {me->position.x, me->position.y, me->position.z + (low ? standH - (moveR + 0.01f) : 0)};
                SithSector* in = sector_at(me->sector, &me->position, &at);
                if (in) k = node_near(&at, 0.08f, in);
                if (k < 0) k = add_node(nodes[i].ix + DX[d] * 4, nodes[i].iy + DY[d] * 4, me->position.z, sec_index(me->sector), -1, 0, PILOT_NODE_CROUCH);
                if (k < 0 || walk_near(i, k, 0.8f)) break;
                push_queue(k);
            }
            const rdVector3 to = nodes[k].p;
            add_link(i, k, PILOT_LINK_SQUEEZE, 0.8f + far / 0.3f, yaw, low, 1, 0, &to);
            Way w;
            for (int q = 0; q < PILOT_WAY; ++q) { const float u = (float)q / (PILOT_WAY - 1); w.p[q].x = p.x + (to.x - p.x) * u; w.p[q].y = p.y + (to.y - p.y) * u; w.p[q].z = p.z + (to.z - p.z) * u; }
            set_way(&to, &w);
            ++found;
            break;
        }
    }
    first = upTo;
    if (found) printf("survey: %d ways to duck under something\n", found);
}

/* ---- crawling along inside walls ---- */

/* Rooms no wider than a player: the cavity in a wall, a slit between crates.
   There is no choosing where to walk in there, only which way to push. So push,
   with the engine's own physics, and note where it leads. */
static uint8_t* cramped; static rdVector3* crampedAxis;
static void find_cramped(void)
{
    cramped = calloc(W->numSectors, 1); crampedAxis = calloc(W->numSectors, sizeof(*crampedAxis));
    for (int i = 0; i < (int)W->numSectors; ++i) {
        const SithSector* s = &W->aSectors[i];
        if (s->flags & SITH_SECTOR_UNDERWATER) continue;
        for (uint32_t k = 0; k < s->numSurfaces; ++k) {
            const rdFace* f = &s->surfaces[k].surfaceInfo.face; float deep = 0;
            if (fabsf(f->normal.z) > 0.3f) continue;
            for (uint32_t v = 0; v < s->numVertices; ++v) {
                rdVector3 d; rdVector_Sub3(&d, &W->aVertices[s->aVertIdxs[v]], &W->aVertices[f->vertexPosIdx[0]]);
                if (rdVector_Dot3(&d, &f->normal) > deep) deep = rdVector_Dot3(&d, &f->normal);
            }
            if (deep < 0.24f && deep > 0.05f) {
                cramped[i] = 1; crampedAxis[i].x = -f->normal.y; crampedAxis[i].y = f->normal.x; crampedAxis[i].z = 0;
                rdVector_Normalize3Acc(&crampedAxis[i]);
                break;
            }
        }
    }
}

/* Push on from p until something stops the player or he stands in a roomier
   place. Held up standing, he hops: hops tells how often. */
static int grope(const rdVector3* p, SithSector* s, float yaw, int low, float* t, int* hops)
{
    const float a = yaw * 0.0174532925f, dx = -sinf(a), dy = cosf(a);
    ++numSims;
    place(p, s, yaw, 0);
    trackN = 0; track_point(&me->position);
    float wasAlong = 0, roomy = 0, hopAlong = -1; int air = 0, inside = 0;
    const int tick = steps_in(0.25f), every = steps_in(0.03f);
    *hops = 0;
    for (int k = 1; k * SIM_DT < 9; ++k) {
        if (low) me->physicsParams.flags |= SITH_PF_CROUCHING;
        press_forward(low ? 0.5f : 1);
        const rdVector3 was = me->position;
        sithPhysics_UpdateThing(me, SIM_DT); sithThing_UpdateMove(me, SIM_DT);
        *t = k * SIM_DT;
        if (k % every == 0) track_point(&me->position);
        if (!me->sector || me->actorParams.health < 100 || me->sector->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_FALLDEATH)) return 0;
        air = me->attach_flags ? 0 : air + 1;
        if (air > steps_in(1.2f)) return 0;
        const float along = (me->position.x - p->x) * dx + (me->position.y - p->y) * dy;
        if (k % tick == 0) {
            if (along < wasAlong + 0.006f && !air) {
                if (low || *hops >= 4 || along < hopAlong + 0.02f) break;
                hopAlong = along; ++*hops;
                sithPlayerActions_JumpWithVel(me, 1.0);
            }
            wasAlong = along;
        }
        if (cramped[sec_index(me->sector)]) { inside = 1; roomy = 0; }
        else roomy += hypotf(me->position.x - was.x, me->position.y - was.y);
        if (roomy > (inside ? 0.12f : 0.3f) && me->attach_flags) break;
    }
    for (int k = 0; k < steps_in(0.8f); ++k) {
        if (low) me->physicsParams.flags |= SITH_PF_CROUCHING;
        rdVector_Zero3(&me->physicsParams.acceleration);
        sithPhysics_UpdateThing(me, SIM_DT); sithThing_UpdateMove(me, SIM_DT);
        if (!me->sector) return 0;
    }
    me->physicsParams.flags &= ~SITH_PF_CROUCHING;
    track_point(&me->position);
    return me->attach_flags && !(me->sector->flags & SITH_SECTOR_UNDERWATER) && hypotf(me->position.x - p->x, me->position.y - p->y) > 0.04f;
}

/* A walker's place off the grid. */
static int loose_place(const rdVector3* p, SithSector* s, int flags)
{
    const int cx = (int)lroundf((p->x - OX) / G), cy = (int)lroundf((p->y - OY) / G);
    for (int ax = -1; ax <= 1; ++ax) for (int ay = -1; ay <= 1; ++ay)
        for (int k = hashHead[hash_key(cx + ax, cy + ay)]; k >= 0; k = hashNext[k])
            if (nodes[k].ix == cx + ax && nodes[k].iy == cy + ay && !(nodes[k].flags & PILOT_NODE_WATER) && nodes[k].mover < 0 && hypotf(nodes[k].p.x - p->x, nodes[k].p.y - p->y) < 0.02f && fabsf(nodes[k].p.z - p->z) < 0.03f && same_place(sec_index(s), p, &nodes[k])) return k;
    if (numNodes + 4 >= capNodes || outside(p->x, p->y)) return -1;
    PilotNode* n = &nodes[numNodes];
    memset(n, 0, sizeof(*n));
    n->ix = cx; n->iy = cy; n->p = *p; n->sec = sec_index(s); n->mover = -1; n->flags = flags | PILOT_NODE_TRIED;
    for (int d = 0; d < 8; ++d) n->nbr[d] = -1;
    const unsigned h = hash_key(cx, cy);
    hashNext[numNodes] = hashHead[h]; hashHead[h] = numNodes;
    return numNodes++;
}

/* Where the last push ended, as a place on the map. */
static int groped_place(int low)
{
    rdVector3 e = me->position; SithSector* s = me->sector; float z;
    if (!probe_floor(s, &e, standH * 2.2f, &z, NULL, NULL)) return -1;
    if (!cramped[sec_index(s)]) {
        rdVector3 q = {e.x, e.y, z + standH};
        const int k = node_near(&q, 0.06f, s);
        return k >= 0 ? k : seed_at(&e, s);
    }
    if (low) { /* Room to stand up again here? */
        const rdVector3 up = {0, 0, 1}; const float rise = standH - moveR - 0.01f;
        if (sweep(s, &e, &up, rise, moveR) >= rise - 0.001f) {
            rdVector3 q = e; q.z += rise;
            SithSector* qs = sector_at(s, &e, &q);
            if (qs) { e = q; s = qs; low = 0; }
        }
    }
    return loose_place(&e, s, low ? PILOT_NODE_CROUCH : 0);
}

static int nooks(void)
{
    const int before = numNodes, linksBefore = numLinks;
    static int* todo; static int cap, n;
    if (!cramped) find_cramped();
    if (!cap) { cap = 20000; todo = malloc(cap * sizeof(int)); }
    n = 0;
    /* In from every roomier place next to one. */
    for (int i = 0; i < W->numSurfaces; ++i) {
        const SithSurface* f = &W->surfaces[i];
        if (!f->pAdjoin || !(f->pAdjoin->flags & SITHSURF_ADJOIN_ALLOW_MOVEMENT) || f->pAdjoin->flags & SITHSURF_ADJOIN_ALLOW_AI_ONLY || !f->pSector || !f->pAdjoin->sector) continue;
        if (cramped[sec_index(f->pSector)] || !cramped[sec_index(f->pAdjoin->sector)] || f->pSector->flags & SITH_SECTOR_UNDERWATER) continue;
        rdVector3 d = f->surfaceInfo.face.normal, mid = {0, 0, 0};
        if (fabsf(d.z) > 0.85f) continue; /* the way in may slope */
        d.z = 0; rdVector_Normalize3Acc(&d);
        const rdVector3 across = {-d.y, d.x, 0};
        float lo = 1e9f, hi = -1e9f;
        for (uint32_t v = 0; v < f->surfaceInfo.face.numVertices; ++v) {
            const rdVector3* q = &W->aVertices[f->surfaceInfo.face.vertexPosIdx[v]];
            const float e = rdVector_Dot3(q, &across);
            if (e < lo) lo = e; if (e > hi) hi = e;
            rdVector_Add3Acc(&mid, q);
        }
        rdVector_Scale3Acc(&mid, 1.0f / f->surfaceInfo.face.numVertices);
        rdVector_ScaleAdd3Acc(&mid, &across, (lo + hi) / 2 - rdVector_Dot3(&mid, &across));
        rdVector_ScaleAdd3Acc(&mid, &d, 0.004f);
        /* The way in may be narrow at the top: from the middle outwards. */
        int in = 0;
        static const float FROM[] = {0.17f, 0.11f, 0.055f}; /* and there may be little room in front of it */
        for (int turn = 0; turn < 42 && !in; ++turn) {
            const int try = turn % 14, low = try & 1; const float shift = (try / 2 + 1) / 2 * 0.03f * (try / 2 & 1 ? 1 : -1);
            if (fabsf(shift) > (hi - lo) / 2 - moveR * 0.5f && try > 1) continue;
            rdVector3 c = mid; rdVector_ScaleAdd3Acc(&c, &across, shift);
            rdVector3 p = c, was; float z, t; int hops;
            rdVector_ScaleAdd3Acc(&p, &d, FROM[turn / 14]);
            SithSector* s = sector_at((SithSector*)f->pSector, &c, &p);
            if (!s || !probe_floor(s, &p, 0.5f, &z, NULL, NULL)) continue;
            rdVector3 up = {p.x, p.y, z + standH};
            const int a = node_near(&up, 0.06f, s);
            if (a < 0) continue; /* nobody gets there */
            was = p; p.z = z + (low ? moveR + 0.01f : standH);
            s = sector_at(s, &was, &p);
            const float yaw = atan2f(d.x, -d.y) * 57.29578f;
            if (!s || !grope(&p, s, yaw, low, &t, &hops)) continue;
            const Way way = track_way(); const rdVector3 end = me->position;
            in = -((end.x - c.x) * d.x + (end.y - c.y) * d.y) > 0.02f; /* past the way in? */
            if (!in) continue;
            const int b = groped_place(low);
            if (b < 0 || b == a) continue;
            add_link(a, b, PILOT_LINK_SQUEEZE, t + 0.8f, yaw, low, 1 + hops, 0, &end);
            set_way(&end, &way);
            if (cramped[nodes[b].sec] && n < cap) todo[n++] = b;
        }
    }
    /* From wherever that led, on in every direction. */
    for (int i = 0; i < n; ++i) {
        const rdVector3 p0 = nodes[todo[i]].p; const int sec = nodes[todo[i]].sec, low0 = nodes[todo[i]].flags & PILOT_NODE_CROUCH ? 1 : 0;
        int seen = 0;
        for (int q = 0; q < i && !seen; ++q) if (todo[q] == todo[i]) seen = 1;
        if (seen) continue;
        for (int d = 0; d < 10; ++d) {
            const rdVector3 ax = crampedAxis[sec];
            const float yaw = d < 8 ? -d * 45.0f : atan2f(d == 8 ? -ax.x : ax.x, d == 8 ? ax.y : -ax.y) * 57.29578f;
            for (int low = low0; low < 2; ++low) {
                float t; rdVector3 p = p0; int hops;
                if (low && !low0) p.z -= standH - moveR - 0.01f;
                if (!grope(&p, &W->aSectors[sec], yaw, low, &t, &hops)) continue;
                const Way way = track_way(); const rdVector3 end = me->position;
                const int b = groped_place(low);
                if (b < 0 || b == todo[i]) continue;
                add_link(todo[i], b, PILOT_LINK_SQUEEZE, t + 0.8f, yaw, low, 1 + hops, 0, &end);
                set_way(&end, &way);
                if (cramped[nodes[b].sec] && n < cap) todo[n++] = b;
                break;
            }
        }
    }
    drain();
    if (numLinks > linksBefore) printf("survey: %d ways through cramped places\n", numLinks - linksBefore);
    return numNodes > before;
}

/* ---- moving things ---- */

static void put_mover(SithThing* t, int f)
{
    rdVector3 pyr = t->trackParams.aFrames[f].rot;
    rdMatrix_BuildRotate34(&t->orient, &pyr);
    rdVector_Zero3(&t->orient.scale);
    t->position = t->trackParams.aFrames[f].pos;
    SithSector* s = sithSector_FindSectorAtPos(W, &t->position);
    if (s && s != t->sector) sithThing_SetSector(t, s, 0);
}

static int is_mover(const SithThing* t)
{
    return t->type && t->moveType == SITH_MT_PATH && t->trackParams.loadedFrames > 0 && !(t->flags & (SITH_TF_DISABLED | SITH_TF_DESTROYED));
}

/* The roof of a lift between two stops, on its way past an opening in the shaft:
   stepped onto from there, or off into it. */
static void put_between(SithThing* t, int f, float z)
{
    put_mover(t, f);
    t->position.z = z;
    SithSector* s = sithSector_FindSectorAtPos(W, &t->position);
    if (s && s != t->sector) sithThing_SetSector(t, s, 0);
}
static int deck_near(int first, int last, float level, float x, float y, float most)
{
    int best = -1;
    for (int k = first; k < last; ++k) {
        const float d = hypotf(nodes[k].p.x - x, nodes[k].p.y - y);
        if (d < most && fabsf(nodes[k].p.z - level) < 0.1f) { most = d; best = k; }
    }
    return best;
}
/* Walk straight on: onto this thing, or (NULL) onto solid floor off whatever carries him. */
static int stroll(const rdVector3* p, SithSector* s, float yaw, float forward, const SithThing* onto, Trial* r)
{
    const float a = yaw * 0.0174532925f, dx = -sinf(a), dy = cosf(a);
    int there = 0;
    memset(r, 0, sizeof(*r));
    ++numSims;
    place(p, s, yaw, 0);
    trackN = 0; track_point(&me->position);
    for (int k = 0; k * SIM_DT < 1.4f && there < steps_in(0.04f); ++k) {
        press_forward(forward);
        sithPhysics_UpdateThing(me, SIM_DT); sithThing_UpdateMove(me, SIM_DT);
        r->t = (k + 1) * SIM_DT; track_point(&me->position);
        if (!me->sector || me->actorParams.health < 95 || me->sector->flags & SITH_SECTOR_UNDERWATER || me->position.z < p->z - 0.6f) return 0;
        const SithThing* on = me->attach_flags & (SITH_ATTACH_THING | SITH_ATTACH_THINGFACE) ? me->attachedThing : NULL;
        const int ok = me->attach_flags && pilot_feet_down() && (onto ? on == onto : !on && (me->position.x - p->x) * dx + (me->position.y - p->y) * dy > 0.06f);
        there = ok ? there + 1 : 0;
    }
    if (there < steps_in(0.04f)) return 0;
    r->touch = me->position;
    coast(r);
    if (!me->sector || !me->attach_flags || me->position.z < r->touch.z - 0.1f) return 0;
    r->p = me->position; r->s = me->sector; r->landed = 1;
    return 1;
}
static float stroll_risk(const rdVector3* p, SithSector* s, float yaw, float forward, const SithThing* onto, const rdVector3* land)
{
    static const float OFF[4][2] = {{0.022f, 1.0f}, {-0.022f, -1.0f}, {0.012f, -1.5f}, {-0.012f, 1.5f}};
    const float a = yaw * 0.0174532925f, dx = -sinf(a), dy = cosf(a);
    int missed = 0;
    for (int k = 0; k < 4; ++k) {
        const rdVector3 q = {p->x + dy * OFF[k][0], p->y - dx * OFF[k][0], p->z};
        SithSector* qs = sithCollision_FindSectorInRadius(s, p, &q, 0.0); Trial t;
        if (!qs || !stroll(&q, qs, yaw + OFF[k][1], forward, onto, &t) || hypotf(t.p.x - land->x, t.p.y - land->y) > 0.2f || fabsf(t.p.z - land->z) > 0.1f) ++missed;
    }
    return missed / 4.0f;
}
static void passing(SithThing* t, int f, int g, int first, int last, int first2, int last2)
{
    const rdVector3 *a = &t->trackParams.aFrames[f].pos, *b = &t->trackParams.aFrames[g].pos;
    if (first >= last || first2 >= last2 || hypotf(a->x - b->x, a->y - b->y) > 0.05f || fabsf(a->z - b->z) < 0.3f) return;
    float rel = -1e9f; int found = 0;
    for (int k = first; k < last; ++k) if (nodes[k].p.z - a->z > rel) rel = nodes[k].p.z - a->z;
    const float lo = fminf(a->z, b->z) + rel, hi = fmaxf(a->z, b->z) + rel;
    int near[4000], n = 0;
    for (int i = 0; i < numNodes && n < 4000; ++i) {
        const PilotNode* q = &nodes[i];
        if (q->mover < 0 && !(q->flags & (PILOT_NODE_WATER | PILOT_NODE_CROUCH)) && q->p.z > lo + 0.02f && q->p.z < hi && fabsf(q->p.x - a->x) < 1.2f && fabsf(q->p.y - a->y) < 1.2f) near[n++] = i;
    }
    for (int e = 0; e < n; ++e) { /* on */
        const int i = near[e];
        const rdVector3 p = nodes[i].p;
        if (!nodes[i].ledge) continue;
        const int hit = deck_near(first, last, a->z + rel, p.x, p.y, 0.5f);
        if (hit < 0 || hypotf(nodes[hit].p.x - p.x, nodes[hit].p.y - p.y) < 0.06f) continue;
        const float yaw = atan2f(-(nodes[hit].p.x - p.x), nodes[hit].p.y - p.y) * 57.29578f;
        put_between(t, f, p.z - 0.15f - rel);
        for (int v = 1; v < 3; ++v) {
            rdVector3 q = p; float z; SithThing* ft = NULL; SithSector* s = &W->aSectors[nodes[i].sec];
            Trial r;
            if (!stroll(&q, s, yaw, v, t, &r)) continue;
            const Way way = track_way();
            q = r.p;
            if (!probe_floor(r.s, &q, standH * 2.2f, &z, &ft, NULL) || ft != t) continue;
            const int to = deck_near(first, last, a->z + rel, q.x, q.y, 0.12f), to2 = deck_near(first2, last2, b->z + rel, q.x, q.y, 0.12f);
            q = p;
            const float risk = stroll_risk(&q, s, yaw, v, t, &r.p);
            for (int k = 0; k < 2; ++k) if ((k ? to2 : to) >= 0) {
                add_link(i, k ? to2 : to, PILOT_LINK_STEPON, r.t + 4.35f, yaw, 0, v, 0, &r.p);
                set_way(&r.touch, &way); links[numLinks - 1].risk = risk; ++found;
            }
            if (risk < 0.3f) break;
        }
    }
    for (int j = first; j < last; ++j) { /* off */
        if (fabsf(nodes[j].p.z - a->z - rel) > 0.1f) continue;
        for (int d = 0; d < 8; ++d) {
            if (nodes[j].nbr[d] >= 0) continue;
            const float len = d & 1 ? 0.7071f : 1, dx = DX[d] * len, dy = DY[d] * len, yaw = -d * 45.0f;
            float at[6]; int heights = 0;
            for (int e = 0; e < n && heights < 6; ++e) {
                const rdVector3* q = &nodes[near[e]].p; const float x = q->x - nodes[j].p.x, y = q->y - nodes[j].p.y, along = x * dx + y * dy;
                if (along < 0.08f || along > 0.5f || fabsf(x * dy - y * dx) > 0.07f) continue;
                int k = 0;
                while (k < heights && fabsf(at[k] - q->z) > 0.1f) ++k;
                if (k == heights) at[heights++] = q->z;
            }
            for (int k = 0; k < heights; ++k) {
                const rdVector3 p = {nodes[j].p.x, nodes[j].p.y, at[k] + 0.06f};
                put_between(t, f, p.z - rel);
                SithSector* s = sithSector_FindSectorAtPos(W, &p);
                if (!s || s->flags & SITH_SECTOR_UNDERWATER) continue;
                for (int v = 1; v < 3; ++v) {
                    rdVector3 q = p; float z; SithThing* ft = NULL;
                    Trial r;
                    if (!stroll(&q, s, yaw, v, NULL, &r)) continue;
                    const Way way = track_way();
                    q = r.p;
                    if (!probe_floor(r.s, &q, standH * 2.2f, &z, &ft, NULL) || ft == t || fabsf(z + standH - at[k]) > 0.1f) continue;
                    q.z = z + standH;
                    int to = node_near(&q, 0.08f, r.s);
                    if (to < 0) to = seed_at(&r.p, r.s);
                    if (to < 0) continue;
                    q = p;
                    const float risk = stroll_risk(&q, s, yaw, v, NULL, &r.p);
                    const int j2 = deck_near(first2, last2, b->z + rel, nodes[j].p.x, nodes[j].p.y, 0.06f);
                    for (int c = 0; c < 2; ++c) if ((c ? j2 : j) >= 0) {
                        add_link(c ? j2 : j, to, PILOT_LINK_STEPOFF, r.t + 4.35f, yaw, 0, v, 0, &r.p);
                        set_way(&r.touch, &way); links[numLinks - 1].risk = risk; ++found;
                    }
                    if (risk < 0.3f) break;
                }
            }
        }
    }
    if (found) printf("survey: lift %d: %d ways on or off in passing\n", (int)(t - W->aThings), found);
}

/* Two decks that meet, such as the halves of a bridge. */
static void join_decks(void)
{
    int found = 0;
    for (int i = 0; i < numNodes; ++i) {
        if (nodes[i].mover < 0) continue;
        SithThing* t = &W->aThings[nodes[i].mover];
        for (int ax = -3; ax <= 3; ++ax) for (int ay = -3; ay <= 3; ++ay)
            for (int k = hashHead[hash_key(nodes[i].ix + ax, nodes[i].iy + ay)]; k >= 0; k = hashNext[k]) {
                const PilotNode *a = &nodes[i], *b = &nodes[k];
                const float far = hypotf(b->p.x - a->p.x, b->p.y - a->p.y);
                if (b->mover < 0 || b->mover == a->mover || b->ix != a->ix + ax || b->iy != a->iy + ay || fabsf(b->p.z - a->p.z) > 0.06f || far > 0.17f) continue;
                SithThing* u = &W->aThings[b->mover];
                put_mover(t, a->frame); put_mover(u, b->frame);
                t->collide = u->collide = SITH_COLLIDE_FACE;
                rdVector3 q = a->p; SithSector* qs = &W->aSectors[a->sec]; SithThing* on = NULL;
                int r = STEP_OK;
                for (int half = far > 0.11f ? 2 : 1; half && r == STEP_OK; --half) { /* the steps of a stair lie farther apart than the grid is wide */
                    const rdVector3 from = q; SithSector* fs = qs;
                    r = walk_step(&from, fs, (b->p.x - from.x) / half, (b->p.y - from.y) / half, standH, &q, &qs, &on);
                    if (r == STEP_OK && on != t && on != u) r = -1;
                }
                int ok = r == STEP_OK && on == u && fabsf(q.z - b->p.z) <= 0.05f;
                if (!ok && far > 0.07f) { /* or a crack between them that he is across before he falls */
                    Trial over;
                    ok = stroll(&a->p, &W->aSectors[a->sec], atan2f(a->p.x - b->p.x, b->p.y - a->p.y) * 57.29578f, 1, u, &over) && hypotf(over.p.x - b->p.x, over.p.y - b->p.y) < 0.07f && fabsf(over.p.z - b->p.z) < 0.03f;
                }
                t->collide = u->collide = 0;
                if (!ok) continue;
                add_link(i, k, PILOT_LINK_DOCK, hypotf(b->p.x - a->p.x, b->p.y - a->p.y) + 0.05f, 0, 0, 1, 0, &b->p);
                ++found;
            }
        put_mover(t, 0);
    }
    for (int i = 0; i < W->numThings + 1; ++i) if (is_mover(&W->aThings[i])) put_mover(&W->aThings[i], 0);
    if (found) printf("survey: %d steps from deck to deck\n", found);
}

/* Things that travel along on a lift, such as crates in a cabin. */
static SithThing* cargo[8]; static int numCargo;
static int is_cargo_of(const SithThing* u, const SithThing* t)
{
    if (u == t || !is_mover(u) || u->trackParams.loadedFrames != t->trackParams.loadedFrames || t->trackParams.loadedFrames < 2 || u->collideSize > t->collideSize * 0.5f) return 0;
    const rdVector3 *a = &u->trackParams.aFrames[0].pos, *b = &t->trackParams.aFrames[0].pos; float far = 0;
    if (rdVector_DistSquared3(a, b) > t->collideSize * t->collideSize) return 0;
    for (uint32_t f = 1; f < t->trackParams.loadedFrames; ++f) {
        rdVector3 e, g; rdVector_Sub3(&e, &u->trackParams.aFrames[f].pos, a); rdVector_Sub3(&g, &t->trackParams.aFrames[f].pos, b);
        if (rdVector_DistSquared3(&e, &g) > 0.0025f) return 0;
        if (rdVector_Len3(&g) > far) far = rdVector_Len3(&g);
    }
    return far > 0.1f;
}
static void load_cargo(const SithThing* t)
{
    numCargo = 0;
    for (int i = 0; i < W->numThings + 1 && numCargo < 8; ++i) if (is_cargo_of(&W->aThings[i], t)) cargo[numCargo++] = &W->aThings[i];
}
static int on_deck(const SithThing* ft, const SithThing* t)
{
    for (int k = 0; k < numCargo; ++k) if (ft == cargo[k]) return 1;
    return ft == t;
}
static void put_deck(SithThing* t, int f)
{
    put_mover(t, f);
    for (int k = 0; k < numCargo; ++k) { cargo[k]->collide = SITH_COLLIDE_FACE; put_mover(cargo[k], f); }
}

/* An exact spot on a deck, off the grid. */
static int deck_place(const rdVector3* p, SithSector* s, int id, int f)
{
    const int cx = (int)lroundf((p->x - OX) / G), cy = (int)lroundf((p->y - OY) / G);
    for (int k = hashHead[hash_key(cx, cy)]; k >= 0; k = hashNext[k])
        if (nodes[k].mover == id && nodes[k].frame == f && rdVector_DistSquared3(&nodes[k].p, p) < 0.00004f) return k;
    if (numNodes + 4 >= capNodes || outside(p->x, p->y)) return -1;
    PilotNode* n = &nodes[numNodes];
    memset(n, 0, sizeof(*n));
    n->ix = cx; n->iy = cy; n->p = *p; n->sec = sec_index(s); n->mover = id; n->frame = f; n->flags = PILOT_NODE_PLATFORM | PILOT_NODE_TRIED;
    for (int d = 0; d < 8; ++d) n->nbr[d] = -1;
    const unsigned h = hash_key(cx, cy);
    hashNext[numNodes] = hashHead[h]; hashHead[h] = numNodes;
    return numNodes++;
}
/* From the top of a crate up through a hatch hardly wider than a player. */
static void hatches(SithThing* t, int id, int f, int first, int last)
{
    enum { SPAN = 9, WIDE = 2 * SPAN + 1 };
    static const float STEP = 0.01f;
    for (int c = 0; c < numCargo; ++c) {
        /* The spot with the most room for error around it, over all directions. */
        float best = 0, yaw = 0; int v = 0; rdVector3 from; SithSector* fs = NULL;
        for (int d = 0; d < 8; ++d) for (int w = 1; w < 3; ++w) {
            uint8_t ok[WIDE][WIDE] = {{0}}; int any = 0;
            for (int ax = 0; ax < WIDE; ++ax) for (int ay = 0; ay < WIDE; ++ay) {
                rdVector3 p = {cargo[c]->position.x + (ax - SPAN) * STEP, cargo[c]->position.y + (ay - SPAN) * STEP, cargo[c]->position.z + 0.02f}, q; float z; SithThing* ft = NULL;
                SithSector* s = sithSector_FindSectorAtPos(W, &p);
                if (!s) continue;
                p.z += 0.08f;
                if (!probe_floor(s, &p, 0.2f, &z, &ft, NULL) || ft != cargo[c]) continue;
                p.z = z + standH;
                q = p;
                const Trial r = trial(&q, s, -d * 45.0f, 0, w, HOP_ONCE, 2.0f);
                if (!r.landed || r.water || r.harm > 5 || !r.s || r.p.z < p.z + 0.15f) continue;
                q = r.p; ft = NULL;
                if (probe_floor(r.s, &q, standH * 2.2f, &z, &ft, NULL) && on_deck(ft, t)) ok[ax][ay] = 1, any = 1;
            }
            if (!any) continue;
            for (int ax = 0; ax < WIDE; ++ax) for (int ay = 0; ay < WIDE; ++ay) {
                if (!ok[ax][ay]) continue;
                float room = 0.05f;
                for (int bx = ax - 5; bx <= ax + 5; ++bx) for (int by = ay - 5; by <= ay + 5; ++by) {
                    if (bx >= 0 && by >= 0 && bx < WIDE && by < WIDE && ok[bx][by]) continue;
                    const float far = hypotf(bx - ax, by - ay) * STEP;
                    if (far < room) room = far;
                }
                if (room <= best) continue;
                rdVector3 p = {cargo[c]->position.x + (ax - SPAN) * STEP, cargo[c]->position.y + (ay - SPAN) * STEP, cargo[c]->position.z + 0.1f}; float z;
                SithSector* s = sithSector_FindSectorAtPos(W, &p);
                if (!probe_floor(s, &p, 0.2f, &z, NULL, NULL)) continue;
                p.z = z + standH;
                best = room; yaw = -d * 45.0f; v = w; from = p; fs = s;
            }
        }
        if (!v) continue;
        rdVector3 q = from;
        const Trial up = trial(&q, fs, yaw, 0, v, HOP_ONCE, 2.0f); const Way way = track_way();
        const int i = deck_place(&from, fs, id, f), to = deck_near(first, last, up.p.z, up.p.x, up.p.y, 0.1f), near = deck_near(first, last, from.z, from.x, from.y, 0.08f);
        if (i < 0 || to < 0 || near < 0 || fabsf(nodes[near].p.z - from.z) > 0.03f) continue;
        add_link(near, i, PILOT_LINK_DOCK, 0.1f, 0, 0, 1, 0, &from);
        add_link(i, near, PILOT_LINK_DOCK, 0.1f, 0, 0, 1, 0, &nodes[near].p);
        add_link(i, to, PILOT_LINK_CLIMB, up.t + 0.35f, yaw, 0, v, 0, &up.p);
        set_way(&up.touch, &way); links[numLinks - 1].risk = best > 0.015f ? 0 : 0.25f;
        printf("survey: lift %d stop %d: up through a hatch from %.2f %.2f %.2f, room for error %.2f\n", id, f, from.x, from.y, from.z, best);
    }
}

static void survey_platform(SithThing* t)
{
    const int id = (int)(t - W->aThings), frames = t->trackParams.loadedFrames;
    static int (*range)[24][2]; /* the places on each deck, for when it is looked at again */
    if (!range) range = calloc(W->numThings + 1, sizeof(*range));
    int start[25], end[25];
    load_cargo(t);
    float rad = t->renderData.type == RD_THING_MODEL3 && t->renderData.model3 ? t->renderData.model3->radius : t->collideSize;
    if (rad > 6) rad = 6;
    for (int f = 0; f < frames && f < 24; ++f) {
        put_deck(t, f);
        int cx = (int)lroundf((t->position.x - OX) / G), cy = (int)lroundf((t->position.y - OY) / G), span = (int)(rad / G) + 1, first = numNodes;
        const int again = range[id][f][1] > range[id][f][0];
        for (int ax = -span; ax <= span && !again; ++ax) for (int ay = -span; ay <= span; ++ay) {
            /* Look down from a little above the mover, in whichever sector that is. */
            /* Several floors can be stacked: those above it, the roof of a cabin and the floor inside. */
            for (float from = t->position.z + rad + 0.02f; from > t->position.z - rad;) {
                rdVector3 top = {(cx + ax) * G + OX, (cy + ay) * G + OY, from};
                SithSector* s = sithSector_FindSectorAtPos(W, &top);
                SithThing* ft = NULL; float z;
                if (!s || !probe_floor(s, &top, from - t->position.z + rad + 0.05f, &z, &ft, NULL)) { from -= 0.1f; continue; }
                from = z - 0.03f;
                if (!on_deck(ft, t)) continue;
                rdVector3 q = {top.x, top.y, z + standH};
                SithSector* qs = sithSector_FindSectorAtPos(W, &q);
                if (!qs || (qs->flags & SITH_SECTOR_UNDERWATER)) continue;
                rdVector3 dn = {0, 0, -1}, a = {q.x, q.y, q.z + 0.01f};
                if (sweep(qs, &a, &dn, 0.012f, moveR) < 0.0119f || !clear_of_walls(qs, &q, moveR - 0.012f)) continue;
                add_node(cx + ax, cy + ay, q.z, sec_index(qs), id, f, PILOT_NODE_PLATFORM);
            }
        }
        int last = numNodes;
        if (again) { first = range[id][f][0]; last = range[id][f][1]; }
        else { range[id][f][0] = first; range[id][f][1] = last; }
        start[f] = first; end[f] = last;
        for (int i = first; i < last; ++i) for (int d = 0; d < 8; ++d) {
            int k = find_node(nodes[i].ix + DX[d], nodes[i].iy + DY[d], nodes[i].p.z, id, f, numCargo ? 0.05f : 0.12f, -1);
            if (k >= 0) { nodes[i].nbr[d] = k; continue; }
            for (int m = 1; m <= 3; ++m) {
                rdVector3 p = nodes[i].p, q; SithSector* qs; SithThing* ft = NULL;
                SithSector* s = &W->aSectors[nodes[i].sec];
                int r = walk_step(&p, s, DX[d] * G * m, DY[d] * G * m, standH, &q, &qs, &ft);
                if (r == STEP_BLOCKED) { /* a hole to crawl into? */
                    const float down = standH - moveR - 0.01f; rdVector3 e = p; e.z -= down;
                    for (int n = m; n <= 3; ++n) {
                        ft = NULL;
                        if (walk_step(&e, s, DX[d] * G * n, DY[d] * G * n, moveR + 0.01f, &q, &qs, &ft) != STEP_OK || !qs) break;
                        if (on_deck(ft, t)) continue;
                        rdVector3 up = {0, 0, 1};
                        if (sweep(qs, &q, &up, down, moveR) >= down - 0.001f) break; /* tall enough after all */
                        const int before = numNodes, to = add_node(nodes[i].ix + DX[d] * n, nodes[i].iy + DY[d] * n, q.z, sec_index(qs), -1, 0, PILOT_NODE_CROUCH);
                        if (to >= 0 && numNodes > before) push_queue(to);
                        if (to >= 0) { add_link(i, to, PILOT_LINK_DOCK, G * n / 0.35f, 0, 0, 1, 0, &q); add_link(to, i, PILOT_LINK_DOCK, G * n / 0.35f, 0, 0, 1, 0, &p); }
                        break;
                    }
                    nodes[i].wall |= 1 << d; break;
                }
                if (r == STEP_OK && !on_deck(ft, t)) {
                    int before = numNodes;
                    int to = find_node(nodes[i].ix + DX[d] * m, nodes[i].iy + DY[d] * m, q.z, -1, 0, 0.05f, sec_index(qs));
                    if (to < 0) { to = add_node(nodes[i].ix + DX[d] * m, nodes[i].iy + DY[d] * m, q.z, sec_index(qs), -1, 0, 0); }
                    if (to >= 0 && numNodes > before) push_queue(to);
                    if (to >= 0) {
                        add_link(i, to, PILOT_LINK_DOCK, G * m, 0, 0, 1, 0, &q);
                        if (fabsf(q.z - p.z) < standH - moveR) add_link(to, i, PILOT_LINK_DOCK, G * m, 0, 0, 1, 0, &p);
                    }
                    break;
                }
                if ((r == STEP_LEDGE || r == STEP_DEATH) && m == 3) nodes[i].ledge |= 1 << d;
            }
        }
        /* Short hops between this mover and the ground around it. */
        for (int i = first; i < last; ++i) {
            if (!nodes[i].ledge || ((nodes[i].ix ^ nodes[i].iy) & 1)) continue;
            for (int d = 0; d < 8; ++d) {
                if (!(nodes[i].ledge & (1 << d))) continue;
                for (int v = 0; v < 3; ++v) {
                    rdVector3 p = nodes[i].p;
                    float run = v == 2 ? find_runway(i, -d * 45.0f) : 0;
                    if (v == 2 && run <= 0) continue;
                    Trial r = trial(&p, &W->aSectors[nodes[i].sec], -d * 45.0f, run, v ? 2 : 1, v ? HOP_ONCE : HOP_NONE, 2.0f);
                    if (!r.landed || r.water || r.harm > 50 || !r.s) continue;
                    const Way way = track_way();
                    rdVector3 q = r.p; float z; SithThing* ft = NULL;
                    if (!probe_floor(r.s, &q, standH * 2.2f, &z, &ft, NULL) || on_deck(ft, t)) continue;
                    q.z = z + standH;
                    int to = node_near(&q, 0.08f, r.s);
                    if (to < 0) to = seed_at(&r.p, r.s);
                    if (to < 0) continue;
                    rdVector3 p0 = nodes[i].p;
                    const float risk = motion_risk(&p0, &W->aSectors[nodes[i].sec], -d * 45.0f, run, v ? 2 : 1, v ? HOP_ONCE : HOP_NONE, &r.p);
                    add_link(i, to, v ? PILOT_LINK_JUMP : PILOT_LINK_DROP, r.t + 0.35f + run * 0.5f + r.harm * 0.12f, -d * 45.0f, run, v ? 2 : 1, r.harm, &r.p);
                    set_way(&r.touch, &way);
                    links[numLinks - 1].risk = risk;
                }
            }
        }
        /* Onto what stands on it, and from there out through a hatch. */
        for (int i = first; i < last && numCargo; ++i) for (int d = 0; d < 8; ++d) {
            const float yaw = -d * 45.0f; SithSector* s = &W->aSectors[nodes[i].sec];
            for (int v = 0; v < 3; ++v) {
                rdVector3 p = nodes[i].p, q; float z;
                Trial r = v ? trial(&p, s, yaw, 0, 3 - v, HOP_ONCE, 2.0f) : push_trial(&p, s, yaw, 1);
                if (!r.landed || r.water || r.harm > 5 || !r.s) continue;
                const Way way = track_way(); SithThing* ft = NULL;
                q = r.p;
                if (!probe_floor(r.s, &q, standH * 2.2f, &z, &ft, NULL) || !on_deck(ft, t) || fabsf(z + standH - p.z) < 0.06f) continue;
                const int to = deck_near(first, last, z + standH, q.x, q.y, 0.08f);
                if (to < 0 || fabsf(nodes[to].p.z - z - standH) > 0.03f) continue;
                p = nodes[i].p;
                const float risk = v ? motion_risk(&p, s, yaw, 0, 3 - v, HOP_ONCE, &r.p) : push_risk(&p, s, yaw, 1, &r.p);
                add_link(i, to, v ? PILOT_LINK_CLIMB : PILOT_LINK_PUSH, r.t + 0.35f, yaw, 0, v ? 3 - v : 1, 0, &r.p);
                set_way(&r.touch, &way); links[numLinks - 1].risk = risk;
                if (risk < 0.3f) break;
            }
        }
        if (numCargo) hatches(t, id, f, first, last);
        /* Up from it: a floor that is a jump higher than the deck. */
        for (int i = first; i < last; ++i) {
            if (!nodes[i].wall || ((nodes[i].ix ^ nodes[i].iy) & 1)) continue;
            for (int d = 0; d < 8; ++d) {
                float top; int window;
                if (!(nodes[i].wall & (1 << d)) || !opening_above(i, d, &top, &window)) continue;
                const float yaw = -d * 45.0f;
                for (int thrust = 2; thrust > 0; --thrust) {
                    rdVector3 p = nodes[i].p, q; float z; SithThing* ft = NULL;
                    Trial r = trial(&p, &W->aSectors[nodes[i].sec], yaw, 0, thrust, HOP_ONCE, 2.0f);
                    if (!r.landed || r.water || r.harm > 50 || !r.s) continue;
                    const Way way = track_way();
                    q = r.p;
                    if (!probe_floor(r.s, &q, standH * 2.2f, &z, &ft, NULL) || on_deck(ft, t)) continue;
                    q.z = z + standH;
                    int to = node_near(&q, 0.08f, r.s);
                    if (to < 0) to = seed_at(&r.p, r.s);
                    if (to < 0) continue;
                    p = nodes[i].p;
                    const float risk = motion_risk(&p, &W->aSectors[nodes[i].sec], yaw, 0, thrust, HOP_ONCE, &r.p);
                    add_link(i, to, PILOT_LINK_CLIMB, r.t + 0.35f + r.harm * 0.12f, yaw, 0, thrust, r.harm, &r.p);
                    set_way(&r.touch, &way);
                    links[numLinks - 1].risk = risk;
                    if (risk < 0.3f) break;
                }
            }
        }
        /* And from nearby ledges onto it. */
        rdVector3 c = t->position;
        int existing = numNodes;
        for (int i = 0; i < existing && last > first; ++i) {
            if (nodes[i].mover >= 0 || !(nodes[i].ledge || nodes[i].wall) || ((nodes[i].ix ^ nodes[i].iy) & 1)) continue;
            if (fabsf(nodes[i].p.x - c.x) > rad + 1.0f || fabsf(nodes[i].p.y - c.y) > rad + 1.0f || fabsf(nodes[i].p.z - nodes[first].p.z) > 2.2f) continue;
            float bx = 0, by = 0, bd = 1.0f; int hit = -1;
            for (int k = first; k < last; ++k) {
                float d = hypotf(nodes[k].p.x - nodes[i].p.x, nodes[k].p.y - nodes[i].p.y);
                if (d < bd) { bd = d; bx = nodes[k].p.x; by = nodes[k].p.y; hit = k; }
            }
            if (hit < 0 || bd < 0.06f) continue;
            if (nodes[hit].p.z > nodes[i].p.z + 0.34f) continue;
            float yaw = atan2f(-(bx - nodes[i].p.x), by - nodes[i].p.y) * 57.29578f;
            /* A low deck edge is walked onto, head on. */
            if (nodes[hit].p.z > nodes[i].p.z + standH - moveR && nodes[hit].p.z < nodes[i].p.z + 0.13f && bd < 0.3f) {
                int on = 0;
                for (int d = 0; d < 8 && !on; ++d) {
                    const float y8 = -d * 45.0f, along = -sinf(y8 * 0.0174532925f) * (bx - nodes[i].p.x) + cosf(y8 * 0.0174532925f) * (by - nodes[i].p.y);
                    if (along < bd * 0.6f) continue;
                    rdVector3 p = nodes[i].p, q; SithSector* ps = &W->aSectors[nodes[i].sec]; float z; SithThing* ft = NULL;
                    Trial r = push_trial(&p, ps, y8, 1);
                    const Way way = track_way();
                    if (!r.landed || !r.s || !probe_floor(r.s, &r.p, standH * 2.2f, &z, &ft, NULL) || !on_deck(ft, t)) continue;
                    q = r.p; int to = -1; float nd = 0.12f;
                    for (int k = first; k < last; ++k) { float e = hypotf(nodes[k].p.x - q.x, nodes[k].p.y - q.y); if (e < nd) { nd = e; to = k; } }
                    if (to < 0) continue;
                    const float risk = push_risk(&p, ps, y8, 1, &r.p);
                    if (risk > 0.3f) continue;
                    add_link(i, to, PILOT_LINK_PUSH, r.t + 0.15f, y8, 0, 1, r.harm, &r.p);
                    set_way(&r.touch, &way);
                    links[numLinks - 1].risk = risk; on = 1;
                }
                if (on) continue;
            }
            for (int v = 0; v < 4; ++v) {
                rdVector3 p = nodes[i].p;
                float run = v == 3 ? find_runway(i, yaw) : 0;
                if (v == 3 && run <= 0) continue;
                Trial r = trial(&p, &W->aSectors[nodes[i].sec], yaw, run, v < 2 ? 1 : 2, v ? HOP_ONCE : HOP_NONE, 2.0f);
                if (!r.landed || r.water || r.harm > 50 || !r.s) continue;
                const Way way = track_way();
                float z; SithThing* ft = NULL; rdVector3 q = r.p;
                if (!probe_floor(r.s, &q, standH * 2.2f, &z, &ft, NULL) || !on_deck(ft, t)) continue;
                int to = -1; float nd = 0.12f;
                for (int k = first; k < last; ++k) {
                    float e = hypotf(nodes[k].p.x - q.x, nodes[k].p.y - q.y);
                    if (e < nd) { nd = e; to = k; }
                }
                if (to >= 0) {
                    rdVector3 p0 = nodes[i].p;
                    const float risk = motion_risk(&p0, &W->aSectors[nodes[i].sec], yaw, run, v < 2 ? 1 : 2, v ? HOP_ONCE : HOP_NONE, &r.p);
                    add_link(i, to, v ? PILOT_LINK_JUMP : PILOT_LINK_DROP, r.t + 0.35f + run * 0.5f + r.harm * 0.12f, yaw, run, v < 2 ? 1 : 2, r.harm, &r.p);
                    set_way(&r.touch, &way);
                    links[numLinks - 1].risk = risk;
                    if (risk < 0.3f) break;
                }
            }
        }
    }
    for (int f = 0; f + 1 < frames && f + 1 < 24; ++f) passing(t, f, f + 1, start[f], end[f], start[f + 1], end[f + 1]);
    put_deck(t, 0);
    for (int k = 0; k < numCargo; ++k) cargo[k]->collide = 0;
    numCargo = 0;
}

/* ---- the same measurements, for the pilot while it plays ---- */

void pilot_bind(void)
{
    W = sithWorld_g_pCurrentWorld;
    me = sithPlayer_g_pLocalPlayerThing;
    standH = sithPhysics_GetThingHeight(me);
    moveR = me->moveSize;
}
float pilot_sweep(SithSector* s, const rdVector3* p, const rdVector3* dir, float dist, float radius) { return sweep(s, p, dir, dist, radius); }
int pilot_floor(SithSector* s, const rdVector3* p, float range, float* z, SithThing** thing) { return probe_floor(s, p, range, z, thing, NULL); }
/* 1 if a straight walk from p to q stays on the floor. End height goes to *z. */
/* Straight on from here the floor ends before a wall does. */
int pilot_walk_drops(const rdVector3* p, SithSector* s, float x, float y)
{
    rdVector3 q; SithSector* qs; SithThing* ft = NULL;
    const float dx = x - p->x, dy = y - p->y;
    const int n = (int)ceilf(sqrtf(dx * dx + dy * dy) / 0.05f);
    rdVector3 a = *p; SithSector* as = s;
    for (int k = 0; k < n; ++k) {
        const int r = walk_unit(&a, as, dx / n, dy / n, standH, &q, &qs, &ft);
        if (r != STEP_OK) return r == STEP_LEDGE || r == STEP_DEATH;
        a = q; as = qs;
    }
    return 0;
}

int pilot_walk_line(const rdVector3* p, SithSector* s, float x, float y, int crouch, float* z)
{
    rdVector3 q; SithSector* qs; SithThing* ft = NULL;
    float dx = x - p->x, dy = y - p->y;
    if (dx * dx + dy * dy < 1e-6f) { if (z) *z = p->z; return 1; }
    int n = (int)ceilf(sqrtf(dx * dx + dy * dy) / 0.0725f);
    rdVector3 a = *p; SithSector* as = s;
    for (int k = 0; k < n; ++k) {
        if (walk_unit(&a, as, dx / n, dy / n, crouch ? moveR + 0.01f : standH, &q, &qs, &ft) != STEP_OK) return 0;
        a = q; as = qs;
    }
    if (z) *z = a.z;
    return 1;
}

static int link_order(const void* a, const void* b)
{
    const PilotLink *x = a, *y = b;
    const float c = x->cost + x->risk * 24, d = y->cost + y->risk * 24;
    return x->from != y->from ? (x->from < y->from ? -1 : 1) : (c > d) - (c < d);
}

int stdAgentSurvey_Run(const char* path)
{
    W = sithWorld_g_pCurrentWorld;
    me = sithPlayer_g_pLocalPlayerThing;
    if (!W || !me || !me->sector) return 0;
    uint64_t t0 = SDL_GetTicks();
    hashHead = malloc(HASH * sizeof(int));
    memset(hashHead, 0xff, HASH * sizeof(int));
    standH = sithPhysics_GetThingHeight(me);
    moveR = me->moveSize;
    thrust = me->actorParams.maxThrust + me->actorParams.extraSpeed;
    SIM_DT = DELTA_PHYSTICK_FPS;

    measure_sectors();
    /* Nothing scripted may react while the map is being measured, and
       hundreds of thousands of test dives need no splash each. */
    me->flags &= ~SITH_TF_SPLASHES;
    me->pSoundClass = NULL;
    const int count = W->numThings + 1;
    for (int i = 0; i < W->numSectors; ++i) W->aSectors[i].flags &= ~SITH_SECTOR_COGLINKED;
    for (int i = 0; i < W->numSurfaces; ++i) W->surfaces[i].flags &= ~SITH_SURFACE_COG_LINKED;
    unsigned char* wasMover = calloc(count, 1);
    for (int i = 0; i < count; ++i) {
        SithThing* t = &W->aThings[i];
        if (!t->type) continue;
        t->flags &= ~SITH_TF_CAPTURED;
        if (t == me) continue;
        if (is_mover(t)) { if (t->collide) wasMover[i] = 1; t->collide = 0; }
        else if (t->type != SITH_THING_COG && t->type != SITH_THING_FREE) t->collide = 0;
        else if (t->moveType == SITH_MT_PHYSICS) t->collide = 0; /* loose crates get pushed */
    }

    /* Draughts that come in gusts count as calm: whoever plays waits for that. */
    char seedPath[600];
    snprintf(seedPath, sizeof(seedPath), "%.*s.after", (int)(strlen(path) > 4 ? strlen(path) - 4 : strlen(path)), path);
    FILE* seeds = fopen(seedPath, "r");
    if (seeds) {
        char what[16]; int k;
        while (fscanf(seeds, "%15s %d", what, &k) == 2) {
            if (!strcmp(what, "try") && fscanf(seeds, "%*d") < 0) break;
            if (!strcmp(what, "still") && k < W->numSectors) { W->aSectors[k].flags &= ~SITH_SECTOR_USETHRUST; rdVector_Zero3(&W->aSectors[k].thrust); }
        }
        fclose(seeds);
    }

    /* Measure the running speed on the spot the player spawned on. */
    rdVector3 home = me->position; SithSector* homeSec = me->sector;
    runSpeed = 0;
    for (int a = 0; a < 8; ++a) {
        place(&home, homeSec, a * 45.0f, 0);
        for (int k = 0; k < steps_in(1.2f); ++k) {
            me->physicsParams.acceleration.y = thrust * 2; me->physicsParams.acceleration.x = me->physicsParams.acceleration.z = 0;
            sithPhysics_UpdateThing(me, SIM_DT); sithThing_UpdateMove(me, SIM_DT);
            float v = hypotf(me->physicsParams.vel.x, me->physicsParams.vel.y);
            if (v > runSpeed) runSpeed = v;
        }
    }
    printf("survey: height %.4f radius %.4f thrust %.3f run %.3f jump %.3f gravity %.2f step 1/%.0f\n", standH, moveR, thrust, runSpeed, me->actorParams.jumpSpeed, W->gravity, 1 / SIM_DT);

    /* One motion, printed tick by tick: x y z yaw forward jumpAt crouch seconds; more probes after a slash. */
    const char* probe = getenv("OPENJKDF2_PILOT_PROBE");
    for (; probe; probe = strchr(probe, '/') ? strchr(probe, '/') + 1 : NULL) {
        float x, y, z, yaw, fwd, jumpAt, crouch, secs, force = 0; /* a last number: how fast a Force jump lifts him */
        if (sscanf(probe, "%f %f %f %f %f %f %f %f %f", &x, &y, &z, &yaw, &fwd, &jumpAt, &crouch, &secs, &force) < 8) break;
        rdVector3 q = {x, y, z}; SithSector* qs = sithSector_FindSectorAtPos(W, &q);
        printf("probe from %.3f %.3f %.3f sector %d\n", x, y, z, sec_index(qs));
        if (!qs) continue;
        place(&q, qs, yaw, 0);
        int jumped = 0;
        for (int k = 0; k * SIM_DT < secs; ++k) {
            if (crouch > 0) me->physicsParams.flags |= SITH_PF_CROUCHING; else me->physicsParams.flags &= ~SITH_PF_CROUCHING;
            press_forward(fwd * (crouch > 0 ? 0.5f : 1));
            if (jumpAt >= 0 && !jumped && k * SIM_DT >= jumpAt) {
                if (force > 0) { sithThing_DetachThing(me); me->physicsParams.vel.z += force; } else sithPlayerActions_JumpWithVel(me, 1.0);
                jumped = 1;
            }
            sithPhysics_UpdateThing(me, SIM_DT); sithThing_UpdateMove(me, SIM_DT);
            if (k % steps_in(0.04f) == 0) printf("  %.2f  %.3f %.3f %.3f  v %.2f %.2f %.2f %s sec %d\n", (k + 1) * SIM_DT, me->position.x, me->position.y, me->position.z, me->physicsParams.vel.x, me->physicsParams.vel.y, me->physicsParams.vel.z, me->attach_flags ? "floor" : "air", sec_index(me->sector));
        }
    }
    if (getenv("OPENJKDF2_PILOT_PROBE")) { fflush(stdout); return 1; }

    seed_at(&home, homeSec);
    for (int i = 0; i < count; ++i) {
        SithThing* t = &W->aThings[i];
        if (!t->type || !t->sector || wasMover[i]) continue;
        if (t->type == SITH_THING_ITEM || t->type == SITH_THING_ACTOR || t->type == SITH_THING_PLAYER) seed_at(&t->position, t->sector);
    }
    /* Places the level file names that this session did not spawn. */
    snprintf(seedPath, sizeof(seedPath), "%.*s.seeds", (int)(strlen(path) > 4 ? strlen(path) - 4 : strlen(path)), path);
    seeds = fopen(seedPath, "r");
    if (seeds) {
        float x, y, z;
        while (fscanf(seeds, "%f %f %f", &x, &y, &z) == 3) {
            rdVector3 q = {x, y, z};
            SithSector* qs = sithSector_FindSectorAtPos(W, &q);
            if (qs) seed_at(&q, qs);
        }
        fclose(seeds);
    }
    drain();
    rims(count);
    drain();
    tight_water(NULL);
    printf("survey: walk %d nodes, %.1fs\n", numNodes, (SDL_GetTicks() - t0) / 1000.0); fflush(stdout);
    for (int pass = 0; pass < 6; ++pass) {
        int before = numNodes;
        for (int i = 0; i < numNodes; ++i) trials_for(i);
        water_exits(0);
        drain();
        printf("survey: pass %d, %d nodes, %d links, %ld trials, %.1fs\n", pass, numNodes, numLinks, numSims, (SDL_GetTicks() - t0) / 1000.0); fflush(stdout);
        if (numNodes == before) break;
    }
    for (int i = 0; i < count; ++i) {
        SithThing* t = &W->aThings[i];
        if (!wasMover[i]) continue;
        t->collide = SITH_COLLIDE_FACE;
        int carried = 0;
        for (int k = 0; k < count && !carried; ++k) if (wasMover[k] && is_cargo_of(t, &W->aThings[k])) { carried = 1; wasMover[i] = 2; }
        if (t->flags & SITH_TF_STANDABLE && !carried) survey_platform(t);
        t->collide = 0;
        drain();
    }
    for (int pass = 0; pass < 4; ++pass) {
        int before = numNodes;
        for (int i = 0; i < numNodes; ++i) if (nodes[i].mover < 0) trials_for(i);
        drain();
        if (numNodes == before) break;
    }
    /* The movers once more, now that the places around them are all known. */
    for (int i = 0; i < count; ++i) {
        SithThing* t = &W->aThings[i];
        if (wasMover[i] != 1 || !(t->flags & SITH_TF_STANDABLE)) continue;
        t->collide = SITH_COLLIDE_FACE;
        survey_platform(t);
        t->collide = 0;
        drain();
    }
    join_decks();
    for (int was = -1; was != numNodes;) { was = numNodes; squeezes(); ducks(); nooks(); for (int i = was; i < numNodes; ++i) if (nodes[i].mover < 0) trials_for(i); drain(); if (was == numNodes) break; }
    /* What a puzzle changes later on: water that drains, openings that clear.
       Dry floor and water of the same place are both kept. While playing only
       the one that is there at the time is used. */
    snprintf(seedPath, sizeof(seedPath), "%.*s.after", (int)(strlen(path) > 4 ? strlen(path) - 4 : strlen(path)), path);
    if ((seeds = fopen(seedPath, "r"))) {
        char what[16]; int k, before = numNodes;
        int dried[64], numDried = 0, hard[16][2], numHard = 0, perches[8], numPerches = 0;
        uint8_t* changed = calloc(W->numSectors, 1);
        while (fscanf(seeds, "%15s %d", what, &k) == 2) {
            if (!strcmp(what, "try")) { int to; if (fscanf(seeds, "%d", &to) != 1) break; if (numHard < 16) { hard[numHard][0] = k; hard[numHard++][1] = to; } }
            else if (!strcmp(what, "perch") && k < (int)W->numSectors) { if (numPerches < 8) perches[numPerches++] = k; }
            else if (!strcmp(what, "wet") && k < (int)W->numSectors) { W->aSectors[k].flags |= SITH_SECTOR_UNDERWATER; if (numDried < 64) dried[numDried++] = k; }
            else if (!strcmp(what, "dry") && k < (int)W->numSectors) { W->aSectors[k].flags &= ~SITH_SECTOR_UNDERWATER; if (numDried < 64) dried[numDried++] = k; }
            else if (!strcmp(what, "calm") && k < (int)W->numSectors) { /* a draught that is switched off */
                W->aSectors[k].flags &= ~SITH_SECTOR_USETHRUST; rdVector_Zero3(&W->aSectors[k].thrust);
                changed[k] = 1;
                for (SithSurfaceAdjoin* a = W->aSectors[k].adjoins; a; a = a->next) {
                    if (!a->sector) continue;
                    const int by = sec_index(a->sector);
                    for (int i = 0; i < before; ++i) if (nodes[i].sec == by && nodes[i].mover < 0 && nodes[i].flags & PILOT_NODE_TRIED) { nodes[i].flags &= ~PILOT_NODE_TRIED; push_queue(i); }
                }
            }
            else if (!strcmp(what, "gone") && k < W->numThingsLoaded) { /* a fan that stops, a crate that is blown away */
                SithThing* t = &W->aThings[k];
                t->collide = 0;
                if (t->sector) changed[sec_index(t->sector)] = 1;
                for (int i = 0; i < before; ++i) {
                    rdVector3 d; rdVector_Sub3(&d, &nodes[i].p, &t->position);
                    if (nodes[i].mover < 0 && rdVector_Len3(&d) < t->collideSize + 0.8f) { nodes[i].flags &= ~PILOT_NODE_TRIED; push_queue(i); }
                }
            }
            else if (!strcmp(what, "pass") && k < W->numSurfaces && W->surfaces[k].pAdjoin) {
                changed[sec_index(W->surfaces[k].pSector)] = 1;
                if (W->surfaces[k].pAdjoin->mirror && W->surfaces[k].pAdjoin->mirror->surface) changed[sec_index(W->surfaces[k].pAdjoin->mirror->surface->pSector)] = 1;
                /* A step or a hop next to it may go through now. */
                const rdFace* f = &W->surfaces[k].surfaceInfo.face; rdVector3 c = {0, 0, 0}; float reach = 0;
                for (uint32_t v = 0; v < f->numVertices; ++v) rdVector_Add3Acc(&c, &W->aVertices[f->vertexPosIdx[v]]);
                rdVector_Scale3Acc(&c, 1.0f / f->numVertices);
                for (uint32_t v = 0; v < f->numVertices; ++v) { rdVector3 d; rdVector_Sub3(&d, &W->aVertices[f->vertexPosIdx[v]], &c); if (rdVector_Len3(&d) > reach) reach = rdVector_Len3(&d); }
                for (int i = 0; i < before; ++i) {
                    rdVector3 d; rdVector_Sub3(&d, &nodes[i].p, &c);
                    if (nodes[i].mover < 0 && rdVector_Len3(&d) < reach + 0.3f) { nodes[i].flags &= ~PILOT_NODE_TRIED; push_queue(i); }
                }
                /* Broken open, or no longer reserved for the level's own people. */
                SithSurfaceAdjoin* sides[2] = {W->surfaces[k].pAdjoin, W->surfaces[k].pAdjoin->mirror};
                for (int q = 0; q < 2; ++q) if (sides[q]) sides[q]->flags = (sides[q]->flags | SITHSURF_ADJOIN_ALLOW_MOVEMENT) & ~SITHSURF_ADJOIN_ALLOW_AI_ONLY;
            }
        }
        fclose(seeds);
        for (int i = 0; i < before; ++i) if (nodes[i].mover < 0) {
            int near = nodes[i].flags & PILOT_NODE_SHORE;
            /* Next to a room that is flooded now: a step down there ends in water. */
            const int sunk = !(nodes[i].flags & PILOT_NODE_WATER) && W->aSectors[nodes[i].sec].flags & SITH_SECTOR_UNDERWATER;
            for (int d = 0; d < 8 && !near && !sunk; ++d) if (nodes[i].nbr[d] >= 0 && !(nodes[nodes[i].nbr[d]].flags & PILOT_NODE_WATER) && W->aSectors[nodes[nodes[i].nbr[d]].sec].flags & SITH_SECTOR_UNDERWATER) near = 1;
            if (near && !sunk) { nodes[i].flags &= ~PILOT_NODE_TRIED; push_queue(i); }
        }
        for (int i = 0; i < numDried; ++i) changed[dried[i]] = 1;
        for (int i = 0; i < numDried; ++i) {
            const SithSector* s = &W->aSectors[dried[i]]; rdVector3 c = {0, 0, 0};
            for (uint32_t v = 0; v < s->numVertices; ++v) rdVector_Add3Acc(&c, &W->aVertices[s->aVertIdxs[v]]);
            rdVector_Scale3Acc(&c, 1.0f / s->numVertices);
            seed_at(&c, (SithSector*)s);
        }
        drain();
        tight_water(changed); free(changed);
        water_exits(0);
        water_exits(1);
        drain();
        for (int pass = 0; pass < 4; ++pass) {
            const int was = numNodes;
            for (int i = 0; i < numNodes; ++i) if (nodes[i].mover < 0) trials_for(i);
            drain();
            if (numNodes == was) break;
        }
        for (int was = -1; was != numNodes;) {
            was = numNodes;
            ducks();
            drain();
            for (int i = was; i < numNodes; ++i) if (nodes[i].mover < 0) trials_for(i);
            drain();
        }
        for (int i = 0; i < numPerches; ++i) {
            const int was = numNodes;
            perch(perches[i]);
            drain();
            for (int j = was; j < numNodes; ++j) if (nodes[j].mover < 0) trials_for(j);
            drain();
        }
        for (int i = 0; i < numHard; ++i) {
            const int was = numNodes;
            try_hard(hard[i][0], hard[i][1]);
            drain();
            for (int j = was; j < numNodes; ++j) if (nodes[j].mover < 0) trials_for(j);
            drain();
        }
        /* Decks that were shut off until then, or have new places around them. */
        for (int i = 0; i < count; ++i) {
            SithThing* t = &W->aThings[i];
            if (wasMover[i] != 1 || !(t->flags & SITH_TF_STANDABLE)) continue;
            t->collide = SITH_COLLIDE_FACE;
            survey_platform(t);
            t->collide = 0;
            drain();
        }
        printf("survey: %d more places after the changes in %s\n", numNodes - before, seedPath);
    }
    /* A body that gets through one way over level ground gets through the other
       way too, even if a low ceiling or a corner stopped the step in that direction. */
    for (int i = 0; i < numNodes; ++i) if (nodes[i].mover < 0 && !(nodes[i].flags & PILOT_NODE_WATER)) for (int d = 0; d < 8; ++d) {
        const int k = nodes[i].nbr[d], back = (d + 4) & 7;
        if (k >= 0 && nodes[k].mover < 0 && !(nodes[k].flags & PILOT_NODE_WATER) && nodes[k].nbr[back] < 0 && nodes[k].wall >> back & 1 && fabsf(nodes[k].p.z - nodes[i].p.z) < 0.03f) nodes[k].nbr[back] = i;
    }
    qsort(links, numLinks, sizeof(*links), link_order);
    /* Of the same move found over and over only the best is worth keeping. */
    int kept = 0;
    for (int i = 0; i < numLinks; ++i) {
        const PilotLink* l = &links[i]; int same = 0;
        for (int k = kept - 1; k >= 0 && links[k].from == l->from && same < 2; --k) if (links[k].to == l->to && links[k].type == l->type && (l->type >= PILOT_LINK_DOCK || fabsf(links[k].yaw - l->yaw) < 4 || ++same > 1)) same = 2;
        if (same < 2) links[kept++] = *l;
    }
    printf("survey: %d of %d links kept\n", kept, numLinks);
    numLinks = kept;
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    PilotNavHeader h = {{'J', 'K', 'N', '4'}, numNodes, numLinks, standH, moveR, runSpeed};
    fwrite(&h, sizeof(h), 1, f);
    fwrite(nodes, sizeof(*nodes), numNodes, f);
    fwrite(links, sizeof(*links), numLinks, f);
    int ok = !ferror(f);
    if (fclose(f)) ok = 0;
    printf("survey: done %d nodes %d links %ld sweeps %ld trials %.1fs -> %s\n", numNodes, numLinks, numSweeps, numSims, (SDL_GetTicks() - t0) / 1000.0, path);
    fflush(stdout);
    return ok;
}
