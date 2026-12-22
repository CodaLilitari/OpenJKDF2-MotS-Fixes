/* Two-player campaign pilot for agent builds. See docs/CAMPAIGN_PILOT.md.
 *
 * Each engine of a local co-op pair runs one pilot for its own player. It reads
 * the running game, follows a surveyed map and a short per-level plan, and acts
 * only through the agent's keyboard, mouse button and mouse motion events. It
 * never moves a player, changes health, touches objectives or ends a level.
 * The one exception is the logged weapon and ammunition allowance. */
#include "Main/stdAgentPilot.h"

#include <fcntl.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <unistd.h>

#include "SDL2_helper.h"

#include "Dss/sithMulti.h"
#include "Engine/sithCollision.h"
#include "Gameplay/jkCoop.h"
#include "Gameplay/sithInventory.h"
#include "Gameplay/sithPlayer.h"
#include "Gameplay/sithTime.h"
#include "Gui/jkGUIRend.h"
#include "Main/jkMain.h"
#include "Main/jkSmack.h"
#include "Main/stdAgent.h"
#include "Primitives/rdMatrix.h"
#include "Primitives/rdVector.h"
#include "World/jkPlayer.h"
#include "World/sithThing.h"
#include "World/sithWorld.h"
#include "jk.h"

static int mode = -1; /* 0 off, 1 survey, 2 play */
static const char* arg;

static void configure(void)
{
    const char* v = getenv("OPENJKDF2_PILOT");
    mode = 0;
    if (!stdAgent_IsActive() || !v) return;
    if (!strncmp(v, "survey:", 7)) { mode = 1; arg = v + 7; }
    else if (!strncmp(v, "play:", 5)) { mode = 2; arg = v + 5; }
}

int stdAgentPilot_IsActive(void) { if (mode < 0) configure(); return mode > 0; }

static int wantDraw(void)
{
    static int every = -1;
    static unsigned n;
    if (every < 0) { const char* e = getenv("OPENJKDF2_PILOT_DRAW"); every = e ? atoi(e) : 0; }
    return stdAgent_WantsFrame() || (every > 0 && ++n % every == 0);
}
int stdAgentPilot_SkipDraw(void) { return stdAgentPilot_IsActive() && !wantDraw(); }

/* ------------------------------------------------------------------ */

typedef struct SeatLink {
    volatile int32_t step, level, alive, beat, atSync, kills, deaths;
    volatile float x, y, z;
} SeatLink;
typedef struct PairLink { volatile uint32_t magic; SeatLink seat[2]; volatile int32_t spare[64]; } PairLink;

enum { V_GO, V_SECTOR, V_ITEM, V_USE, V_USETHING, V_BOARD, V_RIDE, V_KILL, V_WAIT, V_LOCK, V_UNLOCK, V_SYNC, V_UNTIL, V_END, V_AVOID, V_HOLD, V_FACE, V_SHOOT, V_JUMPTO, V_CLEAR, V_PRESS };
static const char* const VERBS[] = {"go", "sector", "item", "use", "usething", "board", "ride", "kill", "wait", "lock", "unlock", "sync", "until", "end", "avoid", "hold", "face", "shoot", "jumpto", "clear", "press", NULL};
enum { C_NONE, C_MOVER, C_GOAL, C_DEAD, C_GONE, C_INV, C_CEL, C_INSEC, C_MOVED, C_ABOVE, C_BELOW };

typedef struct Cond { int type, a, b; float f; } Cond;
typedef struct Step {
    int who; /* 0 both, 1 host, 2 client */
    int verb, a, b, once, on;
    float x, y, z, r, limit;
    Cond until;
    int tries;
    char text[120];
} Step;

typedef struct Skill { int fired; } Skill;

static PairLink* shared;
static SeatLink *mine, *other;
static int role; /* 0 host, 1 client */
static FILE *logFile, *keyFile;
static SithWorld* W;
static SithThing *me, *mate;
static uint32_t now;      /* game milliseconds */
static float yaw, pitch;  /* degrees, as JKL things write them */
static float speed2d;
static int onGround;
static SithThing* standing; /* thing underfoot */

static PilotNavHeader nav;
static PilotNode* nodes;
static PilotLink* links;
static int* linkStart;
#define NHASH (1 << 18)
static int *nhead, *nnext;

static Step steps[512];
static int numSteps, stepIdx;
static uint32_t stepSince, stepBudgetAt;
static char levelName[64];

static void logline(const char* fmt, ...)
{
    if (!logFile) return;
    va_list ap;
    va_start(ap, fmt);
    fprintf(logFile, "%.3f ", now / 1000.0);
    vfprintf(logFile, fmt, ap);
    va_end(ap);
    fputc('\n', logFile);
    fflush(logFile);
}

/* ---- keyboard and mouse ---- */

enum { K_W = 26, K_A = 4, K_S = 22, K_D = 7, K_X = 27, K_C = 6, K_SPACE = 44, K_SHIFT = 225, K_CTRL = 224, K_ENTER = 40, K_ESC = 41, K_CAPS = 57, K_F = 9 };
static uint8_t want[256], held[256];
static int wantFire, heldFire; /* bit 0 primary, bit 1 secondary */
static uint32_t lastRefresh;

static void key(int k) { want[k] = 1; }
static void journal(const char* what, int a, int b)
{
    if (keyFile) fprintf(keyFile, "%u %s %d %d\n", now, what, a, b);
}
static void push_inputs(void)
{
    const uint32_t t = SDL_GetTicks();
    const int refresh = t - lastRefresh > 500;
    if (refresh) lastRefresh = t;
    for (int k = 1; k < 256; ++k) {
        if (want[k] != held[k]) { stdAgent_PilotKey(k, want[k]); held[k] = want[k]; journal("key", k, want[k]); }
        else if (held[k] && refresh) stdAgent_PilotKey(k, 1);
    }
    for (int b = 0; b < 2; ++b) {
        int w = wantFire >> b & 1, h = heldFire >> b & 1;
        if (w != h) { stdAgent_PilotButton(b ? 3 : 1, w); journal("button", b ? 3 : 1, w); }
        else if (h && refresh) stdAgent_PilotButton(b ? 3 : 1, 1);
    }
    heldFire = wantFire;
    memset(want, 0, sizeof(want));
    wantFire = 0;
}

static float wrap(float a) { while (a > 180) a -= 360; while (a < -180) a += 360; return a; }

/* Turn with the mouse. Counts are whole numbers, like a real mouse. */
static float yawScale = 0.4f, pitchScale = 0.3f, maxTurn = 34;
static uint32_t lookFrame;
static float look(float toYaw, float toPitch)
{
    float dy = wrap(toYaw - yaw), dp = toPitch - pitch;
    if (lookFrame == now) return fabsf(dy);
    lookFrame = now;
    float cy = dy > maxTurn ? maxTurn : dy < -maxTurn ? -maxTurn : dy;
    float cp = dp > maxTurn ? maxTurn : dp < -maxTurn ? -maxTurn : dp;
    int mx = (int)lroundf(-cy / yawScale), my = (int)lroundf(-cp / pitchScale);
    if (mx || my) { stdAgent_PilotMouse(mx, my); journal("mouse", mx, my); }
    return fabsf(dy);
}

static float yaw_to(float x, float y) { return atan2f(-(x - me->position.x), y - me->position.y) * 57.29578f; }

/* ---- sensing ---- */

static int thing_id(const SithThing* t) { return t ? (int)(t - W->aThings) : -1; }
static int alive(const SithThing* t)
{
    return t && t->type && !(t->flags & (SITH_TF_DEAD | SITH_TF_DESTROYED | SITH_TF_DISABLED)) && t->actorParams.health > 0;
}
static int mover_moving(const SithThing* t) { return t->trackParams.flags != 0; }
static int mover_at(int id, int frame)
{
    if (id < 0 || id >= W->numThingsLoaded) return 0;
    const SithThing* t = &W->aThings[id];
    return t->moveType == SITH_MT_PATH && t->curframe == frame && !mover_moving(t);
}

static void find_mate(void)
{
    mate = NULL;
    for (int i = 0; i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; ++i) {
        SithPlayer* p = &jkPlayer_playerInfos[i];
        if (!(p->flags & 1) || p == sithPlayer_g_pLocalPlayer || !p->pLocalPlayer) continue;
        if (p->pLocalPlayer->type == SITH_THING_PLAYER) mate = p->pLocalPlayer;
    }
}

/* Read-only: the drawn pose of a level's goal bins. */
static int goal_done(int n) { return ((int)sithInventory_GetInventory(me, 100 + n) & GOAL_COMPLETE) != 0; }

static int cond_met(const Cond* c)
{
    const SithThing* t;
    switch (c->type) {
    case C_MOVER: return mover_at(c->a, c->b);
    case C_GOAL: return goal_done(c->a);
    case C_DEAD: t = &W->aThings[c->a]; return !t->type || (t->flags & (SITH_TF_DEAD | SITH_TF_DESTROYED | SITH_TF_DISABLED)) || (t->type == SITH_THING_ACTOR && t->actorParams.health <= 0) || t->type == SITH_THING_CORPSE;
    case C_GONE: t = &W->aThings[c->a]; return !t->type || (t->flags & (SITH_TF_DESTROYED | SITH_TF_DISABLED));
    case C_INV: return sithInventory_GetInventory(me, c->a) >= c->b;
    case C_CEL: return W->surfaces[c->a].surfaceInfo.face.wallCel == (uint32_t)c->b;
    case C_INSEC: return me->sector && (int)(me->sector - W->aSectors) == c->a;
    case C_MOVED: return W->aThings[c->a].curframe != c->b || mover_moving(&W->aThings[c->a]);
    case C_ABOVE: return me->position.z > c->f;
    case C_BELOW: return me->position.z < c->f;
    }
    return 0;
}

