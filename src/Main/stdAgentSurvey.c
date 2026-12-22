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

static int add_node(int ix, int iy, float z, int sec, int mover, int frame, int flags)
{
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
    float dist = sqrtf(dx * dx + dy * dy), z;
    rdVector3 dir = {dx / dist, dy / dist, 0};
    if (sweep(s, p, &dir, dist, moveR) < dist - 0.0005f) {
        /* Up a steep ramp a player rises a little with every tick. */
        if (dist < 0.018f || !pilot_hitSurface || pilot_hitSurface->surfaceInfo.face.normal.z < 0.5f) return STEP_BLOCKED;
        rdVector3 m; SithSector* ms;
        int r = walk_unit(p, s, dx / 2, dy / 2, h, &m, &ms, floorThing);
        return r != STEP_OK ? r : walk_unit(&m, ms, dx / 2, dy / 2, h, q, qs, floorThing);
    }
    q->x = p->x + dx; q->y = p->y + dy; q->z = p->z;
    *qs = sector_at(s, p, q);
    if (!*qs) return STEP_BLOCKED;
    if ((*qs)->flags & SITH_SECTOR_UNDERWATER) return STEP_WATER;
    if (!probe_floor(*qs, q, h * 2, &z, floorThing, NULL)) {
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

static void place(const rdVector3* p, SithSector* s, float yawDeg, float speed)
{
    rdVector3 pyr = {0, yawDeg, 0};
    sithThing_DetachThing(me);
    rdMatrix_BuildRotate34(&me->orient, &pyr);
    rdVector_Zero3(&me->orient.scale);
    me->position = *p;
    if (me->sector != s) sithThing_SetSector(me, s, 0);
    sithPhysics_ResetThingMovement(me);
    me->physicsParams.flags &= ~(SITH_PF_CROUCHING | SITH_PF_ONWATERSURFACE);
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
        if (me->attach_flags && (hypotf(me->physicsParams.vel.x, me->physicsParams.vel.y) < 0.1f || k > slow) && pilot_feet_down()) return;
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
static Trial trial(const rdVector3* p, SithSector* s, float yaw, float runway, float forward, int hop, float maxT)
{
    Trial r = {0};
    ++numSims;
    const float a = yaw * 0.0174532925f, dx = -sinf(a), dy = cosf(a);
    rdVector3 from = *p; SithSector* fs = s;
    if (runway > 0) {
        if (walk_step(p, s, -dx * runway, -dy * runway, standH, &from, &fs, NULL) != STEP_OK) return r;
        if (fabsf(from.z - p->z) > 0.06f) return r;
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
        else if (air) { if (pilot_feet_down() || ++leaning > lean) { r.landed = 1; break; } }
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
static float motion_risk(const rdVector3* p, SithSector* s, float yaw, float runway, float forward, int hop, const rdVector3* land)
{
    static const float OFF[4][4] = {{0.02f, 0, 0.6f, 0.02f}, {-0.02f, 0, -0.6f, -0.025f}, {0, 0.022f, 1.0f, -0.035f}, {0, -0.022f, -1.0f, 0.01f}};
    const float a = yaw * 0.0174532925f, dx = -sinf(a), dy = cosf(a);
    int tested = 0, missed = 0;
    for (int k = 0; k < 4; ++k) {
        rdVector3 q; SithSector* qs;
        if (walk_step(p, s, dx * OFF[k][0] + dy * OFF[k][1], dy * OFF[k][0] - dx * OFF[k][1], standH, &q, &qs, NULL) != STEP_OK) continue;
        hopShift = hop == HOP_ONCE ? OFF[k][3] : 0;
        Trial t = trial(&q, qs, yaw + OFF[k][2], runway, forward, hop, 2.6f);
        hopShift = 0;
        ++tested;
        if (!t.landed || hypotf(t.p.x - land->x, t.p.y - land->y) > 0.2f || fabsf(t.p.z - land->z) > 0.1f) ++missed;
    }
    return tested ? (float)missed / tested : 0.5f;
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
        if (!probe_floor(r.s, &q, standH * 2.2f, &z, NULL, NULL)) return 0;
        q.z = z + standH;
        to = node_near(&q, 0.08f, r.s);
        if (to < 0) to = seed_at(&r.p, r.s);
    }
    if (to < 0 || to == i) return 0;
    float d = hypotf(nodes[to].p.x - p.x, nodes[to].p.y - p.y);
    if (!r.water && walk_near(i, to, 1.6f * d + 0.3f)) return 0;
    int same = -1;
    for (int k = numLinks - 1; k >= 0 && links[k].from == i && same < 0; --k)
        if (hypotf(links[k].land.x - r.p.x, links[k].land.y - r.p.y) < 0.12f && fabsf(links[k].land.z - r.p.z) < 0.1f) same = k;
    if (same >= 0 && links[same].risk < 0.01f) return 1;
    float risk = motion_risk(&p, s, yaw, runway, forward, hop, &r.p);
    if (same >= 0) {
        /* Of two ways to the same place keep the more forgiving one. */
        if (risk < links[same].risk - 0.01f) links[same] = links[--numLinks]; else return 1;
    }
    add_link(i, to, type, r.t + 0.35f + runway * 0.5f + r.harm * 0.12f, yaw, runway, forward, r.harm, &r.p);
    set_way(&r.touch, &way);
    links[numLinks - 1].risk = risk;
    return 1;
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
            rdVector3 up = {0, 0, 1}, p = nodes[i].p;
            SithSector* s = &W->aSectors[nodes[i].sec];
            /* Is there an opening at some height a jump gets to: the top of an
               edge, or a window that a full jump would overshoot? */
            static const float AT[] = {0.30f, 0.24f, 0.18f, 0.12f, 0.06f};
            const float rise = sweep(s, &p, &up, 0.30f, moveR), len = (d & 1) ? 0.7071f : 1.0f;
            const rdVector3 dir = {DX[d] * len, DY[d] * len, 0};
            float z = p.z - standH; int open = 0, window = 0;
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
                window = at < rise - 0.02f;
            }
            if (!open) continue;
            float yaw = -d * 45.0f, top = z + standH - p.z;
            {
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
        }
    }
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

static void survey_platform(SithThing* t)
{
    const int id = (int)(t - W->aThings), frames = t->trackParams.loadedFrames;
    float rad = t->renderData.type == RD_THING_MODEL3 && t->renderData.model3 ? t->renderData.model3->radius : t->collideSize;
    if (rad > 6) rad = 6;
    for (int f = 0; f < frames && f < 24; ++f) {
        put_mover(t, f);
        int cx = (int)lroundf((t->position.x - OX) / G), cy = (int)lroundf((t->position.y - OY) / G), span = (int)(rad / G) + 1, first = numNodes;
        for (int ax = -span; ax <= span; ++ax) for (int ay = -span; ay <= span; ++ay) {
            /* Look down from a little above the mover, in whichever sector that is. */
            rdVector3 top = {(cx + ax) * G + OX, (cy + ay) * G + OY, t->position.z + rad + 0.02f};
            SithSector* s = NULL;
            for (float z = top.z; z > t->position.z - rad && !s; z -= 0.1f) { top.z = z; s = sithSector_FindSectorAtPos(W, &top); }
            if (!s) continue;
            SithThing* ft = NULL; float z;
            /* Several floors can be stacked: take the first one that is this mover. */
            if (!probe_floor(s, &top, 2 * rad + 0.3f, &z, &ft, NULL) || ft != t) continue;
            rdVector3 q = {top.x, top.y, z + standH};
            SithSector* qs = sithSector_FindSectorAtPos(W, &q);
            if (!qs || (qs->flags & SITH_SECTOR_UNDERWATER)) continue;
            rdVector3 dn = {0, 0, -1}, a = {q.x, q.y, q.z + 0.01f};
            if (sweep(qs, &a, &dn, 0.012f, moveR) < 0.0119f) continue;
            add_node(cx + ax, cy + ay, q.z, sec_index(qs), id, f, PILOT_NODE_PLATFORM);
        }
        int last = numNodes;
        for (int i = first; i < last; ++i) for (int d = 0; d < 8; ++d) {
            int k = find_node(nodes[i].ix + DX[d], nodes[i].iy + DY[d], nodes[i].p.z, id, f, 0.12f, -1);
            if (k >= 0) { nodes[i].nbr[d] = k; continue; }
            for (int m = 1; m <= 3; ++m) {
                rdVector3 p = nodes[i].p, q; SithSector* qs; SithThing* ft = NULL;
                SithSector* s = &W->aSectors[nodes[i].sec];
                int r = walk_step(&p, s, DX[d] * G * m, DY[d] * G * m, standH, &q, &qs, &ft);
                if (r == STEP_BLOCKED) { nodes[i].wall |= 1 << d; break; }
                if (r == STEP_OK && ft != t) {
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
                    if (!probe_floor(r.s, &q, standH * 2.2f, &z, &ft, NULL) || ft == t) continue;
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
                    if (!r.landed || !r.s || !probe_floor(r.s, &r.p, standH * 2.2f, &z, &ft, NULL) || ft != t) continue;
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
                if (!probe_floor(r.s, &q, standH * 2.2f, &z, &ft, NULL) || ft != t) continue;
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
    put_mover(t, 0);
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
        float x, y, z, yaw, fwd, jumpAt, crouch, secs;
        if (sscanf(probe, "%f %f %f %f %f %f %f %f", &x, &y, &z, &yaw, &fwd, &jumpAt, &crouch, &secs) != 8) break;
        rdVector3 q = {x, y, z}; SithSector* qs = sithSector_FindSectorAtPos(W, &q);
        printf("probe from %.3f %.3f %.3f sector %d\n", x, y, z, sec_index(qs));
        if (!qs) continue;
        place(&q, qs, yaw, 0);
        int jumped = 0;
        for (int k = 0; k * SIM_DT < secs; ++k) {
            if (crouch > 0) me->physicsParams.flags |= SITH_PF_CROUCHING; else me->physicsParams.flags &= ~SITH_PF_CROUCHING;
            press_forward(fwd * (crouch > 0 ? 0.5f : 1));
            if (jumpAt >= 0 && !jumped && k * SIM_DT >= jumpAt) { sithPlayerActions_JumpWithVel(me, 1.0); jumped = 1; }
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
    char seedPath[600];
    snprintf(seedPath, sizeof(seedPath), "%.*s.seeds", (int)(strlen(path) > 4 ? strlen(path) - 4 : strlen(path)), path);
    FILE* seeds = fopen(seedPath, "r");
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
        if (t->flags & SITH_TF_STANDABLE) survey_platform(t);
        t->collide = 0;
        drain();
    }
    for (int pass = 0; pass < 4; ++pass) {
        int before = numNodes;
        for (int i = 0; i < numNodes; ++i) if (nodes[i].mover < 0) trials_for(i);
        drain();
        if (numNodes == before) break;
    }
    for (int was = -1; was != numNodes;) { was = numNodes; squeezes(); for (int i = was; i < numNodes; ++i) if (nodes[i].mover < 0) trials_for(i); drain(); if (was == numNodes) break; }
    /* What a puzzle changes later on: water that drains, openings that clear.
       Dry floor and water of the same place are both kept. While playing only
       the one that is there at the time is used. */
    snprintf(seedPath, sizeof(seedPath), "%.*s.after", (int)(strlen(path) > 4 ? strlen(path) - 4 : strlen(path)), path);
    if ((seeds = fopen(seedPath, "r"))) {
        char what[16]; int k, before = numNodes;
        int dried[64], numDried = 0;
        uint8_t* changed = calloc(W->numSectors, 1);
        while (fscanf(seeds, "%15s %d", what, &k) == 2) {
            if (!strcmp(what, "wet") && k < (int)W->numSectors) { W->aSectors[k].flags |= SITH_SECTOR_UNDERWATER; if (numDried < 64) dried[numDried++] = k; }
            else if (!strcmp(what, "dry") && k < (int)W->numSectors) { W->aSectors[k].flags &= ~SITH_SECTOR_UNDERWATER; if (numDried < 64) dried[numDried++] = k; }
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
                W->surfaces[k].pAdjoin->flags |= SITHSURF_ADJOIN_ALLOW_MOVEMENT;
                if (W->surfaces[k].pAdjoin->mirror) W->surfaces[k].pAdjoin->mirror->flags |= SITHSURF_ADJOIN_ALLOW_MOVEMENT;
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
        printf("survey: %d more places after the changes in %s\n", numNodes - before, seedPath);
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