/* ---- the map ---- */

static unsigned nkey(int ix, int iy) { return ((unsigned)(ix * 73856093) ^ (unsigned)(iy * 19349663)) & (NHASH - 1); }

/* Specks of map the survey found inside furniture are no use as a location:
   from them hardly anywhere else can be walked to. */
static uint8_t* speck;
static void find_specks(void)
{
    enum { ENOUGH = 14 };
    free(speck); speck = calloc(nav.numNodes, 1);
    for (int i = 0; i < nav.numNodes; ++i) {
        int seen[ENOUGH], n = 1, h = 0;
        seen[0] = i;
        while (h < n && n < ENOUGH) {
            int a = seen[h++];
            for (int e = 0; e < 8 + linkStart[a + 1] - linkStart[a] && n < ENOUGH; ++e) {
                int m = e < 8 ? nodes[a].nbr[e] : links[linkStart[a] + e - 8].to, k = 0;
                if (m < 0) continue;
                while (k < n && seen[k] != m) ++k;
                if (k == n) seen[n++] = m;
            }
        }
        speck[i] = nodes[i].mover < 0 && n < ENOUGH;
    }
}

static uint8_t* avoidSec; /* sectors a plan rules out */
static uint8_t* locked;   /* movers that would not open */
static uint32_t* lockedAt;
static int numThingsAtLoad;

static int load_nav(const char* level)
{
    char path[512];
    free(nodes); free(links); free(linkStart); free(nnext); nodes = NULL; links = NULL; linkStart = NULL; nnext = NULL;
    snprintf(path, sizeof(path), "%s/nav/%s.nav", arg, level);
    FILE* f = fopen(path, "rb");
    if (!f) { logline("no map %s", path); return 0; }
    if (fread(&nav, sizeof(nav), 1, f) != 1 || memcmp(nav.magic, "JKN1", 4)) { fclose(f); return 0; }
    nodes = malloc(nav.numNodes * sizeof(*nodes));
    links = malloc((nav.numLinks + 1) * sizeof(*links));
    int ok = fread(nodes, sizeof(*nodes), nav.numNodes, f) == (size_t)nav.numNodes && fread(links, sizeof(*links), nav.numLinks, f) == (size_t)nav.numLinks;
    fclose(f);
    if (!ok) return 0;
    linkStart = calloc(nav.numNodes + 2, sizeof(int));
    for (int i = 0; i < nav.numLinks; ++i) ++linkStart[links[i].from + 1];
    for (int i = 0; i < nav.numNodes; ++i) linkStart[i + 1] += linkStart[i];
    if (!nhead) nhead = malloc(NHASH * sizeof(int));
    memset(nhead, 0xff, NHASH * sizeof(int));
    nnext = malloc(nav.numNodes * sizeof(int));
    for (int i = 0; i < nav.numNodes; ++i) { unsigned h = nkey(nodes[i].ix, nodes[i].iy); nnext[i] = nhead[h]; nhead[h] = i; }
    find_specks();
    /* Sectors the level's own scripts make deadly to stand in. */
    snprintf(path, sizeof(path), "%s/nav/%s.avoid", arg, level);
    if ((f = fopen(path, "r"))) {
        int k;
        while (fscanf(f, "%d", &k) == 1) if (k >= 0 && k < (int)W->numSectors) avoidSec[k] = 2;
        fclose(f);
    }
    return 1;
}

/* Closest node to a point: same height first, then anything near. */
static int nearest_node(const rdVector3* p, int moverId, int frame, float maxd)
{
    const float gx = nodes[0].p.x - nodes[0].ix * PILOT_GRID, gy = nodes[0].p.y - nodes[0].iy * PILOT_GRID;
    int cx = (int)lroundf((p->x - gx) / PILOT_GRID), cy = (int)lroundf((p->y - gy) / PILOT_GRID), best = -1;
    int span = (int)ceilf(maxd / PILOT_GRID);
    float bd = 1e9f;
    for (int ax = -span; ax <= span; ++ax) for (int ay = -span; ay <= span; ++ay)
        for (int i = nhead[nkey(cx + ax, cy + ay)]; i >= 0; i = nnext[i]) {
            const PilotNode* n = &nodes[i];
            if (n->ix != cx + ax || n->iy != cy + ay) continue;
            if (moverId >= 0 ? (n->mover != moverId || n->frame != frame) : n->mover >= 0) continue;
            float dz = fabsf(n->p.z - p->z);
            if (moverId < 0 && dz > 0.35f) continue;
            float d = hypotf(n->p.x - p->x, n->p.y - p->y) + (moverId >= 0 ? 0 : dz * 3) + (speck[i] ? 0.6f : 0);
            if (d < bd) { bd = d; best = i; }
        }
    return best;
}

static int here(void)
{
    if (standing && standing->moveType == SITH_MT_PATH) {
        int n = nearest_node(&me->position, thing_id(standing), standing->curframe, 0.25f);
        if (n >= 0 && !mover_moving(standing)) return n;
    }
    int span = -1;
    for (float r = 0.1f; r <= 0.41f && span < 0; r *= 2) span = nearest_node(&me->position, -1, 0, r);
    return span;
}

/* Movers in the way right now, marked on the nodes they cover. */
static uint32_t* coverStamp; static int16_t* coverBy; static uint32_t coverNow;
static void mark_movers(void)
{
    static int cap;
    if (cap < nav.numNodes) {
        cap = nav.numNodes;
        coverStamp = realloc(coverStamp, cap * sizeof(*coverStamp));
        coverBy = realloc(coverBy, cap * sizeof(*coverBy));
        memset(coverStamp, 0, cap * sizeof(*coverStamp));
        coverNow = 0;
    }
    ++coverNow;
    const float gx = nodes[0].p.x - nodes[0].ix * PILOT_GRID, gy = nodes[0].p.y - nodes[0].iy * PILOT_GRID;
    for (int t = 0; t < numThingsAtLoad; ++t) {
        SithThing* m = &W->aThings[t];
        if (!m->type || m->moveType != SITH_MT_PATH || m->collide != SITH_COLLIDE_FACE || (m->flags & (SITH_TF_DISABLED | SITH_TF_DESTROYED))) continue;
        if (m->renderData.type != RD_THING_MODEL3 || !m->renderData.model3) continue;
        const rdModel3* mdl = m->renderData.model3;
        rdVector3 lo = {1e9f, 1e9f, 1e9f}, hi = {-1e9f, -1e9f, -1e9f};
        const rdGeoset* g = &mdl->aGeos[0];
        for (uint32_t k = 0; k < g->numMeshes; ++k) for (uint32_t v = 0; v < g->aMeshes[k].numVertices; ++v) {
            const rdVector3* q = &g->aMeshes[k].aVertices[v];
            if (q->x < lo.x) lo.x = q->x; if (q->x > hi.x) hi.x = q->x;
            if (q->y < lo.y) lo.y = q->y; if (q->y > hi.y) hi.y = q->y;
            if (q->z < lo.z) lo.z = q->z; if (q->z > hi.z) hi.z = q->z;
        }
        if (lo.x > hi.x) continue;
        const float R = nav.radius * 0.9f;
        float rad = mdl->radius + 0.1f;
        if (rad > 5) rad = 5;
        int cx = (int)lroundf((m->position.x - gx) / PILOT_GRID), cy = (int)lroundf((m->position.y - gy) / PILOT_GRID), span = (int)(rad / PILOT_GRID) + 1;
        for (int ax = -span; ax <= span; ++ax) for (int ay = -span; ay <= span; ++ay)
            for (int i = nhead[nkey(cx + ax, cy + ay)]; i >= 0; i = nnext[i]) {
                if (nodes[i].ix != cx + ax || nodes[i].iy != cy + ay || nodes[i].mover == t) continue;
                rdVector3 d; rdVector_Sub3(&d, &nodes[i].p, &m->position);
                float lx = rdVector_Dot3(&d, &m->orient.rvec), ly = rdVector_Dot3(&d, &m->orient.lvec), lz = rdVector_Dot3(&d, &m->orient.uvec);
                if (lx < lo.x - R || lx > hi.x + R || ly < lo.y - R || ly > hi.y + R || lz < lo.z - R || lz > hi.z + R) continue;
                coverStamp[i] = coverNow; coverBy[i] = (int16_t)t;
            }
    }
}

/* ---- path search ---- */

static float* gCost; static int *cameFrom, *cameLink; static uint32_t *openStamp, *goalStamp; static uint32_t searchNow;
typedef struct { float f; int n; } HeapItem;
static HeapItem* heap; static int heapN, heapCap;
static void heap_push(float f, int n)
{
    if (heapN == heapCap) { heapCap = heapCap ? heapCap * 2 : 65536; heap = realloc(heap, heapCap * sizeof(*heap)); }
    int i = heapN++;
    while (i > 0 && heap[(i - 1) / 2].f > f) { heap[i] = heap[(i - 1) / 2]; i = (i - 1) / 2; }
    heap[i].f = f; heap[i].n = n;
}
static int heap_pop(float* f)
{
    int n = heap[0].n; *f = heap[0].f;
    HeapItem last = heap[--heapN];
    int i = 0;
    for (;;) {
        int c = 2 * i + 1;
        if (c >= heapN) break;
        if (c + 1 < heapN && heap[c + 1].f < heap[c].f) ++c;
        if (heap[c].f >= last.f) break;
        heap[i] = heap[c]; i = c;
    }
    heap[i] = last;
    return n;
}

static void ready_search(void)
{
    static int cap;
    if (cap < nav.numNodes) {
        cap = nav.numNodes;
        gCost = realloc(gCost, cap * sizeof(*gCost)); cameFrom = realloc(cameFrom, cap * sizeof(int)); cameLink = realloc(cameLink, cap * sizeof(int));
        openStamp = realloc(openStamp, cap * sizeof(*openStamp)); goalStamp = realloc(goalStamp, cap * sizeof(*goalStamp));
        memset(openStamp, 0, cap * sizeof(*openStamp)); memset(goalStamp, 0, cap * sizeof(*goalStamp));
        searchNow = 0;
    }
    ++searchNow;
}

/* Links that failed in practice cost more the next time. */
static uint8_t* linkFails;
static int assumeMover = -1, assumeFrame; /* a lift we intend to wait for */

static int path[60000], pathLink[60000], pathN;
static float pathCost;

/* A* to any node stamped as a goal. Returns 1 and fills path[]. */
static int find_path(int start, const rdVector3* target, float slack, float maxCost)
{
    pathN = 0;
    if (start < 0) return 0;
    mark_movers();
    heapN = 0;
    gCost[start] = 0; cameFrom[start] = -1; cameLink[start] = -1; openStamp[start] = searchNow;
    heap_push(0, start);
    int goal = -1;
    static uint32_t* closed; static int closedCap; static uint32_t closedNow;
    if (closedCap < nav.numNodes) { closedCap = nav.numNodes; closed = realloc(closed, closedCap * sizeof(*closed)); memset(closed, 0, closedCap * sizeof(*closed)); closedNow = 0; }
    ++closedNow;
    while (heapN) {
        float f; int n = heap_pop(&f);
        if (closed[n] == closedNow) continue;
        closed[n] = closedNow;
        if (goalStamp[n] == searchNow) { goal = n; break; }
        if (gCost[n] > maxCost) break;
        const PilotNode* a = &nodes[n];
        const int isWater = a->flags & PILOT_NODE_WATER;
        for (int e = 0; e < (isWater ? 6 : 8) + linkStart[n + 1] - linkStart[n]; ++e) {
            int m, li = -1; float c;
            if (e < (isWater ? 6 : 8)) {
                m = a->nbr[e];
                if (m < 0) continue;
                rdVector3 d; rdVector_Sub3(&d, &nodes[m].p, &a->p);
                c = rdVector_Len3(&d) / (isWater ? 0.75f : (nodes[m].flags & PILOT_NODE_CROUCH) ? 0.35f : 1.15f);
                if (nodes[m].ledge) c += 0.012f;
                if (nodes[m].wall) c += 0.012f;
                if (nodes[m].flags & PILOT_NODE_NEARDEATH) c += 0.05f;
            } else {
                li = linkStart[n] + e - (isWater ? 6 : 8);
                const PilotLink* l = &links[li];
                m = l->to;
                c = l->cost + linkFails[li] * 4.0f;
                if (linkFails[li] > 4) continue;
                if (l->harm > 0 && me->actorParams.health < l->harm + 15) c += 6;
            }
            if (closed[m] == closedNow) continue;
            const PilotNode* b = &nodes[m];
            if (avoidSec[b->sec]) continue;
            if (b->mover >= 0) {
                /* Riders only step on when the lift is where this node says. */
                if (!(b->mover == assumeMover && b->frame == assumeFrame) && !mover_at(b->mover, b->frame)) continue;
            }
            if (coverStamp[m] == coverNow) {
                if (locked[coverBy[m]]) continue;
                c += coverStamp[n] == coverNow ? 0.05f : 2.5f;
            }
            float g = gCost[n] + c;
            if (openStamp[m] == searchNow && g >= gCost[m]) continue;
            openStamp[m] = searchNow; gCost[m] = g; cameFrom[m] = n; cameLink[m] = li;
            float h = 0;
            if (target) {
                rdVector3 d; rdVector_Sub3(&d, target, &b->p);
                h = (rdVector_Len3(&d) - slack) / 1.3f;
                if (h < 0) h = 0;
            }
            heap_push(g + h, m);
        }
    }
    if (goal < 0) return 0;
    pathCost = gCost[goal];
    int count = 0;
    for (int n = goal; n >= 0; n = cameFrom[n]) ++count;
    if (count > (int)(sizeof(path) / sizeof(path[0]))) return 0;
    pathN = count;
    for (int n = goal; n >= 0; n = cameFrom[n]) { path[--count] = n; pathLink[count] = cameLink[n]; }
    return 1;
}

/* ---- goals for each kind of step ---- */

typedef struct Aim { int node; rdVector3 at; } Aim;
static Aim aims[96]; static int numAims;

/* What pressing Use from this spot at this point would touch first. */
static int use_hits(const rdVector3* from, SithSector* s, const rdVector3* at, int surf, int thing)
{
    rdVector3 eye = *from, d;
    rdVector_Add3Acc(&eye, &me->actorParams.eyeOffset);
    SithSector* es = sithCollision_FindSectorInRadius(s, from, &eye, 0.0);
    if (!es) return 0;
    rdVector_Sub3(&d, at, &eye);
    float len = rdVector_Normalize3Acc(&d);
    if (len > me->moveSize + 0.1f + 0.02f) return 0;
    int hit = 0;
    sithCollision_SearchForCollisions(es, me, &eye, &d, me->moveSize + 0.1f, 0.025f, RAYCAST_2);
    for (SithCollision* c = sithCollision_PopStack(); c; c = sithCollision_PopStack()) {
        if (c->type & SITHCOLLISION_WORLD) {
            if (c->surface == &W->surfaces[surf >= 0 ? surf : 0] && surf >= 0) { hit = 1; break; }
            if (c->surface->flags & SITH_SURFACE_COG_LINKED) break;
        } else if (c->type & SITHCOLLISION_THING) {
            if (thing >= 0 && c->pThingCollided == &W->aThings[thing]) { hit = 1; break; }
            if (c->pThingCollided->type != SITH_THING_ITEM && c->pThingCollided->type != SITH_THING_WEAPON && (c->pThingCollided->flags & SITH_TF_CAPTURED)) break;
        }
    }
    sithCollision_DecreaseStackLevel();
    return hit;
}

static void surface_middle(int s, rdVector3* c)
{
    const rdFace* f = &W->surfaces[s].surfaceInfo.face;
    rdVector_Zero3(c);
    for (uint32_t i = 0; i < f->numVertices; ++i) rdVector_Add3Acc(c, &W->aVertices[f->vertexPosIdx[i]]);
    rdVector_Scale3Acc(c, 1.0f / f->numVertices);
}

static int aim_order(const void* a, const void* b) { (void)a; (void)b; return 0; }

/* Spots from which Use reaches a surface or a thing. */
static void find_use_spots(int surf, int thing, int on)
{
    numAims = 0;
    rdVector3 pts[9]; int np = 0;
    if (surf >= 0) {
        rdVector3 c; surface_middle(surf, &c);
        pts[np++] = c;
        const rdFace* f = &W->surfaces[surf].surfaceInfo.face;
        for (uint32_t i = 0; i < f->numVertices && np < 9; ++i) {
            const rdVector3* v = &W->aVertices[f->vertexPosIdx[i]];
            rdVector3 q = {c.x + (v->x - c.x) * 0.6f, c.y + (v->y - c.y) * 0.6f, c.z + (v->z - c.z) * 0.6f};
            pts[np++] = q;
        }
    } else pts[np++] = W->aThings[thing].position;
    const float gx = nodes[0].p.x - nodes[0].ix * PILOT_GRID, gy = nodes[0].p.y - nodes[0].iy * PILOT_GRID;
    float reach = thing >= 0 && W->aThings[thing].renderData.type == RD_THING_MODEL3 && W->aThings[thing].renderData.model3 ? W->aThings[thing].renderData.model3->radius : 0;
    if (reach > 1.2f) reach = 1.2f;
    int span = (int)((0.22f + reach) / PILOT_GRID) + 1;
    for (int k = 0; k < np && numAims < 90; ++k) {
        int cx = (int)lroundf((pts[k].x - gx) / PILOT_GRID), cy = (int)lroundf((pts[k].y - gy) / PILOT_GRID);
        for (int ax = -span; ax <= span; ++ax) for (int ay = -span; ay <= span; ++ay)
            for (int i = nhead[nkey(cx + ax, cy + ay)]; i >= 0 && numAims < 90; i = nnext[i]) {
                const PilotNode* n = &nodes[i];
                if (n->ix != cx + ax || n->iy != cy + ay || fabsf(n->p.z - pts[k].z) > 0.4f + reach) continue;
                if (n->mover >= 0 && !mover_at(n->mover, n->frame)) continue;
                if (on >= 0 && n->mover != on) continue;
                int dup = 0;
                for (int j = 0; j < numAims; ++j) if (aims[j].node == i) dup = 1;
                if (dup) continue;
                rdVector3 at = pts[k];
                if (thing >= 0) { /* aim along the line to its middle, stopping within reach */
                    rdVector3 d; rdVector_Sub3(&d, &at, &n->p);
                    float len = rdVector_Normalize3Acc(&d);
                    float go = len < 0.15f ? len : 0.15f;
                    at = n->p; rdVector_ScaleAdd3Acc(&at, &d, go);
                }
                if (!use_hits(&n->p, &W->aSectors[n->sec], &at, surf, thing)) continue;
                aims[numAims].node = i; aims[numAims++].at = at;
            }
    }
}

static rdVector3 goalPoint; static float goalSlack;

static void stamp_goal(int n) { goalStamp[n] = searchNow; }

static int stamp_near(const rdVector3* p, float r, float dz)
{
    const float gx = nodes[0].p.x - nodes[0].ix * PILOT_GRID, gy = nodes[0].p.y - nodes[0].iy * PILOT_GRID;
    int cx = (int)lroundf((p->x - gx) / PILOT_GRID), cy = (int)lroundf((p->y - gy) / PILOT_GRID), span = (int)ceilf(r / PILOT_GRID), c = 0;
    for (int ax = -span; ax <= span; ++ax) for (int ay = -span; ay <= span; ++ay)
        for (int i = nhead[nkey(cx + ax, cy + ay)]; i >= 0; i = nnext[i]) {
            const PilotNode* n = &nodes[i];
            if (n->ix != cx + ax || n->iy != cy + ay || fabsf(n->p.z - p->z) > dz) continue;
            if (hypotf(n->p.x - p->x, n->p.y - p->y) > r + 0.001f) continue;
            stamp_goal(i); ++c;
        }
    return c;
}

static int assumeForStep(const Step* s) { return s->verb == V_BOARD; }

/* Mark every node that would satisfy a step. 0 when the step needs no walking. */
static int stamp_step(const Step* s)
{
    ready_search();
    goalSlack = 0.3f;
    switch (s->verb) {
    case V_GO: case V_HOLD: case V_FACE: case V_SHOOT: case V_JUMPTO: {
        goalPoint.x = s->x; goalPoint.y = s->y; goalPoint.z = s->z;
        float r = s->r > 0 ? s->r : 0.08f;
        int c = 0;
        for (float dz = 0.16f; !c && dz < 0.5f; dz += 0.12f) c = stamp_near(&goalPoint, r, dz);
        for (float g = r * 2; !c && g < 0.6f; g += 0.1f) c = stamp_near(&goalPoint, g, 0.35f);
        goalSlack = r + 0.3f;
        return c;
    }
    case V_SECTOR: {
        int c = 0; goalSlack = 0;
        rdVector_Zero3(&goalPoint);
        for (int i = 0; i < nav.numNodes; ++i) if (nodes[i].sec == s->a && (nodes[i].mover < 0 || mover_at(nodes[i].mover, nodes[i].frame))) { stamp_goal(i); if (!c++) goalPoint = nodes[i].p; }
        goalSlack = 3;
        return c;
    }
    case V_ITEM: {
        goalPoint = W->aThings[s->a].position;
        goalPoint.z += nav.standHeight - 0.03f;
        goalSlack = 0.5f;
        int c = 0;
        for (float r = 0.08f; !c && r < 0.4f; r += 0.06f) c = stamp_near(&goalPoint, r, 0.22f);
        return c;
    }
    case V_USE: case V_USETHING:
        find_use_spots(s->verb == V_USE ? s->a : -1, s->verb == V_USETHING ? s->a : -1, s->on);
        for (int i = 0; i < numAims; ++i) stamp_goal(aims[i].node);
        if (s->verb == V_USE) surface_middle(s->a, &goalPoint); else goalPoint = W->aThings[s->a].position;
        goalSlack = 1.6f;
        return numAims;
    case V_BOARD: {
        int c = 0; rdVector_Zero3(&goalPoint);
        for (int i = 0; i < nav.numNodes; ++i) if (nodes[i].mover == s->a && nodes[i].frame == s->b) { stamp_goal(i); rdVector_Add3Acc(&goalPoint, &nodes[i].p); ++c; }
        if (c) rdVector_Scale3Acc(&goalPoint, 1.0f / c);
        goalSlack = 1.6f;
        return c;
    }
    case V_KILL:
        goalPoint = W->aThings[s->a].position; goalSlack = 2.2f;
        return stamp_near(&goalPoint, 1.8f, 0.9f);
    }
    return 0;
}

static int step_needs_walk(const Step* s)
{
    switch (s->verb) { case V_GO: case V_SECTOR: case V_ITEM: case V_USE: case V_USETHING: case V_BOARD: case V_KILL: case V_HOLD: case V_FACE: case V_SHOOT: case V_JUMPTO: return 1; }
    return 0;
}

static int step_done(const Step* s)
{
    if (s->until.type && s->verb != V_UNTIL) return cond_met(&s->until);
    if (s->verb == V_ITEM) { Cond c = {C_GONE, s->a}; return cond_met(&c); }
    if (s->verb == V_KILL) { Cond c = {C_DEAD, s->a}; return cond_met(&c); }
    return 0;
}

static int reachable(const Step* s, int from)
{
    if (!step_needs_walk(s)) return 1;
    if (!stamp_step(s)) return 0;
    if (assumeForStep(s)) { assumeMover = s->a; assumeFrame = s->b; }
    int ok = find_path(from, &goalPoint, goalSlack, 1e9f);
    assumeMover = -1;
    return ok;
}

/* ---- walking ---- */

static int pathAt;            /* last path node passed */
static uint32_t pathSince, progressAt; static float progressBest;
static int linkState; static uint32_t linkSince; static int linkAir, linkHopped;
static uint32_t doorUse[4096]; static int doorTries[4096]; static int blockedDoor = -1; static uint32_t doorSince;
static uint32_t replanAt;
static const char* moveNote = "";

static void forget_path(void) { pathN = 0; pathAt = 0; linkState = 0; }

/* Hold the direction keys that best move us toward a heading. */
static void walk_toward(float heading, int run)
{
    float rel = wrap(heading - yaw) * 0.0174532925f;
    float f = cosf(rel), l = sinf(rel); /* l > 0 is left */
    if (f > 0.38f) key(K_W); else if (f < -0.38f) key(K_S);
    if (l > 0.38f) key(K_A); else if (l < -0.38f) key(K_D);
    if (run) key(K_SHIFT);
}

static int fighting; /* aim belongs to combat this frame */

static void steer(float x, float y, int run)
{
    float h = yaw_to(x, y);
    if (!fighting) {
        float off = look(h, 0);
        if (off > 50) return; /* turn first */
    }
    walk_toward(h, run);
}

static float dist2(float x, float y) { return hypotf(x - me->position.x, y - me->position.y); }

/* Creep onto a spot and stop there. */
static int settle(float x, float y, float tol)
{
    float d = dist2(x, y);
    if (d <= tol) return speed2d < 0.06f;
    float brake = speed2d * 0.11f;
    if (d > brake + tol * 0.5f) {
        if (!fighting && look(yaw_to(x, y), 0) > 25) return 0;
        walk_toward(yaw_to(x, y), d > 0.45f);
        if (d < 0.12f) key(K_CAPS);
    }
    return 0;
}

/* Returns the mover standing between us and a point, or -1. */
static int mover_between(const rdVector3* q)
{
    rdVector3 d; rdVector_Sub3(&d, q, &me->position); d.z = 0;
    float len = rdVector_Normalize3Acc(&d);
    if (len < 0.001f) return -1;
    float reach = len < 0.25f ? 0.25f : len;
    if (pilot_sweep(me->sector, &me->position, &d, reach, me->moveSize) < reach - 0.001f && pilot_hitThing && pilot_hitThing->moveType == SITH_MT_PATH && pilot_hitThing != standing)
        return thing_id(pilot_hitThing);
    return -1;
}

static void press_use(void) { key(K_SPACE); }

/* 1 while dealing with a door. */
static int handle_door(int m, const rdVector3* beyond)
{
    SithThing* t = &W->aThings[m];
    moveNote = "door";
    if (blockedDoor != m) { blockedDoor = m; doorSince = now; doorTries[m & 4095] = 0; }
    if (mover_moving(t)) { if (now - doorSince > 9000) { doorSince = now; ++doorTries[m & 4095]; } return 1; }
    if (now - doorUse[m & 4095] < 900) return 1;
    rdVector3 at = *beyond;
    float h = yaw_to(at.x, at.y);
    if (look(h, 0) > 6) return 1;
    if (doorTries[m & 4095] >= 4) {
        logline("door %d will not open", m);
        locked[m] = 1; lockedAt[m] = now; blockedDoor = -1; forget_path();
        return 1;
    }
    /* Get close enough to touch it. */
    if (pilot_sweep(me->sector, &me->position, &me->orient.lvec, 0.09f, me->moveSize * 0.9f) >= 0.089f) { key(K_W); }
    press_use();
    if (held[K_SPACE]) { want[K_SPACE] = 0; doorUse[m & 4095] = now; ++doorTries[m & 4095]; }
    return 1;
}

/* Follow path[]. Returns 1 on arrival, 0 on the way, -1 to plan again. */
static int follow(void)
{
    if (!pathN) return -1;
    const int last = pathN - 1;
    moveNote = "walk";
    if (me->sector->flags & SITH_SECTOR_UNDERWATER) {
        /* Swim: face the next few nodes and hold forward. */
        moveNote = "swim";
        int near = pathAt; float bd = 1e9f;
        for (int i = pathAt; i <= last && i < pathAt + 14; ++i) {
            rdVector3 d; rdVector_Sub3(&d, &nodes[path[i]].p, &me->position);
            float l = rdVector_Len3(&d);
            if (l < bd) { bd = l; near = i; }
        }
        pathAt = near;
        if (near == last && bd < 0.14f) return 1;
        if (bd > 0.8f) return -1;
        int to = near + 1 <= last ? near + 1 : last;
        for (int i = near + 1; i <= last && i <= near + 3; ++i) { if (pathLink[i] >= 0) { to = i; break; } to = i; }
        const PilotLink* l = to <= last && pathLink[to] >= 0 ? &links[pathLink[to]] : NULL;
        rdVector3 q = nodes[path[to]].p;
        if (l && l->type == PILOT_LINK_EXITWATER) {
            look(l->yaw, 0); key(K_W); key(K_SHIFT);
            if (now / 100 % 2) key(K_X);
            return 0;
        }
        float dx = q.x - me->position.x, dy = q.y - me->position.y, dz = q.z - me->position.z, h = hypotf(dx, dy);
        if (h > 0.05f) look(yaw_to(q.x, q.y), atan2f(dz, h) * 57.29578f); else look(yaw, dz > 0 ? 70 : -70);
        key(K_W); key(K_SHIFT);
        if (dz > 0.07f) key(K_X); else if (dz < -0.07f) key(K_C);
        return 0;
    }

    if (linkState) { /* on a drop, jump or climb */
        const PilotLink* l = &links[pathLink[pathAt + 1]];
        const PilotNode* a = &nodes[l->from];
        const float r = l->yaw * 0.0174532925f, dx = -sinf(r), dy = cosf(r);
        moveNote = l->type == PILOT_LINK_DROP ? "drop" : l->type == PILOT_LINK_CLIMB ? "climb" : "jump";
        fighting = 0;
        if (linkState == 1) {
            if (nodes[l->to].mover >= 0 && !mover_at(nodes[l->to].mover, nodes[l->to].frame)) { linkSince = now; return 0; }
            float sx = a->p.x - dx * l->runway, sy = a->p.y - dy * l->runway;
            if (now - linkSince > 5000) { linkFails[pathLink[pathAt + 1]]++; return -1; }
            if (!settle(sx, sy, 0.035f)) return 0;
            linkState = 2; linkSince = now;
        }
        if (linkState == 2) {
            if (dist2(a->p.x - dx * l->runway, a->p.y - dy * l->runway) > 0.07f) { linkState = 1; return 0; }
            if (look(l->yaw, 0) > 0.6f) { if (now - linkSince > 1500) return -1; return 0; }
            linkState = 3; linkSince = now; linkAir = linkHopped = 0;
        }
        look(l->yaw, 0);
        key(K_W);
        if (l->forward > 1.5f) key(K_SHIFT);
        if (l->type != PILOT_LINK_DROP && !linkHopped && (me->position.x - a->p.x) * dx + (me->position.y - a->p.y) * dy >= -0.012f - speed2d * 0.02f) key(K_X);
        if (!onGround) { linkAir = 1; linkHopped = 1; }
        if (linkAir && (onGround || (me->sector->flags & SITH_SECTOR_UNDERWATER))) {
            linkState = 0; memset(want, 0, sizeof(want));
            float miss = hypotf(me->position.x - l->land.x, me->position.y - l->land.y);
            if (miss > 0.35f || fabsf(me->position.z - l->land.z) > 0.2f) {
                logline("missed %s to %.2f %.2f %.2f by %.2f", moveNote, l->land.x, l->land.y, l->land.z, miss);
                linkFails[pathLink[pathAt + 1]]++;
                return -1;
            }
            ++pathAt;
            if (pathAt == last) return 1;
            return 0;
        }
        if (now - linkSince > 3200) { linkFails[pathLink[pathAt + 1]]++; return -1; }
        return 0;
    }

    /* Where along the path are we? */
    int segEnd = pathAt;
    while (segEnd < last && pathLink[segEnd + 1] < 0) ++segEnd;
    float bd = 1e9f; int near = pathAt;
    for (int i = pathAt; i <= segEnd && i < pathAt + 60; ++i) {
        float d = dist2(nodes[path[i]].p.x, nodes[path[i]].p.y) + fabsf(nodes[path[i]].p.z - me->position.z) * 1.5f;
        if (d < bd - 0.001f) { bd = d; near = i; }
    }
    if (bd > 0.5f) return -1;
    pathAt = near;
    if (near == last && bd < 0.07f) return 1;
    if (near == segEnd && segEnd < last) {
        const PilotLink* l = &links[pathLink[segEnd + 1]];
        const PilotNode* b = &nodes[l->to];
        if (l->type == PILOT_LINK_DOCK || l->type == PILOT_LINK_ENTERWATER) {
            if (b->mover >= 0 && !mover_at(b->mover, b->frame)) { moveNote = "wait lift"; return 0; }
            if (nodes[l->from].mover >= 0 && !mover_at(nodes[l->from].mover, nodes[l->from].frame)) { moveNote = "wait lift"; return 0; }
            float x = b->p.x, y = b->p.y;
            if (l->type == PILOT_LINK_ENTERWATER) { x = l->land.x; y = l->land.y; }
            if (dist2(x, y) < 0.06f && fabsf(b->p.z - me->position.z) < 0.15f) { ++pathAt; return pathAt == last; }
            steer(x, y, l->type == PILOT_LINK_ENTERWATER);
            return 0;
        }
        linkState = 1; linkSince = now;
        return 0;
    }

    /* Look ahead as far as the floor allows. */
    static const int TRY[] = {40, 26, 17, 11, 7, 4, 2, 1};
    int to = near + 1 <= segEnd ? near + 1 : segEnd; float tz;
    static int cacheTo = -1; static uint32_t cacheAt;
    int crouch = (nodes[path[near]].flags | nodes[path[to]].flags) & PILOT_NODE_CROUCH;
    if (cacheTo > near && cacheTo <= segEnd && now - cacheAt < 120) to = cacheTo;
    else {
        int found = 0;
        for (int k = 0; k < 8 && !found; ++k) {
            int i = near + TRY[k];
            if (i > segEnd) { if (k == 7 || near + TRY[k + 1] < segEnd) i = segEnd; else continue; }
            if (i <= near) continue;
            if (crouch && i > near + 2) continue;
            if (pilot_walk_line(&me->position, me->sector, nodes[path[i]].p.x, nodes[path[i]].p.y, crouch != 0, &tz) && fabsf(tz - nodes[path[i]].p.z) < 0.08f) { to = i; found = 1; }
        }
        if (!found) {
            int m = mover_between(&nodes[path[to]].p);
            if (m < 0 && to + 3 <= segEnd) m = mover_between(&nodes[path[to + 3]].p);
            if (m >= 0) return handle_door(m, &nodes[path[to]].p) ? 0 : -1;
        }
        cacheTo = to; cacheAt = now;
    }
    blockedDoor = -1;
    const PilotNode* t = &nodes[path[to]];
    float left = dist2(t->p.x, t->p.y);
    int stopAhead = to == segEnd && left < 0.3f;
    if (crouch) key(K_C);
    if (stopAhead && segEnd < last) {
        const PilotLink* l = &links[pathLink[segEnd + 1]];
        if (l->type != PILOT_LINK_DOCK && l->type != PILOT_LINK_ENTERWATER) { linkState = 1; linkSince = now; pathAt = segEnd; return 0; }
    }
    if (to == last && left < 0.12f) { if (settle(t->p.x, t->p.y, 0.05f)) return 1; return left < 0.05f; }
    int tight = nodes[path[near]].ledge && left < 0.22f;
    steer(t->p.x, t->p.y, !stopAhead && !tight && !crouch);
    return 0;
}

/* Watch for no progress and shake loose. */
static int stuckLevel; static rdVector3 stuckAt; static uint32_t stuckSince;
static int unstick(void)
{
    rdVector3 d; rdVector_Sub3(&d, &me->position, &stuckAt);
    if (rdVector_Len3(&d) > 0.12f) { stuckAt = me->position; stuckSince = now; stuckLevel = 0; return 0; }
    uint32_t t = now - stuckSince;
    if (t < 1400) return 0;
    if (t > 5200) { stuckSince = now; ++stuckLevel; logline("stuck at %.3f %.3f %.3f sector %d (%s)", me->position.x, me->position.y, me->position.z, (int)(me->sector - W->aSectors), moveNote); forget_path(); return 1; }
    uint32_t p = (t / 350 + role) % 6;
    if (p == 0) { key(K_X); key(K_W); } else if (p == 1) key(K_A); else if (p == 2) key(K_D); else if (p == 3) key(K_S); else if (p == 4) { key(K_W); key(K_X); } else return 0;
    return 1;
}

/* ---- combat ---- */

static int foe = -1; static uint32_t foeSince, foeHpAt, lastShot, ignoreUntil[4096]; static float foeHp;
static uint32_t scanAt; static int foeSeen; static uint32_t foeSeenAt;

static int hostile(const SithThing* t)
{
    if (t->type != SITH_THING_ACTOR || !alive(t) || !t->actorParams.pWeaponTemplate) return 0;
#ifdef SITH_DEBUG_STRUCT_NAMES
    if (!strncasecmp(t->aName, "max", 3) || !strncasecmp(t->aName, "jan", 3) || !strncasecmp(t->aName, "8t88", 4)) return 0;
#endif
    return 1;
}

static int clear_shot(const SithThing* t)
{
    return sithCollision_HasLOS(me, (SithThing*)t, 1);
}

static void pick_foe(void)
{
    if (now - scanAt < 160 && foe >= 0) return;
    scanAt = now;
    int best = -1; float bs = 1e9f;
    for (int i = 0; i < W->numThings + 1; ++i) {
        SithThing* t = &W->aThings[i];
        if (!hostile(t) || !t->sector) continue;
        if (ignoreUntil[i & 4095] > now) continue;
        rdVector3 d; rdVector_Sub3(&d, &t->position, &me->position);
        float r = rdVector_Len3(&d);
        if (r > 7.5f) continue;
        float s = r + fabsf(wrap(yaw_to(t->position.x, t->position.y) - yaw)) * 0.008f - (i == foe ? 0.8f : 0);
        if (s >= bs) continue;
        if (!clear_shot(t)) continue;
        bs = s; best = i;
    }
    if (best != foe) { foe = best; foeSince = now; foeHpAt = now; foeHp = best >= 0 ? W->aThings[best].actorParams.health : 0; }
}

static int weapon_now(void) { return sithInventory_GetCurrentWeapon(me); }
static uint32_t switchAt;
static int use_weapon(int bin)
{
    static const int KEYS[] = {39, 30, 31, 32, 33, 34, 35, 36, 37, 38}; /* digits 0-9 */
    if (weapon_now() == bin) return now - switchAt > 450;
    if (now - switchAt > 900) { key(KEYS[bin % 10]); if (held[KEYS[bin % 10]]) { want[KEYS[bin % 10]] = 0; switchAt = now; } }
    return 0;
}

static float have(int bin) { return sithInventory_GetInventory(me, bin); }

/* Aim and shoot. Returns 1 while a fight should hold us in place. */
static int combat(void)
{
    pick_foe();
    fighting = 0;
    if (foe < 0) return 0;
    SithThing* t = &W->aThings[foe];
    if (!hostile(t)) { foe = -1; return 0; }
    if (t->actorParams.health < foeHp - 0.01f) { foeHp = t->actorParams.health; foeHpAt = now; }
    else if (now - foeHpAt > 4500) { ignoreUntil[foe & 4095] = now + 5000; foe = -1; return 0; }
    fighting = 1;
    rdVector3 d; rdVector_Sub3(&d, &t->position, &me->position);
    float r = rdVector_Len3(&d);
    int heavy = have(SITHBIN_CONCUSSION_RIFLE) > 0 && have(SITHBIN_POWER) >= 8;
    int bin = heavy ? SITHBIN_CONCUSSION_RIFLE : have(SITHBIN_STORMTROOPER_RIFLE) > 0 && have(SITHBIN_ENERGY) >= 1 ? SITHBIN_STORMTROOPER_RIFLE : have(SITHBIN_ENERGY) >= 1 ? SITHBIN_BRYARPISTOL : SITHBIN_FISTS;
    int armed = use_weapon(bin);
    /* Lead by flight time. */
    float v = bin == SITHBIN_CONCUSSION_RIFLE ? 7.0f : 6.0f, lead = r / v;
    rdVector3 at = t->position, vel = {0, 0, 0};
    if (t->moveType == SITH_MT_PHYSICS) vel = t->physicsParams.vel;
    rdVector_ScaleAdd3Acc(&at, &vel, lead);
    float h = hypotf(at.x - me->position.x, at.y - me->position.y);
    float wantYaw = yaw_to(at.x, at.y), wantPitch = atan2f(at.z - (me->position.z + me->actorParams.eyeOffset.z), h) * 57.29578f;
    if (wantPitch > 75) wantPitch = 75; if (wantPitch < -75) wantPitch = -75;
    float off = look(wantYaw, wantPitch);
    if (armed && off < 5 + 6 / (r + 0.4f) && fabsf(wantPitch - pitch) < 8) {
        /* The concussion rifle's blast hurts its owner up close. Its second mode does not. */
        int blast = bin == SITHBIN_CONCUSSION_RIFLE && r > 1.5f;
        if (now / 60 % 5 < 4) wantFire = bin == SITHBIN_CONCUSSION_RIFLE ? (blast ? 1 : 2) : 1;
        lastShot = now;
    }
    if (r > 5.5f) return 0; /* keep moving while trading long shots */
    return 1;
}

/* ---- the allowance ---- */

static uint32_t grantAt;
static void allowance(void)
{
    if (now - grantAt < 3000) return;
    grantAt = now;
    static const struct { int bin; float floor, to; } G[] = {
        {SITHBIN_RAIL_DETONATOR, 1, 1}, {SITHBIN_CONCUSSION_RIFLE, 1, 1}, {SITHBIN_POWER, 60, 400}, {SITHBIN_RAILCHARGES, 5, 30}, {SITHBIN_ENERGY, 40, 300},
    };
    for (unsigned i = 0; i < sizeof(G) / sizeof(G[0]); ++i) {
        float a = have(G[i].bin);
        if (a >= G[i].floor) continue;
        sithInventory_SetInventory(me, G[i].bin, G[i].to);
        logline("allowance bin %d %.0f -> %.0f", G[i].bin, a, have(G[i].bin));
    }
}

/* ---- plans ---- */

static int parse_cond(char** tok, int n, int i, Cond* c)
{
    static const struct { const char* name; int type, args; } K[] = {{"mover", C_MOVER, 2}, {"goal", C_GOAL, 1}, {"dead", C_DEAD, 1}, {"gone", C_GONE, 1}, {"inv", C_INV, 2}, {"cel", C_CEL, 2}, {"insec", C_INSEC, 1}, {"moved", C_MOVED, 2}, {"above", C_ABOVE, 1}, {"below", C_BELOW, 1}};
    if (i >= n) return i;
    for (unsigned k = 0; k < sizeof(K) / sizeof(K[0]); ++k) if (!strcmp(tok[i], K[k].name)) {
        c->type = K[k].type;
        if (i + 1 < n) { c->a = atoi(tok[i + 1]); c->f = atof(tok[i + 1]); }
        if (K[k].args > 1 && i + 2 < n) c->b = atoi(tok[i + 2]);
        return i + 1 + K[k].args;
    }
    return i;
}

static int load_plan(const char* level)
{
    char p[512], line[256];
    numSteps = 0;
    snprintf(p, sizeof(p), "%s/plans/%s.plan", arg, level);
    FILE* f = fopen(p, "r");
    if (!f) { logline("no plan %s", p); return 0; }
    while (fgets(line, sizeof(line), f) && numSteps < 512) {
        char* hash = strchr(line, '#');
        if (hash) *hash = 0;
        char copy[256]; strcpy(copy, line);
        char* tok[24]; int n = 0;
        for (char* t = strtok(line, " \t\r\n"); t && n < 24; t = strtok(NULL, " \t\r\n")) tok[n++] = t;
        if (!n) continue;
        Step* s = &steps[numSteps];
        memset(s, 0, sizeof(*s));
        int i = 0;
        if (!strcmp(tok[0], "h:")) { s->who = 1; i = 1; } else if (!strcmp(tok[0], "c:")) { s->who = 2; i = 1; }
        s->verb = -1;
        for (int k = 0; i < n && VERBS[k]; ++k) if (!strcmp(tok[i], VERBS[k])) s->verb = k;
        if (s->verb < 0) { logline("bad plan line: %s", copy); continue; }
        ++i;
        s->tries = 6; s->limit = 0; s->on = -1;
        switch (s->verb) {
        case V_GO: case V_HOLD: case V_FACE: case V_SHOOT: case V_JUMPTO:
            if (i + 2 < n) { s->x = atof(tok[i]); s->y = atof(tok[i + 1]); s->z = atof(tok[i + 2]); i += 3; }
            break;
        case V_BOARD: case V_RIDE: s->a = atoi(tok[i]); s->b = i + 1 < n ? atoi(tok[i + 1]) : 0; i += 2; break;
        case V_WAIT: s->limit = i < n ? atof(tok[i]) : 1; ++i; break;
        case V_UNTIL: i = parse_cond(tok, n, i, &s->until); break;
        case V_SYNC: case V_END: case V_CLEAR: break;
        default: s->a = i < n ? atoi(tok[i]) : 0; ++i; break;
        }
        while (i < n) {
            if (!strcmp(tok[i], "until")) i = parse_cond(tok, n, i + 1, &s->until);
            else if (!strcmp(tok[i], "r") && i + 1 < n) { s->r = atof(tok[i + 1]); i += 2; }
            else if (!strcmp(tok[i], "limit") && i + 1 < n) { s->limit = atof(tok[i + 1]); i += 2; }
            else if (!strcmp(tok[i], "tries") && i + 1 < n) { s->tries = atoi(tok[i + 1]); i += 2; }
            else if (!strcmp(tok[i], "on") && i + 1 < n) { s->on = atoi(tok[i + 1]); i += 2; }
            else if (!strcmp(tok[i], "once")) { s->once = 1; ++i; }
            else ++i;
        }
        int len = 0;
        for (char* c = copy; *c && len < (int)sizeof(s->text) - 1; ++c) if (*c != '\n' && *c != '\r') s->text[len++] = *c;
        ++numSteps;
    }
    fclose(f);
    return numSteps;
}

static int stepUses; static uint32_t stepUsedAt; static int stepArrived; static int noPath;

static void set_step(int k)
{
    if (k < 0) k = 0;
    stepIdx = k; stepSince = now; stepUses = 0; stepUsedAt = 0; stepArrived = 0; noPath = 0;
    forget_path();
    mine->step = k;
    if (k < numSteps) logline("step %d %s | hp %.0f at %.2f %.2f %.2f sector %d", k, steps[k].text, me->actorParams.health, me->position.x, me->position.y, me->position.z, me->sector ? (int)(me->sector - W->aSectors) : -1);
    else logline("plan finished");
}

/* After a respawn or a dead end, pick up wherever this spot allows. */
static void rebase(const char* why)
{
    int from = here();
    int tries[64], n = 0;
    if (mate && other->alive && other->level == mine->level && other->step < numSteps) tries[n++] = other->step;
    for (int k = stepIdx; k < numSteps && k < stepIdx + 6 && n < 60; ++k) tries[n++] = k;
    for (int k = stepIdx - 1; k >= 0 && n < 60; --k) tries[n++] = k;
    for (int i = 0; i < n; ++i) {
        const Step* s = &steps[tries[i]];
        if (!step_needs_walk(s) || step_done(s) || (s->who && s->who != role + 1)) continue;
        if (!reachable(s, from)) continue;
        logline("rebase (%s) from step %d to %d", why, stepIdx, tries[i]);
        set_step(tries[i]);
        return;
    }
    logline("rebase (%s): nothing reachable from node %d", why, from);
}

static int walk_to_step(const Step* s)
{
    if (!pathN || now >= replanAt) {
        if (linkState && pathN) goto go;
        if (!onGround && !(me->sector->flags & SITH_SECTOR_UNDERWATER)) return 0;
        if (standing && standing->moveType == SITH_MT_PATH && mover_moving(standing)) return 0;
        int from = here();
        if (!stamp_step(s)) { if (++noPath > 3) { logline("no spot for: %s", s->text); rebase("no spot"); } replanAt = now + 700; return 0; }
        if (assumeForStep(s)) { assumeMover = s->a; assumeFrame = s->b; }
        int ok = find_path(from, &goalPoint, goalSlack, 1e9f);
        assumeMover = -1;
        if (!ok) {
            ++noPath;
            if (noPath == 1) logline("no path from node %d (%.2f %.2f %.2f) for: %s", from, me->position.x, me->position.y, me->position.z, s->text);
            for (int i = 0; i < numThingsAtLoad; ++i) if (locked[i] == 1 && now - lockedAt[i] > 8000) locked[i] = 0;
            if (noPath > 6) { noPath = 0; rebase("no path"); }
            replanAt = now + 900; pathN = 0;
            return 0;
        }
        noPath = 0; pathAt = 0; linkState = 0; pathSince = now;
        replanAt = now + 20000;
    }
go:;
    int r = follow();
    if (r < 0) { forget_path(); replanAt = now; return 0; }
    return r;
}

static void advance(void) { set_step(stepIdx + 1); }

static void follow_mate(float gap)
{
    static uint32_t at;
    moveNote = "follow";
    if (!mate || !alive(mate)) return;
    float d = dist2(mate->position.x, mate->position.y) + fabsf(mate->position.z - me->position.z);
    if (d < gap) { forget_path(); return; }
    if (!pathN || (now - at > 1500 && !linkState)) {
        if (!onGround && !(me->sector->flags & SITH_SECTOR_UNDERWATER)) return;
        at = now;
        ready_search();
        int c = 0;
        for (float r = 0.3f; !c && r < 1.0f; r += 0.3f) c = stamp_near(&mate->position, r, 0.3f);
        if (!c || !find_path(here(), &mate->position, 0.9f, 60)) { pathN = 0; return; }
        pathAt = 0; linkState = 0;
    }
    if (follow() != 0) forget_path();
}

static void run_plan(void)
{
    if (stepIdx >= numSteps) { follow_mate(0.6f); return; }
    Step* s = &steps[stepIdx];
    if (s->who && s->who != role + 1) {
        /* The other seat's job: stay close until they have done it. */
        if (step_done(s) || other->step > stepIdx || other->level != mine->level) { advance(); return; }
        follow_mate(0.7f);
        return;
    }
    if (step_done(s)) { advance(); return; }
    const uint32_t age = now - stepSince;
    switch (s->verb) {
    case V_GO: case V_SECTOR:
        if (walk_to_step(s) == 1) advance();
        break;
    case V_ITEM: {
        if (walk_to_step(s) == 1) {
            const rdVector3* p = &W->aThings[s->a].position;
            if (!stepArrived) { stepArrived = 1; stepUsedAt = now; }
            if (dist2(p->x, p->y) > 0.03f) steer(p->x, p->y, 0);
            if (now - stepUsedAt > 2500) { key(K_X); if (now - stepUsedAt > 5000) { logline("could not pick up: %s", s->text); advance(); } }
            replanAt = now + 20000;
        }
        break;
    }
    case V_USE: case V_USETHING: {
        int r = walk_to_step(s);
        if (r != 1) break;
        /* Face the spot this node was chosen for, then press. */
        int n = path[pathN - 1]; const Aim* a = NULL;
        for (int i = 0; i < numAims; ++i) if (aims[i].node == n) a = &aims[i];
        if (!a) { forget_path(); break; }
        if (dist2(nodes[n].p.x, nodes[n].p.y) > 0.045f && now - stepUsedAt > 1200) { settle(nodes[n].p.x, nodes[n].p.y, 0.035f); if (++stepArrived < 150) break; }
        float ez = me->position.z + me->actorParams.eyeOffset.z, h = dist2(a->at.x, a->at.y);
        float p = atan2f(a->at.z - ez, h) * 57.29578f;
        if (look(yaw_to(a->at.x, a->at.y), p) > 3 || fabsf(p - pitch) > 4) break;
        if (stepUsedAt && now - stepUsedAt < 1500) break;
        press_use();
        if (held[K_SPACE]) {
            want[K_SPACE] = 0; stepUsedAt = now; stepArrived = 0; ++stepUses;
            logline("pressed Use %d for: %s", stepUses, s->text);
            if (s->once || !s->until.type) { advance(); break; }
            if (stepUses >= s->tries) { logline("Use had no effect: %s", s->text); stepUses = 0; forget_path(); if (s->limit < 0) advance(); }
        }
        break;
    }
    case V_BOARD:
        if (standing && thing_id(standing) == s->a && speed2d < 0.3f) { advance(); break; }
        /* A lift that never comes has to be called again. */
        if (age > (s->limit > 0 ? s->limit * 1000 : 14000) && !mover_at(s->a, s->b) && !mover_moving(&W->aThings[s->a])) {
            int k = stepIdx - 1;
            while (k > 0 && steps[k].verb != V_USE && steps[k].verb != V_USETHING) --k;
            logline("calling lift %d again", s->a); set_step(k); break;
        }
        if (walk_to_step(s) == 1) advance();
        break;
    case V_RIDE:
        if (mover_at(s->a, s->b) && standing && thing_id(standing) == s->a) { advance(); break; }
        moveNote = "ride";
        if (!standing || thing_id(standing) != s->a) {
            if (onGround && age > 1200) { set_step(stepIdx > 0 && steps[stepIdx - 1].verb == V_BOARD ? stepIdx - 1 : stepIdx); if (steps[stepIdx].verb == V_RIDE && now - stepBudgetAt > 6000) { stepBudgetAt = now; rebase("fell off"); } }
        } else {
            /* Stay near the middle of the deck. */
            float dx = standing->position.x - me->position.x, dy = standing->position.y - me->position.y;
            if (hypotf(dx, dy) > 0.22f && age < 1500) steer(standing->position.x, standing->position.y, 0);
            if (age > 25000) { logline("lift %d never arrived", s->a); set_step(stepIdx > 1 ? stepIdx - 1 : 0); }
        }
        break;
    case V_KILL:
        if (foe != s->a) walk_to_step(s);
        break;
    case V_WAIT:
        moveNote = "wait";
        if (age > s->limit * 1000) advance();
        break;
    case V_UNTIL:
        moveNote = "until";
        if (cond_met(&s->until)) advance();
        else if (s->limit > 0 && age > s->limit * 1000) { logline("gave up waiting: %s", s->text); advance(); }
        break;
    case V_LOCK: locked[s->a] = 2; advance(); break;
    case V_UNLOCK: locked[s->a] = 0; advance(); break;
    case V_AVOID: avoidSec[s->a] = 1; advance(); break;
    case V_CLEAR: for (int i = 0; i < (int)W->numSectors; ++i) if (avoidSec[i] == 1) avoidSec[i] = 0; memset(locked, 0, numThingsAtLoad); advance(); break;
    case V_SYNC:
        moveNote = "sync";
        mine->atSync = stepIdx + 1;
        if (other->level == mine->level && (other->step > stepIdx || other->atSync == stepIdx + 1)) advance();
        else if (age > (s->limit > 0 ? s->limit * 1000 : 45000)) { logline("went on without the other seat"); advance(); }
        break;
    case V_HOLD:
        if (walk_to_step(s) == 1 || stepArrived) { if (!stepArrived) { stepArrived = 1; stepUsedAt = now; } if (now - stepUsedAt > (s->limit > 0 ? s->limit : 1) * 1000) advance(); }
        break;
    case V_FACE: {
        if (!stepArrived) { stepArrived = 1; stepUsedAt = now; }
        float h = dist2(s->x, s->y);
        look(yaw_to(s->x, s->y), atan2f(s->z - me->position.z - me->actorParams.eyeOffset.z, h) * 57.29578f);
        if (now - stepUsedAt > (s->limit > 0 ? s->limit : 1) * 1000) advance();
        break;
    }
    case V_SHOOT: {
        float h = dist2(s->x, s->y), p = atan2f(s->z - me->position.z - me->actorParams.eyeOffset.z, h) * 57.29578f;
        fighting = 1;
        if (look(yaw_to(s->x, s->y), p) < 2 && fabsf(p - pitch) < 2 && use_weapon(SITHBIN_CONCUSSION_RIFLE)) { if (now / 60 % 5 < 4) wantFire = h > 1.5f ? 1 : 2; }
        if (!s->until.type && age > (s->limit > 0 ? s->limit : 2) * 1000) advance();
        break;
    }
    case V_JUMPTO: { /* a hand-placed running jump from here toward a point */
        float h = yaw_to(s->x, s->y);
        if (!stepArrived) { if (look(h, 0) < 1) { stepArrived = 1; stepUsedAt = now; } break; }
        key(K_W); key(K_SHIFT); look(h, 0);
        if (now - stepUsedAt > (uint32_t)(s->limit * 1000)) key(K_X);
        if (now - stepUsedAt > 600 && onGround) advance();
        break;
    }
    case V_PRESS: key(s->a); if (age > 200) advance(); break;
    case V_END: moveNote = "end"; follow_mate(0.6f); break;
    default: advance();
    }
}

/* ---- screens between levels ---- */

static void run_menus(void)
{
    static uint32_t at; static int phase, lastGui = -1, lastMenu = -1;
    uint32_t t = SDL_GetTicks();
    int gui = jkSmack_currentGuiState, menu = jkGuiRend_IsMenuActive();
    if (gui != lastGui || menu != lastMenu) { logline("screen gui %d menu %d", gui, menu); lastGui = gui; lastMenu = menu; at = t; phase = 0; }
    if (phase == 1) { if (t - at > 120) { stdAgent_PilotKey(K_ENTER, 0); stdAgent_PilotKey(K_ESC, 0); phase = 0; at = t; } return; }
    if (t - at < 1200) return;
    int k = menu ? K_ENTER : K_ESC;
    if (gui == 5 && !menu) return;
    stdAgent_PilotKey(k, 1); journal("menu", k, 1);
    phase = 1; at = t;
}

/* ---- main ---- */

static void open_files(void)
{
    char p[512];
    role = sithNet_isServer ? 0 : 1;
    snprintf(p, sizeof(p), "%s/%s.log", arg, role ? "client" : "host");
    logFile = fopen(p, "a");
    snprintf(p, sizeof(p), "%s/%s.keys", arg, role ? "client" : "host");
    keyFile = fopen(p, "a");
    snprintf(p, sizeof(p), "%s/pair.link", arg);
    int fd = open(p, O_RDWR | O_CREAT, 0600);
    if (fd >= 0 && !ftruncate(fd, sizeof(PairLink))) shared = mmap(NULL, sizeof(PairLink), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fd >= 0) close(fd);
    static PairLink alone;
    if (!shared || shared == MAP_FAILED) shared = &alone;
    mine = &shared->seat[role]; other = &shared->seat[!role];
}

static int begin_level(void)
{
    snprintf(levelName, sizeof(levelName), "%s", W->map_jkl_fname);
    char* dot = strrchr(levelName, '.');
    if (dot) *dot = 0;
    for (char* c = levelName; *c; ++c) if (*c >= 'A' && *c <= 'Z') *c += 32;
    numThingsAtLoad = W->numThingsLoaded;
    logline("level %s things %d difficulty %d", levelName, W->numThingsLoaded, jkCoop_GetDifficulty());
    free(avoidSec); avoidSec = calloc(W->numSectors + 1, 1);
    free(locked); locked = calloc(W->numThingsLoaded + 1, 1);
    free(lockedAt); lockedAt = calloc(W->numThingsLoaded + 1, sizeof(*lockedAt));
    memset(ignoreUntil, 0, sizeof(ignoreUntil));
    foe = -1; grantAt = 0; stuckSince = now;
    int ok = load_nav(levelName);
    if (ok) { free(linkFails); linkFails = calloc(nav.numLinks + 1, 1); }
    load_plan(levelName);
    int hash = 0;
    for (char* c = levelName; *c; ++c) hash = hash * 31 + *c;
    mine->level = hash; mine->atSync = 0;
    set_step(0);
    return ok;
}

static void play(void)
{
    static SithWorld* lastWorld; static char lastName[64]; static uint32_t deadAt, lastBeat, lastNow; static int dead, ready;
    if (!logFile) { if (!sithNet_isMulti) return; open_files(); }
    const int inWorld = jkMain_bLevelActive && sithWorld_g_pCurrentWorld && sithWorld_bLoaded && sithPlayer_g_pLocalPlayerThing && sithPlayer_g_pLocalPlayerThing->sector && !(g_submodeFlags & 8u);
    if (!inWorld || jkGuiRend_IsMenuActive() || jkSmack_currentGuiState != 5) {
        if (!inWorld) { lastWorld = NULL; ready = 0; }
        memset(want, 0, sizeof(want)); push_inputs();
        run_menus();
        return;
    }
    W = sithWorld_g_pCurrentWorld; me = sithPlayer_g_pLocalPlayerThing; now = sithTime_g_msecGameTime;
    if (W != lastWorld || strcmp(lastName, W->map_jkl_fname)) {
        lastWorld = W; snprintf(lastName, sizeof(lastName), "%s", W->map_jkl_fname);
        ready = begin_level(); dead = 0;
        jkPlayer_fpslimit = 60;
    }
    if (now == lastNow) return; /* no new game frame since the last look */
    lastNow = now;
    pilot_bind();
    find_mate();
    rdVector3 pyr; rdMatrix_ExtractAngles34(&me->orient, &pyr);
    yaw = pyr.y; pitch = me->actorParams.headPYR.x;
    speed2d = hypotf(me->physicsParams.vel.x, me->physicsParams.vel.y);
    onGround = me->attach_flags != 0;
    standing = (me->attach_flags & (SITH_ATTACH_THING | SITH_ATTACH_THINGFACE)) ? me->attachedThing : NULL;
    ++mine->beat;
    mine->alive = alive(me); mine->x = me->position.x; mine->y = me->position.y; mine->z = me->position.z;
    if (!alive(me)) {
        if (!dead) { dead = 1; deadAt = now; ++mine->deaths; forget_path(); logline("died at %.2f %.2f %.2f sector %d step %d", me->position.x, me->position.y, me->position.z, (int)(me->sector - W->aSectors), stepIdx); }
        /* Fire asks for a respawn, as it does for anyone. */
        if (now - deadAt > 2600 && (now / 250) % 3 == 0) key(K_CTRL);
        push_inputs();
        return;
    }
    if (dead) { dead = 0; stuckAt = me->position; stuckSince = now; logline("respawned at %.2f %.2f %.2f sector %d", me->position.x, me->position.y, me->position.z, (int)(me->sector - W->aSectors)); if (ready) rebase("respawn"); }
    if (ready) {
        allowance();
        int hold = combat();
        if (linkState >= 2 || (standing && standing->moveType == SITH_MT_PATH && mover_moving(standing) && !hold)) hold = 0;
        if (hold && !(me->sector->flags & SITH_SECTOR_UNDERWATER)) { stuckAt = me->position; stuckSince = now; moveNote = "fight"; }
        else {
            const char* note = moveNote; (void)note;
            run_plan();
            if (strcmp(moveNote, "wait") && strcmp(moveNote, "until") && strcmp(moveNote, "sync") && strcmp(moveNote, "ride") && strcmp(moveNote, "follow") && strcmp(moveNote, "wait lift") && strcmp(moveNote, "end") && strcmp(moveNote, "door") && !stepArrived) unstick();
            else { stuckAt = me->position; stuckSince = now; }
        }
    }
    push_inputs();
    if (now - lastBeat > 2000) {
        lastBeat = now;
        logline("at %.2f %.2f %.2f sec %d hp %.0f step %d %s path %d/%d foe %d mate %d", me->position.x, me->position.y, me->position.z, (int)(me->sector - W->aSectors), me->actorParams.health, stepIdx, moveNote, pathAt, pathN, foe, mate ? (int)(mate->sector ? mate->sector - W->aSectors : -1) : -2);
        if (keyFile) fflush(keyFile);
    }
}

void stdAgentPilot_Frame(void)
{
    if (!stdAgentPilot_IsActive()) return;
    if (mode == 1) {
        static int settleFrames;
        if (!jkMain_bLevelActive || !sithWorld_g_pCurrentWorld || !sithPlayer_g_pLocalPlayerThing || !sithPlayer_g_pLocalPlayerThing->sector) return;
        if (++settleFrames < 30) return;
        int ok = stdAgentSurvey_Run(arg);
        fflush(NULL);
        _Exit(ok ? 0 : 3);
    }
    play();
}
