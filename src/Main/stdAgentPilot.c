/* Two-player campaign pilot for agent builds. See docs/CAMPAIGN_PILOT.md.
 *
 * Each engine of a local co-op pair runs one pilot for its own player. It reads
 * the running game, follows a surveyed map and a short per-level plan, and acts
 * only through the agent's keyboard, mouse button and mouse motion events. It
 * never moves a player, changes health, touches objectives or ends a level.
 * The one exception is the logged weapon and ammunition allowance. */
#include "Main/stdAgentPilot.h"

#include <stddef.h>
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
#include "Cog/sithCog.h"
#include "Engine/sithCollision.h"
#include "Engine/sithPhysics.h"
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
#include "World/sithSector.h"
#include "World/sithSurface.h"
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

/* Painting a frame without a graphics card takes long enough to miss a jump. */
static int every(const char* name, unsigned* n)
{
    const char* e = getenv(name);
    int k = e ? atoi(e) : 0;
    return k > 0 && ++*n % k == 0;
}
int stdAgentPilot_SkipDraw(void) { static unsigned n; return stdAgentPilot_IsActive() && !stdAgent_WantsFrame() && !every("OPENJKDF2_PILOT_DRAW", &n); }
static int looking;
int stdAgentPilot_BeginLook(void) { static unsigned n; looking = stdAgentPilot_IsActive() && every("OPENJKDF2_PILOT_LOOK", &n); return looking; }
void stdAgentPilot_EndLook(void) { looking = 0; }
int stdAgentPilot_Looking(void) { return looking; }

/* ------------------------------------------------------------------ */

typedef struct SeatLink {
    volatile int32_t step, level, alive, beat, atSync, kills, deaths;
    volatile float x, y, z;
    volatile int32_t lift, aboard; /* the lift this one is on or about to board, plus one */
    volatile int32_t wayN; volatile float way[24][3]; /* where this one is about to walk */
} SeatLink;
/* Each seat's view of every creature, so the two games can be compared. */
typedef struct ActorView { volatile int32_t type, dead; volatile float hp, x, y, z; } ActorView;
#define NVIEW 2048
typedef struct PairLink { volatile uint32_t magic; SeatLink seat[2]; volatile int32_t spare[64]; ActorView view[2][NVIEW]; } PairLink;

enum { V_GO, V_SECTOR, V_ITEM, V_USE, V_USETHING, V_BOARD, V_RIDE, V_KILL, V_WAIT, V_LOCK, V_UNLOCK, V_SYNC, V_UNTIL, V_END, V_AVOID, V_HOLD, V_FACE, V_SHOOT, V_JUMPTO, V_CLEAR, V_PRESS, V_MOUNT, V_STAY, V_DISMOUNT, V_CROSS, V_BREAK, V_RESPAWN, V_DASH, V_RUSH, V_CALM, V_MANUAL, V_NOFIRE, V_FIRE, V_NEED, V_LEAP, V_SKIP, V_POST, V_POWER, V_VAULT, V_HANDS, V_WEAR, V_BEHIND, V_FLOAT, V_DONE, V_STAIR, V_BAR };
static const char* const VERBS[] = {"go", "sector", "item", "use", "usething", "board", "ride", "kill", "wait", "lock", "unlock", "sync", "until", "end", "avoid", "hold", "face", "shoot", "jumpto", "clear", "press", "mount", "stay", "dismount", "cross", "break", "respawn", "dash", "rush", "calm", "manual", "nofire", "fire", "need", "leap", "skip", "post", "power", "vault", "hands", "wear", "behind", "float", "done", "stair", "bar", NULL};
enum { C_NONE, C_MOVER, C_GOAL, C_DEAD, C_GONE, C_INV, C_CEL, C_INSEC, C_MOVED, C_ABOVE, C_BELOW, C_NEAR, C_OPEN, C_WIND, C_MATEIN, C_MATENEAR, C_GUST, C_TURNED, C_SHUT, C_UPRIGHT, C_TILT, C_RISING, C_SINKING };

typedef struct Cond { int type, a, b; float f, g, h; } Cond;
typedef struct Step {
    int who; /* 0 both, 1 host, 2 client */
    int aside, verb, a, b, once, on, spot, low, push, back, blade, knock, land, near, press[2]; float into, hop, soft;
    float x, y, z, r, limit;
    Cond until;
    int tries;
    char what[24]; /* name of the moving things a step is about */
    char text[120];
} Step;

typedef struct Skill { int fired; } Skill;

static PairLink* shared;
static SeatLink *mine, *other;
static int role; /* 0 host, 1 client */
static FILE *logFile, *keyFile;
static SithWorld* W;
static SithThing *me, *mate;
static uint32_t now;      /* game milliseconds; the level's clock starts again with every level, this one never runs back */
static uint32_t clockBase; /* what it is ahead of the level's clock */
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
static char levelName[64]; static int levelsSeen;

static void logline(const char* fmt, ...)
{
    if (!logFile) return;
    va_list ap;
    va_start(ap, fmt);
    fprintf(logFile, "%.3f ", (now - clockBase) / 1000.0);
    vfprintf(logFile, fmt, ap);
    va_end(ap);
    fputc('\n', logFile);
    fflush(logFile);
}

/* ---- keyboard and mouse ---- */

enum { K_W = 26, K_A = 4, K_S = 22, K_D = 7, K_X = 27, K_C = 6, K_SPACE = 44, K_SHIFT = 225, K_CTRL = 224, K_ENTER = 40, K_ESC = 41, K_RBRACKET = 48, K_CAPS = 57, K_F = 9, K_E = 8 };
static uint8_t want[256], held[256];
static int wantFire, heldFire; /* bit 0 primary, bit 1 secondary */
static uint32_t lastRefresh;

static void key(int k) { want[k] = 1; }
static void journal(const char* what, int a, int b)
{
    if (keyFile) fprintf(keyFile, "%u %s %d %d\n", now - clockBase, what, a, b);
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
        /* Default controls: left fires, middle is secondary fire, right jumps. */
        if (w != h) { stdAgent_PilotButton(b ? 2 : 1, w); journal("button", b ? 2 : 1, w); }
        else if (h && refresh) stdAgent_PilotButton(b ? 2 : 1, 1);
    }
    heldFire = wantFire;
    memset(want, 0, sizeof(want));
    wantFire = 0;
}

static float wrap(float a) { while (a > 180) a -= 360; while (a < -180) a += 360; return a; }

/* Turn with the mouse. Counts are whole numbers, like a real mouse. */
static float yawScale = 0.4f, pitchScale = 0.3f, maxTurn = 34;
static uint32_t lookFrame;
/* The game takes a mouse movement over the next physics steps, not at once.
   What is still under way must not be asked for again, or the view swings. */
static float turningYaw, turningPitch; static uint32_t turnedAt;
static float look(float toYaw, float toPitch)
{
    const float seen = fabsf(wrap(toYaw - yaw));
    if (lookFrame == now) return seen;
    lookFrame = now;
    float dy = wrap(toYaw - yaw - turningYaw), dp = toPitch - pitch - turningPitch;
    float cy = dy > maxTurn ? maxTurn : dy < -maxTurn ? -maxTurn : dy;
    float cp = dp > maxTurn ? maxTurn : dp < -maxTurn ? -maxTurn : dp;
    int mx = (int)lroundf(-cy / yawScale), my = (int)lroundf(-cp / pitchScale);
    if (mx || my) {
        stdAgent_PilotMouse(mx, my); journal("mouse", mx, my);
        turningYaw -= mx * yawScale; turningPitch -= my * pitchScale; turnedAt = now;
    }
    return seen;
}
/* Once per frame: how much of the turn asked for has happened by now? */
static void follow_turn(void)
{
    static float wasYaw, wasPitch;
    const float y = wrap(yaw - wasYaw), p = pitch - wasPitch;
    wasYaw = yaw; wasPitch = pitch;
    turningYaw = now - turnedAt > 100 || turningYaw * (turningYaw - y) <= 0 ? 0 : turningYaw - y;
    turningPitch = now - turnedAt > 100 || turningPitch * (turningPitch - p) <= 0 ? 0 : turningPitch - p;
}

static float yaw_to(float x, float y) { return atan2f(-(x - me->position.x), y - me->position.y) * 57.29578f; }

/* ---- sensing ---- */

typedef struct LiftCall { int mover, frame, n, surf[8]; } LiftCall;

static int thing_id(const SithThing* t) { return t ? (int)(t - W->aThings) : -1; }
static int alive(const SithThing* t)
{
    /* The copy of the other player does not get his health back when he respawns; its flags do tell. */
    return t && t->type && !(t->flags & (SITH_TF_DEAD | SITH_TF_DESTROYED | SITH_TF_DISABLED)) && (t->flags & SITH_TF_INVULN || t->actorParams.health > 0);
}
static int mover_moving(const SithThing* t) { return t->trackParams.flags != 0; }
/* Tables and other furniture are path things too, but have nowhere to go. */
static int can_move(const SithThing* t) { return t->moveType == SITH_MT_PATH && t->trackParams.loadedFrames > 0; }
static int mover_at(int id, int frame)
{
    if (id < 0 || id >= W->numThingsLoaded) return 0;
    const SithThing* t = &W->aThings[id];
    if (t->moveType != SITH_MT_PATH) return 0;
    /* Carried along by another, like the steps of a stair that comes out of a wall: his own frame says nothing. */
    const SithThing* by = (t->attach_flags & (SITH_ATTACH_THING | SITH_ATTACH_THINGFACE)) ? t->attachedThing : NULL;
    if (by && by->moveType == SITH_MT_PATH && by->trackParams.loadedFrames > 0 && frame < (int)t->trackParams.loadedFrames)
        return !mover_moving(by) && rdVector_DistSquared3(&t->position, &t->trackParams.aFrames[frame].pos) < 0.0004f;
    return t->curframe == frame && !mover_moving(t);
}

/* The stop a deck is at, his own or, for one that is carried along, by where it is. */
static int frame_of(const SithThing* t)
{
    const SithThing* by = (t->attach_flags & (SITH_ATTACH_THING | SITH_ATTACH_THINGFACE)) ? t->attachedThing : NULL;
    if (by && by->moveType == SITH_MT_PATH && by->trackParams.loadedFrames > 0)
        for (int f = 0; f < (int)t->trackParams.loadedFrames; ++f) if (rdVector_DistSquared3(&t->position, &t->trackParams.aFrames[f].pos) < 0.0004f) return f;
    return t->curframe;
}

static const LiftCall* lift_call(int mover, int frame);
/* Doors with a catch: one side only, a key, or not by hand at all. */
static struct { int16_t side, oneway; uint8_t key, shut, opened; } doorRule[4096];
/* How long each lift stands at a stop, learned by watching it. */
static const rdVector3* speed_of(const SithThing* t);
static uint32_t stoppedAt[4096], stayedAt[4096][8]; static uint8_t wasMoving[4096], runsAlone[4096];
#define stayed(id, frame) stayedAt[(id) & 4095][(frame) & 7]
/* OPENJKDF2_PILOT_WATCH="16 17 18": report every start, stop and turn of these movers. */
/* OPENJKDF2_PILOT_COGS="13 14": report every change of these scripts' variables, and of every wind. 10024 is what
   works Force power 24, or whatever else is in that place of the inventory. */
static int cogsWatched;
static void watch_cogs(void)
{
    static int ids[8], num = -1; static int64_t was[8][96]; static uint8_t seen[8];
    if (num < 0) { num = 0; const char* e = getenv("OPENJKDF2_PILOT_COGS"); for (int k, used; e && num < 8 && sscanf(e, "%d%n", &k, &used) == 1; e += used) ids[num++] = k; cogsWatched = num; }
    for (int i = 0; i < num; ++i) {
        if (ids[i] >= W->numCogs && (ids[i] < 10000 || ids[i] >= 10000 + SITHBIN_NUMBINS)) continue;
        const sithCog* c = ids[i] >= 10000 ? sithInventory_g_aTypes[ids[i] - 10000].cog : &W->aCogs[ids[i]];
        if (!c || !c->pSymbolTable || !c->pScript || !c->pScript->pSymbolTable) continue;
        const int n = (int)c->pSymbolTable->numUsedSymbols < 95 ? (int)c->pSymbolTable->numUsedSymbols : 95;
        for (int k = 0; k <= n; ++k) {
            const int64_t v = k == n ? (int64_t)c->script_running : (int64_t)c->pSymbolTable->aSymbols[k].val.data[0];
            const char* name = k == n ? "running" : k < (int)c->pScript->pSymbolTable->numUsedSymbols ? c->pScript->pSymbolTable->aSymbols[k].pName : NULL;
            if (seen[i] && was[i][k] != v) logline("cog %d %s %lld -> %lld", ids[i], name ? name : "?", (long long)was[i][k], (long long)v);
            was[i][k] = v;
        }
        seen[i] = 1;
    }
}
static void watch_movers(void)
{
    static int ids[12], num = -1; static int was[12][4];
    if (num < 0) { num = 0; const char* e = getenv("OPENJKDF2_PILOT_WATCH"); for (int k, used; e && num < 12 && sscanf(e, "%d%n", &k, &used) == 1; e += used) ids[num++] = k; }
    for (int i = 0; i < num; ++i) {
        const SithThing* t = &W->aThings[ids[i] & 4095];
        if (!t->type || t->moveType != SITH_MT_PATH) continue;
        const int is[4] = {t->trackParams.flags, t->curframe, t->goalframe, t->sector ? (int)(t->sector - W->aSectors) : -1};
        if (!memcmp(is, was[i], sizeof(is))) continue;
        memcpy(was[i], is, sizeof(is));
        logline("mover %d flags %x frame %d goal %d at %.2f %.2f %.2f sector %d", ids[i], is[0], is[1], is[2], t->position.x, t->position.y, t->position.z, is[3]);
    }
}

static void watch_lifts(int n)
{
    watch_movers(); watch_cogs();
    for (int i = 0; i < n && i < 4096; ++i) {
        const SithThing* t = &W->aThings[i];
        if (!t->type || t->moveType != SITH_MT_PATH || !t->trackParams.loadedFrames) continue;
        const int m = mover_moving(t);
        if (m == wasMoving[i]) continue;
        wasMoving[i] = m; doorRule[i].opened = 1;
        if (!m) stoppedAt[i] = now;
        else {
            if (stoppedAt[i]) stayed(i, t->curframe) = now - stoppedAt[i];
            if (standing != t) runsAlone[i] = 1;
        }
        if (getenv("OPENJKDF2_PILOT_TRACE") && lift_call(i, t->curframe) && hypotf(t->position.x - me->position.x, t->position.y - me->position.y) < 3) logline("lift %d %s %d (%.2f %.2f %.2f)", i, m ? "leaves" : "stops at", t->curframe, t->position.x, t->position.y, t->position.z);
    }
}
/* At its stop, and not about to leave again within so many seconds. */
static int mover_ready(int id, int frame, float need)
{
    if (!mover_at(id, frame)) return 0;
    const uint32_t s = stayed(id, frame), gone = now - stoppedAt[id & 4095];
    return !stoppedAt[id & 4095] || !s || s < (uint32_t)(need * 1300) || s > 20000 || gone + (uint32_t)(need * 1000) < s;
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

static void load_gates(const char* level);
static float dist3(const rdVector3* a, const rdVector3* b);

/* A grate that has been cut or a pane that has been broken lets people through. */
static int surface_open(int s)
{
    const SithSurfaceAdjoin* a = s >= 0 && s < W->numSurfaces ? W->surfaces[s].pAdjoin : NULL;
    return a && (a->flags & SITHSURF_ADJOIN_ALLOW_MOVEMENT) && !(a->flags & SITHSURF_ADJOIN_ALLOW_AI_ONLY);
}

/* What a step does for the other one is done when he stands at the next meeting point, or is past it. */
static int mate_past(const Cond* c)
{
    const char* p = (const char*)c - offsetof(Step, until);
    if (p < (const char*)steps || p >= (const char*)(steps + numSteps) || other->level != mine->level) return 0;
    int k = (int)((const Step*)p - steps);
    while (k < numSteps && steps[k].verb != V_SYNC) ++k;
    return other->step >= k;
}
static const rdVector3* speed_of(const SithThing* t);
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
    case C_NEAR: return hypotf(me->position.x - c->f, me->position.y - c->g) < c->h;
    case C_OPEN: return surface_open(c->a);
    case C_TURNED: case C_SHUT: { /* something that swings round: at rest away from how it hung at first, or back */
        t = &W->aThings[c->a];
        if (mover_moving(t) || !t->trackParams.loadedFrames) return 0;
        rdMatrix34 m; rdVector3 rot = t->trackParams.aFrames[0].rot; rdMatrix_BuildRotate34(&m, &rot);
        const int back = rdVector_Dot3(&m.lvec, &t->orient.lvec) > 0.998f && rdVector_Dot3(&m.uvec, &t->orient.uvec) > 0.998f;
        return c->type == C_SHUT ? back : !back;
    }
    case C_TILT: { /* a beam turning about its middle: its near end this many degrees below the other */
        t = &W->aThings[c->a];
        rdVector3 u = t->orient.uvec;
        if (u.x * (me->position.x - t->position.x) + u.y * (me->position.y - t->position.y) < 0) rdVector_Neg3Acc(&u);
        const float down = -asinf(fmaxf(-1, fminf(1, u.z))) * 57.29578f;
        return down >= c->g && down <= c->h;
    }
    case C_UPRIGHT: return fabsf(W->aThings[c->a].orient.uvec.z) > cosf(c->g * 0.0174532925f); /* tumbles end over end, and is within some degrees of standing on one of them */
    case C_MATENEAR: return !mate || (alive(mate) && hypotf(mate->position.x - c->f, mate->position.y - c->g) < c->h) || mate_past(c);
    case C_MATEIN: return !mate || (alive(mate) && mate->sector == &W->aSectors[c->a]) || mate_past(c);
    case C_GUST: { /* the wind has come up this far and is still rising */
        static float last; static uint32_t roseAt, askedAt; static const Cond* asked;
        const float wind = rdVector_Len3(&W->aSectors[c->a].thrust);
        if (asked != c || now - askedAt > 1000) { asked = c; last = wind; roseAt = 0; } /* he has to see it rise */
        askedAt = now;
        if (wind > last + 0.1f) roseAt = now;
        last = wind;
        return wind >= c->g && roseAt && now - roseAt < 1700;
    }
    case C_WIND: { const float wind = rdVector_Len3(&W->aSectors[c->a].thrust); return wind >= c->g && wind <= c->h; }
    case C_RISING: case C_SINKING: { /* it passes between these heights, that way */
        const SithThing* t = &W->aThings[c->a];
        const float vz = speed_of(t)->z;
        return t->position.z >= c->g && t->position.z <= c->h && (c->type == C_RISING ? vz > 0.05f : vz < -0.05f);
    }
    }
    return 0;
}

/* ---- the map ---- */

static unsigned nkey(int ix, int iy) { return ((unsigned)(ix * 73856093) ^ (unsigned)(iy * 19349663)) & (NHASH - 1); }

/* Swimming where there is water at the moment, walking where there is none. */
static int in_season(int i) { return !(nodes[i].flags & PILOT_NODE_WATER) == !(W->aSectors[nodes[i].sec].flags & SITH_SECTOR_UNDERWATER); }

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

/* Doors that only open from a switch on the wall. */
typedef struct SwitchDoor { int door, n, surf[8]; } SwitchDoor;
static SwitchDoor switchDoors[64]; static int numSwitchDoors;
static const SwitchDoor* switch_door(int t)
{
    for (int i = 0; i < numSwitchDoors; ++i) if (switchDoors[i].door == t) return &switchDoors[i];
    return NULL;
}

/* Lifts: which switch brings one to a stop, and what sends it off again. */
typedef struct LiftGo { int mover, from, to, n, surf[8]; float secs; } LiftGo;
static LiftCall liftCalls[160]; static int numLiftCalls;
static LiftGo liftGos[160]; static int numLiftGos;
static uint32_t callDead[4096][16]; /* no way to the switch that brings it to that stop until then */
/* Crates a script keeps sending along the frames of an invisible marker. */
typedef struct Spawner { int ghost; rdVector3 half; } Spawner;
static Spawner spawners[64]; static int numSpawners;
static uint8_t manualLift[4096]; /* takes two, or good timing: never part of a way he plans himself */
static const LiftCall* lift_call(int mover, int frame)
{
    if (manualLift[mover & 4095]) return NULL;
    if (mover < 0 || callDead[mover & 4095][frame & 15] > now) return NULL;
    for (int i = 0; i < numLiftCalls; ++i) if (liftCalls[i].mover == mover && liftCalls[i].frame == frame) {
        /* One that comes by itself does so while it is running. Once it has come
           to rest somewhere else it waits there for a passenger. */
        const SithThing* t = &W->aThings[mover];
        if (!liftCalls[i].n && t->type && !mover_moving(t) && t->curframe != frame && (!stoppedAt[mover & 4095] || now - stoppedAt[mover & 4095] > 30000)) return NULL;
        return &liftCalls[i];
    }
    return NULL;
}
static void load_lifts(const char* level)
{
    char path[512], line[256];
    numLiftCalls = numLiftGos = numSpawners = 0;
    snprintf(path, sizeof(path), "%s/nav/%s.lifts", arg, level);
    FILE* f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof(line), f)) {
        int used = 0, k; char* c = line;
        Spawner sp;
        if (numSpawners < 64 && sscanf(line, "crate %d %f %f %f", &sp.ghost, &sp.half.x, &sp.half.y, &sp.half.z) == 4) { spawners[numSpawners++] = sp; continue; }
        if (sscanf(line, "call %d %d%n", &liftCalls[numLiftCalls % 160].mover, &liftCalls[numLiftCalls % 160].frame, &used) == 2 && numLiftCalls < 160) {
            LiftCall* l = &liftCalls[numLiftCalls++]; l->n = 0;
            for (c += used; l->n < 8 && sscanf(c, "%d%n", &k, &used) == 1; c += used) l->surf[l->n++] = k;
        } else if (sscanf(line, "go %d %d %d %f%n", &liftGos[numLiftGos % 160].mover, &liftGos[numLiftGos % 160].from, &liftGos[numLiftGos % 160].to, &liftGos[numLiftGos % 160].secs, &used) == 4 && numLiftGos < 160) {
            LiftGo* l = &liftGos[numLiftGos++]; l->n = 0;
            for (c += used; l->n < 8 && sscanf(c, "%d%n", &k, &used) == 1; c += used) l->surf[l->n++] = k;
        }
    }
    fclose(f);
}

/* Is it going, or about to go again by itself? */
static int lift_runs(int m)
{
    const SithThing* t = &W->aThings[m];
    return t->type && (mover_moving(t) || (stoppedAt[m & 4095] && now - stoppedAt[m & 4095] < 12000));
}
static int starts_itself(int m); /* once somebody stands on it */
static uint8_t* avoidSec; /* sectors a plan rules out */
static uint8_t* hurtSec;  /* sectors that cost some health */
static uint8_t* locked;   /* movers that would not open */
static uint32_t* lockedAt;
static int numThingsAtLoad;
/* Things made while playing take over the numbers of those that are gone. */
static uint32_t* signAtLoad;
static int spawned(int m) { return m >= numThingsAtLoad || W->aThings[m].signature != signAtLoad[m]; }
static int is_locked(int m) { return !spawned(m) && locked[m]; }

/* Something on its deck that takes the room: a crate on a goods lift. */
static int laden(int m)
{
    static uint32_t at[4096]; static uint8_t is[4096];
    if (m < 0 || m > 4095) return 0;
    if (at[m] == now) return is[m];
    at[m] = now; is[m] = 0;
    const SithThing* t = &W->aThings[m];
    for (int i = 0; i <= W->numThings && !is[m]; ++i) {
        const SithThing* c = &W->aThings[i];
        if (!c->type || c == t || c == me || c->moveType != SITH_MT_PATH || !c->collide) continue;
        const float dz = c->position.z - t->position.z;
        if (fabsf(c->position.x - t->position.x) < 0.24f && fabsf(c->position.y - t->position.y) < 0.24f && dz > 0.02f && dz < 0.5f) is[m] = 1;
    }
    return is[m];
}
/* Seconds until a lift that comes and goes by itself is at this stop with room on it, for
   somebody who needs so many seconds to get there. */
static float own_wait(int m, int frame, float need)
{
    const SithThing* t = &W->aThings[m];
    if (t->moveType != SITH_MT_PATH || frame < 0 || frame >= (int)t->trackParams.loadedFrames) return 1000; /* gone, and something else has its number */
    const float v = 0.62f; float way = 0;
    for (uint32_t k = 1; k < t->trackParams.loadedFrames; ++k) way += dist3(&t->trackParams.aFrames[k].pos, &t->trackParams.aFrames[k - 1].pos);
    const float far = dist3(&t->position, &t->trackParams.aFrames[frame].pos), turn = 2 * way / v + 6;
    float s;
    if (mover_moving(t)) s = t->goalframe == frame ? far / v : (2 * way - far) / v + 3;
    else {
        const float left = ((float)stayed(m, t->curframe) - (float)(now - stoppedAt[m & 4095])) / 1000;
        if (t->curframe == frame) s = left > need || !stayed(m, frame) ? 0 : left + turn;
        else s = (left > 0 ? left : 0) + far / v;
    }
    if (laden(m) && (s < 0.1f || t->goalframe == frame)) s += turn;
    while (s > 0.1f && s + 0.4f < need) s += turn;
    return s;
}

static int deck_spot(int mover, int frame), deck_spot_at(int mover, int frame, float level), deck_levels(int mover, int frame, float* level, int most);
static int by_from(const void* a, const void* b)
{
    const PilotLink *x = a, *y = b;
    return x->from != y->from ? (x->from < y->from ? -1 : 1) : (x->cost > y->cost) - (x->cost < y->cost);
}
/* Crates and the like that travel along on a lift belong to its deck. */
static uint16_t carrierOf[4096]; /* plus one */
static void find_cargo(void)
{
    memset(carrierOf, 0, sizeof(carrierOf));
    for (int i = 0; i < numThingsAtLoad && i < 4096; ++i) {
        const SithThing* u = &W->aThings[i];
        if (!u->type || !can_move(u) || u->trackParams.loadedFrames < 2) continue;
        for (int k = 0; k < numThingsAtLoad && !carrierOf[i]; ++k) {
            const SithThing* t = &W->aThings[k];
            if (k == i || !t->type || !can_move(t) || t->trackParams.loadedFrames != u->trackParams.loadedFrames || u->collideSize > t->collideSize * 0.5f) continue;
            const rdVector3 *a = &u->trackParams.aFrames[0].pos, *b = &t->trackParams.aFrames[0].pos; float far = 0; int same = dist3(a, b) < t->collideSize;
            for (uint32_t f = 1; f < t->trackParams.loadedFrames && same; ++f) {
                rdVector3 e, g; rdVector_Sub3(&e, &u->trackParams.aFrames[f].pos, a); rdVector_Sub3(&g, &t->trackParams.aFrames[f].pos, b);
                if (dist3(&e, &g) > 0.05f) same = 0;
                if (rdVector_Len3(&g) > far) far = rdVector_Len3(&g);
            }
            if (same && far > 0.1f) { carrierOf[i] = k + 1; logline("thing %d travels on lift %d", i, k); }
        }
    }
}

/* A button that starts the lift has to be within reach of somebody on it. */
static void surface_middle(int s, rdVector3* c);
static int button_aboard(const LiftGo* g)
{
    if (!g->n) return 1;
    for (int b = 0; b < g->n; ++b) {
        rdVector3 c; surface_middle(g->surf[b], &c);
        for (int i = 0; i < nav.numNodes; ++i) if (nodes[i].mover == g->mover && nodes[i].frame == g->from) {
            rdVector3 eye = nodes[i].p; rdVector_Add3Acc(&eye, &me->actorParams.eyeOffset);
            if (rdVector_DistSquared3(&eye, &c) < 0.35f * 0.35f) return 1;
        }
    }
    return 0;
}

static int model_box(const SithThing* m, rdVector3* lo, rdVector3* hi);
/* A pad for one: the two take turns on it, see after_you(), each in its middle, since
   the shaft may be hardly wider than the pad. */
static int pad_for_one(const SithThing* t)
{
    rdVector3 lo, hi;
    return model_box(t, &lo, &hi) && !(hi.x - lo.x > 0.55f && hi.y - lo.y > 0.55f);
}
static int turnsOnDeck;

/* A ride joins our spot on the deck at one stop to the same spot at another. */
static void add_rides(void)
{
    find_cargo();
    if (!numLiftGos) return;
    links = realloc(links, (nav.numLinks + numLiftGos * 4 + 1) * sizeof(*links));
    int added = 0;
    for (int k = 0; k < numLiftGos; ++k) {
        const LiftGo* g = &liftGos[k]; const SithThing* t = &W->aThings[g->mover];
        if (g->mover >= numThingsAtLoad || !can_move(t) || g->from >= (int)t->trackParams.loadedFrames || g->to >= (int)t->trackParams.loadedFrames || !button_aboard(g)) continue;
        float level[4];
        for (int deck = deck_levels(g->mover, g->from, level, 4) - 1; deck >= 0; --deck) {
            turnsOnDeck = pad_for_one(t);
            int a = deck_spot_at(g->mover, g->from, level[deck]), b = -1; float bd = 0.2f;
            turnsOnDeck = 0;
            if (a < 0) continue;
            const rdVector3 *p = &t->trackParams.aFrames[g->from].pos, *q = &t->trackParams.aFrames[g->to].pos;
            for (int i = 0; i < nav.numNodes; ++i) if (nodes[i].mover == g->mover && nodes[i].frame == g->to && fabsf(nodes[i].p.z - q->z - level[deck]) < 0.15f) {
                float d = hypotf(nodes[i].p.x - q->x - nodes[a].p.x + p->x, nodes[i].p.y - q->y - nodes[a].p.y + p->y);
                if (d < bd) { bd = d; b = i; }
            }
            if (b < 0) continue;
            PilotLink* l = &links[nav.numLinks + added++];
            memset(l, 0, sizeof(*l));
            l->from = a; l->to = b; l->type = PILOT_LINK_RIDE; l->cost = g->secs + 1; l->runway = (float)k;
            l->land.x = nodes[b].p.x; l->land.y = nodes[b].p.y; l->land.z = nodes[b].p.z;
        }
    }
    nav.numLinks += added;
    /* Stepping on or off on the way: the ride from or to that stop takes its time too. */
    for (int i = 0; i < nav.numLinks; ++i) {
        PilotLink* l = &links[i];
        if (l->type != PILOT_LINK_STEPON && l->type != PILOT_LINK_STEPOFF) continue;
        const PilotNode* c = &nodes[l->type == PILOT_LINK_STEPON ? l->to : l->from]; const float z = nodes[l->type == PILOT_LINK_STEPON ? l->from : l->to].p.z;
        float speed = 0.4f;
        for (int k = 0; k < numLiftGos; ++k) {
            const LiftGo* g = &liftGos[k];
            if (g->mover != c->mover || (g->from != c->frame && g->to != c->frame) || g->secs < 0.1f) continue;
            const SithThing* t = &W->aThings[g->mover];
            if (g->from >= (int)t->trackParams.loadedFrames || g->to >= (int)t->trackParams.loadedFrames) continue;
            speed = fabsf(t->trackParams.aFrames[g->from].pos.z - t->trackParams.aFrames[g->to].pos.z) / g->secs;
            break;
        }
        l->cost += fabsf(c->p.z - z) / (speed > 0.05f ? speed : 0.05f);
    }
    qsort(links, nav.numLinks, sizeof(*links), by_from);
    logline("%d lift rides on the map", added);
}

/* Flag every node that stands on this floor surface. */
static uint8_t* deadly; /* floor the level's own scripts make deadly to touch */
static void mark_floor(int surf, uint8_t* flags)
{
    const rdFace* f = &W->surfaces[surf].surfaceInfo.face;
    if (f->normal.z < 0.3f) return;
    const float gx = nodes[0].p.x - nodes[0].ix * PILOT_GRID, gy = nodes[0].p.y - nodes[0].iy * PILOT_GRID, R = nav.radius * 0.6f;
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    const rdVector3* a = &W->aVertices[f->vertexPosIdx[0]];
    for (uint32_t i = 0; i < f->numVertices; ++i) {
        const rdVector3* q = &W->aVertices[f->vertexPosIdx[i]];
        if (q->x < x0) x0 = q->x; if (q->x > x1) x1 = q->x; if (q->y < y0) y0 = q->y; if (q->y > y1) y1 = q->y;
    }
    for (int cx = (int)floorf((x0 - gx) / PILOT_GRID); cx <= (int)ceilf((x1 - gx) / PILOT_GRID); ++cx)
        for (int cy = (int)floorf((y0 - gy) / PILOT_GRID); cy <= (int)ceilf((y1 - gy) / PILOT_GRID); ++cy)
            for (int i = nhead[nkey(cx, cy)]; i >= 0; i = nnext[i]) {
                const PilotNode* n = &nodes[i];
                if (n->ix != cx || n->iy != cy || n->mover >= 0) continue;
                const float z = a->z - (f->normal.x * (n->p.x - a->x) + f->normal.y * (n->p.y - a->y)) / f->normal.z;
                if (fabsf(n->p.z - nav.standHeight - z) > 0.05f) continue;
                /* Inside the outline, give or take part of a body's width. Corners run counterclockwise. */
                int in = 1;
                for (uint32_t k = 0; k < f->numVertices && in; ++k) {
                    const rdVector3 *u = &W->aVertices[f->vertexPosIdx[k]], *w = &W->aVertices[f->vertexPosIdx[(k + 1) % f->numVertices]];
                    const float ex = w->x - u->x, ey = w->y - u->y, len = hypotf(ex, ey);
                    if (len > 0.0001f && ((n->p.y - u->y) * ex - (n->p.x - u->x) * ey) / len < -R) in = 0;
                }
                if (in) flags[i] = 1;
            }
}

static void find_shafts(void);
static int load_nav(const char* level)
{
    char path[512];
    free(nodes); free(links); free(linkStart); free(nnext); nodes = NULL; links = NULL; linkStart = NULL; nnext = NULL;
    snprintf(path, sizeof(path), "%s/nav/%s.nav", arg, level);
    FILE* f = fopen(path, "rb");
    if (!f) { logline("no map %s", path); return 0; }
    if (fread(&nav, sizeof(nav), 1, f) != 1 || memcmp(nav.magic, "JKN4", 4)) { fclose(f); return 0; }
    nodes = malloc(nav.numNodes * sizeof(*nodes));
    links = malloc((nav.numLinks + 1) * sizeof(*links));
    int ok = fread(nodes, sizeof(*nodes), nav.numNodes, f) == (size_t)nav.numNodes && fread(links, sizeof(*links), nav.numLinks, f) == (size_t)nav.numLinks;
    fclose(f);
    if (!ok) return 0;
    if (!nhead) nhead = malloc(NHASH * sizeof(int));
    memset(nhead, 0xff, NHASH * sizeof(int));
    nnext = malloc(nav.numNodes * sizeof(int));
    for (int i = 0; i < nav.numNodes; ++i) { unsigned h = nkey(nodes[i].ix, nodes[i].iy); nnext[i] = nhead[h]; nhead[h] = i; }
    /* A jump that starts on a slope is hard to repeat, since nobody stands still there: rather from level ground. */
    for (int i = 0; i < nav.numLinks; ++i) {
        PilotLink* l = &links[i]; const PilotNode* n = &nodes[l->from]; int tilted = 0;
        if (l->type != PILOT_LINK_JUMP) continue;
        for (int d = 0; d < 8 && !tilted; ++d) if (n->nbr[d] >= 0) {
            const rdVector3* q = &nodes[n->nbr[d]].p;
            tilted = fabsf(q->z - n->p.z) > 0.45f * hypotf(q->x - n->p.x, q->y - n->p.y);
        }
        if (tilted) l->cost += 1.2f;
    }
    load_lifts(level);
    add_rides();
    linkStart = calloc(nav.numNodes + 2, sizeof(int));
    for (int i = 0; i < nav.numLinks; ++i) ++linkStart[links[i].from + 1];
    for (int i = 0; i < nav.numNodes; ++i) linkStart[i + 1] += linkStart[i];
    find_specks();
    find_shafts();
    /* Sectors and floors the level's own scripts make deadly. */
    free(deadly); deadly = calloc(nav.numNodes + 1, 1);
    snprintf(path, sizeof(path), "%s/nav/%s.avoid", arg, level);
    if ((f = fopen(path, "r"))) {
        char w[32]; int k;
        while (fscanf(f, "%31s", w) == 1) {
            if (*w == 's') { k = atoi(w + 1); if (k >= 0 && k < W->numSurfaces) mark_floor(k, deadly); }
            else if (*w == 'h') { k = atoi(w + 1); if (k >= 0 && k < (int)W->numSectors) hurtSec[k] = 1; }
            else { k = atoi(w); if (k >= 0 && k < (int)W->numSectors) avoidSec[k] = 2; }
        }
        fclose(f);
    }
    numSwitchDoors = 0; memset(doorRule, 0, sizeof(doorRule));
    snprintf(path, sizeof(path), "%s/nav/%s.doors", arg, level);
    if ((f = fopen(path, "r"))) {
        char line[200];
        while (numSwitchDoors < 64 && fgets(line, sizeof(line), f)) {
            SwitchDoor* d = &switchDoors[numSwitchDoors]; int used, k; char* c = line;
            if (sscanf(line, "side %d %d", &used, &k) == 2) { doorRule[used & 4095].side = k + 1; continue; }
            if (sscanf(line, "oneway %d %d", &used, &k) == 2) { doorRule[used & 4095].oneway = k + 1; continue; }
            if (sscanf(line, "key %d %d", &used, &k) == 2) { doorRule[used & 4095].key = k; continue; }
            if (sscanf(line, "shut %d", &used) == 1) { doorRule[used & 4095].shut = 1; continue; }
            d->n = 0;
            if (sscanf(c, "%d%n", &d->door, &used) != 1) continue;
            for (c += used; d->n < 8 && sscanf(c, "%d%n", &k, &used) == 1; c += used) d->surf[d->n++] = k;
            if (d->n) ++numSwitchDoors;
        }
        fclose(f);
    }
    load_gates(level);
    return 1;
}

/* ---- openings that are shut until somebody breaks them ---- */

static int gateSurf[32], numGates;
static uint8_t *nodeGate, *linkGate;

/* Distance from a surface's plane, and whether the point lies over the surface. */
static float over_surface(int s, const rdVector3* p, float margin, int* over)
{
    const rdFace* f = &W->surfaces[s].surfaceInfo.face;
    rdVector3 d; rdVector_Sub3(&d, p, &W->aVertices[f->vertexPosIdx[0]]);
    const float dist = rdVector_Dot3(&f->normal, &d);
    *over = 1;
    for (uint32_t i = 0; i < f->numVertices; ++i) {
        const rdVector3 *a = &W->aVertices[f->vertexPosIdx[i]], *b = &W->aVertices[f->vertexPosIdx[(i + 1) % f->numVertices]];
        rdVector3 e, in, q; rdVector_Sub3(&e, b, a); rdVector_Sub3(&q, p, a);
        rdVector_Cross3(&in, &f->normal, &e);
        const float len = rdVector_Len3(&in);
        if (len > 1e-6f && rdVector_Dot3(&in, &q) / len < -margin) *over = 0;
    }
    return dist;
}

static void load_gates(const char* level)
{
    char p[512], what[16]; int k;
    numGates = 0;
    nodeGate = realloc(nodeGate, nav.numNodes + 1); linkGate = realloc(linkGate, nav.numLinks + 1);
    memset(nodeGate, 0, nav.numNodes + 1); memset(linkGate, 0, nav.numLinks + 1);
    snprintf(p, sizeof(p), "%s/nav/%s.after", arg, level);
    FILE* f = fopen(p, "r");
    if (!f) return;
    while (fscanf(f, "%15s %d", what, &k) == 2) if (!strcmp(what, "pass") && k >= 0 && k < W->numSurfaces && W->surfaces[k].pAdjoin && numGates < 32) gateSurf[numGates++] = k;
    fclose(f);
    for (int g = 0; g < numGates; ++g) {
        int over;
        const rdFace* q = &W->surfaces[gateSurf[g]].surfaceInfo.face;
        const rdVector3 c = W->aVertices[q->vertexPosIdx[0]];
        float reach = 0.2f;
        for (uint32_t i = 1; i < q->numVertices; ++i) { rdVector3 d; rdVector_Sub3(&d, &W->aVertices[q->vertexPosIdx[i]], &c); if (rdVector_Len3(&d) + 0.2f > reach) reach = rdVector_Len3(&d) + 0.2f; }
        for (int i = 0; i < nav.numNodes; ++i) {
            if (nodeGate[i] || fabsf(nodes[i].p.x - c.x) > reach || fabsf(nodes[i].p.y - c.y) > reach || fabsf(nodes[i].p.z - c.z) > reach) continue;
            if (fabsf(over_surface(gateSurf[g], &nodes[i].p, 0.05f, &over)) < 0.06f && over) nodeGate[i] = g + 1; /* no body fits there while it is shut */
        }
        for (int i = 0; i < nav.numLinks; ++i) {
            const PilotLink* l = &links[i];
            if (linkGate[i] || dist3(&nodes[l->from].p, &c) > reach + 4) continue;
            rdVector3 a = nodes[l->from].p;
            for (int w = 0; w <= PILOT_WAY && !linkGate[i]; ++w) {
                rdVector3 b = nodes[l->to].p;
                if (w < PILOT_WAY) { b.x = l->way[w].x; b.y = l->way[w].y; b.z = l->way[w].z; if (b.x == 0 && b.y == 0 && b.z == 0) continue; }
                const float da = over_surface(gateSurf[g], &a, 0, &over), db = over_surface(gateSurf[g], &b, 0, &over);
                if (da * db < 0) {
                    rdVector3 m = b; rdVector_Sub3Acc(&m, &a); rdVector_Scale3Acc(&m, da / (da - db)); rdVector_Add3Acc(&m, &a);
                    over_surface(gateSurf[g], &m, 0.05f, &over);
                    if (over) linkGate[i] = g + 1;
                }
                a = b;
            }
        }
    }
    if (numGates) logline("%d openings to break", numGates);
}
static int gate_shut(int g) { return g && !surface_open(gateSurf[g - 1]); }

/* Closest node to a point: same height first, then anything near. */
static int nearest_node(const rdVector3* p, int moverId, int frame, float maxd, const SithSector* from)
{
    const float gx = nodes[0].p.x - nodes[0].ix * PILOT_GRID, gy = nodes[0].p.y - nodes[0].iy * PILOT_GRID;
    int cx = (int)lroundf((p->x - gx) / PILOT_GRID), cy = (int)lroundf((p->y - gy) / PILOT_GRID), best = -1;
    int span = (int)ceilf(maxd / PILOT_GRID);
    float bd = 1e9f;
    for (int ax = -span; ax <= span; ++ax) for (int ay = -span; ay <= span; ++ay)
        for (int i = nhead[nkey(cx + ax, cy + ay)]; i >= 0; i = nnext[i]) {
            const PilotNode* n = &nodes[i];
            if (n->ix != cx + ax || n->iy != cy + ay || !in_season(i)) continue;
            if (moverId >= 0 ? (n->mover != moverId || n->frame != frame) : n->mover >= 0) continue;
            float dz = fabsf(n->p.z - p->z);
            if (moverId < 0 && dz > 0.35f) continue;
            float d = hypotf(n->p.x - p->x, n->p.y - p->y) + (moverId >= 0 ? 0 : dz * 3) + (speck[i] ? 0.6f : 0);
            if (moverId >= 0) { /* on the roof of a cabin or inside it? */
                const SithThing* t = &W->aThings[moverId];
                if (frame < (int)t->trackParams.loadedFrames && fabsf(n->p.z - t->trackParams.aFrames[frame].pos.z - p->z + t->position.z) > 0.06f) d += fminf(fabsf(n->p.z - t->trackParams.aFrames[frame].pos.z - p->z + t->position.z) * 2, 0.5f);
            }
            if (d >= bd) continue;
            if (from && n->sec != (int)(from - W->aSectors)) {
                /* Rooms can overlap in space: is it really this one? */
                rdVector3 q = n->p;
                const SithSector* s = sithCollision_FindSectorInRadius((SithSector*)from, p, &q, 0.0);
                if (!s || (int)(s - W->aSectors) != n->sec) d += 0.5f;
                if (d >= bd) continue;
            }
            bd = d; best = i;
        }
    return best;
}

static int here(void)
{
    if (standing && can_move(standing)) {
        int n = nearest_node(&me->position, thing_id(standing), frame_of(standing), 0.25f, NULL);
        if (n >= 0 && !mover_moving(standing)) return n;
    }
    int span = -1;
    for (float r = 0.1f; r <= 0.41f && span < 0; r *= 2) span = nearest_node(&me->position, -1, 0, r, me->sector);
    return span;
}

/* On a beam with the shoulder to the wall: his middle is over its edge. */
static int rim_here(void)
{
    if (!onGround || !nav.numNodes) return -1;
    const float gx = nodes[0].p.x - nodes[0].ix * PILOT_GRID, gy = nodes[0].p.y - nodes[0].iy * PILOT_GRID;
    const int cx = (int)lroundf((me->position.x - gx) / PILOT_GRID), cy = (int)lroundf((me->position.y - gy) / PILOT_GRID); int best = -1; float bd = 0.06f;
    for (int ax = -1; ax <= 1; ++ax) for (int ay = -1; ay <= 1; ++ay)
        for (int i = nhead[nkey(cx + ax, cy + ay)]; i >= 0; i = nnext[i]) {
            const PilotNode* n = &nodes[i];
            if (!(n->flags & PILOT_NODE_RIM) || n->ix != cx + ax || n->iy != cy + ay || fabsf(n->p.z - me->position.z) > 0.04f) continue;
            const float d = hypotf(n->p.x - me->position.x, n->p.y - me->position.y);
            if (d < bd) { bd = d; best = i; }
        }
    return best;
}

static int model_box(const SithThing* m, rdVector3* lo, rdVector3* hi)
{
    if (m->renderData.type != RD_THING_MODEL3 || !m->renderData.model3) return 0;
    const rdGeoset* g = &m->renderData.model3->aGeos[0];
    lo->x = lo->y = lo->z = 1e9f; hi->x = hi->y = hi->z = -1e9f;
    for (uint32_t k = 0; k < g->numMeshes; ++k) for (uint32_t v = 0; v < g->aMeshes[k].numVertices; ++v) {
        const rdVector3* q = &g->aMeshes[k].aVertices[v];
        if (q->x < lo->x) lo->x = q->x; if (q->x > hi->x) hi->x = q->x;
        if (q->y < lo->y) lo->y = q->y; if (q->y > hi->y) hi->y = q->y;
        if (q->z < lo->z) lo->z = q->z; if (q->z > hi->z) hi->z = q->z;
    }
    return lo->x <= hi->x;
}

/* The part of it between two heights only: a statue is slimmer at the feet than at the shoulders. */
static int model_slab(const SithThing* m, float from, float to, rdVector3* lo, rdVector3* hi)
{
    const rdGeoset* g = &m->renderData.model3->aGeos[0];
    lo->x = lo->y = 1e9f; hi->x = hi->y = -1e9f; lo->z = from; hi->z = to;
    for (uint32_t k = 0; k < g->numMeshes; ++k) for (uint32_t f = 0; f < g->aMeshes[k].numFaces; ++f) {
        const rdFace* face = &g->aMeshes[k].faces[f];
        for (uint32_t v = 0; v < face->numVertices; ++v) {
            rdVector3 a = g->aMeshes[k].aVertices[face->vertexPosIdx[v]], b = g->aMeshes[k].aVertices[face->vertexPosIdx[(v + 1) % face->numVertices]];
            if (a.z > b.z) { const rdVector3 c = a; a = b; b = c; }
            if (b.z < from || a.z > to) continue;
            for (int e = 0; e < 2; ++e) {
                const float z = e ? fminf(to, b.z) : fmaxf(from, a.z), u = b.z - a.z > 1e-5f ? (z - a.z) / (b.z - a.z) : (float)e;
                const float x = a.x + (b.x - a.x) * u, y = a.y + (b.y - a.y) * u;
                lo->x = fminf(lo->x, x); hi->x = fmaxf(hi->x, x); lo->y = fminf(lo->y, y); hi->y = fmaxf(hi->y, y);
            }
        }
    }
    return lo->x <= hi->x;
}

/* Every node a mover's body would touch at a given pose. */
static void cover_nodes(int t, const rdMatrix34* m, const rdVector3* pos, const rdVector3* lo, const rdVector3* hi, void (*mark)(int node, int mover))
{
    const float gx = nodes[0].p.x - nodes[0].ix * PILOT_GRID, gy = nodes[0].p.y - nodes[0].iy * PILOT_GRID, R = nav.radius * 0.985f;
    float far2 = 0;
    for (int k = 0; k < 4; ++k) { float x = k & 1 ? hi->x : lo->x, y = k & 2 ? hi->y : lo->y; if (x * x + y * y > far2) far2 = x * x + y * y; }
    float zz = fmaxf(fabsf(hi->z), fabsf(lo->z)), rad = sqrtf(far2 + zz * zz) + 0.1f;
    if (rad > 6) rad = 6;
    int cx = (int)lroundf((pos->x - gx) / PILOT_GRID), cy = (int)lroundf((pos->y - gy) / PILOT_GRID), span = (int)(rad / PILOT_GRID) + 1;
    for (int ax = -span; ax <= span; ++ax) for (int ay = -span; ay <= span; ++ay)
        for (int i = nhead[nkey(cx + ax, cy + ay)]; i >= 0; i = nnext[i]) {
            if (nodes[i].ix != cx + ax || nodes[i].iy != cy + ay || nodes[i].mover == t) continue;
            rdVector3 d; rdVector_Sub3(&d, &nodes[i].p, pos);
            float lx = rdVector_Dot3(&d, &m->rvec), ly = rdVector_Dot3(&d, &m->lvec), lz = rdVector_Dot3(&d, &m->uvec);
            if (lx < lo->x - R || lx > hi->x + R || ly < lo->y - R || ly > hi->y + R || lz < lo->z - R || lz > hi->z + R) continue;
            mark(i, t);
        }
}

/* Lift shafts: floor that some platform's body passes through on its way.
   Fine to cross, no place to stand about. */
static uint8_t* shaft;
static void mark_shaft(int i, int t) { (void)t; shaft[i] = 1; }
static void find_shafts(void)
{
    free(shaft); shaft = calloc(nav.numNodes + 1, 1);
    for (int t = 0; t < numThingsAtLoad; ++t) {
        const SithThing* m = &W->aThings[t]; rdVector3 lo, hi;
        const Spawner* sp = NULL;
        for (int k = 0; k < numSpawners; ++k) if (spawners[k].ghost == t) sp = &spawners[k];
        if (sp) { hi = sp->half; rdVector_Neg3(&lo, &hi); }
        else if (!m->type || !can_move(m) || !(m->flags & SITH_TF_STANDABLE) || !model_box(m, &lo, &hi)) continue;
        for (int f = 0; f + 1 < (int)m->trackParams.loadedFrames && f < 24; ++f) {
            const rdVector3 *a = &m->trackParams.aFrames[f].pos, *b = &m->trackParams.aFrames[f + 1].pos;
            if (fabsf(a->z - b->z) < 0.05f) continue; /* what slides sideways pushes, it does not crush */
            float len = rdVector_Dist3(a, b);
            int n = (int)(len / 0.12f) + 1;
            if (n > 80) n = 80;
            rdMatrix34 mat; rdMatrix_BuildRotate34(&mat, &m->trackParams.aFrames[f].rot);
            for (int k = 0; k <= n; ++k) {
                rdVector3 q = {a->x + (b->x - a->x) * k / n, a->y + (b->y - a->y) * k / n, a->z + (b->z - a->z) * k / n};
                cover_nodes(t, &mat, &q, &lo, &hi, mark_shaft);
            }
        }
    }
}

/* Floor that is a running conveyor belt. */
static uint8_t* belt; static uint32_t beltAt;
static void find_belts(void)
{
    if (beltAt && now - beltAt < 4000) return;
    beltAt = now;
    memset(belt, 0, nav.numNodes);
    for (int k = 0; k < W->numSurfaces; ++k) {
        SithSurface* s = &W->surfaces[k]; rdVector3 v;
        if (!(s->flags & SITH_SURFACE_SCROLLING) || s->surfaceInfo.face.normal.z < 0.6f) continue;
        sithSurface_DetachThing(s, &v);
        if (hypotf(v.x, v.y) > 0.05f) mark_floor(k, belt);
    }
}

/* Movers in the way right now, marked on the nodes they cover. */
static uint32_t* coverStamp; static int16_t* coverBy; static uint32_t coverNow;
static void mark_cover(int i, int t) { coverStamp[i] = coverNow; coverBy[i] = (int16_t)t; }
static uint8_t post[4096]; /* no door: it only stands or creeps about, and one walks round it */
static uint8_t noBoard[4096]; /* and up onto it only where the plan says so: each was measured without the others about it */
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
    for (int t = 0; t < W->numThings + 1; ++t) {
        const SithThing* m = &W->aThings[t]; rdVector3 lo, hi;
        if (!m->type || !can_move(m) || m->collide != SITH_COLLIDE_FACE || (m->flags & (SITH_TF_DISABLED | SITH_TF_DESTROYED))) continue;
        if (!model_box(m, &lo, &hi)) continue;
        if (post[t & 4095]) {
            for (float z = lo.z, top = hi.z; z < top; z += 0.08f) if (model_slab(m, z, z + 0.08f, &lo, &hi)) cover_nodes(t, &m->orient, &m->position, &lo, &hi, mark_cover);
            continue;
        }
        cover_nodes(t, &m->orient, &m->position, &lo, &hi, mark_cover);
    }
}

/* ---- path search ---- */

/* Mines: things that go off when somebody comes within their reach. */
static int mines[64], numMines; static uint8_t* mined;
static void look_for_mines(void)
{
    static uint32_t at; static int numNodesThen;
    if (mined && now - at < 700 && numNodesThen == nav.numNodes) return;
    at = now;
    int found[64], n = 0;
    for (int i = 0; i < W->numThings + 1 && n < 64; ++i) {
        const SithThing* t = &W->aThings[i];
        if (t->type == SITH_THING_WEAPON && t->sector && t->weaponParams.flags & SITH_WF_PROXIMITY && !(t->flags & (SITH_TF_DISABLED | SITH_TF_DESTROYED))) found[n++] = i;
    }
    if (mined && numNodesThen == nav.numNodes && n == numMines && !memcmp(found, mines, n * sizeof(int))) return;
    if (numNodesThen != nav.numNodes) { free(mined); mined = NULL; }
    if (!mined) mined = malloc(nav.numNodes + 1);
    numNodesThen = nav.numNodes; numMines = n; memcpy(mines, found, n * sizeof(int));
    memset(mined, 0, nav.numNodes);
    for (int k = 0; k < n; ++k) {
        const SithThing* t = &W->aThings[mines[k]]; const float reach = t->collideSize + me->collideSize + 0.05f;
        for (int i = 0; i < nav.numNodes; ++i) if (rdVector_DistSquared3(&nodes[i].p, &t->position) < reach * reach) mined[i] = 1;
    }
}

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

/* Links that failed in practice cost more the next time. Floor where something
   kept us from getting through is left alone for a while. */
static uint8_t* linkFails;
static uint32_t* blockUntil;
static void block_floor(const rdVector3* p, float r, uint32_t ms)
{
    const float gx = nodes[0].p.x - nodes[0].ix * PILOT_GRID, gy = nodes[0].p.y - nodes[0].iy * PILOT_GRID;
    int cx = (int)lroundf((p->x - gx) / PILOT_GRID), cy = (int)lroundf((p->y - gy) / PILOT_GRID), span = (int)ceilf(r / PILOT_GRID);
    for (int ax = -span; ax <= span; ++ax) for (int ay = -span; ay <= span; ++ay)
        for (int i = nhead[nkey(cx + ax, cy + ay)]; i >= 0; i = nnext[i])
            if (nodes[i].mover < 0 && hypotf(nodes[i].p.x - p->x, nodes[i].p.y - p->y) <= r && fabsf(nodes[i].p.z - p->z) < 0.12f) blockUntil[i] = now + ms;
}
static int assumeMover = -1, assumeFrame; /* a lift we intend to wait for */

static int path[60000], pathLink[60000], pathN;
static float pathCost;

/* Will this closed door open for someone standing at node n? */
static int door_opens(int d, int n)
{
    if (spawned(d) || W->aThings[d].curframe != 0) return 1;
    if (doorRule[d & 4095].shut) return 0;
    if (doorRule[d & 4095].key && sithInventory_GetInventory(me, doorRule[d & 4095].key) < 1) return 0;
    if (coverStamp[n] == coverNow) return 1; /* already past the question */
    if (doorRule[d & 4095].side && !doorRule[d & 4095].opened && nodes[n].sec != doorRule[d & 4095].side - 1) return 0;
    return !doorRule[d & 4095].oneway || nodes[n].sec == doorRule[d & 4095].oneway - 1;
}

/* The jumps were measured with the machinery out of the way. Does some moving
   thing stand in the arc of this one at the moment? */
static uint32_t* linkShut; static uint8_t* linkBarred;
static int link_blocked(int li)
{
    const PilotLink* l = &links[li];
    if (l->type == PILOT_LINK_SWIM) { /* a lift that is a hatch at the same time */
        const PilotNode *a = &nodes[l->from], *b = &nodes[l->to];
        rdVector3 d; rdVector_Sub3(&d, &b->p, &a->p);
        const float len = rdVector_Normalize3Acc(&d);
        return pilot_sweep(&W->aSectors[a->sec], &a->p, &d, len, me->moveSize * 0.9f) < len - 0.001f && pilot_hitThing && can_move(pilot_hitThing) ? thing_id(pilot_hitThing) + 1 : 0;
    }
    if (l->type != PILOT_LINK_DROP && l->type != PILOT_LINK_JUMP && l->type != PILOT_LINK_CLIMB && l->type != PILOT_LINK_PUSH && l->type != PILOT_LINK_SQUEEZE) return 0;
    const int from = nodes[l->from].mover, to = nodes[l->to].mover;
    rdVector3 p = {l->way[0].x, l->way[0].y, l->way[0].z};
    SithSector* s = sithCollision_FindSectorInRadius(&W->aSectors[nodes[l->from].sec], &nodes[l->from].p, &p, 0.0);
    for (int k = 1; k < PILOT_WAY && s; ++k) {
        rdVector3 q = {l->way[k].x, l->way[k].y, l->way[k].z}, d;
        rdVector_Sub3(&d, &q, &p);
        const float len = rdVector_Normalize3Acc(&d);
        if (len < 0.001f) continue;
        if (pilot_sweep(s, &p, &d, len, me->moveSize * (l->type == PILOT_LINK_SQUEEZE ? 0.9f : 1.04f)) < len - 0.001f && pilot_hitThing && can_move(pilot_hitThing)) {
            const int m = thing_id(pilot_hitThing);
            /* Through a narrow opening with a door in it: only one that opens from here. */
            if (l->type == PILOT_LINK_SQUEEZE && !spawned(m) && !is_locked(m) && door_opens(m, l->from)) return 0;
            if (m != from && m != to) return m + 1;
        }
        s = sithCollision_FindSectorInRadius(s, &p, &q, 0.0);
        p = q;
    }
    return 0;
}

/* A* to any node stamped as a goal. Returns 1 and fills path[]. */
static uint32_t openNow;
/* For finding out why there is no way: rules left out of the search. */
enum { RELAX_LOCKS = 1, RELAX_AVOID = 2, RELAX_FAILS = 4, RELAX_LIFTS = 8 };
static int relax;
/* How many steps of deck there are past the place where one steps onto it, at
   the stop where there is most room (near a ceiling the map shows less of it). */
static int deck_beyond(const PilotLink* l)
{
    const int d = ((int)lroundf(-l->yaw / 45) % 8 + 8) % 8; /* clockwise from +y */
    int best = 0;
    for (int i = linkStart[l->from]; i < linkStart[l->from + 1]; ++i) {
        const PilotLink* o = &links[i];
        if (o->type != PILOT_LINK_STEPON || o->yaw != l->yaw || nodes[o->to].mover != nodes[l->to].mover) continue;
        int n = o->to, k = 0;
        while (k < 3 && nodes[n].nbr[d] >= 0 && nodes[nodes[n].nbr[d]].mover == nodes[n].mover) { n = nodes[n].nbr[d]; ++k; }
        if (k > best) best = k;
    }
    return best;
}
static int noCore;
static int search_path(int start, const rdVector3* target, float slack, float maxCost)
{
    pathN = 0;
    if (start < 0) return 0;
    heapN = 0; ++openNow;
    gCost[start] = 0; cameFrom[start] = -1; cameLink[start] = -1; openStamp[start] = openNow;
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
                if (nodes[m].ledge) c += 0.05f;
                if (nodes[m].wall) c += 0.012f;
                if (nodes[m].flags & PILOT_NODE_NEARDEATH) c += 0.05f;
                if (shaft[m]) c += 0.15f;
                if (belt[m]) c += 0.1f;
            } else {
                li = linkStart[n] + e - (isWater ? 6 : 8);
                const PilotLink* l = &links[li];
                m = l->to;
                c = l->cost + linkFails[li] * 6.0f + l->risk * 24.0f; /* a fall costs half a minute */
                if (l->type == PILOT_LINK_JUMP || l->type == PILOT_LINK_CLIMB) c += 1.0f + l->runway * 2; /* lining it up takes time */
                else if (l->type == PILOT_LINK_STEPON) c += 1.5f * (3 - deck_beyond(l)); /* room to come to a stop */
                else if (l->type == PILOT_LINK_DROP) c += 0.6f;
                if (belt[n] && l->type != PILOT_LINK_DOCK && l->type != PILOT_LINK_RIDE) c += 6; /* no steady place to take off from */
                if (linkBarred && linkBarred[li]) continue; /* the plan knows better */
                if ((linkFails[li] > 4 || linkShut[li] > now) && !(relax & RELAX_FAILS)) continue;
                if (shaft[m]) c += 1.5f;
                if (l->harm > 0 && me->actorParams.health < l->harm + 15) c += 6;
            }
            if (closed[m] == closedNow) continue;
            if (li >= 0 && links[li].type == PILOT_LINK_STEPOFF && !lift_runs(a->mover) && !starts_itself(a->mover)) continue; /* off it in passing, but it is not going anywhere */
            const PilotNode* b = &nodes[m];
            if (!in_season(m)) continue;
            if (isWater && W->aSectors[a->sec].flags & SITH_SECTOR_USETHRUST) {
                /* No swimming up a strong current. */
                const rdVector3* t = &W->aSectors[a->sec].thrust; const float push = rdVector_Len3(t);
                rdVector3 d; rdVector_Sub3(&d, &b->p, &a->p);
                const float with = rdVector_Dot3(&d, t) / (push * rdVector_Len3(&d) + 1e-6f);
                if (push > 1.1f && with < -0.3f && !(relax & RELAX_FAILS)) continue;
                if (with < 0) c *= 1 + push * (push > 0.8f ? 8 : 3);
            }
            if (noCore && b->sec != a->sec && W->aSectors[b->sec].flags & SITH_SECTOR_USETHRUST && W->aSectors[b->sec].thrust.z > 4.2f) continue; /* it would carry him up and away */
            if ((gate_shut(nodeGate[m]) || (li >= 0 && gate_shut(linkGate[li]))) && !(relax & RELAX_LOCKS)) continue;
            if (li >= 0 && links[li].harm > me->actorParams.health - 3 && links[li].harm > 0) c += 12; /* a fall he would not survive: any other way, or some health on the way there */
            if (avoidSec[b->sec] && avoidSec[nodes[start].sec]) c += 1; /* in there already: out again, the short way */
            if ((((avoidSec[b->sec] && !avoidSec[nodes[start].sec]) || deadly[m]) && !(relax & RELAX_AVOID)) || (blockUntil[m] > now && !(relax & RELAX_FAILS))) continue;
            if (hurtSec[b->sec]) c += 0.25f;
            if (mined && mined[m]) c += mined[n] ? 1 : 6;
            if (b->mover >= 0 && a->mover < 0 && noBoard[b->mover & 4095]) continue;
            if (b->mover >= 0) {
                /* A lift that is elsewhere can still be used if it can be called
                   or comes back by itself. */
                if (li >= 0 && links[li].type == PILOT_LINK_STEPON) {
                    if (!lift_runs(b->mover)) continue;
                } else if (a->mover != b->mover && !(b->mover == assumeMover && b->frame == assumeFrame)) {
                    const int here = mover_at(b->mover, b->frame);
                    const LiftCall* call = here ? NULL : lift_call(b->mover, b->frame);
                    if (!here && !call && !(relax & RELAX_LIFTS)) continue;
                    if (runsAlone[b->mover & 4095] && lift_runs(b->mover)) c += own_wait(b->mover, b->frame, gCost[n] + c) + (role && mate && other->alive && other->lift == b->mover + 1 ? 5 : 0); /* one each, if there are several */
                    else if (!here) c += call && call->n ? 6 : 4;
                }
            }
            if (coverStamp[m] == coverNow && post[coverBy[m] & 4095]) { /* whoever is up against it may only step away */
                const rdVector3* q = &W->aThings[coverBy[m]].position;
                if (coverStamp[n] != coverNow || coverBy[n] != coverBy[m] || hypotf(b->p.x - q->x, b->p.y - q->y) < hypotf(a->p.x - q->x, a->p.y - q->y)) continue;
                c += 0.3f;
            }
            else if (coverStamp[m] == coverNow) {
                if ((is_locked(coverBy[m]) || !door_opens(coverBy[m], n)) && !(relax & RELAX_LOCKS)) continue;
                c += coverStamp[n] == coverNow ? 0.05f : 2.5f;
            }
            float g = gCost[n] + c;
            if (openStamp[m] == openNow && g >= gCost[m]) continue;
            openStamp[m] = openNow; gCost[m] = g; cameFrom[m] = n; cameLink[m] = li;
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
static int find_path(int start, const rdVector3* target, float slack, float maxCost)
{
    pathN = 0;
    if (start < 0) return 0;
    mark_movers(); find_belts();
    for (int tries = 0; search_path(start, target, slack, maxCost); ++tries) {
        int bad = 0;
        for (int i = 1; i < pathN; ++i) {
            const int li = pathLink[i], m = li >= 0 ? link_blocked(li) : 0;
            if (m) { linkShut[li] = now + (mover_moving(&W->aThings[m - 1]) ? 3000 : 15000); ++bad; }
        }
        if (!bad || tries >= 25) return 1;
    }
    return 0;
}

/* Which rule keeps us from the goals stamped just now? */
static void explain_no_path(int start, const rdVector3* target, float slack)
{
    static const struct { int bits; const char* what; } R[] = {{RELAX_LOCKS, "locked doors"}, {RELAX_AVOID, "avoided sectors"}, {RELAX_FAILS, "failed jumps and blocked floor"}, {RELAX_LIFTS, "lifts out of reach"}, {15, "all of these"}};
    for (int i = 0; i < 5; ++i) {
        relax = R[i].bits;
        const int ok = search_path(start, target, slack, 1e9f);
        relax = 0;
        if (!ok) continue;
        logline("  there would be a way (%d nodes) but for %s", pathN, R[i].what);
        for (int k = 1; k < pathN; ++k) {
            const PilotNode* b = &nodes[path[k]]; const int li = pathLink[k];
            const char* why = avoidSec[b->sec] || deadly[path[k]] ? "avoided" : blockUntil[path[k]] > now ? "blocked" : coverStamp[path[k]] == coverNow && (is_locked(coverBy[path[k]]) || !door_opens(coverBy[path[k]], path[k - 1])) ? "locked" : li >= 0 && (linkFails[li] > 4 || linkShut[li] > now) ? "failed link" : b->mover >= 0 && nodes[path[k - 1]].mover != b->mover && !mover_at(b->mover, b->frame) && !lift_call(b->mover, b->frame) ? "lift away" : gate_shut(nodeGate[path[k]]) || (li >= 0 && gate_shut(linkGate[li])) ? "not broken open" : NULL;
            if (why) {
                logline("  first at %.2f %.2f %.2f sector %d mover %d frame %d: %s", b->p.x, b->p.y, b->p.z, b->sec, b->mover, b->frame, why);
                if (*why == 'l') { const int d = coverBy[path[k]] & 4095; logline("  door %d: given up on %d, needs item %d and he has %.0f of it, from room %d", d, locked[d], doorRule[d].key, doorRule[d].key ? sithInventory_GetInventory(me, doorRule[d].key) : 0, nodes[path[k - 1]].sec); }
                break;
            }
        }
        pathN = 0;
        return;
    }
    relax = 15; search_path(start, target, slack, 1e9f); relax = 0;
    int near = -1; float d = 1e9f;
    for (int i = 0; i < nav.numNodes && target; ++i) if (openStamp[i] == openNow && dist3(&nodes[i].p, target) < d) { d = dist3(&nodes[i].p, target); near = i; }
    if (near < 0) logline("  no way at all, whatever is left out");
    else logline("  no way at all, whatever is left out; as far as %.2f %.2f %.2f sector %d mover %d", nodes[near].p.x, nodes[near].p.y, nodes[near].p.z, nodes[near].sec, nodes[near].mover);
    pathN = 0;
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
            if (c->pThingCollided->type == SITH_THING_ACTOR || c->pThingCollided->type == SITH_THING_PLAYER) continue; /* a guard before the switch will not stand there for ever */
            if (c->pThingCollided->type != SITH_THING_ITEM && c->pThingCollided->type != SITH_THING_WEAPON && (c->pThingCollided->flags & SITH_TF_CAPTURED)) break;
        }
    }
    sithCollision_DecreaseStackLevel();
    return hit;
}

/* The same from where he is, looking this way: 1 if the wanted one takes the Use.
   What takes it is left in useSurf or useThing. */
static int useSurf, useThing; static float useDist;
static int use_meets(float y, float p, int surf, int thing)
{
    const float a = y * 0.0174532925f, e = p * 0.0174532925f;
    rdVector3 eye = me->position, d = {-sinf(a) * cosf(e), cosf(a) * cosf(e), sinf(e)};
    rdVector_Add3Acc(&eye, &me->actorParams.eyeOffset);
    useSurf = useThing = -1; useDist = 0;
    SithSector* es = sithCollision_FindSectorInRadius(me->sector, &me->position, &eye, 0.0);
    if (!es) return 0;
    sithCollision_SearchForCollisions(es, me, &eye, &d, me->moveSize + 0.1f, 0.025f, RAYCAST_2);
    for (SithCollision* c = sithCollision_PopStack(); c; c = sithCollision_PopStack()) {
        useDist = c->distance;
        if (c->type & SITHCOLLISION_WORLD) {
            if (c->surface->flags & SITH_SURFACE_COG_LINKED) { useSurf = (int)(c->surface - W->surfaces); break; }
        } else if (c->type & SITHCOLLISION_THING) {
            const SithThing* t = c->pThingCollided;
            if (t->type != SITH_THING_ITEM && t->type != SITH_THING_WEAPON && (t->flags & SITH_TF_CAPTURED)) { useThing = thing_id(t); break; }
        }
    }
    sithCollision_DecreaseStackLevel();
    return surf >= 0 ? useSurf == surf : useThing == thing;
}

/* For the log: what lies along his line of fire, up to the first wall. */
static void say_line_of_fire(void)
{
    const float a = yaw * 0.0174532925f, e = pitch * 0.0174532925f;
    rdVector3 from = me->position, d = {-sinf(a) * cosf(e), cosf(a) * cosf(e), sinf(e)};
    char out[400]; int n = 0;
    out[0] = 0;
    sithCollision_SearchForCollisions(me->sector, me, &from, &d, 12.0f, 0.0f, 0);
    for (SithCollision* c = sithCollision_PopStack(); c && n < (int)sizeof(out) - 90; c = sithCollision_PopStack()) {
        if (c->type & SITHCOLLISION_THING) {
            const SithThing* t = c->pThingCollided;
            n += snprintf(out + n, sizeof(out) - n, " thing %d %s type %d hp %.0f at %.2f;", thing_id(t), t->pTemplate ? t->pTemplate->aName : "?", (int)t->type, t->type == SITH_THING_ACTOR ? t->actorParams.health : 0.0f, c->distance);
        } else if (c->type & SITHCOLLISION_WORLD) { n += snprintf(out + n, sizeof(out) - n, " surface %d at %.2f", (int)(c->surface - W->surfaces), c->distance); break; }
    }
    sithCollision_DecreaseStackLevel();
    logline("line of fire %.1f/%.1f from %.2f %.2f %.2f:%s", yaw, pitch, from.x, from.y, from.z, out);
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
static void add_use_spots(int surf, int thing, int on)
{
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
    /* Rather not from the very end of the arm's reach: nobody stands that exactly. */
    const int before = numAims;
    for (int slack = 1; slack >= 0 && numAims == before; --slack)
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
                if (slack) {
                    rdVector3 off = {n->p.x - at.x, n->p.y - at.y, 0}, back = n->p;
                    if (rdVector_Normalize3Acc(&off) > 0.03f) {
                        rdVector_ScaleAdd3Acc(&back, &off, 0.03f);
                        if (!use_hits(&back, &W->aSectors[n->sec], &at, surf, thing)) continue;
                    }
                }
                aims[numAims].node = i; aims[numAims++].at = at;
            }
    }
}

static int shotFor = -1; /* what the list of spots was last made for, if it was to break something */
static void find_use_spots(int surf, int thing, int on) { numAims = 0; shotFor = -1; add_use_spots(surf, thing, on); }

/* How hard the water or air of a room pushes. A swimmer makes about 1.2. */
static float current(int sec)
{
    const SithSector* s = &W->aSectors[sec];
    return s->flags & SITH_SECTOR_USETHRUST ? rdVector_Len3(&s->thrust) : 0;
}

/* Draughts that come and go. They blow hard for a moment and then rest for a few seconds. */
static struct { uint8_t blowing, pulses; uint32_t since, lull, from; } gust[2048];
static void forget_path(void);
static void watch_wind(void)
{
    static float windWas[2048];
    for (int i = 0; i < W->numSectors && i < 2048; ++i) {
        if (!(W->aSectors[i].flags & SITH_SECTOR_USETHRUST)) { if (avoidSec[i] == 4) { avoidSec[i] = 0; forget_path(); } continue; }
        const float v = current(i);
        if (cogsWatched && fabsf(v - windWas[i]) > 1) { logline("wind in %d %.1f -> %.1f", i, windWas[i], v); windWas[i] = v; }
        if (v > 0.6f && !gust[i].blowing) { if (gust[i].since) gust[i].lull = now - gust[i].since; gust[i].blowing = 1; }
        else if (v < 0.25f && gust[i].blowing) { gust[i].blowing = 0; gust[i].pulses = 1; gust[i].since = now; }
        if (v > 0.6f) { if (!gust[i].from) gust[i].from = now; } else gust[i].from = 0;
        /* One that blows for good, and sideways hard enough to carry off anybody: no way through until something stops it. */
        const rdVector3* t = &W->aSectors[i].thrust;
        if (gust[i].from && now - gust[i].from > 1500 && hypotf(t->x, t->y) > 5.5f && !(W->aSectors[i].flags & SITH_SECTOR_UNDERWATER)) { if (!avoidSec[i]) avoidSec[i] = 4; }
        else if (avoidSec[i] == 4 && (!gust[i].from || hypotf(t->x, t->y) < 4.0f)) { avoidSec[i] = 0; forget_path(); } /* dying down is enough */
    }
}
static int gusty(int sec) { return sec >= 0 && sec < 2048 && gust[sec].pulses; }
/* Off his feet in an updraught that never rests. */
static int lifted(void) { return !onGround && me->sector->flags & SITH_SECTOR_USETHRUST && !gusty(me->sector - W->aSectors) && me->sector->thrust.z > W->gravity; }
/* 1 while it is no time to go in there: it blows, or will before one is through. */
static int blows_soon(int sec, uint32_t need)
{
    if (!gusty(sec)) return 0;
    if (gust[sec].blowing) return 1;
    const uint32_t calm = now - gust[sec].since, lull = gust[sec].lull ? gust[sec].lull : 8000; /* the first calm ever: something switched it off, for a while at least */
    if (calm < 350) return 0; /* never a better moment */
    if (calm > lull + 2500) return 0; /* they are as regular as clocks: this one has been stopped */
    return calm + need > lull;
}

/* Places to break a surface from: a clear line to its middle, or to a wall close
   enough for the blast to reach it, and out of the blast oneself. */
static rdVector3 hits[200]; static int numHits; /* where a blast reaches the surface */
#define BLAST_AWAY 0.95f /* the concussion rifle's blast reaches 0.8 */
static float hitFar[200];
static int bladeOnly;
static float cutReach = 0.5f; /* how far the blade is thought to reach: less after a few cuts in vain */
static void find_shot_spots(int surf, int thing)
{
    static const void* reachFor; static int reachStep = -1;
    if (reachFor != (const void*)W->surfaces || reachStep != stepIdx) { reachFor = W->surfaces; reachStep = stepIdx; cutReach = 0.5f; }
    static uint32_t lastAt;
    const int key = (thing >= 0 ? -2 - thing : surf) + (bladeOnly ? 1000000 : 0);
    if (key == shotFor && now - lastAt < 4000 && numAims) return;
    shotFor = key; lastAt = now; numAims = 0;
    if (thing >= 0) { /* a stuck door: any clear line to its middle does */
        const rdVector3 c = W->aThings[thing].position;
        hits[0] = hits[1] = c; numHits = 0;
        if (W->aThings[thing].type == SITH_THING_ACTOR) { /* a gun in the wall: from wherever there is a line to it, with room to spare if possible */
            for (float wide = 0.035f; numAims < 6 && wide > 0.01f; wide *= 0.4f) for (int i = role; i < nav.numNodes && numAims < 90; i += 1 + (i & 1)) {
                const PilotNode* q = &nodes[i];
                const float d = dist3(&q->p, &c);
                if (d > 4.4f || d < 0.35f || q->mover >= 0 || !in_season(i) || nodeGate[i] || q->ledge || ((q->ix + q->iy) & 1) || deadly[i] || avoidSec[q->sec] || q->flags & PILOT_NODE_WATER) continue;
                rdVector3 eye = q->p, a; rdVector_Add3Acc(&eye, &me->actorParams.eyeOffset);
                SithSector* s = sithCollision_FindSectorInRadius(&W->aSectors[q->sec], &q->p, &eye, 0.0);
                rdVector_Sub3(&a, &c, &eye);
                const float len = rdVector_Normalize3Acc(&a);
                if (!s || fabsf(a.z) > 0.9f || pilot_sweep(s, &eye, &a, len + 0.1f, wide) < len - W->aThings[thing].moveSize - 0.02f) continue; /* the sweep looks through the living */
                aims[numAims].node = i; aims[numAims++].at = c;
                if (getenv("OPENJKDF2_PILOT_TRACE") && numAims <= 40) logline("line to %d, %.3f wide, from %.2f %.2f %.2f, %.2f away", thing, wide, q->p.x, q->p.y, q->p.z, d);
            }
            return;
        }
        for (int pass = 0; pass < (bladeOnly ? 1 : 2); ++pass) /* the places right at it first */
        for (int i = 0; i < nav.numNodes && numAims < (pass ? 80 : 40); ++i) {
            const PilotNode* q = &nodes[i];
            const float d = dist3(&q->p, &c);
            if ((d > 0.4f) != pass) continue;
            if (d > 2.6f || (d > 0.4f && d < BLAST_AWAY + 0.1f) || q->mover >= 0 || !in_season(i) || nodeGate[i] || ((q->ix + q->iy) & 1)) continue; /* a blast from afar or the saber close by */
            rdVector3 eye = q->p, a; rdVector_Add3Acc(&eye, &me->actorParams.eyeOffset);
            SithSector* s = sithCollision_FindSectorInRadius(&W->aSectors[q->sec], &q->p, &eye, 0.0);
            rdVector_Sub3(&a, &c, &eye);
            const float len = rdVector_Normalize3Acc(&a);
            if (!s || fabsf(a.z) > 0.9f) continue;
            pilot_sweep(s, &eye, &a, len + 0.1f, 0.006f);
            if (pilot_hitThing != &W->aThings[thing]) continue;
            aims[numAims].node = i; aims[numAims++].at = c;
        }
        return;
    }
    SithSurface* f = &W->surfaces[surf]; SithSurface* back = f->pAdjoin && f->pAdjoin->mirror ? f->pAdjoin->mirror->surface : NULL;
    /* Its middle seen from either side, then the walls around it on either side. */
    rdVector3 c; uint8_t sideOf[200];
    numHits = 2;
    surface_middle(surf, &c); hits[0] = hits[1] = c; sideOf[0] = 0; sideOf[1] = 1;
    for (int side = 0; side < 2; ++side) {
        SithSurface* g = side ? back : f;
        if (!g || !g->pSector) continue;
        rdVector3 p = c, by = c; rdVector_ScaleAdd3Acc(&p, &g->surfaceInfo.face.normal, 0.05f); rdVector_ScaleAdd3Acc(&by, &g->surfaceInfo.face.normal, 0.003f);
        SithSector* in = sithCollision_FindSectorInRadius((SithSector*)g->pSector, &by, &p, 0.0);
        if (!in) continue;
        for (int k = 0; k < 343 && numHits < (side ? 200 : 100); ++k) { /* all around, from the shell of a cube */
            rdVector3 d = {k % 7 - 3, k / 7 % 7 - 3, k / 49 - 3};
            if ((fabsf(d.x) < 3 && fabsf(d.y) < 3 && fabsf(d.z) < 3) || rdVector_Dot3(&d, &g->surfaceInfo.face.normal) < -0.1f) continue;
            rdVector_Normalize3Acc(&d);
            const float far = pilot_sweep(in, &p, &d, 0.6f, 0.004f);
            if (far > 0.599f || far < 0.03f) continue;
            rdVector3 h = p; rdVector_ScaleAdd3Acc(&h, &d, far);
            int known = 0;
            for (int q = 2; q < numHits && !known; ++q) if (sideOf[q] == side && rdVector_DistSquared3(&hits[q], &h) < 0.0036f) known = 1;
            if (!known) { hits[numHits] = h; hitFar[numHits] = far; sideOf[numHits++] = side; }
        }
    }
    int spots[2] = {0, 0}; /* only one side of it may be within reach */
    static int near[30000];
    for (int band = 0; band < 5; ++band) {
        /* 0-2: standing still, at a safe distance from the blast of the concussion
           rifle or, closer, of a rail charge; 3: in passing, carried along by a
           current; 4: right at it, with the saber. */
        const float lo = band == 4 ? 0.05f : band == 3 ? 1.1f : band == 2 ? 0.7f : BLAST_AWAY, hi = band == 4 ? 0.45f : band == 2 ? BLAST_AWAY : band ? 3.0f : 1.7f;
        const int open[2] = {band == 4 || !spots[0], band == 4 || !spots[1]};
        if (band == 4) spots[0] = spots[1] = 0;
        if ((!open[0] && !open[1]) || (bladeOnly && band < 4)) continue;
        int n = 0;
        for (int i = 0; i < nav.numNodes && n < 30000; ++i) {
            const PilotNode* q = &nodes[i];
            if (fabsf(q->p.x - c.x) > hi || fabsf(q->p.y - c.y) > hi || fabsf(q->p.z - c.z) > hi || q->mover >= 0 || !in_season(i) || (band < 4 ? nodeGate[i] || (current(q->sec) > 1.1f) != (band == 3) : gate_shut(nodeGate[i]))) continue;
            near[n++] = i;
        }
        if (band == 4) for (int j = 0; j < n && j < 24; ++j) { /* the closest first: a blade is short */
            int b = j;
            for (int k = j + 1; k < n; ++k) if (dist3(&nodes[near[k]].p, &c) < dist3(&nodes[near[b]].p, &c)) b = k;
            const int swap = near[j]; near[j] = near[b]; near[b] = swap;
        }
        for (int j = 0, stride = n / 500 + 1; j < n && numAims < (band < 4 ? 80 : 96); j += stride) {
            const PilotNode* q = &nodes[near[j]];
            rdVector3 eye = q->p; rdVector_Add3Acc(&eye, &me->actorParams.eyeOffset);
            SithSector* s = sithCollision_FindSectorInRadius(&W->aSectors[q->sec], &q->p, &eye, 0.0);
            if (!s) continue;
            for (int k = 0; k < (band < 4 ? numHits : 2); ++k) {
                if (!open[sideOf[k]] || spots[sideOf[k]] >= (band < 4 ? 40 : 16) || (band == 2 && k > 1 && hitFar[k] > 0.42f)) continue;
                rdVector3 d; rdVector_Sub3(&d, &hits[k], &eye);
                const float len = rdVector_Normalize3Acc(&d);
                if (len < lo || len > hi || (band < 4 && fabsf(d.z) > 0.97f)) continue;
                if (band == 4 && ((spots[sideOf[k]] >= 8 && len > 0.26f) || len > cutReach)) continue; /* a cut from farther off meets only air: for want of anything better */
                if (band == 4 && q->flags & PILOT_NODE_WATER && fabsf(rdVector_Dot3(&d, &f->surfaceInfo.face.normal)) < 0.4f) continue; /* a swimmer can get in front of it, and along it the blade slides off */
                const float far = pilot_sweep(s, &eye, &d, len + 0.03f, 0.006f);
                if (k < 2 ? !pilot_hitSurface || pilot_hitSurface != (k ? back : f) : far < len - 0.03f) continue;
                aims[numAims].node = near[j]; aims[numAims++].at = hits[k]; ++spots[sideOf[k]];
                break;
            }
        }
    }
    if (getenv("OPENJKDF2_PILOT_TRACE")) logline("surface %d: %d places to hit near it, %d spots in all, %d and %d right at it", surf, numHits, numAims, spots[0], spots[1]);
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
            if (n->ix != cx + ax || n->iy != cy + ay || fabsf(n->p.z - p->z) > dz || !in_season(i)) continue;
            if (hypotf(n->p.x - p->x, n->p.y - p->y) > r + 0.001f) continue;
            stamp_goal(i); ++c;
        }
    return c;
}

/* Where each seat stands on a lift: well inside its edges and side by side. */
/* A cabin has two decks: the floor inside and the roof. Heights above the lift itself, lowest first. */
static int deck_levels(int mover, int frame, float* level, int most)
{
    const float base = W->aThings[mover].trackParams.aFrames[frame].pos.z; int n = 0;
    for (int i = 0; i < nav.numNodes; ++i) if (nodes[i].mover == mover && nodes[i].frame == frame) {
        const float z = nodes[i].p.z - base; int k = 0;
        while (k < n && fabsf(level[k] - z) > 0.15f) ++k;
        if (k < n || n >= most) continue;
        for (k = n++; k > 0 && level[k - 1] > z; --k) level[k] = level[k - 1];
        level[k] = z;
    }
    return n;
}
static int on_level(int i, float level) { return fabsf(nodes[i].p.z - W->aThings[nodes[i].mover].trackParams.aFrames[nodes[i].frame].pos.z - level) < 0.15f; }
static int deck_spot(int mover, int frame)
{
    float level[4];
    return deck_levels(mover, frame, level, 4) ? deck_spot_at(mover, frame, level[0]) : -1;
}
static int deck_spot_at(int mover, int frame, float level)
{
    rdVector3 c = {0, 0, 0}; int n = 0, a = -1, b = -1; float da = 1e9f;
    for (int i = 0; i < nav.numNodes; ++i) if (nodes[i].mover == mover && nodes[i].frame == frame && on_level(i, level)) { rdVector_Add3Acc(&c, &nodes[i].p); ++n; }
    if (!n) return -1;
    rdVector_Scale3Acc(&c, 1.0f / n);
    for (int i = 0; i < nav.numNodes; ++i) if (nodes[i].mover == mover && nodes[i].frame == frame && on_level(i, level)) {
        float d = hypotf(nodes[i].p.x - c.x, nodes[i].p.y - c.y);
        if (d < da) { da = d; a = i; }
    }
    if (n < 60) c = nodes[a].p; /* small deck: share it out from the middle */
    float best = 1e9f;
    for (int i = 0; i < nav.numNodes; ++i) if (nodes[i].mover == mover && nodes[i].frame == frame && on_level(i, level)) {
        float sep = hypotf(nodes[i].p.x - nodes[a].p.x, nodes[i].p.y - nodes[a].p.y);
        if (sep < 0.14f) continue;
        int open = 0; for (int k = 0; k < 8; ++k) open += nodes[i].nbr[k] >= 0;
        float d = sep + (8 - open) * 0.03f;
        if (d < best) { best = d; b = i; }
    }
    return role && b >= 0 && !turnsOnDeck ? b : a;
}

/* Where on a deck a step wants him: near a point it names, or in the middle. */
static int step_spot(const Step* s)
{
    if (!s->spot) return deck_spot(s->a, s->b);
    int best = -1; float bd = 1e9f;
    for (int i = 0; i < nav.numNodes; ++i) if (nodes[i].mover == s->a && nodes[i].frame == s->b) {
        const float d = hypotf(nodes[i].p.x - s->x, nodes[i].p.y - s->y);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

static int assumeForStep(const Step* s) { return s->verb == V_BOARD; }

/* Mark every node that would satisfy a step. 0 when the step needs no walking. */
static uint32_t* dud; static int dudCap; /* from there he is not to be seen after all */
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
        /* Well inside it, where there is such a place. */
        const SithSector* t = &W->aSectors[s->a];
        int c = 0;
        rdVector_Zero3(&goalPoint);
        for (float in = 0.1f; !c && in > -0.05f; in -= 0.05f)
            for (int i = 0; i < nav.numNodes; ++i) if (nodes[i].sec == s->a && in_season(i) && (nodes[i].mover < 0 || mover_at(nodes[i].mover, nodes[i].frame))) {
                int deep = 1;
                for (uint32_t k = 0; k < t->numSurfaces && deep && in > 0.01f; ++k) {
                    const rdFace* f = &t->surfaces[k].surfaceInfo.face;
                    if (fabsf(f->normal.z) > 0.7f) continue;
                    rdVector3 d; rdVector_Sub3(&d, &nodes[i].p, &W->aVertices[f->vertexPosIdx[0]]);
                    if (rdVector_Dot3(&d, &f->normal) < in) deep = 0;
                }
                if (deep) { stamp_goal(i); if (!c++) goalPoint = nodes[i].p; }
            }
        goalSlack = 3;
        return c;
    }
    case V_ITEM: {
        goalPoint = W->aThings[s->a].position;
        goalSlack = 0.5f;
        int c = stamp_near(&goalPoint, 0.16f, 0.1f); /* touching it; not on the shelf above it */
        goalPoint.z += nav.standHeight - 0.03f;
        for (float r = 0.08f; !c && r < 0.4f; r += 0.06f) c = stamp_near(&goalPoint, r, 0.22f);
        return c;
    }
    case V_USE: case V_USETHING:
        if (s->what[0]) { /* one that walks about: close to wherever it is */
            goalPoint = W->aThings[s->a].position; goalSlack = 0.8f;
            int c = 0;
            for (float r = 0.16f; !c && r < 0.7f; r += 0.09f) c = stamp_near(&goalPoint, r, 0.3f);
            return c;
        }
        find_use_spots(s->verb == V_USE ? s->a : -1, s->verb == V_USETHING ? s->a : -1, s->on);
        for (int i = 0; i < numAims; ++i) stamp_goal(aims[i].node);
        if (s->verb == V_USE) surface_middle(s->a, &goalPoint); else goalPoint = W->aThings[s->a].position;
        goalSlack = 1.6f;
        return numAims;
    case V_BREAK:
        bladeOnly = s->blade;
        find_shot_spots(s->a, s->b ? s->a : -1);
        for (int i = 0; i < numAims; ++i) stamp_goal(aims[i].node);
        if (s->b) goalPoint = W->aThings[s->a].position; else surface_middle(s->a, &goalPoint);
        goalSlack = 3.0f;
        return numAims;
    case V_BOARD: {
        int k = step_spot(s);
        if (k < 0) return 0;
        stamp_goal(k); goalPoint = nodes[k].p; goalSlack = 0;
        /* On the move: anywhere he can step on will do, he finds his spot on the way. */
        if (!mover_at(s->a, s->b)) for (int i = 0; i < nav.numLinks; ++i) if (links[i].type == PILOT_LINK_STEPON && nodes[links[i].to].mover == s->a && nodes[links[i].to].frame == s->b) {
            stamp_goal(links[i].to);
            const float d = rdVector_DistSquared3(&nodes[links[i].to].p, &goalPoint);
            if (d > goalSlack * goalSlack) goalSlack = sqrtf(d);
        }
        return 1;
    }
    case V_KILL:
        goalPoint = W->aThings[s->a].position; {
        if (dudCap < nav.numNodes) { dudCap = nav.numNodes; dud = realloc(dud, dudCap * sizeof(*dud)); memset(dud, 0, dudCap * sizeof(*dud)); }
        /* From wherever there is a line to him: he may float beside a walkway, or under it. */
        static int near[30000]; int n = 0, c = 0, close = -1; float nd = 1e9f;
        goalSlack = 4.0f;
        for (int i = 0; i < nav.numNodes && n < 30000; ++i) {
            const PilotNode* q = &nodes[i];
            if (q->mover >= 0 || !in_season(i) || deadly[i] || avoidSec[q->sec] || nodeGate[i] || q->flags & PILOT_NODE_WATER) continue;
            const float d = dist3(&q->p, &goalPoint);
            if (d < nd) { nd = d; close = i; }
            if (dud[i] > now || (mate && alive(mate) && dist3(&q->p, &mate->position) < 0.25f)) continue; /* nothing to be seen from there, or the other's place */
            if (d < 4.0f) near[n++] = i;
        }
        for (int edge = 0; edge < 2 && !c; ++edge) for (int j = 0, stride = n / 400 + 1; j < n; j += stride) {
            const PilotNode* q = &nodes[near[j]];
            if (!edge && q->ledge) continue; /* the brink only if nothing else will do */
            rdVector3 eye = q->p, a; rdVector_Add3Acc(&eye, &me->actorParams.eyeOffset);
            SithSector* in = sithCollision_FindSectorInRadius(&W->aSectors[q->sec], &q->p, &eye, 0.0);
            rdVector_Sub3(&a, &goalPoint, &eye);
            const float len = rdVector_Normalize3Acc(&a);
            if (in && pilot_sweep(in, &eye, &a, len, 0.02f) > len - 0.15f) { stamp_goal(near[j]); ++c; }
        }
        if (!c) { goalSlack = 2.2f; c = stamp_near(&goalPoint, 1.8f, 0.9f); }
        if (!c && close >= 0) { stamp_goal(close); goalSlack = nd + 0.2f; c = 1; }
        return c; }
    }
    return 0;
}

static int step_needs_walk(const Step* s)
{
    switch (s->verb) { case V_GO: case V_SECTOR: case V_ITEM: case V_USE: case V_USETHING: case V_BOARD: case V_KILL: case V_HOLD: case V_FACE: case V_SHOOT: case V_JUMPTO: case V_BREAK: return 1; }
    return 0;
}

/* A target given by its name: the nearest one there is by now. */
static int named(const SithThing* t, const char* what);
static uint32_t stepSince;
static int resolve(const Step* c)
{
    Step* s = (Step*)c;
    if (!s->what[0] || (s->verb != V_KILL && s->verb != V_ITEM && s->verb != V_USETHING)) return 1;
    float bd = 1e9f; int best = -1;
    for (int i = 0; i < W->numThings + 1; ++i) {
        const SithThing* t = &W->aThings[i];
        if (!t->type || !t->sector || !named(t, s->what) || (s->verb == V_USETHING ? 0 : s->verb == V_KILL ? t->type != SITH_THING_ACTOR || !alive(t) : t->type != SITH_THING_ITEM || (t->flags & (SITH_TF_DISABLED | SITH_TF_DESTROYED)))) continue;
        const float d = rdVector_DistSquared3(&t->position, &me->position);
        if (d < bd) { bd = d; best = i; }
    }
    s->a = best;
    return best >= 0;
}
/* He stands on the side where a jump was to take him: straight on over the floor to the place, or a short way by the map. */
static int across(const Step* s)
{
    const float h = hypotf(s->x - me->position.x, s->y - me->position.y);
    if (!onGround || h > 3 || fabsf(me->position.z - s->z) > 1) return 0;
    if (h < 1.2f && fabsf(me->position.z - s->z) < 0.4f && pilot_walk_line(&me->position, me->sector, s->x, s->y, 0, NULL)) return 1;
    static const Step* asked; static uint32_t askedAt; static int was;
    if (asked == s && now - askedAt < 500) return was;
    asked = s; askedAt = now;
    was = stamp_step(s) && find_path(here(), &goalPoint, goalSlack, 6);
    pathN = 0;
    return was;
}
static int step_done(const Step* s)
{
    if (s->verb == V_JUMPTO || s->verb == V_VAULT) return across(s);
    if (!s->until.type && !resolve(s)) return s->verb == V_KILL && now - stepSince > 4000; /* none left */
    if (s->until.type && s->verb != V_UNTIL && s->verb != V_STAY && s->verb != V_NEED && s->verb != V_SKIP && s->verb != V_BEHIND) return cond_met(&s->until);
    if (s->verb == V_ITEM) {
#ifdef SITH_DEBUG_STRUCT_NAMES /* the party has it already; keys come back after a while */
        static const struct { const char* name; int bin; } KEYS[] = {{"keyred", 46}, {"keyblue", 47}, {"keyyellow", 48}, {"wrchblue", 49}, {"wrchyellow", 50}, {"keygreen", 51}};
        for (unsigned k = 0; k < sizeof(KEYS) / sizeof(KEYS[0]); ++k) if (!strcasecmp(W->aThings[s->a].aName, KEYS[k].name)) return sithInventory_GetInventory(me, KEYS[k].bin) > 0;
#endif
        Cond c = {C_GONE, s->a}; return cond_met(&c);
    }
    if (s->verb == V_KILL) { Cond c = {C_DEAD, s->a}; return cond_met(&c); }
    return 0;
}

static int reachable(const Step* s, int from)
{
    if (!step_needs_walk(s)) return 1;
    if (!resolve(s)) return 0;
    if (!stamp_step(s)) return 0;
    if (assumeForStep(s)) { assumeMover = s->a; assumeFrame = s->b; }
    int ok = find_path(from, &goalPoint, goalSlack, 1e9f);
    assumeMover = -1;
    return ok;
}

/* ---- walking ---- */

static int pathAt;            /* last path node passed */
static uint32_t pathSince, progressAt; static float progressBest;
static int linkState; static float linkTol; static uint32_t linkSince, linkTouch; static int linkAir, linkHopped, linkLoose;
static uint32_t doorUse[4096]; static int doorTries[4096]; static int blockedDoor = -1; static uint32_t doorSince; static uint8_t locks[4096];
static uint32_t replanAt;
static const char* moveNote = "";
static int detour, detourFrame;
static void start_detour(int mover, int frame);

static int squeezeLink = -1, squeezePhase; static uint32_t squeezeAt;
static uint32_t afloatUntil;
static int rideLink = -1, exitLink = -1, exitAt, exitPhase, exitTries, exitDry, exitSide; static float exitTop; static uint32_t exitSince, exitPhaseAt;
static void forget_path(void) { pathN = 0; pathAt = 0; linkState = 0; rideLink = -1; exitLink = -1; squeezeLink = -1; }

/* Hold the direction keys that best move us toward a heading. */
static void walk_toward(float heading, int run)
{
    /* Eight directions are all the keys can do. In between, tap back and forth
       between the two nearest, or he drifts off to the side - and off a ledge. */
    static float owed; static uint32_t owedAt;
    const float rel = wrap(heading - yaw) / 45, base = floorf(rel), part = rel - base; /* to the left, in eighths */
    if (now - owedAt > 300) owed = 0.5f;
    owedAt = now;
    int k = (int)base;
    if (part > 0.88f) ++k;
    else if (part > 0.12f && (owed += part) >= 1) { owed -= 1; ++k; }
    k = ((k % 8) + 8) % 8;
    if (k <= 1 || k == 7) key(K_W); else if (k >= 3 && k <= 5) key(K_S);
    if (k >= 1 && k <= 3) key(K_A); else if (k >= 5) key(K_D);
    if (run) key(K_SHIFT);
}

/* Coasting to a stop takes a quarter of a second of travel. The keys the other
   way halve that. */
static void brake(void)
{
    if (!onGround || speed2d < 0.25f) return;
    want[K_W] = want[K_A] = want[K_S] = want[K_D] = want[K_SHIFT] = 0;
    walk_toward(atan2f(me->physicsParams.vel.x, -me->physicsParams.vel.y) * 57.29578f, 0);
}

/* A big turn at a run swings the whole body's momentum round with it. Where that
   would end below, turn bit by bit and let the feet correct it. */
static int may_swing(float toYaw);
static float offPath; /* how far he is from the path at the moment */
static void ease_round(float toYaw)
{
    static uint32_t at;
    if (now - at < 90 || offPath > 0.09f) return;
    at = now;
    const float d = wrap(toYaw - yaw), most = 4.5f;
    look(yaw + (d > most ? most : d < -most ? -most : d), pitch);
}

static int fighting; /* aim belongs to combat this frame */
static int narrow;   /* the next steps run along a drop */

static void steer(float x, float y, int run)
{
    float h = yaw_to(x, y);
    if (!fighting) {
        if (speed2d > 0.35f && fabsf(wrap(h - yaw)) > 15 && !may_swing(h)) { ease_round(h); walk_toward(h, run && !narrow); return; }
        float off = look(h, 0);
        if (off > (narrow ? 7 : 50)) return; /* turn first */
        if (narrow) { key(K_W); if (run) key(K_SHIFT); return; }
    }
    walk_toward(h, run);
}

static float dist2(float x, float y) { return hypotf(x - me->position.x, y - me->position.y); }

static float dist3(const rdVector3* a, const rdVector3* b) { return sqrtf(rdVector_DistSquared3(a, b)); }

/* Creep onto a spot and stop there. */
/* A slope steep enough to slide down: creeping up it gets nowhere. */
static int on_slope(void)
{
    return (me->attach_flags & SITH_ATTACH_SURFACE) && me->attachedSurface && me->attachedSurface->surfaceInfo.face.normal.z < 0.93f;
}

static int settle(float x, float y, float tol)
{
    float d = dist2(x, y);
    if (d <= tol) return speed2d < 0.06f;
    /* A lip or the round bottom of a pipe can be too much for creeping. */
    static float forX, forY, best; static uint32_t bestAt, lastAt;
    if (forX != x || forY != y || d < best - 0.008f || now - lastAt > 200) { forX = x; forY = y; best = d; bestAt = now; }
    lastAt = now;
    const uint32_t held = now - bestAt;
    if (speed2d > 0.35f && d < speed2d * 0.21f) { brake(); return 0; }
    if (d > speed2d * 0.11f + tol * 0.5f) {
        if (!fighting && look(yaw_to(x, y), 0) > 25) return 0;
        walk_toward(yaw_to(x, y), d > 0.45f || (held > 1000 && held < 1500));
        if (d < 0.12f && !on_slope() && held < 500) key(K_CAPS);
    }
    return 0;
}

static float feet(void) { return me->position.z - nav.standHeight; }
/* Seconds from take-off until the feet are level with a spot this much higher. */
static float hop_time(float vz, float rise)
{
    const float g = W->gravity, disc = vz * vz - 2 * g * rise;
    return disc < 0 ? vz / g : (vz + sqrtf(disc)) / g;
}
/* In the air: nudge the fall so that it ends on a spot, which may be moving. */
static void air_steer(float x, float y, float zFeet, const rdVector3* v)
{
    const rdVector3* m = &me->physicsParams.vel;
    float t = hop_time(m->z, zFeet - feet());
    if (t < 0.02f) t = 0.02f;
    float ex = x + (v ? v->x * t : 0) - me->position.x - m->x * t, ey = y + (v ? v->y * t : 0) - me->position.y - m->y * t;
    if (hypotf(ex, ey) < 0.03f) return;
    walk_toward(atan2f(-ex, ey) * 57.29578f, hypotf(ex, ey) > 0.12f);
}
static int pick_power(int bin);
static float have(int bin);
/* Returns the mover standing between us and a point, or -1. */
static int mover_between(const rdVector3* q)
{
    rdVector3 d; rdVector_Sub3(&d, q, &me->position); d.z = 0;
    float len = rdVector_Normalize3Acc(&d);
    if (len < 0.001f) return -1;
    float reach = len < 0.25f ? 0.25f : len;
    if (pilot_sweep(me->sector, &me->position, &d, reach, me->moveSize) < reach - 0.001f && pilot_hitThing && can_move(pilot_hitThing) && pilot_hitThing != standing)
        return thing_id(pilot_hitThing);
    return -1;
}

static void press_use(void) { key(K_SPACE); }

/* A door or a lift with a switch: go and press that, then carry on. */
static int detour = -1; static uint32_t detourSince, detourBy, detourUsedAt; static int detourUses;
static void start_detour(int mover, int frame)
{
    if (detour == mover && detourFrame == frame) return;
    detour = mover; detourFrame = frame; detourSince = now; detourBy = now + 25000; detourUsedAt = 0; detourUses = 0;
    forget_path();
}
static int follow(void);
static int door_shut(int m) { const SithThing* t = &W->aThings[m]; return t->curframe == 0 && !mover_moving(t); }
static int detour_needed(void)
{
    if (detourFrame < 0) return door_shut(detour);
    return !mover_moving(&W->aThings[detour]) && !mover_at(detour, detourFrame);
}
static void end_detour(int failed)
{
    if (failed) {
        if (detourFrame < 0) { locked[detour] = 1; lockedAt[detour] = now; } else callDead[detour & 4095][detourFrame & 15] = now + 12000;
    }
    detour = -1; forget_path(); replanAt = now;
}
/* Out from under a lift, to the nearest floor beside its shaft. */
static int leaving;
static int leave_shaft(void)
{
    if (!leaving) return 0;
    moveNote = "clear";
    if (!pathN) {
        if (!onGround) return 1;
        ready_search();
        int c = 0;
        for (int i = 0; i < nav.numNodes; ++i) {
            const PilotNode* n = &nodes[i];
            if (n->mover >= 0 || shaft[i] || speck[i] || n->flags & PILOT_NODE_WATER || fabsf(n->p.z - me->position.z) > 0.4f) continue;
            const float d = dist2(n->p.x, n->p.y);
            if (d < 0.28f || d > 1.6f) continue;
            int by = 0;
            for (int k = 0; k < 8 && !by; ++k) if (n->nbr[k] >= 0 && shaft[n->nbr[k]]) by = 1;
            if (by) continue;
            stamp_goal(i); ++c;
        }
        if (!c || !find_path(here(), NULL, 0, 12)) { leaving = 0; forget_path(); return 0; }
        pathAt = 0; linkState = 0;
    }
    if (follow() != 0) { leaving = 0; forget_path(); replanAt = now; }
    return 1;
}

/* Turned so that the Use key meets just this surface or thing. From where he came
   to stand something else may be nearer, or his hand a hair too short. */
static int take_aim(const Aim* a, int wantS, int wantT, int what)
{
    static float offY, offP; static uint32_t offAt; static int offFor;
    const float toward = yaw_to(a->at.x, a->at.y), h = dist2(a->at.x, a->at.y), p = atan2f(a->at.z - me->position.z - me->actorParams.eyeOffset.z, h) * 57.29578f;
    if (offFor != what || now - offAt > 4000) { offFor = what; offY = offP = 0; }
    offAt = now;
    if (look(toward + offY, p + offP) > 3 || fabsf(p + offP - pitch) > 4) return 0;
    if (use_meets(yaw, pitch, wantS, wantT)) return 1;
    const int sS = useSurf, sT = useThing; const float sD = useDist;
    float best = 1e9f, bY = 0, bP = 0;
    for (int i = -9; i <= 9; ++i) for (int j = -8; j <= 8; ++j) {
        const float cost = (float)(i * i + j * j), y = i * 6.0f, q = p + j * 6.0f;
        if (cost < best && fabsf(q) < 60 && use_meets(toward + y, q, wantS, wantT)) { best = cost; bY = y; bP = j * 6.0f; }
    }
    static uint32_t told, leanAt, leanSince;
    if (now - told > 1500) { told = now; logline("Use would meet surface %d thing %d at %.3f, not %d; %s", sS, sT, sD, wantS >= 0 ? wantS : wantT, best < 1e9f ? "looking elsewhere" : "leaning in"); }
    if (best < 1e9f && (fabsf(bY - offY) > 1 || fabsf(bP - offP) > 1)) { offY = bY; offP = bP; return 0; }
    if (now - leanAt > 500) leanSince = now;
    if (best >= 1e9f && onGround && h > 0.05f && h < 0.35f && now - leanSince < 1800) { /* a hand too short: lean in */
        leanAt = now; steer(a->at.x, a->at.y, on_slope()); return 0;
    }
    return 1;
}
static int surface_at(const int* surf, int n, const rdVector3* p)
{
    int best = -1; float bd = 1e9f;
    for (int i = 0; i < n; ++i) { rdVector3 c; surface_middle(surf[i], &c); const float d = dist3(&c, p); if (d < bd) { bd = d; best = surf[i]; } }
    return best;
}

/* 1 while the switch is being seen to. */
static int run_detour(void)
{
    if (detour < 0) return 0;
    const SwitchDoor* sd = detourFrame < 0 ? switch_door(detour) : NULL;
    const LiftCall* lc = detourFrame >= 0 ? lift_call(detour, detourFrame) : NULL;
    const int n = sd ? sd->n : lc ? lc->n : 0; const int* surf = sd ? sd->surf : lc ? lc->surf : NULL;
    if (!n || !detour_needed()) { end_detour(0); return 0; }
    if (now > detourBy) { logline("switch for mover %d did not work", detour); end_detour(1); return 0; }
    moveNote = "switch";
    if (!pathN) {
        if (!onGround) return 1;
        ready_search();
        numAims = 0; shotFor = -1;
        for (int i = 0; i < n; ++i) add_use_spots(surf[i], -1, -1);
        for (int i = 0; i < numAims; ++i) stamp_goal(aims[i].node);
        uint8_t was = locked[detour]; locked[detour] = 1;
        uint32_t* const dead = detourFrame < 0 ? NULL : &callDead[detour & 4095][detourFrame & 15]; const uint32_t wasDead = dead ? *dead : 0; if (dead) *dead = now + 1;
        int ok = numAims && find_path(here(), NULL, 0, 40);
        locked[detour] = was; if (dead) *dead = wasDead;
        if (!ok) { logline("no way to a switch for mover %d", detour); end_detour(1); return 0; }
        if (detourBy == detourSince + 25000) detourBy += pathN * 120; /* it may be a long way off */
        pathAt = 0; linkState = 0;
    }
    int r = follow();
    if (r < 0) { forget_path(); return 1; }
    if (!r) return 1;
    const Aim* a = NULL;
    for (int i = 0; i < numAims; ++i) if (aims[i].node == path[pathN - 1]) a = &aims[i];
    if (!a) { forget_path(); return 1; }
    moveNote = "switch";
    if (detourUsedAt && now - detourUsedAt < 1300) return 1;
    if (!take_aim(a, surface_at(surf, n, &a->at), -1, 100000 + detour)) return 1;
    press_use();
    if (held[K_SPACE]) {
        want[K_SPACE] = 0; detourUsedAt = now;
        logline("pressed the switch of mover %d", detour);
        if (++detourUses % 3 == 0) { settle(nodes[a->node].p.x, nodes[a->node].p.y, 0.03f); forget_path(); }
    }
    return 1;
}

/* On a lift that is part of the path. Same results as follow(). */
static int rideUses; static uint32_t rideSince, rideUsedAt, rideStillAt;
static int starts_itself(int m)
{
    for (int i = 0; i < numLiftGos; ++i) if (liftGos[i].mover == m && liftGos[i].from == W->aThings[m].curframe && !liftGos[i].n) return 1;
    return 0;
}
static int ride(int li)
{
    const PilotLink* l = &links[li]; const LiftGo* g = &liftGos[(int)l->runway];
    SithThing* t = &W->aThings[g->mover];
    moveNote = "ride";
    if (rideLink != li) { rideLink = li; rideSince = rideStillAt = now; rideUsedAt = 0; rideUses = 0; }
    const int aboard = standing == t;
    if (!aboard) { if (onGround || now - rideSince > 2500) { rideLink = -1; return -1; } return 0; }
    if (mover_at(g->mover, g->to)) {
        logline("rode lift %d to stop %d in %.1f s", g->mover, g->to, (now - rideSince) / 1000.0);
        rideLink = -1; ++pathAt; replanAt = now + 20000;
        return pathAt == pathN - 1;
    }
    const rdVector3* f = &t->trackParams.aFrames[g->from].pos;
    const float x = t->position.x + nodes[l->from].p.x - f->x, y = t->position.y + nodes[l->from].p.y - f->y;
    if (mover_moving(t)) { rideStillAt = now; settle(x, y, 0.05f); return 0; }
    if (t->curframe != g->from) { if (now - rideStillAt > 1500) { rideLink = -1; return -1; } return 0; }
    if (!g->n) {
        settle(x, y, 0.05f);
        const uint32_t stay = stayed(g->mover, g->from);
        if (now - rideStillAt > (stay > 2000 ? stay + 4000 : runsAlone[g->mover & 4095] ? 26000 : 6000)) {
            logline("lift %d does not start, stepping off and on", g->mover);
            ++linkFails[li]; rideLink = -1; forget_path(); leaving = 1;
        }
        return 0;
    }
    /* Press the button that is within reach of the deck. */
    if (rideUsedAt && now - rideUsedAt < 1600) return 0;
    numAims = 0; shotFor = -1;
    for (int i = 0; i < g->n; ++i) add_use_spots(g->surf[i], -1, g->mover);
    const Aim* best = NULL; float bd = 1e9f;
    for (int i = 0; i < numAims; ++i) { float d = dist2(nodes[aims[i].node].p.x, nodes[aims[i].node].p.y); if (d < bd) { bd = d; best = &aims[i]; } }
    if (!best || rideUses >= 5) { logline("no button within reach on lift %d", g->mover); linkFails[li] = 9; rideLink = -1; return -1; }
    if (!settle(nodes[best->node].p.x, nodes[best->node].p.y, 0.035f) && now - rideStillAt < 6000) return 0;
    if (!take_aim(best, surface_at(g->surf, g->n, &best->at), -1, 200000 + g->mover)) return 0;
    press_use();
    if (held[K_SPACE]) { want[K_SPACE] = 0; rideUsedAt = now; ++rideUses; logline("pressed the button on lift %d", g->mover); }
    return 0;
}

static float top_of(const SithThing* t);
static const char* foe_name(int i);
static uint32_t moverStill[4096]; /* at rest since */
/* Something came to rest on the way, a crate that fell for one, and stays: over
   it, for the first place on the way that is clear of it. */
static int overMover = -1; static uint32_t overSince, overHopAt, overGaveUp[4096]; static rdVector3 overTo, overDir; static float overLeft;
static void start_escape(void);
static int climb_over(int m, const rdVector3* beyond)
{
    const SithThing* t = &W->aThings[m];
    if (now < overGaveUp[m & 4095]) return 0;
    { /* Past it by the map, again and again, and yet not a step farther: wedged beside it. */
        static int last = -1, again; static rdVector3 at; static uint32_t since;
        if (last != m || now - since > 1500 || dist3(&at, &me->position) > 0.03f) { again = 0; at = me->position; }
        last = m; since = now;
        if (++again > 6) { again = 0; overGaveUp[m & 4095] = now + 4000; forget_path(); start_escape(); return 1; }
    }
    const float r = t->collideSize + 0.04f; int i = pathAt;
    overMover = m; overSince = overHopAt = now; overLeft = 1e9f; overTo = *beyond;
    while (i < pathN - 1 && dist3(&nodes[path[i]].p, &t->position) >= r) ++i;
    while (i < pathN - 1 && dist3(&nodes[path[i]].p, &t->position) < r) ++i;
    if (pathN && dist3(&nodes[path[i]].p, &t->position) < r + 1.0f) overTo = nodes[path[i]].p;
    rdVector_Sub3(&overDir, &overTo, &me->position); overDir.z = 0; rdVector_Normalize3Acc(&overDir);
    logline("over thing %d (%s), which lies in the way, to %.2f %.2f %.2f", m, foe_name(m), overTo.x, overTo.y, overTo.z);
    return 1;
}
/* 1 while at it. */
static int going_over(void)
{
    if (overMover < 0) return 0;
    const SithThing* t = &W->aThings[overMover];
    const float left = (overTo.x - me->position.x) * overDir.x + (overTo.y - me->position.y) * overDir.y; /* along the way only */
    if (left < 0.12f && standing != t && onGround && fabsf(me->position.z - overTo.z) < 0.25f) { overMover = -1; forget_path(); return 0; }
    if (now - overSince > 12000) { logline("could not get over thing %d", overMover); overGaveUp[overMover & 4095] = now + 20000; overMover = -1; forget_path(); return 0; }
    moveNote = "over"; fighting = 0;
    steer(overTo.x + overDir.x * 0.35f, overTo.y + overDir.y * 0.35f, 1); /* right down the far side of it */
    if (left < overLeft - 0.02f) { overLeft = left; overHopAt = now; }
    if (onGround && now - overHopAt > 900) { key(K_X); if (held[K_X]) { want[K_X] = 0; overHopAt = now; } }
    return 1;
}

/* 1 while dealing with a door. */
static int handle_door(int m, const rdVector3* beyond)
{
    SithThing* t = &W->aThings[m];
    if (spawned(m)) { /* not a door but a crate on its way somewhere */
        static uint32_t at;
        const float over = top_of(t) - feet();
        moveNote = "crate";
        if (over < 0.24f) { steer(beyond->x, beyond->y, 1); if (onGround) key(K_X); }
        else if (now - at > 300) { at = now; forget_path(); replanAt = now; }
        return 1;
    }
    moveNote = "door";
    if (getenv("OPENJKDF2_PILOT_TRACE")) {
        static uint32_t told;
        if (now - told > 1000) {
            told = now;
            logline("door %d: frame %d of %d to %d, next %d, flags %x, left %.2f at %.2f, blocked %d, at %.3f %.3f %.3f", m, t->curframe, (int)t->trackParams.loadedFrames, t->goalframe, t->field_258,
                (unsigned)t->trackParams.flags, (float)t->trackParams.field_1C, (float)t->trackParams.moveVel, (int)t->field_250, (float)t->position.x, (float)t->position.y, (float)t->position.z);
        }
    }
    if (switch_door(m)) {
        if (door_shut(m)) start_detour(m, -1);
        else if (!mover_moving(t)) steer(beyond->x, beyond->y, 0); /* its open wing sticks out a little: along it */
        return 1;
    }
    if (!mover_moving(t) && t->trackParams.loadedFrames > 1 && t->curframe == (int)t->trackParams.loadedFrames - 1 && now - moverStill[m & 4095] > 3500 && !is_locked(m) && climb_over(m, beyond)) return 1; /* an open door shuts again before that */
    static uint32_t metAt;
    if (blockedDoor != m || now - metAt > 1500) { blockedDoor = m; doorSince = now; doorTries[m & 4095] = 0; }
    metAt = now;
    if (mover_moving(t)) {
        if (now - doorSince > 5000) { doorSince = now; doorTries[m & 4095] += 2; logline("mover %d (%s) in the way, frame %d, moving, at %.2f %.2f %.2f", m, foe_name(m), t->curframe, t->position.x, t->position.y, t->position.z); }
        if (doorTries[m & 4095] < 4) return 1;
    }
    if (now - doorUse[m & 4095] < 900) return 1;
    rdVector3 at = *beyond;
    float h = yaw_to(at.x, at.y);
    if (look(h, 0) > 6) return 1;
    if (doorTries[m & 4095] >= 4) {
        static int crowd; static uint32_t crowdAt;
        use_meets(yaw, pitch, -1, m);
        if (now - crowdAt > 20000) crowd = 0;
        if (useThing >= 0 && useThing != m && (W->aThings[useThing].type == SITH_THING_ACTOR || W->aThings[useThing].type == SITH_THING_PLAYER) && ++crowd < 10) { /* somebody stands before it, which is no fault of the door */
            if (crowd == 1) logline("thing %d stands before door %d", useThing, m);
            crowdAt = now; doorTries[m & 4095] = 2; doorUse[m & 4095] = now;
            return 1;
        }
        logline("door %d will not open: frame %d%s, at %.2f %.2f %.2f, a Use would meet surface %d thing %d at %.3f", m, t->curframe, mover_moving(t) ? ", moving" : "", me->position.x, me->position.y, me->position.z, useSurf, useThing, useDist);
        block_floor(beyond, 0.06f, 20000u + 20000u * (locks[m & 4095] < 5 ? locks[m & 4095] : 5)); ++locks[m & 4095];
        locked[m] = 1; lockedAt[m] = now;
        blockedDoor = -1; forget_path();
        return 1;
    }
    /* Whoever leans on a door may be what holds it. */
    if (doorTries[m & 4095] >= 2 && now - doorUse[m & 4095] < 1500 && pilot_sweep(me->sector, &me->position, &me->orient.lvec, 0.04f, me->moveSize * 0.9f) < 0.039f) { key(K_S); return 1; }
    /* Get close enough to touch it. */
    const int room = pilot_sweep(me->sector, &me->position, &me->orient.lvec, 0.09f, me->moveSize * 0.9f) >= 0.089f;
    if (room) key(K_W);
    static uint32_t nearAt, nearSince; static int nearDoor = -1;
    if (nearDoor != m || now - nearAt > 1500) { nearDoor = m; nearSince = now; }
    nearAt = now;
    if (room && now - nearSince < 1600 && !use_meets(yaw, pitch, -1, m)) return 1;
    press_use();
    if (held[K_SPACE]) {
        nearSince = now;
        want[K_SPACE] = 0; doorUse[m & 4095] = now; ++doorTries[m & 4095];
    }
    return 1;
}

static uint32_t liftAt;
/* A pad for one: whoever is on it, or was there first, goes first. The other
   keeps clear of it, since a lift that meets somebody turns back. Returns 1
   while waiting. */
static int after_you(void)
{
    static uint32_t since; static int forLift = -1;
    if (mine->aboard) { forLift = -1; return 0; }
    if (!onGround || linkState > 1 || exitLink >= 0 || squeezeLink >= 0) return 0;
    int lift = -1, at = -1; float along = 0;
    for (int i = pathAt; i < pathN && i < pathAt + 40 && along < 0.9f; ++i) {
        if (i > pathAt) along += dist3(&nodes[path[i]].p, &nodes[path[i - 1]].p);
        if (nodes[path[i]].mover >= 0) { lift = nodes[path[i]].mover; at = i; break; }
    }
    if (lift < 0 || !lift_runs(lift)) { forLift = -1; return 0; }
    if (!pad_for_one(&W->aThings[lift])) return 0;
    if (steps[stepIdx].verb == V_BOARD && steps[stepIdx].spot && steps[stepIdx].a == lift) { forLift = -1; return 0; } /* the plan has a place on it for each of them */
    mine->lift = lift + 1; liftAt = now;
    if (!mate || !other->alive || other->level != mine->level || other->lift != lift + 1) { forLift = -1; return 0; }
    if (!other->aboard && role == 0) return 0; /* both at the door: the host first */
    if (forLift != lift) { forLift = lift; since = now; }
    if (now - since > 25000) { if (now - since > 40000) forLift = -1; return 0; }
    moveNote = "after you";
    const SithThing* t = &W->aThings[lift];
    if (dist2(t->position.x, t->position.y) > 0.5f) { if (speed2d > 0.2f) brake(); return 1; }
    /* Back along the way he came, or wherever there is room. */
    for (int i = at; i >= 0; --i) if (nodes[path[i]].mover < 0 && hypotf(nodes[path[i]].p.x - t->position.x, nodes[path[i]].p.y - t->position.y) > 0.55f) { steer(nodes[path[i]].p.x, nodes[path[i]].p.y, 0); return 1; }
    { /* the nearest place by foot that is clear of the lift, its shaft and the other one */
        static int q[700], from[700]; int head = 0, tail = 0; const int start = here();
        if (start >= 0) { q[tail] = start; from[tail++] = -1; }
        for (; head < tail; ++head) {
            const PilotNode* n = &nodes[q[head]];
            if (n->mover < 0 && !shaft[q[head]] && hypotf(n->p.x - t->position.x, n->p.y - t->position.y) > 0.55f && dist3(&n->p, &mate->position) > 0.25f) {
                int way[256], c = 0; /* back from there to here */
                for (int k = head; k >= 0 && c < 256; k = from[k]) way[c++] = q[k];
                if (c == 1) { if (speed2d > 0.15f) brake(); }
                else { const rdVector3* to = &nodes[way[c > 3 ? c - 4 : 0]].p; steer(to->x, to->y, 0); }
                return 1;
            }
            for (int k = 0; k < 8; ++k) {
                const int m = n->nbr[k]; int seen = m < 0 || tail >= 700;
                for (int i = 0; !seen && i < tail; ++i) seen = q[i] == m;
                if (!seen) { q[tail] = m; from[tail++] = head; }
            }
        }
    }
    /* No such place on this floor: he stands in the pit it comes down into. */
    forget_path(); leaving = 1;
    return 1;
}

/* The height of the surface above a place under water, if that can be reached straight up; 0 if not. */
static float air_over(const rdVector3* p, int sec, float reach)
{
    /* As the engine looks for it: straight up to where the water ends, and close enough under that. */
    const rdVector3 up = {0, 0, 1};
    float top = 0;
    sithCollision_SearchForCollisions(&W->aSectors[sec], me, p, &up, reach, 0.0, RAYCAST_1);
    for (SithCollision* c = sithCollision_PopStack(); c; c = sithCollision_PopStack()) {
        if (!(c->type & SITHCOLLISION_ADJOINCROSS)) { if (c->type & SITHCOLLISION_WORLD) break; continue; }
        if (c->surface->pAdjoin->sector->flags & SITH_SECTOR_UNDERWATER) continue;
        top = p->z + c->distance;
        break;
    }
    sithCollision_DecreaseStackLevel();
    return top > 0 || top < 0 ? (pilot_sweep(&W->aSectors[sec], p, &up, top - p->z, 0.06f) > top - p->z - 0.045f ? top : 0) : 0;
}

/* How long a swim it is from each place under water to the nearest one with air over it. */
static float* airCost; static int airCap;
static void map_air(void)
{
    if (airCap < nav.numNodes) { airCap = nav.numNodes; airCost = realloc(airCost, airCap * sizeof(*airCost)); }
    int wet = 0, open = 0;
    heapN = 0;
    for (int i = 0; i < nav.numNodes; ++i) {
        airCost[i] = 1e9f;
        if (!(nodes[i].flags & PILOT_NODE_WATER)) continue;
        ++wet;
        if (air_over(&nodes[i].p, nodes[i].sec, 0.25f) == 0) continue;
        airCost[i] = 0; ++open; heap_push(0, i);
    }
    logline("%d places under water, %d of them with air right above", wet, open);
    int* into = calloc(nav.numNodes + 2, sizeof(int)); /* the swim links that lead to each place */
    int* which = malloc((nav.numLinks + 1) * sizeof(int));
    for (int i = 0; i < nav.numLinks; ++i) if (links[i].type == PILOT_LINK_SWIM) ++into[links[i].to + 2];
    for (int i = 2; i < nav.numNodes + 2; ++i) into[i] += into[i - 1];
    for (int i = 0; i < nav.numLinks; ++i) if (links[i].type == PILOT_LINK_SWIM) which[into[links[i].to + 1]++] = i;
    while (heapN) {
        float f; const int n = heap_pop(&f);
        if (f > airCost[n]) continue;
        for (int e = 0; e < 6 + into[n + 1] - into[n]; ++e) {
            const int m = e < 6 ? nodes[n].nbr[e] : links[which[into[n] + e - 6]].from;
            if (m < 0 || !(nodes[m].flags & PILOT_NODE_WATER)) continue;
            const float g = f + dist3(&nodes[n].p, &nodes[m].p) / 0.6f;
            if (g < airCost[m]) { airCost[m] = g; heap_push(g, m); }
        }
    }
    free(into); free(which);
}
static int airFor = -1;
static float air_cost(int n) { if (airFor != levelsSeen) { airFor = levelsSeen; map_air(); } return n >= 0 ? airCost[n] : 1e9f; }

/* A bend in the path beside a drop: whoever takes it at a run is carried straight on
   and off. Returns how far it is to the next such bend, or something large. */
static float bend_ahead(int near, int last)
{
    static int forBend = -1, bad; static uint32_t askedAt;
    if (speed2d < 0.35f) return 1e9f;
    const rdVector3* v = &me->physicsParams.vel; const float vx = v->x / speed2d, vy = v->y / speed2d;
    float way = dist2(nodes[path[near]].p.x, nodes[path[near]].p.y);
    for (int i = near; i < last && way < 0.7f; ++i) {
        const PilotNode *a = &nodes[path[i]], *b = &nodes[path[i + 4 <= last ? i + 4 : last]];
        if (i > near) { if (pathLink[i] >= 0) return 1e9f; way += hypotf(a->p.x - nodes[path[i - 1]].p.x, a->p.y - nodes[path[i - 1]].p.y); }
        const float dx = b->p.x - a->p.x, dy = b->p.y - a->p.y, len = hypotf(dx, dy);
        if (len < 0.1f || (dx * vx + dy * vy) / len > 0.8f) continue;
        if (forBend != path[i] || now - askedAt > 400) {
            forBend = path[i]; askedAt = now; bad = 0;
            for (int k = i; k <= i + 4 && k <= last && !bad; ++k) { const PilotNode* n = &nodes[path[k]]; bad = n->mover < 0 && pilot_walk_drops(&n->p, &W->aSectors[n->sec], n->p.x + vx * 0.3f, n->p.y + vy * 0.3f); }
        }
        return bad ? way : 1e9f;
    }
    return 1e9f;
}

static int stuckLevel; /* how often he has got stuck here */

/* Follow path[]. Returns 1 on arrival, 0 on the way, -1 to plan again. */
static int follow(void)
{
    if (!pathN) return -1;
    const int last = pathN - 1;
    moveNote = "walk";
    if (going_over()) return 0;
    if (!pathN) return -1;
    if (after_you()) return 0;
    if (rideLink >= 0) {
        if (pathAt < last && pathLink[pathAt + 1] == rideLink) return ride(rideLink);
        rideLink = -1;
    }
    if (squeezeLink >= 0) {
        const PilotLink* l = &links[squeezeLink];
        const float r = l->yaw * 0.0174532925f, dx = -sinf(r), dy = cosf(r), along = (me->position.x - l->way[0].x) * dx + (me->position.y - l->way[0].y) * dy;
        const int low = l->runway > 0.5f;
        moveNote = "squeeze"; fighting = 0;
        static float squeezeAlong; static uint32_t squeezeTickAt; static int squeezeHop, squeezeTries, triesFor = -1;
        if (triesFor != squeezeLink || along > 0.2f) { triesFor = squeezeLink; squeezeTries = 0; }
        static uint32_t doorLookAt; static int doorInWay; /* a shut door in the opening wants a push first */
        if (now - doorLookAt > 150) { doorLookAt = now; doorInWay = mover_between(&l->land); if (doorInWay >= 0 && spawned(doorInWay)) doorInWay = -1; }
        if (doorInWay >= 0) { squeezeAt = now; if (low) key(K_C); handle_door(doorInWay, &l->land); return 0; }
        if (now - squeezeAt > (squeezePhase ? 3000 + (uint32_t)(l->cost * 1500) : 4000)) { linkFails[squeezeLink]++; squeezeLink = -1; return -1; }
        if (squeezePhase == 0) {
            /* Already inside the wall there is no choosing where to start from. */
            const int there = dist2(l->way[0].x, l->way[0].y) < 0.05f && now - squeezeAt > 700;
            if (low) key(K_C);
            if ((!there && !settle(l->way[0].x, l->way[0].y, now - squeezeAt < 2000 ? 0.012f : 0.02f)) || look(l->yaw, 0) > 0.8f) return 0;
            squeezePhase = 1; squeezeAt = squeezeTickAt = now; squeezeAlong = along; squeezeHop = 0;
        }
        look(l->yaw, 0);
        if (low) key(K_C);
        if (low && now - squeezeAt < 300) return 0; /* down first */
        key(K_W);
        /* Before a window in a slope the ground takes him sideways: hold the line, or line up again. */
        const float aside = (me->position.x - l->way[0].x) * dy - (me->position.y - l->way[0].y) * dx;
        if (along < 0.15f && onGround) {
            if (fabsf(aside) > 0.05f && fabsf(aside) < 0.3f) { squeezePhase = 0; squeezeAt = now; if (++squeezeTries > 3) { linkFails[squeezeLink]++; squeezeLink = -1; return -1; } return 0; }
            if (fabsf(aside) > 0.008f) key(aside > 0 ? K_A : K_D);
        }
        if (l->forward > 1.5f && now - squeezeTickAt >= 250) {
            squeezeHop = onGround && along < squeezeAlong + 0.006f;
            squeezeTickAt = now; squeezeAlong = along;
        }
        if (squeezeHop && now - squeezeTickAt < 90) key(K_X);
        if (along > hypotf(l->land.x - l->way[0].x, l->land.y - l->way[0].y) - 0.04f) { squeezeLink = -1; ++pathAt; return pathAt == last; }
        return 0;
    }
    if (exitLink >= 0) { /* hopping out of the water, in it and above it alike */
        const PilotLink* l = &links[exitLink]; const PilotNode* a = &nodes[l->from];
        moveNote = "climb out"; fighting = 0;
        static rdVector3 wedgedAt; static uint32_t wedgedSince; /* between the surface and the bank, neither up nor on */
        if (dist3(&wedgedAt, &me->position) > 0.006f) { wedgedAt = me->position; wedgedSince = now; }
        if (now - wedgedSince > 900 && exitPhase == 2) { linkFails[exitLink] += 3; exitLink = -1; afloatUntil = now + 900; wedgedSince = now; return -1; }
        if (onGround && pilot_feet_down() && !(me->sector->flags & SITH_SECTOR_UNDERWATER)) {
            const int ok = hypotf(me->position.x - l->land.x, me->position.y - l->land.y) < 0.35f && fabsf(me->position.z - l->land.z) < 0.15f;
            if (!ok) { linkFails[exitLink]++; exitLink = -1; return -1; }
            exitLink = -1; pathAt = exitAt;
            return pathAt == last;
        }
        if (now - exitSince > 9000 || dist2(a->p.x, a->p.y) > 0.6f) { linkFails[exitLink] += 2; exitLink = -1; return -1; }
        const int wet = me->sector->flags & SITH_SECTOR_UNDERWATER;
        if (!wet) exitDry = 1;
        else if (exitDry) { exitDry = 0; exitPhase = 0; ++exitTries; exitPhaseAt = now; } /* fell back in: once more */
        const int strong = exitTries && have(SITHBIN_F_JUMP) > 0 && have(SITHBIN_FORCEMANA) >= 40; /* and with the Force this time */
        if (wet && a->p.z - me->position.z > 0.12f && now - exitPhaseAt > (exitPhase ? 700u : 1600u)) { linkFails[exitLink]++; exitLink = -1; return -1; } /* under the bank, where there is no way up */
        if (exitPhase == 0) { /* to where the map's hop began, below the surface */
            const float dx = a->p.x - me->position.x, dy = a->p.y - me->position.y, dz = a->p.z - me->position.z, h = hypotf(dx, dy);
            if (wet && (h > 0.05f || dz < -0.03f || dz > 0.05f) && now - exitPhaseAt < 1600) { /* deeper, the way on may end under the bank */
                if (h > 0.05f) { look(yaw_to(a->p.x, a->p.y), 0); if (fabsf(wrap(yaw_to(a->p.x, a->p.y) - yaw)) < 40) key(K_W); } else look(l->yaw, 0);
                if (dz < -0.03f) key(K_C); else if (dz > 0.05f) key(K_X);
                return 0;
            }
            if (wet && look(l->yaw, 0) > 6 && now - exitPhaseAt < 2200) return 0;
            exitPhase = strong ? 2 : 1; exitPhaseAt = now;
        }
        look(l->yaw, 0); key(K_W); key(K_SHIFT);
        if (exitPhase == 2 && (wet || (!exitSide && me->physicsParams.vel.z > 0 && me->position.z < exitTop + 0.07f))) {
            /* A hair off the bank while passing the surface: its edges bump a body that touches them. */
            want[K_W] = want[K_SHIFT] = 0;
            if (now - exitPhaseAt < 60) key(K_S);
        }
        if (!wet) return 0;
        exitTop = me->position.z;
        const float vz = me->physicsParams.vel.z;
        if (exitPhase == 1) { /* up against the bank first: a hop on the way to it glances off */
            const int still = speed2d < 0.05f && now - exitPhaseAt > 250;
            if (still || now - exitPhaseAt > 1100) { exitPhase = 2; exitSide = !still; exitPhaseAt = now; }
            else { if (me->position.z > a->p.z + 0.02f) key(K_C); else if (me->position.z < a->p.z - 0.03f && vz < 0.1f) key(K_X); return 0; }
        }
        /* The engine notices the surface only while the body rises slower than 0.2,
           and a fresh press of the jump key there adds the hop to that speed. */
        static uint32_t forceAt; const int afloat = (me->physicsParams.flags & SITH_PF_ONWATERSURFACE) != 0;
        if (strong && (held[K_F] || (afloat && pick_power(SITHBIN_F_JUMP)))) {
            key(K_F);
            if (!held[K_F]) forceAt = now;
            else if (now - forceAt >= 120) want[K_F] = 0;
        }
        else if (afloat) { if (!strong && !held[K_X]) key(K_X); }
        else if (vz < 0.16f) key(K_X);
        return 0;
    }
    if (me->sector->flags & SITH_SECTOR_UNDERWATER) {
        /* Swim: face the next few nodes and hold forward. */
        moveNote = "swim";
        if (linkState) { /* jumped or dropped in */
            const PilotLink* l = &links[pathLink[pathAt + 1]];
            linkState = 0;
            if (!(nodes[l->to].flags & PILOT_NODE_WATER) || dist3(&nodes[l->to].p, &me->position) > 0.6f) return -1;
            ++pathAt;
        }
        int near = pathAt; float bd = 1e9f;
        for (int i = pathAt; i <= last && i < pathAt + 14; ++i) {
            rdVector3 d; rdVector_Sub3(&d, &nodes[path[i]].p, &me->position);
            float l = rdVector_Len3(&d);
            if (l < bd) { bd = l; near = i; }
        }
        pathAt = near;
        if (near == last && bd < 0.14f) return 1;
        if (bd > 0.8f) return -1;
        /* Air for twenty seconds. If that does not last to the end of the water, up for
           more at the last place along the way that has some overhead. */
        static uint32_t gaspUntil, gaspLook; static float gaspTop;
        if (me->actorParams.endurance > 3000 && now > gaspLook && now >= gaspUntil) {
            gaspLook = now + 300;
            float spent = me->actorParams.endurance / 1000.0f, top; int lastAir = -1, dry = 0;
            for (int i = near; i < last && spent < 17; ++i) {
                if (!(nodes[path[i]].flags & PILOT_NODE_WATER)) { dry = 1; break; }
                if ((i == near || i % 3 == 0) && air_cost(path[i]) == 0) lastAir = i;
                spent += dist3(&nodes[path[i]].p, &nodes[path[i + 1]].p) * 1.5f;
            }
            /* No need either if there is enough left at the end of the way, and for more from there. */
            const int enough = dry || (spent < 17 && spent + air_cost(path[last]) * 1.3f < 18);
            if (!enough && (lastAir < 0 || lastAir < near + 3) && (top = air_over(&me->position, (int)(me->sector - W->aSectors), 1.6f)) != 0) { gaspTop = top; gaspUntil = now + 4000; logline("up for air, %.1f s under", me->actorParams.endurance / 1000.0); }
        }
        if (now < gaspUntil) {
            if (me->actorParams.endurance < 100) gaspUntil = 0;
            moveNote = "air";
            look(near < last ? yaw_to(nodes[path[near + 1]].p.x, nodes[path[near + 1]].p.y) : yaw, 0);
            if (gaspTop - me->position.z > 0.2f || me->physicsParams.vel.z < 0.16f) key(K_X); /* the surface is only noticed by those who come up slowly */
            return 0;
        }
        int to = near + 1 <= last ? near + 1 : last;
        for (int i = near + 1; i <= last && i <= near + 3; ++i) { if (pathLink[i] >= 0) { to = i; break; } to = i; }
        /* Swept past a turn, he heads back for a spot with nothing in between. */
        for (int i = to; i >= 0 && i >= near - 8; --i) {
            const int out = i > near && pathLink[i] >= 0 && links[pathLink[i]].type == PILOT_LINK_EXITWATER; /* to where the hop begins, that is */
            rdVector3 d; rdVector_Sub3(&d, &nodes[out ? links[pathLink[i]].from : path[i]].p, &me->position);
            const float len = rdVector_Normalize3Acc(&d);
            if (out && len < 0.12f) { to = i; break; }
            if (i == near && len < 0.025f) { to = near < last ? near + 1 : last; break; }
            if (pilot_sweep(me->sector, &me->position, &d, len, 0.06f) > len - 0.015f || pilot_hitThing) { to = i; break; }
        }
        const PilotLink* l = to > near && to <= last && pathLink[to] >= 0 ? &links[pathLink[to]] : NULL;
        rdVector3 q = nodes[path[to]].p;
        if (l && l->type == PILOT_LINK_EXITWATER && dist3(&nodes[l->from].p, &me->position) < 0.12f) { exitLink = pathLink[to]; exitAt = to; exitSince = exitPhaseAt = now; exitPhase = exitTries = exitDry = 0; return 0; }
        if (l && l->type == PILOT_LINK_EXITWATER) q = nodes[l->from].p;
        float dx = q.x - me->position.x, dy = q.y - me->position.y, dz = q.z - me->position.z, h = hypotf(dx, dy);
        if (current((int)(me->sector - W->aSectors)) > 0.6f) {
            /* The stream carries him along, and he hardly gets back up it: reckon with
               it, and with the way he has on, and slow down before a turn. In numbers:
               a stroke pushes 1.2, the stream what the map says, the water takes 2 v. */
            moveNote = "stream";
            rdVector3 d; rdVector_Sub3(&d, &q, &me->position);
            float room = rdVector_Normalize3Acc(&d);
            for (int i = to; i < last && room < 0.6f; ++i) {
                rdVector3 e; rdVector_Sub3(&e, &nodes[path[i + 1]].p, &nodes[path[i]].p);
                const float len = rdVector_Normalize3Acc(&e);
                if (len > 0.01f && rdVector_Dot3(&e, &d) < 0.64f) break;
                room += len;
            }
            const float v = room > 0.55f ? 1.1f : 0.2f + 1.5f * room;
            rdVector3 a = {4 * d.x * v - me->sector->thrust.x - 2 * me->physicsParams.vel.x, 4 * d.y * v - me->sector->thrust.y - 2 * me->physicsParams.vel.y, 4 * d.z * v - me->sector->thrust.z - 2 * me->physicsParams.vel.z};
            const float need = rdVector_Normalize3Acc(&a), flat = hypotf(a.x, a.y);
            if (need < 0.3f) return 0;
            look(flat > 0.15f ? atan2f(-a.x, a.y) * 57.29578f : yaw, atan2f(a.z, flat > 0.05f ? flat : 0.05f) * 57.29578f);
            key(K_W); key(K_SHIFT);
            if (a.z > 0.35f) key(K_X); else if (a.z < -0.35f) key(K_C);
            return 0;
        }
        /* Caught on an edge: a stroke to the side, to where nothing is in the way. */
        static rdVector3 slipTo; static uint32_t slipUntil, slowSince;
        if (rdVector_Len3(&me->physicsParams.vel) > 0.14f || dist3(&q, &me->position) < 0.06f) slowSince = now;
        if (now >= slipUntil && now - slowSince > 350) {
            slowSince = now;
            float best = 1e9f;
            for (int k = 0; k < 42; ++k) for (int f = 1; f <= 3; ++f) {
                const float a = (k % 14) * 0.4488f, e = (k / 14 - 1) * 0.7854f, far = f * 0.06f;
                rdVector3 d = {-sinf(a) * cosf(e), cosf(a) * cosf(e), sinf(e)}, at = me->position, on;
                if (k % 14 == 13 && e != 0) { d.x = d.y = 0; d.z = e > 0 ? 1 : -1; }
                if (pilot_sweep(me->sector, &me->position, &d, far, 0.063f) < far - 0.002f) continue;
                rdVector_ScaleAdd3Acc(&at, &d, far);
                SithSector* in = sithCollision_FindSectorInRadius(me->sector, &me->position, &at, 0.0);
                rdVector_Sub3(&on, &q, &at);
                const float left = rdVector_Normalize3Acc(&on);
                if (!in || !(in->flags & SITH_SECTOR_UNDERWATER) || far + left > best || pilot_sweep(in, &at, &on, left, 0.063f) < left - 0.01f) continue;
                best = far + left; slipTo = at; slipUntil = now + 150 + (uint32_t)(far * 3000);
            }
            if (best > 1e8f) { slipTo = me->position; slipTo.x -= dx; slipTo.y -= dy; slipUntil = now + 250; } /* back off, then */
        }
        if (now < slipUntil) {
            moveNote = "slip";
            const float sz = slipTo.z - me->position.z;
            if (dist3(&slipTo, &me->position) < 0.025f) slipUntil = 0;
            if (dist2(slipTo.x, slipTo.y) > 0.015f) walk_toward(yaw_to(slipTo.x, slipTo.y), 1);
            if (sz > 0.015f) key(K_X); else if (sz < -0.015f) key(K_C);
            return 0;
        }
        if (to <= near && h < 0.2f) { /* back to the turn, and no farther */
            moveNote = "turn back";
            const float off = h > 0.015f ? look(yaw_to(q.x, q.y), 0) : 0;
            const float in = h > 0.001f ? (me->physicsParams.vel.x * dx + me->physicsParams.vel.y * dy) / h : 0;
            if (h > 0.015f && off < 30 && in < h * 3 + 0.05f) key(K_W);
            if (dz > 0.03f) key(K_X); else if (dz < -0.03f) key(K_C);
            return 0;
        }
        if (h > 0.05f) look(yaw_to(q.x, q.y), atan2f(dz, h) * 57.29578f); else look(yaw, dz > 0 ? 70 : -70);
        key(K_W); key(K_SHIFT);
        if (dz > 0.07f) key(K_X); else if (dz < -0.07f) key(K_C);
        return 0;
    }

    if (linkState) { /* on a drop, jump or climb */
        const PilotLink* l = &links[pathLink[pathAt + 1]];
        const PilotNode* a = &nodes[l->from];
        const float r = l->yaw * 0.0174532925f, dx = -sinf(r), dy = cosf(r);
        moveNote = l->type == PILOT_LINK_PUSH ? "push" : l->type == PILOT_LINK_DROP ? "drop" : l->type == PILOT_LINK_CLIMB ? "climb" : "jump";
        if (linkState >= 2) fighting = 0; /* lining up can be done with the eyes on a target */
        const int there = nodes[l->to].mover < 0 || l->type >= PILOT_LINK_STEPON || mover_ready(nodes[l->to].mover, nodes[l->to].frame, 0.7f);
        if (linkState < 3 && !there) {
            /* Line up while the lift is on its way. */
            static uint32_t from;
            if (linkState == 2 || now - from > 60000) from = now;
            linkState = 1; linkSince = now;
            if (now - from > 40000) { linkFails[pathLink[pathAt + 1]]++; from = now; return -1; }
            moveNote = "wait lift";
            if (onGround && !shaft[l->from] && settle(a->p.x - dx * l->runway, a->p.y - dy * l->runway, belt[l->from] ? 0.04f : 0.02f)) look(l->yaw, 0);
            return 0;
        }
        if (linkState == 1) {
            float sx = a->p.x - dx * l->runway, sy = a->p.y - dy * l->runway;
            if (now - linkSince > 5000) { linkFails[pathLink[pathAt + 1]]++; return -1; }
            /* As exact as time allows: the map was measured from this very spot. */
            const uint32_t spent = now - linkSince;
            linkTol = belt[l->from] ? 0.05f : spent < 1500 ? 0.014f : spent < 3000 ? 0.028f : 0.05f;
            if (onGround && l->type == PILOT_LINK_CLIMB && l->runway < 0.01f && on_slope() && spent > 500) {
                /* No standing still here: go at it and hop on the way past. */
                const float along = (me->position.x - a->p.x) * dx + (me->position.y - a->p.y) * dy, side = (me->position.x - a->p.x) * dy - (me->position.y - a->p.y) * dx;
                if (fabsf(side) < 0.07f && along > -0.16f) {
                    look(l->yaw, 0); walk_toward(l->yaw, 1);
                    if (along > -0.03f || (speed2d < 0.05f && spent > 900)) { linkState = 3; linkSince = now; linkAir = linkHopped = 0; linkTouch = 0; }
                    return 0;
                }
            }
            if (onGround && l->type == PILOT_LINK_JUMP && l->runway > 0.01f && on_slope()) {
                /* A run-up that climbs starts where nobody stands still: hover about the spot, eyes ahead, and go. */
                const float ex = me->position.x - sx, ey = me->position.y - sy, along = ex * dx + ey * dy, side = ex * dy - ey * dx;
                const float going = me->physicsParams.vel.x * dx + me->physicsParams.vel.y * dy, off = look(l->yaw, 0);
                fighting = 1;
                if (off < 3 && fabsf(side) < 0.028f && along < 0.02f && along > -0.035f && going > -0.3f && speed2d < 0.35f) { linkState = 3; linkSince = now; linkAir = linkHopped = 0; linkTouch = 0; }
                else settle(sx, sy, 0.012f);
                return 0;
            }
            linkLoose = 0;
            if (onGround && l->type == PILOT_LINK_DROP && l->runway < 0.01f && spent > 1200 && dist2(a->p.x, a->p.y) < 0.17f && fabsf(me->position.z - a->p.z) < 0.12f) {
                /* On the brink already, and the exact spot cannot be had: over the edge from here. */
                linkState = 3; linkSince = now; linkAir = linkHopped = 0; linkTouch = 0; linkLoose = 1;
                return 0;
            }
            if (onGround && l->type == PILOT_LINK_CLIMB && l->runway < 0.01f && spent > 600 && speed2d < 0.05f && dist2(a->p.x, a->p.y) < 0.16f && dist2(a->p.x, a->p.y) > linkTol) {
                /* Something small keeps him from the exact spot: hop from here. */
                const float along = (me->position.x - a->p.x) * dx + (me->position.y - a->p.y) * dy, side = (me->position.x - a->p.x) * dy - (me->position.y - a->p.y) * dx;
                static uint32_t heldAt; static int heldLink = -1;
                if (heldLink != pathLink[pathAt + 1] || now - heldAt > 1500) { heldLink = pathLink[pathAt + 1]; heldAt = now; }
                if (now - heldAt > 350 && along < 0.03f && fabsf(side) < 0.1f) { linkState = 3; linkSince = now; linkAir = linkHopped = 0; linkTouch = 0; linkLoose = 1; heldLink = -1; return 0; }
            }
            if (!onGround || !settle(sx, sy, linkTol)) return 0;
            linkState = 2; linkSince = now;
        }
        if (linkState == 2) {
            if (dist2(a->p.x - dx * l->runway, a->p.y - dy * l->runway) > linkTol + 0.025f) { linkState = 1; return 0; }
            if (look(l->yaw, 0) > 0.6f) { if (now - linkSince > (l->type >= PILOT_LINK_STEPON ? 45000 : 1500)) return -1; return 0; }
            if (l->type >= PILOT_LINK_STEPON) { /* until the lift comes by at the right height */
                const PilotNode* c = &nodes[l->type == PILOT_LINK_STEPON ? l->to : l->from]; const SithThing* t = &W->aThings[c->mover];
                const float deck = t->position.z + c->p.z - t->trackParams.aFrames[c->frame].pos.z, vz = speed_of(t)->z;
                const float over = l->type == PILOT_LINK_STEPON ? me->position.z - deck - vz * 0.3f : deck + vz * 0.25f - l->land.z;
                moveNote = l->type == PILOT_LINK_STEPON ? "wait for deck" : "wait for floor";
                if (l->type == PILOT_LINK_STEPOFF && standing != t) return -1;
                if (now - linkSince > 45000) { linkFails[pathLink[pathAt + 1]]++; return -1; }
                if (over < (vz > 0.05f && l->type == PILOT_LINK_STEPON ? 0.1f : 0.0f) || over > (l->type == PILOT_LINK_STEPON ? 0.45f : 0.2f)) return 0;
                if (l->type == PILOT_LINK_STEPON) { /* only when it is going his way */
                    const float left = t->trackParams.aFrames[c->frame].pos.z - t->position.z;
                    if (fabsf(left) > 0.05f && vz * left <= 0) return 0;
                }
                logline("%s lift %d in passing, %.2f above it, going %.2f/s", l->type == PILOT_LINK_STEPON ? "onto" : "off", c->mover, over, vz);
            }
            if (gusty(nodes[l->to].sec) || gusty(nodes[l->from].sec)) { /* through a draught in the calm between two gusts */
                static uint32_t from; static int which = -1;
                if (which != pathLink[pathAt + 1]) { which = pathLink[pathAt + 1]; from = now; }
                if ((blows_soon(nodes[l->to].sec, 1200) || blows_soon(nodes[l->from].sec, 600)) && now - from < 20000) { moveNote = "wait lift"; linkSince = now; return 0; }
                which = -1;
            }
            linkState = 3; linkSince = now; linkAir = linkHopped = 0; linkTouch = 0;
            if (getenv("OPENJKDF2_PILOT_TRACE")) logline("go %s from %.3f %.3f %.3f (at %.3f %.3f %.3f) yaw %.1f (%.1f) runway %.2f keys %.0f to %.3f %.3f %.3f risk %.2f", moveNote, a->p.x, a->p.y, a->p.z, me->position.x, me->position.y, me->position.z, l->yaw, yaw, l->runway, l->forward, l->land.x, l->land.y, l->land.z, l->risk);
        }
        look(linkLoose && dist2(l->touch.x, l->touch.y) > 0.03f ? yaw_to(l->touch.x, l->touch.y) : l->yaw, 0);
        /* The same keys as when the map was measured, until the feet are down. */
        if (!linkTouch) {
            key(K_W);
            if (l->forward > 1.5f) key(K_SHIFT);
        }
        if (l->type == PILOT_LINK_PUSH) {
            const float along = (me->position.x - a->p.x) * dx + (me->position.y - a->p.y) * dy, goal = (l->land.x - a->p.x) * dx + (l->land.y - a->p.y) * dy;
            if (onGround && along > 0.13f && fabsf(me->position.z - l->land.z) < 0.05f) {
                want[K_W] = want[K_SHIFT] = 0;
                if (speed2d > 0.12f && now - linkSince < 2000) return 0;
                if (along > goal - 0.08f) { linkState = 0; ++pathAt; return pathAt == last; }
            }
            if (now - linkSince > 2200) { linkFails[pathLink[pathAt + 1]] += 2; return -1; }
            return 0;
        }
        if (l->type != PILOT_LINK_DROP && l->type < PILOT_LINK_STEPON && !linkHopped && (linkLoose || (me->position.x - a->p.x) * dx + (me->position.y - a->p.y) * dy >= -0.012f - speed2d * 0.02f)) key(K_X);
        if (!onGround) { linkAir = 1; linkHopped = 1; }
        if (l->type == PILOT_LINK_STEPON && onGround && standing && thing_id(standing) == nodes[l->to].mover) {
            memset(want, 0, sizeof(want)); /* from here it is a ride until it stops */
            if (speed2d > 0.2f && now - linkSince < 1500) { brake(); return 0; }
            forget_path(); return 0;
        }
        if (l->type == PILOT_LINK_STEPOFF && !linkAir && onGround && standing != &W->aThings[nodes[l->from].mover] && hypotf(me->position.x - l->land.x, me->position.y - l->land.y) < 0.12f) linkAir = 1;
        if (linkAir && onGround && !linkTouch && (pilot_feet_down() || (nodes[l->to].flags & PILOT_NODE_RIM && rim_here() >= 0))) linkTouch = now;
        if (linkAir && ((onGround && linkTouch) || (me->sector->flags & SITH_SECTOR_UNDERWATER))) {
            const float miss = hypotf(me->position.x - l->land.x, me->position.y - l->land.y), low = l->land.z - me->position.z;
            const int target = nodes[l->to].mover;
            /* Only bumped the edge and dropped back: hop again. */
            if (onGround && low > 0.045f && miss < 0.5f && now - linkSince < 2600 && l->land.z > a->p.z - 0.5f) { linkAir = linkHopped = 0; linkTouch = 0; return 0; } /* not after a jump down: he has arrived */
            memset(want, 0, sizeof(want));
            /* Skid to a stop before the next move, as the map was measured. */
            if (onGround && speed2d > 0.12f && now - linkTouch < 900) return 0;
            linkState = 0;
            if (miss > 0.3f || fabsf(low) > (target >= 0 ? 0.05f : 0.12f)) {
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
    offPath = bd;
    if (near == last && bd < 0.07f) return 1;
    static uint32_t gateLookAt; /* a force field can come back on: a stray shot at its switch does it */
    if (numGates && now - gateLookAt > 200) {
        gateLookAt = now;
        for (int i = near + 1; i <= last && i < near + 14; ++i)
            if ((gate_shut(nodeGate[path[i]]) && !gate_shut(nodeGate[path[near]])) || (pathLink[i] >= 0 && gate_shut(linkGate[pathLink[i]]))) { logline("the way at %.2f %.2f %.2f has closed", nodes[path[i]].p.x, nodes[path[i]].p.y, nodes[path[i]].p.z); return -1; }
    }
    static uint32_t waitSeen; int hurry = 0;
    if (segEnd < last) {
        /* A lift that is not there yet is waited for a step back from its shaft. */
        const PilotLink* l = &links[pathLink[segEnd + 1]];
        const PilotNode *a = &nodes[l->from], *b = &nodes[l->to];
        if (l->type != PILOT_LINK_RIDE && l->type != PILOT_LINK_STEPON && l->type != PILOT_LINK_STEPOFF && ((b->mover >= 0 && !mover_at(b->mover, b->frame)) || (a->mover >= 0 && !mover_at(a->mover, a->frame)))) {
            int k = segEnd;
            /* Close by and it is standing at another stop: call it. */
            if (a->mover < 0 && b->mover >= 0 && !mover_moving(&W->aThings[b->mover]) && segEnd - near < 40) {
                const LiftCall* call = lift_call(b->mover, b->frame);
                if (call && call->n) { start_detour(b->mover, b->frame); return 0; }
            }
            if (a->mover < 0 && shaft[path[near]] && !leaving) {
                /* No standing about in the shaft itself. */
                int free = 0;
                for (int i = near; i >= 0 && !free; --i) if (!shaft[path[i]]) free = 1;
                if (!free) { forget_path(); leaving = 1; return 0; }
            }
            /* One that comes and goes by itself does not wait long: right at the edge for that. */
            const float back = b->mover >= 0 && runsAlone[b->mover & 4095] && !laden(b->mover) ? 0.06f : 0.2f;
            if (a->mover < 0) while (k > 0 && pathLink[k] < 0 && (shaft[path[k]] || dist3(&nodes[path[k]].p, &a->p) < back)) --k;
            if (near >= k) {
                moveNote = "wait lift"; settle(nodes[path[k]].p.x, nodes[path[k]].p.y, 0.07f);
                /* Another one may be nearer by now. */
                if (replanAt > now + 1200) replanAt = now + 1200;
                waitSeen = now;
                return 0;
            }
            segEnd = k;
        } else if (now - waitSeen < 400) { waitSeen = 0; if (replanAt < now + 5000) replanAt = now + 5000; } /* here it is: no second thoughts */
        hurry = l->type == PILOT_LINK_DOCK && b->mover >= 0 && a->mover < 0 && runsAlone[b->mover & 4095] && dist2(a->p.x, a->p.y) < 1;
    }
    if (near == segEnd && segEnd < last && pathLink[segEnd + 1] >= 0) {
        const PilotLink* l = &links[pathLink[segEnd + 1]];
        if (l->type == PILOT_LINK_RIDE) {
            const PilotNode* a = &nodes[l->from];
            /* Set off from the middle of the deck, or as soon as it moves. */
            if (standing && thing_id(standing) == a->mover && (mover_moving(standing) || settle(a->p.x, a->p.y, 0.05f))) { pathAt = segEnd; return ride(pathLink[segEnd + 1]); }
            if (!standing || thing_id(standing) != a->mover) steer(a->p.x, a->p.y, 0);
            return 0;
        }
        const PilotNode* b = &nodes[l->to];
        if (l->type == PILOT_LINK_SQUEEZE) { pathAt = segEnd; squeezeLink = pathLink[segEnd + 1]; squeezePhase = 0; squeezeAt = now; return 0; }
        if (l->type == PILOT_LINK_SWIM || l->type == PILOT_LINK_EXITWATER) {
            /* On his feet in a corner where the map has him swimming: a hop toward the next dry place. */
            static uint32_t wadeAt; static int wadeLink = -1;
            const int li = pathLink[segEnd + 1]; int k = segEnd + 1;
            if (wadeLink != li || now - wadeAt > 4000) { wadeLink = li; wadeAt = now; }
            while (k < last && nodes[path[k]].flags & PILOT_NODE_WATER) ++k;
            const rdVector3* q = dist2(nodes[path[k]].p.x, nodes[path[k]].p.y) < 0.6f ? &nodes[path[k]].p : &b->p;
            moveNote = "wade"; fighting = 0;
            if (now - wadeAt > 2500) { linkFails[li] += 2; wadeLink = -1; return -1; }
            if (look(yaw_to(q->x, q->y), 0) < 12) { key(K_W); if (onGround && now - wadeAt > 200) key(K_X); }
            return 0;
        }
        if (l->type == PILOT_LINK_DOCK || l->type == PILOT_LINK_ENTERWATER) {
            if (b->mover >= 0 && !mover_at(b->mover, b->frame)) { moveNote = "wait lift"; return 0; }
            if (nodes[l->from].mover >= 0 && !mover_at(nodes[l->from].mover, nodes[l->from].frame)) { moveNote = "wait lift"; return 0; }
            float x = b->p.x, y = b->p.y;
            if (l->type == PILOT_LINK_ENTERWATER) { x = l->land.x; y = l->land.y; }
            if ((b->flags | nodes[l->from].flags) & PILOT_NODE_CROUCH) key(K_C);
            if (dist2(x, y) < 0.06f && fabsf(b->p.z - me->position.z) < 0.15f) { ++pathAt; return pathAt == last; }
            static uint32_t slowAt; static int slowLink = -1;
            if (slowLink != pathLink[segEnd + 1] || speed2d > 0.12f) { slowLink = pathLink[segEnd + 1]; slowAt = now; }
            if (l->type == PILOT_LINK_ENTERWATER && now - slowAt > 700) { /* held up on the bank: straight for the water, then give this way up */
                x = b->p.x; y = b->p.y;
                if (now - slowAt > 2600) { linkFails[slowLink]++; slowAt = now; return -1; }
            }
            steer(x, y, l->type == PILOT_LINK_ENTERWATER || hurry);
            return 0;
        }
        linkState = 1; linkSince = now;
        return 0;
    }

    if ((nodes[path[near]].flags | nodes[path[near + 1 <= segEnd ? near + 1 : segEnd]].flags) & PILOT_NODE_RIM) {
        /* Along a beam step by step, eyes on the way, never fast. */
        int to = near + 1 <= segEnd ? near + 1 : segEnd;
        while (to < segEnd && to < near + 4 && dist2(nodes[path[to]].p.x, nodes[path[to]].p.y) < 0.07f) ++to;
        const PilotNode* t = &nodes[path[to]];
        moveNote = "rim"; fighting = 0; narrow = 1;
        for (int k = near + 1; k <= segEnd && k < near + 10 && dist2(nodes[path[k]].p.x, nodes[path[k]].p.y) < 0.32f; ++k) { /* the shutter of a window, seen from the ledge before it */
            const int m = mover_between(&nodes[path[k]].p);
            if (m < 0 || spawned(m)) continue;
            if (speed2d > 0.25f) { brake(); return 0; }
            return handle_door(m, &nodes[path[k]].p) ? 0 : -1;
        }
        if (to == segEnd && segEnd < last && dist2(t->p.x, t->p.y) < 0.05f) { linkState = 1; linkSince = now; pathAt = segEnd; return 0; }
        if (to == last && dist2(t->p.x, t->p.y) < 0.05f) return settle(t->p.x, t->p.y, 0.05f);
        if (speed2d > 0.42f) brake(); else steer(t->p.x, t->p.y, 0);
        return 0;
    }

    if (!gusty(me->sector - W->aSectors)) { /* a draught ahead: in as it dies down, and across in one go */
        int in = -1; uint32_t need = 300;
        for (int i = near; i < pathN; ++i) {
            const int g = gusty(nodes[path[i]].sec);
            if (in < 0 && (i > near + 5 || (i > segEnd && !g))) break;
            if (in < 0 && g) in = i;
            if (in >= 0) { if (!g) break; need += i > 0 && pathLink[i] >= 0 ? 700 : 55; }
        }
        static uint32_t since, seenAt;
        if (in >= 0) { if (now - seenAt > 2000) since = now; seenAt = now; }
        if (in > near && blows_soon(nodes[path[in]].sec, need) && now - since < 20000) {
            moveNote = "wait lift";
            const PilotNode* n = &nodes[path[in - 1 > near ? near + 1 : near]];
            settle(n->p.x, n->p.y, 0.05f);
            return 0;
        }
    } else fighting = 0;
    { /* Pushing against something and getting nowhere, however much he fidgets: that way is no good. */
        static int headN, headBest; static uint32_t headSince;
        if (headN != pathN || near > headBest || fighting) { headN = pathN; headBest = near; headSince = now; }
        else if (now - headSince > 7000 && near < last) {
            for (int i = near + 1; i <= near + 3 && i <= last; ++i) if (pathLink[i] >= 0) { linkFails[pathLink[i]] += 3; break; }
            block_floor(&nodes[path[near + 1]].p, 0.04f, 15000);
            logline("no headway at %.2f %.2f %.2f toward %.2f %.2f", me->position.x, me->position.y, me->position.z, nodes[path[near + 1]].p.x, nodes[path[near + 1]].p.y);
            headSince = now;
            return -1;
        }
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
            if (m >= 0 && post[m & 4095]) { static uint32_t at; if (now - at > 400) { at = now; return -1; } m = -1; } /* it has moved into the way: round it */
            /* Brushing along a door on the way to its own switch is fine. */
            if (m >= 0 && !(detour == m && detourFrame < 0)) return handle_door(m, &nodes[path[to]].p) ? 0 : -1;
        }
        cacheTo = to; cacheAt = now;
    }
    blockedDoor = -1;
    const PilotNode* t = &nodes[path[to]];
    float left = dist2(t->p.x, t->p.y);
    int stopAhead = to == segEnd && left < 0.3f;
    if (crouch && stuckLevel & 1) crouch = 0; /* where he sticks on his knees he may still slip through at a run */
    if (crouch) key(K_C);
    if (stopAhead && segEnd < last && pathLink[segEnd + 1] >= 0) {
        const PilotLink* l = &links[pathLink[segEnd + 1]];
        if (l->type != PILOT_LINK_RIDE && l->type != PILOT_LINK_DOCK && l->type != PILOT_LINK_ENTERWATER && l->type != PILOT_LINK_SQUEEZE && l->type != PILOT_LINK_SWIM && l->type != PILOT_LINK_EXITWATER) { linkState = 1; linkSince = now; pathAt = segEnd; return 0; }
    }
    if (to == last && left < 0.12f) { if (settle(t->p.x, t->p.y, 0.05f)) return 1; return left < 0.05f; }
    narrow = 0;
    for (int i = near; i <= to && i < near + 9; ++i) if (nodes[path[i]].ledge || nodes[path[i]].flags & PILOT_NODE_NEARDEATH) narrow = 1;
    /* Off the path and on the brink oneself: that counts too. */
    if (!narrow && onGround && bd > 0.07f && to > near) { const int i = here(); if (i >= 0 && nodes[i].ledge && dist3(&nodes[i].p, &me->position) < 0.08f) { narrow = 1; if (near + 2 <= to) t = &nodes[path[near + 2]]; } }
    if (narrow && fighting && nodes[path[near]].ledge) return 0;
    /* Drifted off the middle of a narrow stretch: get back on it first. */
    if (narrow && near < to && pathLink[near + 1] < 0 && dist2(nodes[path[near]].p.x, nodes[path[near]].p.y) > 0.035f && to > near + 3) t = &nodes[path[near + 2]];
    int tight = nodes[path[near]].ledge && left < 0.22f;
    const int uphill = onGround && on_slope() && speed2d < 0.2f && t->p.z > me->position.z + 0.01f; /* a steep floor takes a run */
    /* Where one slope meets the next, feet that find now this one and now that one get nowhere: a hop onto it. */
    static uint32_t climbAt;
    if (!uphill || crouch || narrow || now - climbAt > 5000) climbAt = now;
    else if (now - climbAt > 350) { key(K_X); if (held[K_X]) { want[K_X] = 0; climbAt = now + 250; } }
    if (onGround && !uphill) {
        const float bend = bend_ahead(near, segEnd);
        if (bend < (speed2d * speed2d - 0.2f) / 8.6f + 0.1f) { if (speed2d > 0.5f) brake(); else steer(t->p.x, t->p.y, 0); return 0; }
    }
    steer(t->p.x, t->p.y, uphill || hurry || (!stopAhead && !tight && !crouch));
    return 0;
}

static const char* foe_name(int i)
{
#ifdef SITH_DEBUG_STRUCT_NAMES
    return W->aThings[i].aName;
#else
    (void)i; return "actor";
#endif
}

/* Watch for no progress and shake loose. */
static rdVector3 stuckAt; static uint32_t stuckSince;
static int inTheWay = -1; static uint32_t inTheWayTill; /* one of the Hutt's guests who fills a narrow doorway and will not budge */
static int unstick(void)
{
    rdVector3 d; rdVector_Sub3(&d, &me->position, &stuckAt);
    if (rdVector_Len3(&d) > 0.12f) { stuckAt = me->position; stuckSince = now; stuckLevel = 0; return 0; }
    uint32_t t = now - stuckSince;
    if (t < 1400) return 0;
    static uint32_t toldAt, heldFirst[4096], heldLast[4096];
    if (now - toldAt > 3000) { /* who stands in the way? */
        toldAt = now;
        for (int i = 0; i < W->numThings + 1; ++i) {
            const SithThing* o = &W->aThings[i];
            if (o == me || !o->type || !o->sector || !(o->collide || o->type == SITH_THING_ACTOR) || dist3(&o->position, &me->position) > o->moveSize + 0.2f) continue;
            logline("held up beside %d (%s, type %d) at %.2f %.2f %.2f", i, foe_name(i), o->type, o->position.x, o->position.y, o->position.z);
            if (o->type != SITH_THING_ACTOR || !alive(o) || strncasecmp(levelName, "s2l", 3)) continue; /* nobody else's guests, and no friends */
            uint32_t* first = &heldFirst[i & 4095], *last = &heldLast[i & 4095]; /* each of them for himself: two can fill a doorway together */
            if (now - *last > 20000 || *last > now) *first = now;
            *last = now;
            if (now - *first > 2500) { inTheWay = i; inTheWayTill = now + 8000; logline("%d will not make way", i); } /* he has had his moment */
        }
    }
    if (t > 5200) { stuckSince = now; ++stuckLevel; logline("stuck at %.3f %.3f %.3f sector %d (%s)", me->position.x, me->position.y, me->position.z, (int)(me->sector - W->aSectors), moveNote);
        if (pathN && pathAt + 1 < pathN && pathLink[pathAt + 1] < 0 && nodes[path[pathAt + 1]].mover < 0) block_floor(&nodes[path[pathAt + 1]].p, 0.06f, 20000);
        forget_path(); return 1; }
    uint32_t p = (t / 350 + role) % 6;
    if (p == 0) { key(K_X); key(K_W); } else if (p == 1) key(K_A); else if (p == 2) key(K_D); else if (p == 3) key(K_S); else if (p == 4) { key(K_W); key(K_X); } else return 0;
    return 1;
}

/* ---- combat ---- */

static int rushing; /* under heavy fire: shoot on the run, stop for nothing */
static int quiet;   /* fumes about: a shot would set them off, so only the saber, and only for what is in the way */

static int foe = -1; static uint32_t foeSince, foeHpAt, lastShot, ignoreUntil[4096]; static float foeHp;
static uint32_t scanAt; static int foeSeen; static uint32_t foeSeenAt;

static int hostile(const SithThing* t)
{
    if (t->type != SITH_THING_ACTOR || !alive(t)) return 0;
    if (inTheWay >= 0 && now < inTheWayTill && thing_id(t) == inTheWay) return 1;
    if (!t->actorParams.pWeaponTemplate) return 0;
#ifdef SITH_DEBUG_STRUCT_NAMES
    if (!strncasecmp(t->aName, "max", 3) || !strncasecmp(t->aName, "jan", 3) || !strncasecmp(t->aName, "8t88", 4)) return 0;
#endif
    if (Main_bMotsCompat && (!t->pClass || t->pClass->alignment >= 0)) return 0; /* soldiers of the New Republic, and guests who mind their own business */
    return 1;
}

static int clear_shot(const SithThing* t)
{
    if (sithCollision_HasLOS(me, (SithThing*)t, 1)) return 1;
    if (stepIdx >= numSteps || steps[stepIdx].verb != V_KILL || steps[stepIdx].a != thing_id(t)) return 0;
    /* That one goes from middle to middle. Whom the plan names is worth a second look, from the eye. */
    rdVector3 eye = me->position, d; rdVector_Add3Acc(&eye, &me->actorParams.eyeOffset);
    SithSector* in = sithCollision_FindSectorInRadius(me->sector, &me->position, &eye, 0.0);
    rdVector_Sub3(&d, &t->position, &eye);
    const float len = rdVector_Normalize3Acc(&d);
    return in && fabsf(d.z) < 0.95f && pilot_sweep(in, &eye, &d, len, 0.01f) > len - t->moveSize;
}


static void pick_foe(void)
{
    if (now - scanAt < 160 && foe >= 0) return;
    scanAt = now;
    int best = -1; float bs = 1e9f;
    for (int i = 0; i < W->numThings + 1; ++i) {
        SithThing* t = &W->aThings[i];
        if (!hostile(t) || !t->sector) continue;
        if (ignoreUntil[i & 4095] > now || t->actorParams.flags & SITH_AF_INVULNERABLE) continue; /* no use shooting at him now */
        rdVector3 d; rdVector_Sub3(&d, &t->position, &me->position);
        float r = rdVector_Len3(&d);
        if (r > 7.5f) continue;
        float s = r + fabsf(wrap(yaw_to(t->position.x, t->position.y) - yaw)) * 0.008f - (i == foe ? 0.8f : 0);
        if (s >= bs) continue;
        if (!clear_shot(t)) continue;
        bs = s; best = i;
    }
    static int told = -1;
    if (best != told && best >= 0) { told = best; logline("fighting %d (%s) hp %.0f at %.1f", best, foe_name(best), W->aThings[best].actorParams.health, dist3(&W->aThings[best].position, &me->position)); }
    static uint32_t metAt[4096], hurtAt[4096]; static float metHp[4096];
    if (foe >= 0) { metAt[foe & 4095] = now; hurtAt[foe & 4095] = foeHpAt; metHp[foe & 4095] = foeHp; }
    if (best != foe) {
        foe = best; foeSince = now; foeHpAt = now; foeHp = best >= 0 ? W->aThings[best].actorParams.health : 0;
        /* In and out of sight: the clock on "no harm done" keeps running. */
        if (best >= 0 && now - metAt[best & 4095] < 3000 && foeHp > metHp[best & 4095] - 0.01f && now > metAt[best & 4095]) foeHpAt = hurtAt[best & 4095];
    }
}

static void note_wounds(void)
{
    static float last; const float hp = me->actorParams.health;
    if (hp < last - 0.5f && getenv("OPENJKDF2_PILOT_TRACE")) {
        char b[300]; int len = 0; b[0] = 0;
        for (int i = 0; i < W->numThings + 1 && len < 240; ++i) {
            SithThing* t = &W->aThings[i];
            if (t->type != SITH_THING_ACTOR || !alive(t) || !t->sector) continue;
            rdVector3 d; rdVector_Sub3(&d, &t->position, &me->position);
            const float r = rdVector_Len3(&d);
            if (r < 3) len += snprintf(b + len, sizeof(b) - len, " %d %s hp %.0f at %.2f %.2f %.2f%s%s", i, foe_name(i), t->actorParams.health, t->position.x, t->position.y, t->position.z, hostile(t) ? "" : " (not hostile)", clear_shot(t) ? "" : " (hidden)");
        }
        logline("hurt %.0f -> %.0f at %.2f %.2f %.2f; near:%s", last, hp, me->position.x, me->position.y, me->position.z, b);
    }
    last = hp;
}

/* Mysteries of the Sith keeps its weapons in places of their own, the lightsaber last. Here they go by Jedi Knight's numbers. */
static int bin_of(int bin) { return !Main_bMotsCompat || bin < SITHBIN_FISTS || bin > SITHBIN_LIGHTSABER ? bin : bin == SITHBIN_LIGHTSABER ? 131 : bin + 120; }
static int weapon_now(void)
{
    const int bin = sithInventory_GetCurrentWeapon(me);
    return !Main_bMotsCompat || bin < 121 ? bin : bin == 131 ? SITHBIN_LIGHTSABER : bin < 130 ? bin - 120 : bin;
}
static uint32_t switchAt;
static int use_weapon(int bin)
{
    static const int KEYS[] = {39, 30, 31, 32, 33, 34, 35, 36, 37, 38}; /* digits 0-9 */
    if (weapon_now() == bin) return now - switchAt > 450;
    const int k = KEYS[Main_bMotsCompat && bin == SITHBIN_LIGHTSABER ? 1 : bin % 10]; /* there the fists and the lightsaber share a key, and it goes from one to the other */
    if (now - switchAt > 900) { key(k); if (held[k]) { want[k] = 0; switchAt = now; } }
    return 0;
}

/* Force powers go by the two keys that step through them and the one that uses the chosen one. */
static int pick_power(int bin)
{
    static uint32_t at, since, last, told; static int of;
    if (sithInventory_GetCurPower(me) == bin) return 1;
    if (of != bin || now - last > 500) { of = bin; since = now; }
    last = now;
    if (now - since > 4000 && now - told > 30000) { told = now; logline("cannot pick power %d: current %d, available %d, had %.0f", bin, sithInventory_GetCurPower(me), sithInventory_IsInventoryAvailable(me, bin), have(bin)); }
    if (now - at > 120) { key(K_E); if (held[K_E]) { want[K_E] = 0; at = now; } }
    return 0;
}
/* 1 at the moment it is used, which is not more often than every so many milliseconds */
static int use_power(int bin, int aimed, uint32_t every)
{
    static uint32_t at, since;
    /* Pull looks for what is meant three times a second while the key is down, and pulls when it is let go. */
    const uint32_t hold = bin == SITHBIN_F_PULL ? 900 : 0;
    if (since && held[K_F] && now - since < 6000) {
        if (!aimed || now - since < hold) { key(K_F); return 0; }
        since = 0; at = now;
        return 1;
    }
    since = 0;
    if (!pick_power(bin) || !aimed || now - at < every) return 0;
    key(K_F);
    if (!held[K_F]) return 0;
    if (hold) { since = now; return 0; }
    want[K_F] = 0; at = now;
    return 1;
}
static float have(int bin) { return sithInventory_GetInventory(me, bin_of(bin)); }

/* On the ground a body's momentum turns with it. Swinging round to a target at
   a run throws a player off a walkway unless there is floor that way too. */
static int may_swing(float toYaw)
{
    if (!onGround || speed2d < 0.12f) return 1;
    const float turn = wrap(toYaw - yaw);
    if (fabsf(turn) < 15) return 1;
    if (speed2d < 0.35f) { const int i = here(); return i < 0 || !nodes[i].ledge; } /* slow enough, unless on the brink */
    for (int k = 1; k <= 2; ++k) {
        const float a = turn * k / 2 * 0.0174532925f, vx = me->physicsParams.vel.x * cosf(a) - me->physicsParams.vel.y * sinf(a), vy = me->physicsParams.vel.x * sinf(a) + me->physicsParams.vel.y * cosf(a);
        const float reach = 0.28f + 0.12f / speed2d; /* how far it slides, in seconds of travel */
        rdVector3 d = {vx / speed2d, vy / speed2d, 0};
        if (!pilot_walk_line(&me->position, me->sector, me->position.x + vx * reach, me->position.y + vy * reach, 0, NULL)
            && pilot_sweep(me->sector, &me->position, &d, speed2d * reach, me->moveSize) > speed2d * reach * 0.9f) return 0;
    }
    return 1;
}

/* A mine on the way ahead is set off from a safe distance. */
static int clear_mines(void)
{
    static uint32_t leave[4096], since, shotAt; static int at = -1, shots;
    static int forLevel;
    if (forLevel != levelsSeen) { forLevel = levelsSeen; memset(leave, 0, sizeof(leave)); at = -1; }
    if (!numMines || foe >= 0 || rushing || quiet || !onGround || linkState || rideLink >= 0 || (standing && can_move(standing)) || !pathN || have(SITHBIN_POWER) < 8) return 0;
    int best = -1; float bd = 3.2f;
    rdVector3 eye = me->position; rdVector_Add3Acc(&eye, &me->actorParams.eyeOffset);
    for (int k = 0; k < numMines; ++k) {
        const SithThing* t = &W->aThings[mines[k]];
        const float d = dist3(&t->position, &me->position); int near = 0;
        if (t->type != SITH_THING_WEAPON || leave[mines[k] & 4095] > now || d < 0.95f || d > bd) continue;
        for (int i = pathAt; i < pathN && i < pathAt + 70 && !near; ++i) if (rdVector_DistSquared3(&nodes[path[i]].p, &t->position) < 0.36f) near = 1;
        if (!near) continue;
        rdVector3 to; rdVector_Sub3(&to, &t->position, &eye);
        const float len = rdVector_Normalize3Acc(&to);
        if (pilot_sweep(me->sector, &eye, &to, len, 0.045f) < len - 0.13f) continue; /* the shot leaves from beside the eye */
        bd = d; best = mines[k];
    }
    if (best < 0) { at = -1; return 0; }
    if (best != at) { at = best; since = now; shots = 0; }
    if (now - since > 5000 || shots > 2) { leave[at & 4095] = now + 20000; at = -1; return 0; }
    fighting = 1; moveNote = "mine";
    const rdVector3* q = &W->aThings[at].position;
    const float p = atan2f(q->z - eye.z, dist2(q->x, q->y)) * 57.29578f;
    if (!use_weapon(SITHBIN_CONCUSSION_RIFLE) || look(yaw_to(q->x, q->y), p) > 2 || fabsf(p - pitch) > 2 || now - shotAt < 1500) return 1;
    wantFire = 1; shotAt = now; ++shots;
    logline("sets off a mine, %.1f away", bd);
    return 1;
}

/* Off the edge that way, but onto a floor not far below that does no harm. */
static int soft_landing(const rdVector3* d, float room)
{
    for (int k = 1; k <= 3; ++k) {
        rdVector3 p = me->position; float z; SithThing* on = NULL;
        rdVector_ScaleAdd3Acc(&p, d, room * k / 3);
        SithSector* s = sithCollision_FindSectorInRadius(me->sector, &me->position, &p, 0.0);
        if (!s || !pilot_floor(s, &p, 0.7f, &z, &on)) return 0;
        rdVector3 q = {p.x, p.y, z + 0.05f};
        SithSector* below = sithCollision_FindSectorInRadius(s, &p, &q, 0.0);
        if (!below || below->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_FALLDEATH) || avoidSec[below - W->aSectors] || hurtSec[below - W->aSectors]) return 0;
    }
    return 1;
}

/* Some creatures of Mysteries of the Sith take no harm from this weapon or that, a rancor none from
   energy. Who has fired it at one from near by, again and again for nothing, tries another. */
static uint16_t inVain[4096];
static int useless(int bin) { return Main_bMotsCompat && foe >= 0 && inVain[foe & 4095] >> bin & 1; }
static void note_vain(int bin, float r)
{
    static int forLevel, of = -1, with = -1, shots; static uint32_t shotAt;
    if (!Main_bMotsCompat) return; /* a kell dragon is left alone after a while, and he goes on past it */
    if (forLevel != levelsSeen) { forLevel = levelsSeen; memset(inVain, 0, sizeof(inVain)); of = -1; }
    if (of != foe || with != bin || foeHpAt > shotAt) { of = foe; with = bin; shots = 0; }
    if (r > 2.4f || now - shotAt < 600) return;
    shotAt = now;
    if (++shots < 6 || now - foeHpAt < 3000) return;
    shots = 0;
    if (inVain[foe & 4095] >> bin & 1) { inVain[foe & 4095] |= 0x8000; return; } /* the last of them, and no use either: he will be left alone */
    inVain[foe & 4095] |= 1u << bin; foeHpAt = now;
    logline("%d (%s) takes no harm from weapon %d", foe, foe_name(foe), bin);
}

static int sought(int i) { return stepIdx < numSteps && steps[stepIdx].verb == V_KILL && steps[stepIdx].a == i; }

/* Aim and shoot. Returns 1 while a fight should hold us in place. */
static int combat(void)
{
    pick_foe();
    fighting = 0;
    if (foe < 0) return 0;
    SithThing* t = &W->aThings[foe];
    if (!hostile(t)) { foe = -1; return 0; }
    if (t->actorParams.health < foeHp - 0.01f) {
        if (t->actorParams.maxHealth > 900) logline("%d (%s) %.0f -> %.0f", foe, foe_name(foe), foeHp, t->actorParams.health);
        foeHp = t->actorParams.health; foeHpAt = now;
    }
    else if (now - foeHpAt > (sought(foe) ? 9000 : 4500)) { ignoreUntil[foe & 4095] = now + (sought(foe) ? 700 : inVain[foe & 4095] & 0x8000 ? 30000 : 5000); foe = -1; return 0; }
    rdVector3 d; rdVector_Sub3(&d, &t->position, &me->position);
    float r = rdVector_Len3(&d);
    /* On a beam or a narrow ledge keep going. A fight there ends below. */
    if (narrow && r > 0.9f) return 0;
    /* Backwards he is half as fast: when it is all about getting through, run. */
    if (rushing && pathN && pathAt + 1 < pathN) {
        const PilotNode* q = &nodes[path[pathAt + 14 < pathN ? pathAt + 14 : pathN - 1]];
        if (dist2(q->p.x, q->p.y) > 0.3f && fabsf(wrap(yaw_to(t->position.x, t->position.y) - yaw_to(q->p.x, q->p.y))) > 65) return 0;
    }
    if (quiet) {
        if (r > 0.7f || fabsf(d.z) > 0.25f) return 0;
        fighting = 1;
        look(yaw_to(t->position.x, t->position.y), atan2f(d.z - me->actorParams.eyeOffset.z, hypotf(d.x, d.y)) * 57.29578f);
        if (r > 0.3f) key(K_W);
        if (use_weapon(SITHBIN_LIGHTSABER) && r < 0.5f) { wantFire = 1; lastShot = now; }
        return 1;
    }
    const int guns = !(Main_bMotsCompat && sithInventory_GetInventory(me, 93) > 0) && ((have(SITHBIN_CONCUSSION_RIFLE) > 0 && have(SITHBIN_POWER) >= 8) || (have(SITHBIN_ENERGY) >= 1 && have(SITHBIN_BRYARPISTOL) + have(SITHBIN_STORMTROOPER_RIFLE) > 0));
    if (Main_bMotsCompat && !guns) { /* nothing but the blade, or his fists: up to him and at him, if there is floor all the way; those out of reach are left alone */
        const int arm = have(SITHBIN_LIGHTSABER) > 0 ? SITHBIN_LIGHTSABER : SITHBIN_FISTS;
        const float reach = arm == SITHBIN_LIGHTSABER ? 0.45f : 0.3f, h = hypotf(d.x, d.y);
        if (h > 2.0f || fabsf(d.z) > 0.4f || (h > reach && !pilot_walk_line(&me->position, me->sector, t->position.x, t->position.y, 0, NULL))) return 0;
        fighting = 1;
        const float off = look(yaw_to(t->position.x, t->position.y), atan2f(d.z - me->actorParams.eyeOffset.z, h) * 57.29578f);
        if (arm == SITHBIN_LIGHTSABER) { /* right up to him, and blow after blow while pressing on: forty, forty, sixty */
            if (off < 40 && h > 0.13f) { key(K_W); if (h > 0.5f) key(K_SHIFT); }
            if (use_weapon(arm) && off < 30 && h < 0.4f) { wantFire = 1; lastShot = now; }
            return 1;
        }
        if (off < 40 && h > reach * 0.6f) { key(K_W); if (h > 0.8f) key(K_SHIFT); }
        if (use_weapon(arm) && off < 30 && h < reach + 0.1f && now - lastShot > 500) { wantFire = 1; lastShot = now; }
        return 1;
    }
    fighting = 1;
    /* The big rifle kicks. Fire it only with floor or a wall behind us. */
    const float back = yaw_to(t->position.x, t->position.y) * 0.0174532925f;
    const rdVector3 away = {sinf(back), -cosf(back), 0};
    const float room = pilot_sweep(me->sector, &me->position, &away, 0.3f, me->moveSize) - 0.01f;
    const int footing = !onGround || room < 0.05f || pilot_walk_line(&me->position, me->sector, me->position.x + away.x * room, me->position.y + away.y * room, 0, NULL) || soft_landing(&away, room);
    static int bin; static uint32_t binAt, footAt;
    if (footing) footAt = now; /* a bad step or two is no reason to put the rifle away */
    if (now - binAt > 1500 || now < binAt || have(bin) <= 0) { /* a choice is kept for a moment: every change costs half a second */
        const int heavy = now - footAt < 1200 && have(SITHBIN_CONCUSSION_RIFLE) > 0 && have(SITHBIN_POWER) >= 8 && !useless(SITHBIN_CONCUSSION_RIFLE);
        const int rail = useless(SITHBIN_CONCUSSION_RIFLE) && !useless(SITHBIN_RAIL_DETONATOR) && have(SITHBIN_RAIL_DETONATOR) > 0 && have(SITHBIN_RAILCHARGES) >= 1;
        const int now_ = heavy ? SITHBIN_CONCUSSION_RIFLE : rail ? SITHBIN_RAIL_DETONATOR : have(SITHBIN_STORMTROOPER_RIFLE) > 0 && have(SITHBIN_ENERGY) >= 1 ? SITHBIN_STORMTROOPER_RIFLE : have(SITHBIN_ENERGY) >= 1 ? SITHBIN_BRYARPISTOL : SITHBIN_FISTS;
        if (now_ != bin) binAt = now;
        bin = now_;
    }
    int armed = use_weapon(bin);
    /* Lead by flight time. */
    float v = bin == SITHBIN_CONCUSSION_RIFLE ? 7.0f : bin == SITHBIN_RAIL_DETONATOR ? 2.5f : 6.0f, lead = bin == SITHBIN_CONCUSSION_RIFLE && r < 4.8f ? 0.03f : r / v; /* its second mode is there at once */
    rdVector3 at = t->position, vel = {0, 0, 0};
    if (t->moveType == SITH_MT_PHYSICS) vel = t->physicsParams.vel;
    rdVector_ScaleAdd3Acc(&at, &vel, lead);
    float h = hypotf(at.x - me->position.x, at.y - me->position.y);
    float wantYaw = yaw_to(at.x, at.y), wantPitch = atan2f(at.z - (me->position.z + me->actorParams.eyeOffset.z), h) * 57.29578f;
    if (wantPitch > 75) wantPitch = 75; if (wantPitch < -75) wantPitch = -75;
    if (!may_swing(wantYaw)) { if (rushing) ease_round(wantYaw); return !rushing; } /* slow down first */
    float off = look(wantYaw, wantPitch);
    static uint32_t toldAt;
    if (getenv("OPENJKDF2_PILOT_TRACE") && now - toldAt > 1500 && now - lastShot > 1200) { toldAt = now; logline("no shot at %d: weapon %d want %d armed %d footing %d off %.0f pitch %.0f/%.0f range %.1f", foe, weapon_now(), bin, armed, footing, off, pitch, wantPitch, r); }
    if (armed && (footing || bin != SITHBIN_CONCUSSION_RIFLE) && off < 5 + 6 / (r + 0.4f) && fabsf(wantPitch - pitch) < 8) {
        /* The concussion rifle's second mode hits at once, reaches 5 units and
           spares its owner the blast of the first. */
        int mode = bin == SITHBIN_CONCUSSION_RIFLE && r < 4.8f ? 2 : 1;
        if (bin == SITHBIN_CONCUSSION_RIFLE && mode == 1) { /* that one bursts at the surface of the water, or on whatever is right in front of him */
            const float a = yaw * 0.0174532925f, e = pitch * 0.0174532925f;
            rdVector3 eye = me->position; const rdVector3 to = {-sinf(a) * cosf(e), cosf(a) * cosf(e), sinf(e)};
            rdVector_Add3Acc(&eye, &me->actorParams.eyeOffset);
            if (me->sector->flags & SITH_SECTOR_UNDERWATER || pilot_sweep(me->sector, &eye, &to, 1.3f, 0.02f) < 1.29f) mode = 0;
        }
        if (bin == SITHBIN_RAIL_DETONATOR && r < 0.75f) mode = 0; /* the blast would take him along */
        wantFire = mode;
        if (mode) note_vain(bin, r);
        static uint32_t firedAt;
        if (mode && getenv("OPENJKDF2_PILOT_TRACE") && now - firedAt > 700) { firedAt = now; logline("fires %d of weapon %d at %d (%s), %.1f away", mode, weapon_now(), foe, foe_name(foe), r); }
        lastShot = now;
    }
    if (r > 5.5f || rushing) return 0; /* keep moving while trading long shots */
    if (t->actorParams.maxThrust < 0.01f) { /* a gun behind the edge of its niche: it hits him more easily than he does it */
        rdVector3 eye = me->position, to; rdVector_Add3Acc(&eye, &me->actorParams.eyeOffset); rdVector_Sub3(&to, &t->position, &eye);
        const float len = rdVector_Normalize3Acc(&to);
        if (pilot_sweep(me->sector, &eye, &to, len, 0.02f) < len - t->moveSize - 0.02f) return 0;
    }
    if (now - foeSince < 250 || fabsf(d.z) > 0.55f) return 0; /* and past what only peeks out or stands on another floor */
    if (standing && can_move(standing)) return 0; /* nobody lingers on a lift */
    { /* Waiting for something at a chosen spot, maybe with a belt beside it: shoot, but stay. */
        const Step* now_ = stepIdx < numSteps ? &steps[stepIdx] : NULL;
        if (now_ && (now_->verb == V_MOUNT || now_->verb == V_CROSS || (now_->verb == V_UNTIL && stepIdx + 1 < numSteps && now_[1].verb == V_JUMPTO))) return 0;
    }
    if (bin == SITHBIN_RAIL_DETONATOR && r < 1.0f && room > 0.1f && pilot_walk_line(&me->position, me->sector, me->position.x + away.x * room, me->position.y + away.y * room, 0, NULL)) key(K_S);
    /* Sidestep, as long as there is floor to do it on. */
    static int side = 1; static uint32_t sideAt;
    if (now - sideAt > 700u + (now >> 4) % 500) { side = -side; sideAt = now; }
    float a = (yaw + side * 90) * 0.0174532925f, sx = me->position.x - sinf(a) * 0.22f, sy = me->position.y + cosf(a) * 0.22f;
    if (onGround && !(standing && can_move(standing)) && pilot_walk_line(&me->position, me->sector, sx, sy, 0, NULL)) key(side > 0 ? K_A : K_D);
    else sideAt = 0;
    return 1;
}

/* ---- do both games agree about the creatures? ---- */

static uint32_t viewAt, oddSince[NVIEW]; static uint8_t oddTold[NVIEW];
static void compare_views(void)
{
    if (now - viewAt < 250) return;
    viewAt = now;
    static int beatSeen; static uint32_t beatAt;
    if (other->beat != beatSeen) { beatSeen = other->beat; beatAt = now; }
    const int live = other->level == mine->level && now - beatAt < 1000;
    for (int i = 0; i < numThingsAtLoad && i < NVIEW; ++i) {
        const SithThing* t = &W->aThings[i]; ActorView* v = &shared->view[role][i]; const ActorView* o = &shared->view[!role][i];
        v->type = t->type; v->dead = (t->flags & (SITH_TF_DEAD | SITH_TF_DESTROYED | SITH_TF_DISABLED)) != 0 || spawned(i); /* what came later may have another number in the other game */
        v->hp = t->type == SITH_THING_ACTOR ? t->actorParams.health : 0; v->x = t->position.x; v->y = t->position.y; v->z = t->position.z;
        if (!live) { oddSince[i] = 0; continue; }
        const char* what = NULL;
        const int a = v->type == SITH_THING_ACTOR && !v->dead && v->hp > 0, b = o->type == SITH_THING_ACTOR && !o->dead && o->hp > 0;
        const float d = hypotf(v->x - o->x, v->y - o->y) + fabsf(v->z - o->z);
        if (a && !b) what = "alive here only";
        else if (a && b && d > 0.8f) what = "place differs";
        if (!what) { if (oddTold[i]) logline("agree again on %d", i); oddSince[i] = 0; oddTold[i] = 0; continue; }
        if (!oddSince[i]) oddSince[i] = now;
        if (!oddTold[i] && now - oddSince[i] > 3000) {
            oddTold[i] = 1;
            logline("DISAGREE %s: %d %s here type %d hp %.0f at %.2f %.2f %.2f, other type %d dead %d hp %.0f at %.2f %.2f %.2f", what, i, foe_name(i), v->type, v->hp, v->x, v->y, v->z, o->type, o->dead, o->hp, o->x, o->y, o->z);
        }
    }
}

/* ---- the allowance ---- */

static uint32_t grantAt;
static int powerTold;
/* What he sets out with, once for each level: weapons and Force powers with their ranks. */
static void list_belongings(void)
{
    static int toldFor, calls;
    if (toldFor == levelsSeen) return;
    if (++calls < 3) return; /* the scripts have had their say by then */
    calls = 0; toldFor = levelsSeen;
    char line[400]; int n = 0;
    for (int bin = 1; bin < SITHBIN_NUMBINS && n < 360; ++bin) {
        const int weapon = Main_bMotsCompat ? bin >= SITHBIN_MOTS_FISTS && bin <= SITHBIN_MOTS_CARBO_GUN : bin <= SITHBIN_LIGHTSABER;
        const float a = sithInventory_GetInventory(me, bin);
        if (a > 0 && (weapon || (bin >= SITHBIN_FORCEMANA && bin <= SITHBIN_FP_END))) n += snprintf(line + n, sizeof(line) - n, " %d:%.0f", bin, a);
    }
    logline("sets out with%s", n ? line : " nothing");
}
static void allowance(void)
{
    if (now - grantAt < 3000) return;
    grantAt = now;
    list_belongings();
    /* Where Mysteries of the Sith has taken the weapons away, or they do not work, there are none from here either. */
    if (Main_bMotsCompat && (sithInventory_GetInventory(me, 93) > 0 || have(SITHBIN_LIGHTSABER) < 1)) return;
    static const struct { int bin; float floor, to; } G[] = {
        {SITHBIN_RAIL_DETONATOR, 1, 1}, {SITHBIN_CONCUSSION_RIFLE, 1, 1}, {SITHBIN_POWER, 60, 400}, {SITHBIN_RAILCHARGES, 5, 30}, {SITHBIN_ENERGY, 40, 300},
    };
    for (unsigned i = 0; i < sizeof(G) / sizeof(G[0]); ++i) {
        float a = have(G[i].bin);
        if (a >= G[i].floor) continue;
        sithInventory_SetInventory(me, bin_of(G[i].bin), G[i].to);
        logline("allowance bin %d %.0f -> %.0f", G[i].bin, a, have(G[i].bin));
    }
    /* A mission started by itself: everyone has the lightsaber from the fourth level on,
       but for the fight with Sariss, where the story takes it away. */
    if (levelsSeen == 1 && atoi(levelName) > 4 && strncasecmp(levelName, "17asarris", 9) && have(SITHBIN_LIGHTSABER) < 1) {
        sithInventory_SetInventory(me, SITHBIN_LIGHTSABER, 1);
        logline("lightsaber given, since this did not start at the first level");
    }
}

/* ---- plans ---- */

static int parse_cond(char** tok, int n, int i, Cond* c)
{
    static const struct { const char* name; int type, args; } K[] = {{"mover", C_MOVER, 2}, {"goal", C_GOAL, 1}, {"dead", C_DEAD, 1}, {"gone", C_GONE, 1}, {"inv", C_INV, 2}, {"cel", C_CEL, 2}, {"insec", C_INSEC, 1}, {"moved", C_MOVED, 2}, {"above", C_ABOVE, 1}, {"below", C_BELOW, 1}, {"near", C_NEAR, 3}, {"open", C_OPEN, 1}, {"wind", C_WIND, 3}, {"rising", C_RISING, 3}, {"sinking", C_SINKING, 3}, {"gust", C_GUST, 2}, {"matein", C_MATEIN, 1}, {"matenear", C_MATENEAR, 3}, {"turned", C_TURNED, 1}, {"shut", C_SHUT, 1}, {"upright", C_UPRIGHT, 2}, {"tilt", C_TILT, 3}};
    if (i >= n) return i;
    for (unsigned k = 0; k < sizeof(K) / sizeof(K[0]); ++k) if (!strcmp(tok[i], K[k].name)) {
        c->type = K[k].type;
        if (i + 1 < n) { c->a = atoi(tok[i + 1]); c->f = atof(tok[i + 1]); }
        if (K[k].args > 1 && i + 2 < n) { c->b = atoi(tok[i + 2]); c->g = atof(tok[i + 2]); }
        if (K[k].args > 2 && i + 3 < n) c->h = atof(tok[i + 3]);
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
        else if (!strcmp(tok[0], "h+:")) { s->who = 1; s->aside = 1; i = 1; } else if (!strcmp(tok[0], "c+:")) { s->who = 2; s->aside = 1; i = 1; } /* the other goes on meanwhile */
        s->verb = -1;
        for (int k = 0; i < n && VERBS[k]; ++k) if (!strcmp(tok[i], VERBS[k])) s->verb = k;
        if (s->verb < 0) { logline("bad plan line: %s", copy); continue; }
        ++i;
        s->tries = 6; s->limit = 0; s->on = -1;
        switch (s->verb) {
        case V_MOUNT: case V_CROSS: if (i < n) snprintf(s->what, sizeof(s->what), "%s", tok[i++]); /* fall through */
        case V_GO: case V_HOLD: case V_FACE: case V_SHOOT: case V_JUMPTO: case V_DISMOUNT: case V_DASH: case V_LEAP: case V_VAULT: case V_FLOAT: case V_BAR:
            if (i + 2 < n) { s->x = atof(tok[i]); s->y = atof(tok[i + 1]); s->z = atof(tok[i + 2]); i += 3; }
            break;
        case V_BOARD: case V_RIDE: s->a = atoi(tok[i]); s->b = i + 1 < n ? atoi(tok[i + 1]) : 0; i += 2;
            if (i + 2 < n && !strcmp(tok[i], "at")) { s->spot = 1; s->x = atof(tok[i + 1]); s->y = atof(tok[i + 2]); i += 3; }
            break;
        case V_WAIT: s->limit = i < n ? atof(tok[i]) : 1; ++i; break;
        case V_UNTIL: case V_NEED: case V_SKIP: case V_BEHIND: i = parse_cond(tok, n, i, &s->until); break;
        case V_SYNC: case V_END: case V_CLEAR: case V_STAY: case V_RESPAWN: case V_RUSH: case V_CALM: case V_NOFIRE: case V_FIRE: case V_DONE: break;
        case V_MANUAL: s->a = atoi(tok[i++]); break;
        case V_STAIR: case V_POST: s->a = i < n ? atoi(tok[i++]) : 0; s->b = i < n && tok[i][0] >= '0' && tok[i][0] <= '9' ? atoi(tok[i++]) : s->a; break; /* one thing, or all from one to another */
        case V_POWER: {
            static const struct { const char* name; int bin; } POWERS[] = {{"jump", SITHBIN_F_JUMP}, {"speed", SITHBIN_F_SPEED}, {"seeing", SITHBIN_F_SEEING}, {"pull", SITHBIN_F_PULL}, {"healing", SITHBIN_F_HEALING}, {"persuasion", SITHBIN_F_PERSUASION}, {"push", SITHBIN_F_PUSH}};
            for (unsigned k = 0; i < n && k < sizeof(POWERS) / sizeof(POWERS[0]); ++k) if (!strcmp(tok[i], POWERS[k].name)) s->a = POWERS[k].bin;
            if (!s->a) logline("no such power: %s", copy);
            ++i;
            if (i + 3 < n && !strcmp(tok[i], "at")) { s->spot = 1; s->x = atof(tok[i + 1]); s->y = atof(tok[i + 2]); s->z = atof(tok[i + 3]); i += 4; }
            else if (i + 1 < n && !strcmp(tok[i], "thing")) { s->spot = 2; s->b = atoi(tok[i + 1]); i += 2; }
            break; }
        case V_HANDS: break;
        case V_BREAK: if (i < n && !strcmp(tok[i], "thing")) { s->b = 1; ++i; } /* fall through */
        default:
            if (i < n && (s->verb == V_KILL || s->verb == V_ITEM || s->verb == V_USETHING) && !(tok[i][0] >= '0' && tok[i][0] <= '9')) { snprintf(s->what, sizeof(s->what), "%s", tok[i++]); s->a = -1; break; } /* something that is made only later: by its name */
            s->a = i < n ? atoi(tok[i]) : 0; ++i; break;
        }
        while (i < n) {
            if (!strcmp(tok[i], "until")) i = parse_cond(tok, n, i + 1, &s->until);
            else if (!strcmp(tok[i], "r") && i + 1 < n) { s->r = atof(tok[i + 1]); i += 2; }
            else if (!strcmp(tok[i], "limit") && i + 1 < n) { s->limit = atof(tok[i + 1]); i += 2; }
            else if (!strcmp(tok[i], "tries") && i + 1 < n) { s->tries = atoi(tok[i + 1]); i += 2; }
            else if (!strcmp(tok[i], "on") && i + 1 < n) { s->on = atoi(tok[i + 1]); i += 2; }
            else if (!strcmp(tok[i], "once")) { s->once = 1; ++i; }
            else if (!strcmp(tok[i], "low")) { s->low = 1; ++i; }
            else if (!strcmp(tok[i], "bob")) { s->low = 2; ++i; }
            else if (!strcmp(tok[i], "land")) { s->land = 1; ++i; } /* he is there when he stands there */
            else if (!strcmp(tok[i], "drift")) { s->low = 3; ++i; } /* over the edge at a walk: the draught does the rest */
            else if (!strcmp(tok[i], "saber")) { s->blade = 1; ++i; } /* nothing else breaks it */
            else if (!strcmp(tok[i], "knock")) { s->knock = 1; ++i; } /* with a Force jump: Use on the way past what is up there */
            else if (!strcmp(tok[i], "press") && i + 2 < n) { s->press[0] = atoi(tok[i + 1]); s->press[1] = atoi(tok[i + 2]); i += 3; } /* two switches that end what makes him invincible */
            else if (!strcmp(tok[i], "hop") && i + 1 < n) { s->hop = atof(tok[i + 1]); i += 2; } /* with a jump, this far from there */
            else if (!strcmp(tok[i], "soft") && i + 1 < n) { s->soft = atof(tok[i + 1]); i += 2; } /* a Force jump that is not to go all the way up: the key held this long, 0.15 seconds or more */
            else if (!strcmp(tok[i], "past") && i + 1 < n) { s->back = atoi(tok[i + 1]); i += 2; }
            else if (!strcmp(tok[i], "back") && i + 1 < n) { s->back = atoi(tok[i + 1]); i += 2; } /* when time is up: this many steps back */
            else if (!strcmp(tok[i], "into") && i + 1 < n) { s->push = 1; s->into = atof(tok[i + 1]); i += 2; } /* off the deck this way the moment there is an opening */
            else ++i;
        }
        int len = 0;
        for (char* c = copy; *c && len < (int)sizeof(s->text) - 1; ++c) if (*c != '\n' && *c != '\r') s->text[len++] = *c;
        ++numSteps;
    }
    fclose(f);
    return numSteps;
}

static int hopGo, busyMoving;
static int stepUses; static uint32_t stepUsedAt; static int stepArrived; static int noPath;

/* What the plan has laid down on the way (what to leave alone, how to go about
   it) holds for whoever joins it at a later step as well. */
static Cond shutBehind;
static int plan_rule(const Step* s)
{
    switch (s->verb) {
    case V_BEHIND: shutBehind = s->until; return 1; /* once this has happened there is no way left for whoever is not through yet; until they meet again */
    case V_LOCK: locked[s->a] = 2; return 1;
    case V_UNLOCK: locked[s->a] = 0; return 1;
    case V_AVOID: avoidSec[s->a] = 1; return 1;
    case V_CLEAR: for (int i = 0; i < (int)W->numSectors; ++i) if (avoidSec[i] == 1) avoidSec[i] = 0; memset(locked, 0, numThingsAtLoad); return 1;
    case V_RUSH: case V_CALM: rushing = s->verb == V_RUSH; return 1;
    case V_DONE: return 1; /* what comes before may undo itself again: nobody goes back for that */
    case V_MANUAL: manualLift[s->a & 4095] = 1; return 1;
    case V_POST: for (int k = s->a; k <= s->b; ++k) post[k & 4095] = 1; return 1;
    case V_STAIR: for (int k = s->a; k <= s->b; ++k) post[k & 4095] = noBoard[k & 4095] = 1; return 1;
    case V_NOFIRE: case V_FIRE: quiet = s->verb == V_NOFIRE; return 1;
    case V_BAR: { /* no jump or fall of the map's from around here: the plan has a better one */
        const rdVector3 at = {s->x, s->y, s->z};
        for (int i = 0; linkBarred && i < nav.numLinks; ++i) {
            const int t = links[i].type;
            if ((t == PILOT_LINK_DROP || t == PILOT_LINK_JUMP || t == PILOT_LINK_CLIMB || t == PILOT_LINK_PUSH) && dist3(&nodes[links[i].from].p, &at) < (s->r > 0 ? s->r : 0.2f)) linkBarred[i] = 1;
        }
        return 1;
    }
    }
    return 0;
}
static void plan_rules_until(int to)
{
    for (int i = 0; i < (int)W->numSectors; ++i) if (avoidSec[i] == 1) avoidSec[i] = 0;
    for (int i = 0; i < numThingsAtLoad; ++i) if (locked[i] == 2) locked[i] = 0;
    memset(manualLift, 0, sizeof(manualLift)); memset(post, 0, sizeof(post)); memset(noBoard, 0, sizeof(noBoard)); rushing = quiet = 0; shutBehind.type = 0;
    if (linkBarred && nav.numLinks) memset(linkBarred, 0, nav.numLinks);
    for (int k = 0; k < to && k < numSteps; ++k) if (!steps[k].who || steps[k].who == role + 1) { if (steps[k].verb == V_SYNC) shutBehind.type = 0; plan_rule(&steps[k]); }
}

static void set_step(int k)
{
    if (k < 0) k = 0;
    if (k != stepIdx + 1) plan_rules_until(k);
    if (linkShut && nav.numLinks) memset(linkShut, 0, nav.numLinks * sizeof(*linkShut)); /* what stood in the way may be gone by now */
    stepIdx = k; stepSince = now; stepUses = 0; stepUsedAt = 0; stepArrived = 0; noPath = 0;
    forget_path();
    hopGo = busyMoving = 0;
    mine->step = k;
    if (k < numSteps) logline("step %d %s | hp %.0f at %.2f %.2f %.2f sector %d", k, steps[k].text, me->actorParams.health, me->position.x, me->position.y, me->position.z, me->sector ? (int)(me->sector - W->aSectors) : -1);
    else logline("plan finished");
}

/* After a respawn or a dead end, pick up wherever this spot allows. */
static void start_escape(void);
static int escapes, escapesAtMove; static uint32_t quitting;
static int is_deed(const Step* s) { return s->verb == V_USE || s->verb == V_USETHING || s->verb == V_BREAK || s->verb == V_KILL || s->verb == V_ITEM || s->verb == V_POWER || s->verb == V_WEAR; }
/* Done after all: the other one had to wait for just this, and has gone on since. */
static int seen_done(int k)
{
    const Cond* c = &steps[k].until;
    for (int j = k + 1; c->type && j < other->step && j < numSteps; ++j) {
        const Step* q = &steps[j];
        if ((q->verb == V_UNTIL || q->verb == V_NEED) && q->who != role + 1 && q->until.type == c->type && q->until.a == c->a && q->until.b == c->b) return 1;
    }
    return 0;
}
/* The other way about: he waits for something that the other has yet to do. */
static int still_to_come(int k)
{
    const Step* w = &steps[k];
    if (w->verb != V_UNTIL || w->who != role + 1 || !w->until.type || w->limit > 0) return 0;
    for (int j = k - 1; j >= 0 && j >= k - 8; --j) {
        const Step* q = &steps[j];
        if (is_deed(q) && q->who == 2 - role && q->until.type == w->until.type && q->until.a == w->until.a && q->until.b == w->until.b) return other->step <= j;
    }
    return 0;
}
/* Where a jump that went wrong is begun again: at the place the plan has picked for it, if it has one, which may stand a step of the other one's further up. */
static int run_up(void)
{
    int k = stepIdx - 1;
    while (k >= 0 && steps[k].who && steps[k].who != role + 1) --k;
    return k >= 0 && steps[k].verb == V_GO ? k : stepIdx;
}
static void rebase(const char* why)
{
    int from = here();
    int tries[64], n = 0;
    const int together = mate && other->alive && other->level == mine->level;
    if (together && other->step < numSteps) tries[n++] = other->step;
    /* Back at his side: go on from the last thing he has done rather than from where this one was. */
    int own = other->step; /* but not past a stretch that is his alone: the other never went there */
    for (int k = stepIdx; k < other->step && k < numSteps; ++k) if (steps[k].aside && steps[k].who == role + 1 && !step_done(&steps[k]) && !seen_done(k)) { own = k; break; }
    if (together && own > stepIdx && dist3(&mate->position, &me->position) < 4) for (int k = own - 1; k > stepIdx && n < 24; --k) tries[n++] = k;
    for (int k = stepIdx; k < numSteps && k < stepIdx + 6 && n < 60; ++k) tries[n++] = k;
    for (int k = stepIdx - 1; k >= 0 && n < 60 && steps[k].verb != V_DONE; --k) tries[n++] = k;
    for (int i = 0; i < n; ++i) {
        const Step* s = &steps[tries[i]];
        if (!step_needs_walk(s) || step_done(s) || (s->who && s->who != role + 1)) continue;
        if (tries[i] < stepIdx && together && other->step > tries[i] && is_deed(s) && seen_done(tries[i])) continue; /* a gate that has shut again behind both */
        int short_ = 0; /* not past something that is still to be done */
        for (int k = stepIdx; k < tries[i] && !short_; ++k) {
            const Step* q = &steps[k];
            const int deed = is_deed(q), passed = together && other->step > k && (!q->aside || seen_done(k)); /* he waited for it */
            short_ = (q->verb == V_NEED || (deed && q->until.type && (!q->who || q->who == role + 1) && !passed) || (together && still_to_come(k))) && !cond_met(&q->until);
            if (q->verb == V_ITEM && (!q->who || q->who == role + 1) && !passed && !step_done(q)) short_ = 1; /* a key, most of the time */
        }
        if (short_ || !reachable(s, from)) continue;
        int to = tries[i];
        /* Going back: a switch just before may have been undone since. */
        for (int j = to - 1; j >= 0 && j >= to - 4 && to < stepIdx + 1; --j) {
            const Step* q = &steps[j];
            if (q->verb == V_DONE) break;
            if ((q->verb != V_USE && q->verb != V_USETHING) || !q->until.type || (q->who && q->who != role + 1)) continue;
            if (cond_met(&q->until) || !reachable(q, from)) break;
            to = j;
            if (j < 1 || steps[j - 1].verb != V_USE || steps[j - 1].who != q->who) break; /* a row of them goes out together */
        }
        for (int j = to - 1; j >= 0 && j >= to - 3; --j) { /* what this step takes for granted is no longer so */
            if (steps[j].who && steps[j].who != role + 1) continue;
            if (steps[j].verb == V_NEED && !cond_met(&steps[j].until)) to = j;
            break;
        }
        /* What lies between here and the other player took both of them, and he is past it. */
        int needsHim = 0;
        for (int k = to; together && other->step > to + 2 && k < other->step && k < numSteps; ++k) if (steps[k].who && steps[k].who != role + 1 && (is_deed(&steps[k]) || steps[k].verb == V_BOARD || steps[k].verb == V_RIDE)) needsHim = 1;
        if (needsHim && dist3(&mate->position, &me->position) < 4) { /* near, but on the other side of a wall or a floor? */
            Step there; memset(&there, 0, sizeof(there));
            there.verb = V_GO; there.on = -1; there.x = mate->position.x; there.y = mate->position.y; there.z = mate->position.z; there.r = 0.3f;
            needsHim = !reachable(&there, from);
        }
        /* Round and round between the same two steps, and the other is past both. */
        static int loopFrom = -1, loopTo, loops; static uint32_t loopSince;
        if (loopFrom != stepIdx || loopTo != to || now - loopSince > 60000) { loopFrom = stepIdx; loopTo = to; loops = 0; loopSince = now; }
        else if (++loops >= 8 && together && other->step > stepIdx) { needsHim = 1; loopFrom = -1; }
        /* Not all the way back because of a jump that went wrong or a lift that was just under way: once more with a clean slate. */
        static uint32_t freshAt;
        if (to < stepIdx - 2 && !needsHim && step_needs_walk(&steps[stepIdx]) && now - freshAt > 20000) {
            freshAt = now;
            memset(linkFails, 0, nav.numLinks); memset(blockUntil, 0, nav.numNodes * sizeof(*blockUntil)); memset(linkShut, 0, nav.numLinks * sizeof(*linkShut));
            if (reachable(&steps[stepIdx], from)) to = stepIdx;
        }
        /* A jump begins at the place the plan has picked for it. */
        if (to > 0 && (steps[to].verb == V_JUMPTO || steps[to].verb == V_VAULT || steps[to].verb == V_LEAP || steps[to].verb == V_DASH || steps[to].verb == V_FLOAT || steps[to].verb == V_SHOOT)
            && steps[to - 1].verb == V_GO && steps[to - 1].who == steps[to].who && reachable(&steps[to - 1], from)) --to;
        logline("rebase (%s) from step %d to %d%s", why, stepIdx, to, needsHim ? ", but the other has gone on: rejoining him" : "");
        detour = -1; leaving = 0;
        set_step(to);
        if (needsHim) quitting = now;
        return;
    }
    /* Beyond everything that is left for him to do, since he came back to life at the other one's side: whatever it was, the other got past it. */
    int owed = 0; /* unless it is his own part that is still undone: the other one did not need to get past that */
    for (int k = stepIdx; k < other->step && k < numSteps; ++k) if (steps[k].who == role + 1 && is_deed(&steps[k]) && !(steps[k].until.type && cond_met(&steps[k].until)) && !seen_done(k)) owed = 1;
    const rdVector3 his = {other->x, other->y, other->z}; /* where he is, or was: he may have died at the same moment */
    if (mate && other->level == mine->level && !owed && other->step > stepIdx && other->step < numSteps && dist3(&his, &me->position) < 6) {
        logline("rebase (%s): no way back to step %d from here, on with the other from step %d", why, stepIdx, other->step);
        detour = -1; leaving = 0;
        set_step(other->step);
        return;
    }
    logline("rebase (%s): nothing reachable from node %d", why, from);
    if (escapes - escapesAtMove >= 6) { logline("trapped, starting over from a respawn"); quitting = now; escapesAtMove = escapes; return; }
    start_escape();
}

/* The ground itself carries him off while he waits (a wet slope, the mouth of a pipe):
   back to where he stood, before it has him over an edge. */
static void keep_place(void)
{
    static rdVector3 stoodAt; static int stands, back;
    const int waits = !strcmp(moveNote, "wait") || !strcmp(moveNote, "until") || !strcmp(moveNote, "sync");
    if (!waits || !onGround || standing || want[K_W] || want[K_A] || want[K_S] || want[K_D] || want[K_X]) { if (!back || !waits || !onGround || standing) stands = back = 0; return; }
    if (!stands) { if (speed2d < 0.2f) { stands = 1; stoodAt = me->position; } return; }
    const float h = hypotf(stoodAt.x - me->position.x, stoodAt.y - me->position.y);
    if (h > 0.9f || fabsf(stoodAt.z - me->position.z) > 0.3f) { stands = back = 0; return; }
    if (h > 0.1f) back = 1; else if (h < 0.04f) back = 0;
    if (back && pilot_walk_line(&me->position, me->sector, stoodAt.x, stoodAt.y, 0, NULL)) walk_toward(atan2f(-(stoodAt.x - me->position.x), stoodAt.y - me->position.y) * 57.29578f, 0);
}

/* Neither of the two has got any further for minutes, or he dies again and again at the
   same point: something done before has been undone, or was skipped. Over the last steps
   once more, each time from farther back. */
static int bestStep, hisBest, bestDeaths, goneBack; static uint32_t bestAt, hisAt;
static void look_back(void)
{
    if (stepIdx > bestStep) { bestStep = stepIdx; bestAt = now; bestDeaths = mine->deaths; goneBack = 0; }
    if (mate && other->level == mine->level && other->step > hisBest) { hisBest = other->step; hisAt = now; }
    if (stepIdx >= numSteps || steps[stepIdx].verb == V_END || !onGround || linkState || busyMoving || rideLink >= 0 || squeezeLink >= 0 || exitLink >= 0) return;
    const Step* s = &steps[stepIdx];
    const int waits = s->verb == V_SYNC || s->verb == V_UNTIL || s->verb == V_WAIT || (s->who && s->who != role + 1);
    if (now - (hisAt > bestAt ? hisAt : bestAt) < (waits ? 480000u : 240000u) && (waits || mine->deaths - bestDeaths < 8)) return;
    bestAt = hisAt = now; bestDeaths = mine->deaths; goneBack += 6;
    const int from = here();
    for (int k = bestStep > goneBack ? bestStep - goneBack : 0; k >= 0 && k > bestStep - goneBack - 8; --k) { /* not the whole level over again */
        const Step* q = &steps[k];
        if (q->verb == V_DONE) break;
        if (!step_needs_walk(q) || (q->who && q->who != role + 1) || !reachable(q, from)) continue;
        logline("no headway past step %d: once more from step %d", bestStep, k);
        set_step(k);
        return;
    }
    if (mate && other->alive && other->level == mine->level && dist3(&mate->position, &me->position) > 4) { logline("no headway past step %d: rejoining the other", bestStep); quitting = now; }
}

static int escaping(void);
/* No way but over a lift that has not moved since the level began. Many a
   script sets one going when the first visitor comes near: as far as the way
   goes without it, then. */
static int partWay;
static int toward_a_sleeping_lift(int from)
{
    relax = RELAX_LIFTS;
    const int ok = search_path(from, &goalPoint, goalSlack, 1e9f);
    relax = 0;
    for (int k = 1; ok && k < pathN; ++k) {
        const PilotNode *a = &nodes[path[k - 1]], *b = &nodes[path[k]];
        if (b->mover < 0 || a->mover == b->mover || mover_at(b->mover, b->frame) || lift_call(b->mover, b->frame)) continue;
        if (stoppedAt[b->mover & 4095] || mover_moving(&W->aThings[b->mover]) || k < 4) break;
        logline("lift %d has not started yet: going there", b->mover);
        pathN = k; partWay = 1;
        return 1;
    }
    pathN = 0;
    return 0;
}

static int walk_to_step(const Step* s)
{
    if (escaping()) return 0;
    if (!onGround && !(me->sector->flags & SITH_SECTOR_UNDERWATER)) { /* lying on the water, held by something: back into it */
        static rdVector3 lastAt; static uint32_t lastMoved;
        if (dist3(&lastAt, &me->position) > 0.006f || now - lastMoved > 5000) { lastAt = me->position; lastMoved = now; }
        if (now - lastMoved > 900 && now >= afloatUntil) { afloatUntil = now + 900; lastMoved = now; }
    }
    if (now < afloatUntil) {
        moveNote = "back off"; key(K_S); key(K_C); key((now / 300) & 1 ? K_A : K_D);
        if ((afloatUntil - now) > 450 && !held[K_X] && !(me->sector->flags & SITH_SECTOR_UNDERWATER)) key(K_X);
        return 0;
    }
    if (leave_shaft()) return 0;
    if (run_detour()) return 0;
    if (!pathN || now >= replanAt) {
        if ((linkState || rideLink >= 0 || exitLink >= 0 || squeezeLink >= 0) && pathN) goto go;
        if (!onGround && !(me->sector->flags & SITH_SECTOR_UNDERWATER)) return 0;
        if (standing && standing->moveType == SITH_MT_PATH && mover_moving(standing)) return 0;
        int from = here();
        static uint32_t spotAt; static int spotStep;
        if (spotStep == stepIdx && now - spotAt < 650) return 0;
        if (!stamp_step(s)) { /* for a blast, a lift may be in the way just now */
            spotStep = stepIdx; spotAt = now;
            if (++noPath > (s->verb == V_BREAK ? 40 : 3)) { logline("no spot for: %s", s->text); rebase("no spot"); }
            return 0;
        }
        if (assumeForStep(s)) { assumeMover = s->a; assumeFrame = s->b; }
        int ok = find_path(from, &goalPoint, goalSlack, 1e9f);
        assumeMover = -1;
        if (!ok) {
            ++noPath;
            if (toward_a_sleeping_lift(from)) { pathAt = 0; linkState = 0; pathSince = now; replanAt = now + 20000; goto go; }
            if (noPath == 1) { logline("no path from node %d (%.2f %.2f %.2f) for: %s", from, me->position.x, me->position.y, me->position.z, s->text); if (from >= 0) explain_no_path(from, &goalPoint, goalSlack); }
            for (int i = 0; i < numThingsAtLoad; ++i) if (locked[i] == 1 && now - lockedAt[i] > 8000) locked[i] = 0;
            if (noPath == 3) { memset(linkFails, 0, nav.numLinks); memset(blockUntil, 0, nav.numNodes * sizeof(*blockUntil)); } /* a second chance for all that went wrong */
            if (s->near) { /* as near as it goes, and wait there */
                int n = -1; float d = 1e9f;
                search_path(from, NULL, 0, 1e9f); /* no goal: all that is within reach */
                for (int i = 0; i < nav.numNodes; ++i) if (openStamp[i] == openNow && nodes[i].mover < 0 && dist3(&nodes[i].p, &goalPoint) < d) { d = dist3(&nodes[i].p, &goalPoint); n = i; }
                noPath = 1; replanAt = now + 700;
                if (n >= 0 && dist3(&nodes[n].p, &me->position) > 0.08f) { ++searchNow; stamp_goal(n); if (find_path(from, &nodes[n].p, 0.01f, 1e9f)) { pathAt = 0; linkState = 0; pathSince = now; goto go; } }
                pathN = 0; moveNote = "wait";
                return 0;
            }
            if (noPath > 6) { noPath = 0; rebase("no path"); }
            replanAt = now + 900; pathN = 0;
            return 0;
        }
        noPath = 0; pathAt = 0; linkState = 0; pathSince = now; partWay = 0;
        replanAt = now + 20000;
        if (getenv("OPENJKDF2_PILOT_TRACE")) {
            static const char* const T[] = {"?", "drop", "jump", "climb", "dock", "enterwater", "exitwater", "ride", "push", "swim", "squeeze", "stepon", "stepoff"};
            char b[400]; int len = 0; b[0] = 0;
            for (int i = 1; i < pathN && len < 340; ++i) if (pathLink[i] >= 0) { const PilotLink* l = &links[pathLink[i]]; len += snprintf(b + len, sizeof(b) - len, " %s(%.1f %.1f %.1f)%s", T[l->type], nodes[l->from].p.x, nodes[l->from].p.y, nodes[l->from].p.z, nodes[l->to].mover >= 0 ? "on" : ""); }
            logline("route %d nodes cost %.1f:%s", pathN, pathCost, b);
            const int l0 = getenv("OPENJKDF2_PILOT_TRACE")[0] >= '3' && moveNote[0] == 'w' && !strcmp(moveNote, "wait lift");
            for (int i = 0; l0 && i < 4096 && i < W->numThings; ++i) if (runsAlone[i] && lift_runs(i) && dist3(&W->aThings[i].position, &me->position) < 3) for (int f = 0; f < 2; ++f) if (lift_call(i, f)) logline("  lift %d at stop %d in %.1f s%s", i, f, own_wait(i, f, 0.3f), laden(i) ? ", laden" : "");
        }
        for (int i = 0; i < pathN; ++i) if (coverStamp[path[i]] == coverNow && switch_door(coverBy[path[i]]) && door_shut(coverBy[path[i]])) {
            float d = dist3(&nodes[path[i]].p, &me->position);
            if (d < 1.6f) { start_detour(coverBy[path[i]], -1); return 0; }
            break;
        }
    }
go:;
    int r = follow();
    if (r < 0) { forget_path(); replanAt = now; return 0; }
    if (r == 1 && partWay) { forget_path(); replanAt = now + 1000; moveNote = "wait"; return 0; }
    return r;
}

/* Wedged somewhere the map has no way out of, such as a booth behind a table:
   hop toward the nearest open floor. */
static uint32_t escapeUntil; static float escapeYaw;
static void start_escape(void)
{
    const float gx = nodes[0].p.x - nodes[0].ix * PILOT_GRID, gy = nodes[0].p.y - nodes[0].iy * PILOT_GRID;
    int cx = (int)lroundf((me->position.x - gx) / PILOT_GRID), cy = (int)lroundf((me->position.y - gy) / PILOT_GRID), best = -1, skip = escapes % 5;
    float bd = 1e9f;
    for (int ax = -24; ax <= 24; ++ax) for (int ay = -24; ay <= 24; ++ay)
        for (int i = nhead[nkey(cx + ax, cy + ay)]; i >= 0; i = nnext[i]) {
            const PilotNode* n = &nodes[i];
            if (n->ix != cx + ax || n->iy != cy + ay || n->mover >= 0 || speck[i] || avoidSec[n->sec] || deadly[i]) continue;
            float dz = n->p.z - me->position.z, h = hypotf(n->p.x - me->position.x, n->p.y - me->position.y);
            if (dz > 0.4f || dz < -1.5f || h < 0.12f + skip * 0.12f) continue;
            if (h + fabsf(dz) < bd) { bd = h + fabsf(dz); best = i; }
        }
    escapeYaw = best >= 0 ? yaw_to(nodes[best].p.x, nodes[best].p.y) : yaw + 137;
    escapeUntil = now + 900; ++escapes;
    logline("wriggling free at %.2f %.2f %.2f heading %.0f", me->position.x, me->position.y, me->position.z, escapeYaw);
}
static int use_weapon(int bin);
static int escaping(void)
{
    if (quitting) { /* what any player does at the bottom of a pit: a blast at the feet */
        moveNote = "escape"; fighting = 1;
        if (now - quitting > 14000) { quitting = 0; return 0; }
        look(yaw, -80);
        if (use_weapon(SITHBIN_CONCUSSION_RIFLE) && pitch < -60) wantFire = 1;
        return 1;
    }
    if (now >= escapeUntil) return 0;
    moveNote = "escape";
    if (look(escapeYaw, 0) < 12) { key(K_W); if (escapeUntil - now < 700) key(K_X); }
    if (now + 40 >= escapeUntil) forget_path();
    return 1;
}

static void advance(void) { escapesAtMove = escapes; set_step(stepIdx + 1); }

static void keep_near(const rdVector3* q, float gap)
{
    static uint32_t at;
    float d = dist2(q->x, q->y) + fabsf(q->z - me->position.z);
    if (d < gap) { forget_path(); return; }
    if (!pathN || (now - at > 1500 && !linkState)) {
        if (!onGround && !(me->sector->flags & SITH_SECTOR_UNDERWATER)) return;
        at = now;
        ready_search();
        int c = 0;
        for (float r = 0.3f; !c && r < 1.0f; r += 0.3f) c = stamp_near(q, r, 0.3f);
        if (!c || !find_path(here(), q, 0.9f, 60)) { pathN = 0; return; }
        pathAt = 0; linkState = 0;
    }
    if (follow() != 0) forget_path();
}
/* 1 when he stands there again. */
static int back_to(const rdVector3* q, float near)
{
    const float d = dist3(q, &me->position);
    if (d < near) return 1;
    moveNote = "walk";
    if (onGround && d < 0.7f && pilot_walk_line(&me->position, me->sector, q->x, q->y, 0, NULL)) { forget_path(); walk_toward(yaw_to(q->x, q->y), 0); }
    else keep_near(q, near);
    return 0;
}
static void follow_mate(float gap)
{
    moveNote = "follow";
    if (mate && alive(mate)) keep_near(&mate->position, gap);
}

/* Nothing left to do but be there when the level ends. He stays where he came to the end:
   each going to meet the other has led both out of the garage of Level 4 again, and there
   the way back out undoes the arrival. If a minute passes and nothing ends, the last places
   once more, since some of them count only on the way in. */
static void at_the_end(void)
{
    static rdVector3 place; static uint32_t since;
    moveNote = "end";
    if (!stepArrived) { stepArrived = 1; place = me->position; since = now; }
    if (now - since > 60000 && onGround && !linkState && !busyMoving) {
        const int from = here();
        int k = -1;
        for (int i = stepIdx - 1; i >= 0 && i >= stepIdx - 3; --i)
            if (step_needs_walk(&steps[i]) && (!steps[i].who || steps[i].who == role + 1) && reachable(&steps[i], from)) k = i;
        since = now;
        if (k >= 0) { logline("the level does not end: once more from step %d", k); set_step(k); return; }
    }
    /* A grate cut from under his feet still holds whoever stands quite still on it. */
    static uint32_t hopped;
    if (now - since > 4000 && now - hopped > 5000 && onGround && !standing) { key(K_X); if (held[K_X]) { want[K_X] = 0; hopped = now; } }
    if (dist3(&place, &me->position) > 0.8f || pathN) keep_near(&place, 0.3f);
}

/* Hurt and with a health pack close by: fetch it first. On the quiet stretches also
   what lies near the way: bacta tanks for the pocket, and shields. */
static int errand = -1, errandKind, errandTries; static uint32_t errandAt, errandSince, errandSkip[4096];
static int kind_of_help(const SithThing* t)
{
#ifdef SITH_DEBUG_STRUCT_NAMES
    if (strcasestr(t->aName, "bacta")) return 2;
    if (strcasestr(t->aName, "health")) return 1;
    if (strcasestr(t->aName, "shield")) return 3;
#else
    (void)t;
#endif
    return 0;
}
/* Waiting in a passage too narrow for two, and the other one has to come through: aside, until he is past. */
static void share_way(void)
{
    int n = 0;
    rdVector3 last = me->position;
    for (int i = pathAt; pathN && i < pathN && n < 24; ++i) {
        const rdVector3* q = &nodes[path[i]].p;
        if (i < pathN - 1 && dist3(q, &last) < 0.09f) continue;
        mine->way[n][0] = q->x; mine->way[n][1] = q->y; mine->way[n][2] = q->z; ++n;
        last = *q;
    }
    mine->wayN = n;
}
static int in_his_way(const rdVector3* p, float r)
{
    for (int k = 0; k < other->wayN && k < 24; ++k) if (hypotf(other->way[k][0] - p->x, other->way[k][1] - p->y) < r && fabsf(other->way[k][2] - p->z) < 0.25f) return 1;
    return 0;
}
static int run_aside(void)
{
    static int going; static uint32_t since, lookAt; static rdVector3 from;
    if (!mate || !alive(mate) || other->level != mine->level || !onGround || linkState) { going = 0; return 0; }
    if (going) {
        if (now - since > 9000 || (going == 2 && now - since > 700 && !in_his_way(&from, 0.17f))) { going = 0; lookAt = now + 1500; forget_path(); replanAt = now; return 0; }
        if (going == 1) { const int f = follow(); if (f) { going = 2; if (f < 0) lookAt = now + 1500; forget_path(); } }
        moveNote = "aside";
        return 1;
    }
    if (now < lookAt || (strcmp(moveNote, "wait") && strcmp(moveNote, "until") && strcmp(moveNote, "sync")) || (standing && can_move(standing))) return 0;
    lookAt = now + 300;
    if (dist3(&mate->position, &me->position) > 0.5f || !in_his_way(&me->position, 0.13f)) return 0;
    block_floor(&mate->position, 0.09f, 1500);
    ready_search();
    int n = 0;
    for (int i = 0; i < nav.numNodes; ++i) {
        const PilotNode* a = &nodes[i];
        if (a->mover >= 0 || (a->flags & (PILOT_NODE_WATER | PILOT_NODE_CROUCH)) || dist3(&a->p, &me->position) > 2.5f || deadly[i] || a->ledge || in_his_way(&a->p, 0.17f)) continue;
        stamp_goal(i); ++n;
    }
    if (!n || !find_path(here(), &me->position, 1e3f, 4)) { lookAt = now + 2500; forget_path(); replanAt = now; return 0; }
    going = 1; since = now; from = me->position; pathAt = 0; linkState = 0;
    logline("makes way for the other: to %.2f %.2f %.2f", nodes[path[pathN - 1]].p.x, nodes[path[pathN - 1]].p.y, nodes[path[pathN - 1]].p.z);
    return 1;
}

/* Under water for longer than one breath lasts: up for air in good time, and back to work. */
static int run_air(void)
{
    static int going; static uint32_t since, notBefore; static float top;
    if (!(me->sector->flags & SITH_SECTOR_UNDERWATER) || me->actorParams.endurance < 100) {
        if (going) { going = 0; forget_path(); replanAt = now; }
        return 0;
    }
    const Step* s = &steps[stepIdx < numSteps ? stepIdx : 0];
    const int over = s->verb == V_UNTIL && me->actorParams.endurance < 13000 && cond_met(&s->until); /* what he waited for has come */
    if (going && (over || now - since > 14000)) { going = 0; notBefore = now + (over ? 1000 : 4000); forget_path(); replanAt = now; }
    if (!going) {
        const float under = me->actorParams.endurance / 1000.0f;
        if (under < 5 || over || now < notBefore || linkState || exitLink >= 0) return 0;
        const float swim = air_cost(here());
        const int waits = !strcmp(moveNote, "wait") || !strcmp(moveNote, "until") || !strcmp(moveNote, "sync");
        const int soon = s->verb == V_UNTIL && (s->until.type == C_MOVED || s->until.type == C_MOVER) && swim < 2; /* a hatch that is about to move: his breath held, and no going away now */
        if (swim > 1e8f || under + swim * 1.3f + 1.5f < (waits && !soon ? 11 : 18)) return 0;
        if (under > 19 && swim * 5 > me->actorParams.health + 15) return 0; /* too far: he may as well go on with what he is at */
        /* No need if his way comes up for air or leaves the water in time. */
        float spent = under;
        for (int i = pathAt; !waits && i < pathN - 1 && spent < 20; ++i) {
            if (!(nodes[path[i]].flags & PILOT_NODE_WATER) || (i > pathAt + 2 && air_cost(path[i]) == 0)) return 0;
            spent += dist3(&nodes[path[i]].p, &nodes[path[i + 1]].p) * 1.5f;
        }
        /* There is more where he is going, or not much missing: whoever is well can do without for a moment. */
        const float well = me->actorParams.health > 95 ? 3 : me->actorParams.health > 50 ? (me->actorParams.health - 50) / 15 : 0;
        if (!waits && pathN > 1 && under < 17 + well && spent + air_cost(path[pathN - 1]) * 1.2f < 18.5f + well) return 0;
        ready_search();
        for (int i = 0; i < nav.numNodes; ++i) if (air_cost(i) == 0) stamp_goal(i);
        if (!find_path(here(), &me->position, 1e3f, 14)) { notBefore = now + 3000; forget_path(); replanAt = now; return 0; }
        going = 1; since = now; top = 0; pathAt = 0; linkState = 0;
        logline("for air at %.2f %.2f %.2f, %.1f s under", nodes[path[pathN - 1]].p.x, nodes[path[pathN - 1]].p.y, nodes[path[pathN - 1]].p.z, under);
    }
    if (top == 0 && !pathN && air_cost(here()) > 0.25f) { going = 0; notBefore = now + 100; replanAt = now; return 0; } /* lost his way, and there is none here */
    if (top != 0 || !pathN || follow() == 1) {
        if (top == 0) top = air_over(&me->position, (int)(me->sector - W->aSectors), 0.6f);
        moveNote = "air";
        look(yaw, 0);
        if (top - me->position.z > 0.2f || me->physicsParams.vel.z < 0.16f) key(K_X);
    } else moveNote = "to air";
    return 1;
}
static int run_errand(void)
{
    if (errand >= 0) {
        const SithThing* t = &W->aThings[errand];
        moveNote = errandKind == 1 ? "health" : "loot";
        if (t->type != SITH_THING_ITEM || (t->flags & (SITH_TF_DISABLED | SITH_TF_DESTROYED)) || now - errandSince > 9000 || (errandKind == 1 && me->actorParams.health > 95)) {
            errandSkip[errand & 4095] = now + 30000; errand = -1; forget_path(); return 0;
        }
        if (detour >= 0 && run_detour()) return 1; /* a door on the way there wants its switch */
        int f = pathN ? follow() : -1;
        if (f == 1) { steer(t->position.x, t->position.y, 0); if (dist2(t->position.x, t->position.y) < 0.04f) { errandSkip[errand & 4095] = now + 30000; errand = -1; forget_path(); } }
        else if (f < 0) {
            rdVector3 q = t->position; q.z += nav.standHeight - 0.03f;
            ready_search();
            if (++errandTries > 3 || !stamp_near(&q, 0.09f, 0.22f) || !find_path(here(), &q, 0.3f, errandKind == 1 ? 5 : 3)) { errandSkip[errand & 4095] = now + (errandKind == 1 ? 15000 : 90000); errand = -1; forget_path(); }
            else { pathAt = 0; linkState = 0; }
        }
        return 1;
    }
    const int hurt = me->actorParams.health <= 60; const Step* s = &steps[stepIdx < numSteps ? stepIdx : 0];
    static uint32_t foeAt; if (foe >= 0) foeAt = now;
    static uint32_t liftSeen; if (!strcmp(moveNote, "wait lift") || !strcmp(moveNote, "after you")) liftSeen = now;
    const int calm = now - foeAt > 1200 && now - liftSeen > 1200 && !rushing && !quiet && !s->limit && !s->low && (s->verb == V_GO || s->verb == V_SECTOR || s->verb == V_USE || s->verb == V_BREAK || s->verb == V_ITEM || s->verb == V_SYNC);
    const int pocket = calm && have(SITHBIN_BACTATANK) < 5, shields = calm && have(SITHBIN_SHIELDS) < 120;
    if (!hurt && !pocket && !shields) return 0;
    if (detour >= 0 || now < errandAt || linkState || !onGround || (standing && can_move(standing)) || (pathN && pathAt < pathN - 1 && nodes[path[pathAt]].mover >= 0)) return 0;
    errandAt = now + (hurt ? 400 : 1500);
    int tried = 0;
    for (int i = 0; i < W->numThings + 1 && tried < 3; ++i) {
        const SithThing* t = &W->aThings[i];
        if (t->type != SITH_THING_ITEM || !t->sector || (t->flags & (SITH_TF_DISABLED | SITH_TF_DESTROYED)) || errandSkip[i & 4095] > now) continue;
        const int kind = kind_of_help(t), need = hurt && kind && kind < 3;
        if (!need && !(kind == 2 && pocket) && !(kind == 3 && shields)) continue;
        if (Main_bMotsCompat && t->sector->flags & SITH_SECTOR_UNDERWATER && !(me->sector->flags & SITH_SECTOR_UNDERWATER)) continue; /* not worth a swim */
        if (dist2(t->position.x, t->position.y) > (need ? 3.5f : 2.2f) || fabsf(t->position.z - me->position.z) > (need ? 1.0f : 0.5f)) continue;
        ++tried;
        rdVector3 q = t->position; q.z += nav.standHeight - 0.03f;
        ready_search();
        int ok = stamp_near(&q, 0.09f, 0.22f) && find_path(here(), &q, 0.3f, need ? 5 : 2.6f);
        if (ok && !need) { /* and back again */
            const int there = path[pathN - 1];
            ready_search();
            ok = stamp_near(&me->position, 0.12f, 0.2f) && find_path(there, &me->position, 0.3f, 4);
            if (ok) { ready_search(); ok = stamp_near(&q, 0.09f, 0.22f) && find_path(here(), &q, 0.3f, 2.6f); }
        }
        if (!ok) { errandSkip[i & 4095] = now + (need ? 20000 : 60000); continue; }
        errand = i; errandKind = kind; errandTries = 0; errandSince = now; pathAt = 0; linkState = 0;
        logline("fetching %s %d at %.2f %.2f %.2f, hp %.0f", kind == 1 ? "health" : kind == 2 ? "bacta" : "shields", i, t->position.x, t->position.y, t->position.z, me->actorParams.health);
        return 1;
    }
    if (tried) { forget_path(); replanAt = now; }
    return 0;
}

/* A bacta tank does nobody any good in the pocket: through the items until it is up, and use it. */
static void use_bacta(void)
{
    static uint32_t at;
    if (me->actorParams.health > 60 || me->actorParams.health <= 0 || have(SITHBIN_BACTATANK) < 1 || now - at < 250) return;
    const int k = sithInventory_GetCurrentItem(me) == SITHBIN_BACTATANK ? K_ENTER : K_RBRACKET;
    key(k);
    if (held[k]) { want[k] = 0; at = now; if (k == K_ENTER) logline("uses a bacta tank at hp %.0f, %.0f in the pocket", me->actorParams.health, have(SITHBIN_BACTATANK)); }
}

/* In Mysteries of the Sith the Force heals as well, 20 for each star he has put into it. It takes 200, or all he has when he cannot hold that much. */
static void use_healing(void)
{
    static uint32_t at;
    const float hp = me->actorParams.health, mana = have(SITHBIN_FORCEMANA);
    if (!Main_bMotsCompat || hp <= 0 || hp > 60 || have(SITHBIN_F_HEALING) < 2 || have(SITHBIN_BACTATANK) > 0 || now - at < 4000 || linkState || !onGround || stepIdx >= numSteps) return;
    if (mana < 220 && mana < have(SITHBIN_JEDI_RANK) * 50) return;
    if (steps[stepIdx].verb == V_VAULT || steps[stepIdx].verb == V_HANDS) return;
    for (int k = stepIdx; k < numSteps && k < stepIdx + 6; ++k) if (steps[k].verb == V_POWER && (!steps[k].who || steps[k].who == role + 1)) return; /* what the plan needs it for comes first */
    if (use_power(SITHBIN_F_HEALING, 1, 1500)) { at = now; logline("heals with the Force at hp %.0f, energy %.0f", hp, mana); }
}

/* ---- things that move by themselves: crates on belts and in shafts ---- */

/* busyMoving: no eyes for a fight while hopping between them */
static uint32_t hopAt;

static int named(const SithThing* t, const char* what)
{
#ifdef SITH_DEBUG_STRUCT_NAMES
    if (!strncasecmp(t->aName, what, strlen(what))) return 1;
    return t->pTemplate && !strncasecmp(t->pTemplate->aName, what, strlen(what));
#else
    (void)t; (void)what; return 0;
#endif
}
static float top_of(const SithThing* t) { rdVector3 lo, hi; return model_box(t, &lo, &hi) ? t->position.z + hi.z : t->position.z; }
/* Distance from the middle of a thing to its edge along a heading. */
static float edge_along(const SithThing* t, float dx, float dy)
{
    rdVector3 lo, hi;
    if (!model_box(t, &lo, &hi)) return 0.1f;
    rdVector3 d = {dx, dy, 0};
    float a = fabsf(rdVector_Dot3(&d, &t->orient.rvec)), b = fabsf(rdVector_Dot3(&d, &t->orient.lvec));
    float ha = (hi.x - lo.x) / 2, hb = (hi.y - lo.y) / 2;
    return fminf(a > 0.01f ? ha / a : 1e9f, b > 0.01f ? hb / b : 1e9f);
}
/* How fast things on paths really move, measured over the last moments. */
static rdVector3 moverPos[4096], moverVel[4096]; static uint32_t moverId[4096], moverAt;
static void track_movers(void)
{
    const uint32_t dt = now - moverAt;
    if (dt < 60) return;
    moverAt = now;
    for (int i = 0; i < W->numThings + 1 && i < 4096; ++i) {
        const SithThing* t = &W->aThings[i];
        if (!t->type || t->moveType != SITH_MT_PATH) { moverId[i] = 0; continue; }
        if (moverId[i] == t->signature + 1 && dt < 1000) { rdVector_Sub3(&moverVel[i], &t->position, &moverPos[i]); rdVector_Scale3Acc(&moverVel[i], 1000.0f / dt); }
        else rdVector_Zero3(&moverVel[i]);
        if (moverId[i] != t->signature + 1 || moverVel[i].x != 0 || moverVel[i].y != 0 || moverVel[i].z != 0) moverStill[i] = now;
        moverId[i] = t->signature + 1; moverPos[i] = t->position;
    }
}
static const rdVector3* speed_of(const SithThing* t) { return &moverVel[thing_id(t) & 4095]; }

/* Run at a spot and take off when the speed we have will carry us there. */
static void run_and_hop(float x, float y, float zFeet, const rdVector3* v)
{
    const float d = dist2(x, y), rise = zFeet - feet(), h = yaw_to(x, y), a = h * 0.0174532925f;
    const float closing = me->physicsParams.vel.x * -sinf(a) + me->physicsParams.vel.y * cosf(a) - (v ? v->x * -sinf(a) + v->y * cosf(a) : 0);
    if (look(h, 0) > 6) return;
    key(K_W); key(K_SHIFT);
    if (closing > 0.2f && d <= closing * hop_time(me->actorParams.jumpSpeed, rise) + 0.03f) key(K_X);
}

/* Get on a passing thing near a point. 1 when standing on it. */
static int mount(const Step* s)
{
    moveNote = "wait";
    if (standing && named(standing, s->what)) { hopGo = 0; return 1; }
    int best = -1; float bd = s->r > 0 ? s->r : 0.3f;
    for (int i = 0; i < W->numThings + 1; ++i) {
        const SithThing* t = &W->aThings[i];
        if (!t->type || t->moveType != SITH_MT_PATH || (t->flags & (SITH_TF_DISABLED | SITH_TF_DESTROYED)) || !named(t, s->what)) continue;
        if (mate && alive(mate) && mate->attachedThing == t && (mate->attach_flags & (SITH_ATTACH_THING | SITH_ATTACH_THINGFACE))) continue;
        float d = hypotf(t->position.x - s->x, t->position.y - s->y), rise = top_of(t) - feet();
        if (fabsf(t->position.z - s->z) > 0.7f || (onGround && (rise > 0.3f || rise < -0.7f))) continue;
        if (d < bd || (hopGo && d < bd + 0.35f)) { bd = d; best = i; }
    }
    if (best < 0) { if (hopGo && onGround) { hopGo = 0; } if (!fighting) look(yaw_to(s->x, s->y), 0); busyMoving = 0; return 0; }
    const SithThing* t = &W->aThings[best];
    const rdVector3* v = speed_of(t);
    if (!hopGo) { hopGo = 1; hopAt = now; logline("getting on %d (%s) at %.2f %.2f %.2f", best, foe_name(best), t->position.x, t->position.y, t->position.z); }
    busyMoving = 1; moveNote = "hop";
    if (!onGround) { look(yaw_to(t->position.x, t->position.y), 0); air_steer(t->position.x, t->position.y, top_of(t), v); return 0; }
    /* Aim where it will be when we land. */
    const float lead = 0.35f + hop_time(me->actorParams.jumpSpeed, top_of(t) - feet()) * 0.6f;
    if (dist2(t->position.x, t->position.y) < 0.02f) return 0;
    run_and_hop(t->position.x + v->x * lead, t->position.y + v->y * lead, top_of(t), v);
    return 0;
}

/* Step or hop from a moving thing to solid ground near a point. */
static int dismount(const Step* s)
{
    busyMoving = 1; moveNote = "hop";
    const int riding = standing && can_move(standing);
    if (onGround && !riding && hopGo) { hopGo = 0; busyMoving = 0; return 1; }
    if (!riding && !hopGo && onGround) return 1;
    hopGo = 1;
    float h = yaw_to(s->x, s->y);
    if (!onGround) { look(h, 0); air_steer(s->x, s->y, s->z - nav.standHeight, NULL); return 0; }
    if (dist2(s->x, s->y) < 0.05f) return 0;
    if (look(h, 0) > 7) return 0;
    key(K_W);
    float d = dist2(s->x, s->y);
    if (riding) {
        float a = h * 0.0174532925f, dx = -sinf(a), dy = cosf(a);
        float along = (me->position.x - standing->position.x) * dx + (me->position.y - standing->position.y) * dy, edge = edge_along(standing, dx, dy);
        if (d > 0.5f) key(K_SHIFT);
        /* Going up it brings him there by itself: at its edge by then, against the wall as the opening comes, and no hop. */
        const float vz = speed_of(standing)->z, rise = s->z - nav.standHeight - feet();
        if (vz > 0.1f) { if (rise > vz * 0.25f + 0.02f && along > edge - 0.06f - speed2d * 0.08f) { want[K_W] = 0; if (speed2d > 0.15f) brake(); } }
        else if ((rise > 0.03f || d > edge - along + 0.22f) && along > edge - 0.07f - speed2d * 0.03f) key(K_X);
    }
    return 0;
}

/* Over a gap by way of a thing that passes through it: 1 across, -1 fell. */
static int cross(const Step* s)
{
    static int via; static float startZ;
    const float dist = dist2(s->x, s->y), goalFeet = s->z - nav.standHeight;
    if (hopGo && onGround && dist < 0.3f && fabsf(me->position.z - s->z) < 0.25f && !(standing && can_move(standing))) { hopGo = 0; busyMoving = 0; return 1; }
    if (!hopGo) {
        moveNote = "wait"; busyMoving = 0;
        float mx = (me->position.x + s->x) / 2, my = (me->position.y + s->y) / 2;
        look(yaw_to(s->x, s->y), 0);
        for (int i = 0; i < W->numThings + 1; ++i) {
            const SithThing* t = &W->aThings[i];
            if (!t->type || t->moveType != SITH_MT_PATH || (t->flags & (SITH_TF_DISABLED | SITH_TF_DESTROYED)) || !named(t, s->what)) continue;
            if (hypotf(t->position.x - mx, t->position.y - my) > 0.5f) continue;
            const float h = yaw_to(s->x, s->y) * 0.0174532925f, dx = -sinf(h), dy = cosf(h), edge = edge_along(t, dx, dy);
            const float gap = (t->position.x - me->position.x) * dx + (t->position.y - me->position.y) * dy - edge - me->moveSize;
            const float vz = speed_of(t)->z, top = top_of(t), on = 0.25f + fmaxf(gap, 0) / 0.9f, off = on + 2 * edge / 1.15f + 0.1f;
            /* Low enough to hop onto by then, and still high enough to leave from. */
            if (top + vz * on > feet() + 0.2f || top + vz * on < feet() - 0.5f || goalFeet - top - vz * off > 0.2f) continue;
            hopGo = 1; hopAt = now; via = i; startZ = me->position.z;
            logline("crossing over %d (%s), its top at %.2f, going %.2f/s", i, foe_name(i), top, vz);
            break;
        }
        return 0;
    }
    busyMoving = 1; moveNote = "hop";
    if (now - hopAt > 5000 || me->position.z < fminf(startZ, s->z) - 0.9f) { hopGo = 0; busyMoving = 0; return -1; }
    const SithThing* t = &W->aThings[via];
    float h = yaw_to(s->x, s->y), a = h * 0.0174532925f, dx = -sinf(a), dy = cosf(a);
    if (!onGround) { /* over the first crack, or on the way to the far side */
        const int far = (me->position.x - t->position.x) * dx + (me->position.y - t->position.y) * dy > 0;
        look(h, 0);
        if (far) air_steer(s->x, s->y, goalFeet, NULL); else key(K_W);
        return 0;
    }
    if (look(h, 0) > 9) return 0;
    if (dist < 0.05f) return 0;
    key(K_W); if (dist > 0.3f) key(K_SHIFT);
    if (onGround) {
        float along = (me->position.x - t->position.x) * dx + (me->position.y - t->position.y) * dy, edge = edge_along(t, dx, dy);
        if (standing && can_move(standing)) {
            const int there = along > edge - 0.09f || dist < 0.28f || (speed2d < 0.15f && now - hopAt > 900);
            if (there && (goalFeet > feet() + 0.03f || dist > 0.45f)) key(K_X);
        }
        else if (along > -edge - me->moveSize - 0.10f && along < 0) key(K_X); /* short hop over the crack */
    }
    return 0;
}

static void run_plan(void)
{
    { /* Whoever has gone for a health pack while he was to wait comes back to where he waited. */
        static rdVector3 post, last; static int postFor = -1, postLevel; static uint32_t leftAt;
        const int v = steps[stepIdx < numSteps ? stepIdx : 0].verb, waits = v == V_UNTIL || v == V_SYNC || v == V_WAIT;
        if (v != V_RIDE && (run_air() || run_aside() || run_errand())) {
            if (waits && (postFor != stepIdx || postLevel != levelsSeen)) { post = last; postFor = stepIdx; postLevel = levelsSeen; }
            leftAt = now;
            return;
        }
        if (onGround || (me->sector->flags & SITH_SECTOR_UNDERWATER)) last = me->position;
        const int over = (v == V_UNTIL && cond_met(&steps[stepIdx].until)) || (v == V_SYNC && other->beat && other->level == mine->level && (other->step > stepIdx || other->atSync == stepIdx + 1));
        const uint32_t patience = me->sector->flags & SITH_SECTOR_UNDERWATER ? 4000 : 20000; /* a current may not let him */
        if (postFor == stepIdx && postLevel == levelsSeen && waits && now - leftAt < patience && !over) { if (!back_to(&post, 0.12f)) return; }
        postFor = -1;
    }
    if (stepIdx >= numSteps) { follow_mate(0.6f); return; }
    Step* s = &steps[stepIdx];
    if (s->who && s->who != role + 1) {
        /* The other seat's job: keep watch here until they have done it. */
        if (s->aside || step_done(s) || other->step > stepIdx || other->level != mine->level) { advance(); return; }
        /* It went wrong and the other has gone back to do it over: so does his helper. */
        static int back = -1; static uint32_t backAt;
        if (other->step >= stepIdx || other->step != back) { back = other->step; backAt = now; }
        if (other->step < stepIdx && other->alive && now - backAt > 4000) {
            int mineToo = 0;
            for (int k = other->step; k < stepIdx; ++k) if (steps[k].who == role + 1) mineToo = 1;
            if (mineToo) { logline("the other is back at step %d, helping once more", other->step); backAt = now; set_step(other->step); return; }
        }
        if (mate && alive(mate) && dist3(&mate->position, &me->position) > 4.5f) follow_mate(3.0f);
        else { forget_path(); moveNote = "wait"; }
        return;
    }
    if (step_done(s)) { advance(); return; }
    if (!resolve(s)) { moveNote = "wait"; return; } /* not there yet */
    if (s->verb == V_KILL && s->press[0]) { /* the switches come out while he heals: one for each of us */
        static Step aux; static int auxFor = -1, of, forLevel;
        int take = -1;
        if (forLevel != levelsSeen) { forLevel = levelsSeen; auxFor = -1; }
        if (now - clockBase > 5000) for (int k = 0; k < 2 && take < 0; ++k) {
            const int b = s->press[role ^ k]; const SithThing* t = &W->aThings[b];
            if (!mover_at(b, 0) || mover_moving(t)) continue;
            if (k && mate && alive(mate) && dist3(&mate->position, &t->position) < dist3(&me->position, &t->position) + 1) continue; /* the other has it nearly done */
            take = b;
        }
        if (take != auxFor || of != stepIdx) {
            if (take >= 0) logline("switch %d first: he heals", take); else if (auxFor >= 0) logline("back to %d", s->a);
            auxFor = take; of = stepIdx; forget_path(); replanAt = now; stepUses = 0; stepArrived = 0; stepUsedAt = 0; noPath = 0;
            memset(&aux, 0, sizeof(aux)); aux.verb = V_USETHING; aux.a = take; aux.on = -1; aux.near = 1; aux.tries = 6; aux.until.type = C_MOVER; aux.until.a = take; aux.until.b = 1;
            snprintf(aux.text, sizeof(aux.text), "press %d", take);
        }
        if (take >= 0) s = &aux;
        noCore = take >= 0;
    } else noCore = 0;
    const uint32_t age = now - stepSince;
    switch (s->verb) {
    case V_SECTOR: {
        static rdVector3 inside; static uint32_t lastStep, ofStep; static int stepsIn; /* a room no deeper than a hand: he may be at its place on the map, and yet not in it */
        if (me->sector && (int)(me->sector - W->aSectors) == s->a) { lastStep = 0; advance(); break; }
        if (ofStep != stepSince) { ofStep = stepSince; lastStep = 0; stepsIn = 0; }
        if (now < lastStep) { moveNote = "walk"; if (!settle(inside.x, inside.y, 0.01f)) break; lastStep = 0; }
        if (walk_to_step(s) == 1) {
            if (pathN && ++stepsIn < 6) { inside = nodes[path[pathN - 1]].p; lastStep = now + 1200; }
            else if (stepsIn >= 6) { stepsIn = 0; start_escape(); }
            forget_path();
        }
        break;
    }
    case V_GO:
        if (s->back && s->limit > 0 && age > s->limit * 1000) { logline("not getting there, %d steps back", s->back); set_step(stepIdx - s->back); break; }
        if (stepArrived || walk_to_step(s) == 1) {
            if (s->r > 0 && s->r < 0.05f && onGround) { /* to the inch, and at rest */
                if (!stepArrived) { stepArrived = 1; stepUsedAt = now; }
                if (now - stepUsedAt < 3000 && !settle(s->x, s->y, s->r)) { moveNote = "walk"; break; }
            }
            advance();
        }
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
    case V_BREAK: { /* blasts at a grate or a pane until it gives way */
        if (!s->b && surface_open(s->a)) { advance(); break; }
        rdVector3 mid; if (s->b) mid = W->aThings[s->a].position; else surface_middle(s->a, &mid);
        const float away = dist3(&mid, &me->position);
        const int gun = s->b && W->aThings[s->a].type == SITH_THING_ACTOR;
        /* Have the launcher out in time, and take any shot that offers itself on the way. */
        if (!s->blade && !gun && away < 3.5f && away > BLAST_AWAY && foe < 0 && use_weapon(SITHBIN_CONCUSSION_RIFLE) && now - stepUsedAt > 1500) {
            const float a = yaw * 0.0174532925f, e = pitch * 0.0174532925f;
            rdVector3 eye = me->position, d = {-sinf(a) * cosf(e), cosf(a) * cosf(e), sinf(e)};
            rdVector_Add3Acc(&eye, &me->actorParams.eyeOffset);
            const float far = pilot_sweep(me->sector, &eye, &d, 3.0f, 0.006f);
            const SithSurface* f = &W->surfaces[s->b ? 0 : s->a];
            int good = s->b ? pilot_hitThing == &W->aThings[s->a] : pilot_hitSurface && (pilot_hitSurface == f || (f->pAdjoin && f->pAdjoin->mirror && pilot_hitSurface == f->pAdjoin->mirror->surface));
            rdVector_ScaleAdd3Acc(&eye, &d, far);
            for (int k = 0; k < numHits && !good; ++k) if (dist3(&hits[k], &eye) < 0.06f) good = 1;
            if (good && far > BLAST_AWAY && far < 2.9f) {
                wantFire = 1; stepUsedAt = now;
                logline("shot %d at %d from %.2f %.2f %.2f, %.1f away", ++stepUses, s->a, me->position.x, me->position.y, me->position.z, far);
            }
        }
        const Aim* a = NULL; static Aim here_; int n = -1;
        if (!s->b && !gun && away >= 0.4f && lifted()) { /* carried up past it: over to its front in good time, blade in hand */
            const rdVector3* f = &W->surfaces[s->a].surfaceInfo.face.normal; const float d = rdVector_Dot3(f, &me->position) - rdVector_Dot3(f, &mid) > 0 ? 0.2f : -0.2f;
            moveNote = "rise"; fighting = 1;
            const float x = mid.x + f->x * d, y = mid.y + f->y * d;
            if (dist2(x, y) > 0.05f) { look(yaw_to(x, y), 0); if (dist2(x, y) > speed2d * 0.4f) key(K_W); else if (speed2d > 0.2f) key(K_S); }
            else look(yaw_to(mid.x, mid.y), 0);
            use_weapon(SITHBIN_LIGHTSABER);
            break;
        }
        const int afloat = !s->b && me->sector->flags & SITH_SECTOR_UNDERWATER && fabsf(rdVector_Dot3(&W->surfaces[s->a].surfaceInfo.face.normal, &me->position) - rdVector_Dot3(&W->surfaces[s->a].surfaceInfo.face.normal, &mid)) > away * 0.5f;
        if (!gun && away < (afloat && cutReach > 0.3f ? 0.3f : cutReach) && (onGround || lifted() || afloat) && !linkState && exitLink < 0 && squeezeLink < 0) { /* already face to face with it, however cramped */
            rdVector3 eye = me->position, d; rdVector_Add3Acc(&eye, &me->actorParams.eyeOffset); rdVector_Sub3(&d, &mid, &eye);
            const float len = rdVector_Normalize3Acc(&d); const SithSurface* f = &W->surfaces[s->b ? 0 : s->a];
            pilot_sweep(me->sector, &eye, &d, len + 0.03f, 0.006f);
            if (s->b) { if (pilot_hitThing == &W->aThings[s->a]) { here_.at = mid; a = &here_; } }
            else if (pilot_hitSurface && (pilot_hitSurface == f || (f->pAdjoin && f->pAdjoin->mirror && pilot_hitSurface == f->pAdjoin->mirror->surface))) { here_.at = mid; a = &here_; }
        }
        if (!a) {
            if (walk_to_step(s) != 1) break;
            n = path[pathN - 1];
            for (int i = 0; i < numAims; ++i) if (aims[i].node == n) a = &aims[i];
        }
        if (!a) { forget_path(); break; }
        const float h = dist2(a->at.x, a->at.y), dz = a->at.z - me->position.z, p = atan2f(dz - me->actorParams.eyeOffset.z, h) * 57.29578f;
        fighting = 1;
        if (gun) { /* the rifle's other mode: it hits at once and spares its owner */
            moveNote = "gun";
            if (!use_weapon(SITHBIN_CONCUSSION_RIFLE) || look(yaw_to(a->at.x, a->at.y), p) > 2 || fabsf(p - pitch) > 2 || (stepUsedAt && now - stepUsedAt < 1200)) break;
            wantFire = 2; stepUsedAt = now;
            logline("shot %d at %d from %.2f %.2f %.2f", ++stepUses, s->a, me->position.x, me->position.y, me->position.z);
            if (stepUses % 4 == 0 && n >= 0) { block_floor(&nodes[n].p, 0.2f, 60000); forget_path(); }
            break;
        }
        if (dist3(&a->at, &me->position) < 0.55f) { /* no room for a blast: up against it with the saber */
            moveNote = "cut";
            const int wet = me->sector->flags & SITH_SECTOR_UNDERWATER;
            const int over = h <= 0.05f && !wet; /* he stands right on it, or under it, maybe in a shaft no wider than himself: a blow to every side in turn, as steep as it goes */
            const float steep = dz < 0 ? -75 : 75;
            if (over) { look(wrap(stepUses * 72.0f), steep); if (dz < 0 && onGround) key(K_C); if (fabsf(pitch - steep) > 12) break; }
            else look(yaw_to(a->at.x, a->at.y), p);
            if (h > 0.1f) key(K_W);
            if (wet) { if (dz < -0.06f) key(K_C); else if (dz > 0.06f) key(K_X); }
            static uint32_t hopTill;
            if ((int32_t)(hopTill - now) > 0 && onGround) key(K_X);
            if (use_weapon(SITHBIN_LIGHTSABER) && now - stepUsedAt > 900) {
                wantFire = 1; stepUsedAt = now; hopTill = !wet && dz > 0.16f ? now + 120 : now; /* what is above his head takes a hop */
                logline("cut %d at %d from %.2f %.2f %.2f, facing %.0f/%.0f", ++stepUses, s->a, me->position.x, me->position.y, me->position.z, yaw, pitch);
                if (stepUses % 5 == 0 && cutReach > 0.2f) { cutReach *= 0.7f; shotFor = -1; forget_path(); } /* closer */
            }
            break;
        }
        moveNote = "break";
        const int armed = use_weapon(dist3(&a->at, &me->position) > BLAST_AWAY - 0.05f ? SITHBIN_CONCUSSION_RIFLE : SITHBIN_RAIL_DETONATOR);
        if (look(yaw_to(a->at.x, a->at.y), p) > 2 || fabsf(p - pitch) > 2 || !armed) break;
        if (stepUsedAt && now - stepUsedAt < 2200) break;
        wantFire = 1; stepUsedAt = now;
        logline("shot %d at %d from %.2f %.2f %.2f", ++stepUses, s->a, me->position.x, me->position.y, me->position.z);
        if (stepUses % 4 == 0 && n >= 0) { block_floor(&nodes[n].p, 0.12f, 60000); forget_path(); }
        break;
    }
    case V_USE: case V_USETHING: {
        if (s->what[0]) { /* a droid: up to it, a word, and out of its way */
            const rdVector3* q = &W->aThings[s->a].position; const float away = dist2(q->x, q->y);
            if (stepUsedAt && now - stepUsedAt < (uint32_t)(s->limit > 0 ? s->limit * 1000 : 15000)) { moveNote = "until"; if (now - stepUsedAt < 1500 && away < 0.4f) key(K_S); break; }
            if (away > 0.3f || !onGround || !pilot_walk_line(&me->position, me->sector, me->position.x + (q->x - me->position.x) * 0.5f, me->position.y + (q->y - me->position.y) * 0.5f, 0, NULL)) { walk_to_step(s); break; }
            moveNote = "use"; fighting = 1;
            if (away > 0.17f) key(K_W);
            if (look(yaw_to(q->x, q->y), atan2f(q->z - me->position.z - me->actorParams.eyeOffset.z, away) * 57.29578f) > 4) break;
            static uint32_t metAt, metSince;
            if (now - metAt > 1000) metSince = now;
            metAt = now;
            if (now - metSince < 2500 && !use_meets(yaw, pitch, -1, s->a)) { key(K_W); break; } /* not within his reach yet */
            press_use();
            if (held[K_SPACE]) { want[K_SPACE] = 0; stepUsedAt = now; logline("pressed Use %d for: %s", ++stepUses, s->text); if (!s->until.type) advance(); }
            break;
        }
        if (s->verb == V_USETHING && standing && thing_id(standing) == s->a && onGround) { /* he stands on it: down at his feet, to whichever side nobody is in the way */
            static int tried, forStep = -1; static uint32_t lookedAt;
            if (forStep != stepIdx) { forStep = stepIdx; tried = 0; lookedAt = now; }
            if (tried < 16) {
                moveNote = "use"; fighting = 1;
                if (stepUsedAt && now - stepUsedAt < 1500) break;
                const float from = mate && dist2(mate->position.x, mate->position.y) < 0.4f ? yaw_to(mate->position.x, mate->position.y) + 180 : 0;
                const float off = look(wrap(from + 45.0f * tried), tried < 8 ? -72.0f : -55.0f);
                if (off < 3 && use_meets(yaw, pitch, -1, s->a)) {
                    press_use();
                    if (held[K_SPACE]) { want[K_SPACE] = 0; stepUsedAt = now; ++tried; ++stepUses; logline("pressed Use %d, at his feet, for: %s", stepUses, s->text); if (s->once || !s->until.type) { tried = 16; advance(); } }
                } else if (now - lookedAt > 700) { lookedAt = now; ++tried; }
                break;
            }
        }
        int r = walk_to_step(s);
        if (r != 1) break;
        /* Face the spot this node was chosen for, then press. */
        int n = path[pathN - 1]; const Aim* a = NULL;
        for (int i = 0; i < numAims; ++i) if (aims[i].node == n) a = &aims[i];
        if (!a) { forget_path(); break; }
        if (dist2(nodes[n].p.x, nodes[n].p.y) > 0.045f && now - stepUsedAt > 1200) { settle(nodes[n].p.x, nodes[n].p.y, 0.035f); if (++stepArrived < 150) break; }
        float ez = me->position.z + me->actorParams.eyeOffset.z, h = dist2(a->at.x, a->at.y);
        float p = atan2f(a->at.z - ez, h) * 57.29578f;
        if (stepUsedAt && now - stepUsedAt < 1500) { look(yaw_to(a->at.x, a->at.y), p); break; }
        if (!take_aim(a, s->verb == V_USE ? s->a : -1, s->verb == V_USE ? -1 : s->a, stepIdx)) break;
        if (s->on >= 0 && (!standing || thing_id(standing) != s->on)) { settle(nodes[n].p.x, nodes[n].p.y, 0.02f); if (now - stepSince > 6000) { stepSince = now; forget_path(); } break; }
        if ((s->until.type == C_MOVER || s->until.type == C_TURNED || s->until.type == C_SHUT) && mover_moving(&W->aThings[s->until.a])) break; /* let it finish */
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
        if (standing && thing_id(standing) == s->a && mover_moving(standing)) { advance(); break; }
        /* A lift that never comes has to be called again. */
        if (age > (s->limit > 0 ? s->limit * 1000 : 14000) && !mover_at(s->a, s->b) && !mover_moving(&W->aThings[s->a])) {
            int k = stepIdx - 1; /* with the switch that is just before in the plan, or one that is said to move it */
            while (k > 0 && ((steps[k].verb != V_USE && steps[k].verb != V_USETHING) || (k < stepIdx - 4 && !((steps[k].until.type == C_MOVER || steps[k].until.type == C_MOVED) && steps[k].until.a == s->a)))) --k;
            if (s->back) k = stepIdx > s->back ? stepIdx - s->back : 0; /* it takes more than one switch */
            if (s->back || steps[k].verb == V_USE || steps[k].verb == V_USETHING) { logline("calling lift %d again", s->a); set_step(k); break; }
            stepSince = now;
        }
        if (walk_to_step(s) == 1) advance();
        break;
    case V_RIDE: {
        const SithThing* t = &W->aThings[s->a];
        const int aboard = standing && thing_id(standing) == s->a;
        if (mover_at(s->a, s->b) && aboard) { advance(); break; }
        moveNote = "ride";
        const rdVector3* f = &t->trackParams.aFrames[s->b].pos;
        const float left = s->push ? fabsf(f->z - t->position.z) : 1e9f;
        if (!aboard) {
            if (left < 0.2f && onGround && age > 400) advance(); /* through the opening already */
            else if (onGround && age > 1200) { set_step(stepIdx > 0 && steps[stepIdx - 1].verb == V_BOARD ? stepIdx - 1 : stepIdx); if (steps[stepIdx].verb == V_RIDE && now - stepBudgetAt > 6000) { stepBudgetAt = now; rebase("fell off"); } }
            break;
        }
        if (age > 25000) { logline("lift %d never arrived", s->a); set_step(stepIdx > 1 ? stepIdx - (s->back ? s->back : 1) : 0); leaving = aboard && !mover_moving(t); break; } /* out and in again: some start when somebody walks in */
        if (left < 0.5f) { fighting = 0; key(K_C); } /* down in good time ... */
        if (left < 0.15f) { if (look(s->into, 0) < 4) key(K_W); break; } /* ... and a push once the opening is near */
        /* Stay on our spot, well inside the edges. */
        const int k = step_spot(s);
        if (k >= 0) settle(t->position.x + (s->push ? s->x : nodes[k].p.x) - f->x, t->position.y + (s->push ? s->y : nodes[k].p.y) - f->y, s->push ? 0.01f : 0.05f);
        break;
    }
    case V_KILL: {
        static uint32_t farAt, toldAt; const SithThing* t = &W->aThings[s->a];
        if (now - toldAt > 10000 || now < toldAt) { toldAt = now; logline("target %d hp %.0f at %.2f %.2f %.2f sector %d%s", s->a, t->actorParams.health, t->position.x, t->position.y, t->position.z, t->sector ? (int)(t->sector - W->aSectors) : -1, t->actorParams.flags & SITH_AF_INVULNERABLE ? ", invulnerable" : ""); }
        if (foe == s->a) { farAt = now; break; }
        walk_to_step(s);
        if (!pathN || dist3(&nodes[path[pathN - 1]].p, &me->position) > 0.3f) farAt = now;
        else if (now - farAt > 1200 && dud) { /* there, and yet he is not to be seen */
            const rdVector3 q = nodes[path[pathN - 1]].p;
            for (int i = 0; i < nav.numNodes; ++i) if (rdVector_DistSquared3(&nodes[i].p, &q) < 0.09f) dud[i] = now + 15000;
            farAt = now; forget_path(); replanAt = now;
        }
        break;
    }
    case V_WAIT:
        moveNote = "wait";
        if (age > s->limit * 1000) advance();
        break;
    case V_SKIP: /* the way round, for whoever needs it */
        set_step(cond_met(&s->until) ? stepIdx + 1 + (s->back ? s->back : 1) : stepIdx + 1);
        break;
    case V_NEED: /* nobody gets past this without it */
        if (cond_met(&s->until)) advance(); else { logline("not done yet: %s", s->text); set_step(stepIdx > s->back ? stepIdx - (s->back ? s->back : 1) : 0); }
        break;
    case V_UNTIL:
        moveNote = "until";
        if (cond_met(&s->until)) advance();
        else if (s->limit > 0 && age > s->limit * 1000) { logline("gave up waiting: %s", s->text); if (s->back) set_step(stepIdx - s->back); else advance(); }
        else if (stepIdx + 1 < numSteps && s[1].verb == V_JUMPTO && foe < 0) look(yaw_to(s[1].x, s[1].y), 0); /* facing where he will have to jump */
        break;
    case V_LOCK: case V_UNLOCK: case V_AVOID: case V_CLEAR: case V_RUSH: case V_CALM: case V_MANUAL: case V_POST: case V_NOFIRE: case V_FIRE: case V_BEHIND: case V_DONE: case V_STAIR: case V_BAR: plan_rule(s); advance(); break;
    case V_SYNC:
        moveNote = "sync";
        mine->atSync = stepIdx + 1;
        static int paired = -1;
        if (paired < 0) paired = getenv("OPENJKDF2_PILOT_PAIR") != NULL; /* a second player is on his way even if nothing was heard of him yet */
        if ((!other->beat && !paired) || (other->beat && other->level == mine->level && (other->step > stepIdx || other->atSync == stepIdx + 1))) { shutBehind.type = 0; advance(); }
        else { /* patience, as long as he gets on with it */
            static int hisStep; static uint32_t movedAt;
            if (other->step != hisStep || movedAt < stepSince) { hisStep = other->step; movedAt = now; }
            if (s->limit > 0 ? age > s->limit * 1000 : now - movedAt > 90000) { logline("went on without the other seat"); advance(); }
        }
        break;
    case V_HOLD:
        if (walk_to_step(s) == 1 || stepArrived) { if (!stepArrived) { stepArrived = 1; stepUsedAt = now; } if (now - stepUsedAt > (s->limit > 0 ? s->limit : 1) * 1000) advance(); }
        break;
    case V_FACE: {
        if (!stepArrived) { stepArrived = 1; stepUsedAt = now; }
        float h = dist2(s->x, s->y);
        const float off = look(yaw_to(s->x, s->y), atan2f(s->z - me->position.z - me->actorParams.eyeOffset.z, h) * 57.29578f);
        if (s->knock && s->until.type) { /* and press what is there, from where no map has a place for him to stand */
            moveNote = "use"; fighting = 1;
            if (cond_met(&s->until)) { advance(); break; }
            const int from = run_up(); /* a breath of air or a fight may have carried him off */
            const rdVector3 stand = {steps[from].x, steps[from].y, steps[from].z};
            if (from != stepIdx && dist3(&stand, &me->position) > 0.5f) { fighting = 0; set_step(from); break; }
            if (off < 3 && now - stepUsedAt > 1200) { press_use(); if (held[K_SPACE]) { want[K_SPACE] = 0; stepUsedAt = now; logline("pressed Use for: %s", s->text); } }
            if (age > (s->limit > 0 ? s->limit : 12) * 1000) rebase("held up");
            break;
        }
        if (now - stepUsedAt > (s->limit > 0 ? s->limit : 1) * 1000) advance();
        break;
    }
    case V_SHOOT: {
        /* The bolt sets out from the middle of the body and 0.02 to the right, along his line of sight, and the mark may be no
           bigger than a hand. When a shot does not count, the next one goes a little beside it. */
        const int shot = stepArrived ? (int)((now - stepSince) / 1500) % 25 : 0, ring = shot == 0 ? 0 : shot < 9 ? 1 : 2, n = ring == 1 ? 8 : 16;
        const float turn = ring ? (shot - (ring == 1 ? 1 : 9)) * 6.2831853f / n : 0, off = 0.012f * ring;
        float h = dist2(s->x, s->y), p = atan2f(s->z + sinf(turn) * off - me->position.z, h) * 57.29578f;
        const float aside = h > 0.1f ? (0.02f + cosf(turn) * off) / h * 57.29578f : 0;
        static rdVector3 stood; static int back; /* the kick of the rifle drives him off the spot from which it can be hit */
        if (!stepArrived) {
            stepArrived = 1; stood = me->position; back = 0;
            for (int k = stepIdx - 1; k >= 0 && k >= stepIdx - 2; --k) /* the plan has picked the spot */
                if (steps[k].verb == V_GO && (!steps[k].who || steps[k].who == role + 1)) { stood.x = steps[k].x; stood.y = steps[k].y; stood.z = steps[k].z; break; }
        }
        if (dist3(&stood, &me->position) > 0.3f) back = 1; else if (dist3(&stood, &me->position) < 0.12f) back = 0;
        if (back) { back_to(&stood, 0.1f); break; }
        fighting = 1;
        const float steady = h > 3 ? 1.5f / h : 2;
        if (use_weapon(SITHBIN_CONCUSSION_RIFLE) & (look(yaw_to(s->x, s->y) + aside, p) < steady) & (fabsf(p - pitch) < steady)) {
            wantFire = h > 1.5f ? 1 : 2;
            static int said; /* a shot that does not count: what stopped it? */
            if (shot > 2 && shot % 4 == 0 && said != shot) say_line_of_fire();
            said = shot;
        }
        if (s->until.type && s->limit > 0 && age > s->limit * 1000) { logline("gave up: %s", s->text); if (s->back) set_step(stepIdx - s->back); else advance(); break; }
        if (!s->until.type && age > (s->limit > 0 ? s->limit : 2) * 1000) advance();
        break;
    }
    case V_POWER: { /* a Force power, if need be again and again, with eyes on what it is meant for */
        moveNote = "switch"; fighting = 1;
        if (s->until.type && cond_met(&s->until)) { fighting = 0; advance(); break; }
        if (s->limit > 0 && age > s->limit * 1000) { logline("gave up: %s", s->text); fighting = 0; advance(); break; }
        static rdVector3 stood; /* on a slope he would slide away from here while he waits for the strength */
        stuckAt = me->position; stuckSince = now; /* he stands still on purpose, maybe on a pillar: no fidgeting */
        if (age < 100) stood = me->position;
        else if (s->spot && onGround && (fabsf(stood.z - me->position.z) > 0.35f || dist2(stood.x, stood.y) > 1.0f)) { /* fallen or driven off: up there again, from where that began */
            int k = stepIdx - 1;
            while (k >= 0 && k > stepIdx - 9 && !(steps[k].verb == V_GO && (!steps[k].who || steps[k].who == role + 1))) --k;
            if (k >= 0 && steps[k].verb == V_GO && (!steps[k].who || steps[k].who == role + 1)) { logline("no longer in his place for: %s", s->text); fighting = 0; set_step(k); break; }
        }
        if (onGround && !s->spot && dist2(stood.x, stood.y) > 0.07f && dist2(stood.x, stood.y) < 0.6f) settle(stood.x, stood.y, 0.04f);
        if (s->until.type && s->spot && stepUses >= 8) { /* it does nothing from here: once more from the place the plan has picked for it */
            int k = stepIdx - 1;
            while (k >= 0 && k > stepIdx - 9 && !(steps[k].verb == V_GO && (!steps[k].who || steps[k].who == role + 1))) --k;
            if (k >= 0 && steps[k].verb == V_GO && (!steps[k].who || steps[k].who == role + 1)) { logline("does nothing from here: %s", s->text); fighting = 0; set_step(k); break; }
        }
        rdVector3 at = {s->x, s->y, s->z}; int aimed = 1;
        /* A fight may have carried him off. */
        if (s->spot == 1 && dist2(s->x, s->y) > 1.3f && stepIdx > 0 && steps[stepIdx - 1].verb == V_GO && dist2(steps[stepIdx - 1].x, steps[stepIdx - 1].y) > 0.4f) { fighting = 0; set_step(stepIdx - 1); break; }
        if (s->spot == 2 && s->b >= 0 && s->b < (int)W->numThings) at = W->aThings[s->b].position;
        if (s->spot) {
            const float h = dist2(at.x, at.y), p = atan2f(at.z - me->position.z - me->actorParams.eyeOffset.z, h) * 57.29578f;
            aimed = look(yaw_to(at.x, at.y), p) < 2 && fabsf(p - pitch) < 3;
        }
        if (use_power(s->a, aimed, 1500)) {
            ++stepUses; logline("Force power %d, time %d, for: %s", s->a, stepUses, s->text);
            if (!s->until.type) { fighting = 0; advance(); }
            else if (s->spot == 1 && stepUses % 6 == 5) /* what is there, if anything? */
                for (int i = 0; i < W->numThings + 1; ++i) {
                    const SithThing* t = &W->aThings[i];
                    if (t->type != SITH_THING_ITEM || dist3(&t->position, &at) > 0.6f) continue;
                    logline("  item %d (%s) at %.2f %.2f %.2f, flags %x, %.1f s left, sector %d", i, foe_name(i), t->position.x, t->position.y, t->position.z, t->flags, t->msecLifeLeft * 0.001f, t->sector ? (int)(t->sector - W->aSectors) : -1);
                }
        }
        break;
    }
    case V_VAULT: { /* a Force jump toward a point, from right here or, with "hop", at a run and this far from there */
        moveNote = "hop"; fighting = 0; busyMoving = 1;
        const float h = yaw_to(s->x, s->y), left = dist2(s->x, s->y);
        if ((s->blade || s->knock) && s->until.type && (onGround || s->knock) && cond_met(&s->until)) { advance(); break; } /* it was to cut something up there */
        if (stepArrived < 2) {
            if (s->blade && !use_weapon(SITHBIN_LIGHTSABER)) { look(h, 0); break; }
            if (have(SITHBIN_F_JUMP) < 1) { /* he waits below until the other one is up, and joins him there */
                moveNote = "until"; busyMoving = 0;
                static uint32_t toldAt;
                if (now - toldAt > 20000) { toldAt = now; logline("cannot jump that high: %s", s->text); }
                if (!quitting && mate && other->alive && other->level == mine->level && other->step > stepIdx) { logline("rejoining the other, who could"); quitting = now; }
                break;
            }
            const int ready = pick_power(SITHBIN_F_JUMP) && have(SITHBIN_FORCEMANA) >= 20;
            const float off = look(h, 0);
            const int wet = (me->sector->flags & SITH_SECTOR_UNDERWATER) != 0, afloat = wet && (me->physicsParams.flags & SITH_PF_ONWATERSURFACE); /* it works from the water as well, but only at the surface */
            if (wet && !afloat && !held[K_F]) { if (me->physicsParams.vel.z < 0.16f) key(K_X); break; }
            if (s->hop > 0 && ready && off < 2) { key(K_W); key(K_SHIFT); }
            if (!(onGround || afloat || held[K_F]) || !ready || off > 2 || (s->hop > 0 ? left > s->hop + speed2d * 0.07f : speed2d > (wet ? 0.3f : 0.05f))) break;
            static uint32_t pressedAt;
            key(K_F);
            if (!held[K_F]) pressedAt = now;
            else if (now - pressedAt >= (uint32_t)(s->soft * 1000)) { want[K_F] = 0; stepArrived = 2; stepUsedAt = now; logline("a Force jump from %.2f %.2f %.2f", me->position.x, me->position.y, me->position.z); } /* it is the release that lifts him */
            break;
        }
        look(h, s->knock ? atan2f(s->z - me->position.z - me->actorParams.eyeOffset.z, left > 0.05f ? left : 0.05f) * 57.29578f : 0);
        if (s->blade) wantFire = 1;
        if (s->knock && left < 0.45f && fabsf(s->z - me->position.z) < 0.3f) { press_use(); if (held[K_SPACE]) want[K_SPACE] = 0; } /* again and again: it is the pressing that counts */
        if (s->r > 0 && !onGround && !(me->sector->flags & SITH_SECTOR_UNDERWATER)) air_steer(s->x, s->y, s->z - nav.standHeight, NULL); /* to be there when he comes down, and no sooner */
        else if (left > 0.04f) { key(K_W); if (now - stepUsedAt < 300) key(K_SHIFT); }
        else if (speed2d > 0.15f) brake();
        if (now - stepUsedAt > 400 && (onGround || (me->sector->flags & SITH_SECTOR_UNDERWATER))) {
            const float dz = me->position.z - s->z;
            logline("lands at %.2f %.2f %.2f, %.2f off", me->position.x, me->position.y, me->position.z, left);
            if (s->blade && s->until.type) { if (cond_met(&s->until)) advance(); else set_step(run_up()); break; }
            if (left < 0.5f && fabsf(dz) < 0.2f) { advance(); break; }
            static int forStep = -1, misses;
            if (forStep != levelsSeen * 1000 + stepIdx) { forStep = levelsSeen * 1000 + stepIdx; misses = 0; }
            if (++misses >= s->tries) { misses = 0; rebase("missed"); break; }
            forget_path(); set_step(run_up()); /* once more from the same place */
        }
        break;
    }
    case V_FLOAT: { /* through a room without gravity: off the floor with a jump, and on with the keys. Where a script has made him weightless, the jump and crouch keys carry him up and down as well */
        moveNote = "float"; fighting = 1; busyMoving = 1; stuckAt = me->position; stuckSince = now;
        if (quitting && escaping()) break;
        const float dx = s->x - me->position.x, dy = s->y - me->position.y, dz = s->z - me->position.z, h = hypotf(dx, dy);
        if (!s->until.type && (s->land ? onGround && h < 0.2f && fabsf(dz) < 0.2f : h < (s->r > 0 ? s->r : 0.12f) && fabsf(dz) < 0.25f)) { advance(); break; }
        if (s->hop > 0 && stepArrived < 2) { /* into a draught that carries whoever is in it: so long at a run, and off with an ordinary jump */
            const float off = look(yaw_to(s->x, s->y), 0);
            if (!stepArrived) { if (off < 1.5f && onGround && speed2d < 0.05f) { stepArrived = 1; stepUsedAt = now; } else break; }
            if (!onGround) { stepArrived = 2; stepUsedAt = now; logline("off into the draught from %.2f %.2f %.2f at %.2f", me->position.x, me->position.y, me->position.z, speed2d); }
            else if (now - stepUsedAt > s->hop * 1000 + 900) stepArrived = 0;
            key(K_W); key(K_SHIFT);
            if (now - stepUsedAt >= s->hop * 1000 && onGround) key(K_X);
            break;
        }
        if (s->hop > 0 && onGround && now - stepUsedAt > 700) { set_step(run_up()); break; } /* back where he was */
        if (age > (s->limit > 0 ? s->limit * 1000 : 20000)) {
            static uint32_t toldAt;
            if (now - toldAt > 5000) { toldAt = now; logline("does not get there floating: %.2f away, %.2f %s", h, fabsf(dz), dz > 0 ? "too low" : "too high"); }
            if (onGround) set_step(run_up()); else if (!quitting) quitting = now;
            break;
        }
        static rdVector3 heldAt; static uint32_t heldSince;
        if (dist3(&heldAt, &me->position) > 0.01f || age < 300) { heldAt = me->position; heldSince = now; }
        else if (now - heldSince > 1500) { /* jammed, against a wall or somebody: any way out */
            static const int WAYS[] = {K_S, K_A, K_D, K_X, K_C};
            key(WAYS[now / 400 % 5]);
            break;
        }
        rdVector3 q = {s->x, s->y, s->z};
        if (s->until.type == C_OPEN) surface_middle(s->until.a, &q);
        if (s->blade) { const float away = dist3(&q, &me->position); if (use_weapon(SITHBIN_LIGHTSABER) && away < 0.55f) wantFire = 1; }
        if (dist2(q.x, q.y) > 0.05f) look(yaw_to(q.x, q.y), s->blade ? atan2f(q.z - me->position.z - me->actorParams.eyeOffset.z, dist2(q.x, q.y)) * 57.29578f : 0);
        if (s->knock && h < 0.3f && fabsf(dz) < 0.3f) { press_use(); if (held[K_SPACE]) want[K_SPACE] = 0; } /* a hatch takes its time: he asks for it on the way */
        const float most = 0.9f, k = h > 0.01f ? (h * 1.6f < most ? 1.6f : most / h) : 0; /* the speed he wants, against the one he has */
        const float ex = dx * k - me->physicsParams.vel.x, ey = dy * k - me->physicsParams.vel.y;
        if (hypotf(ex, ey) > 0.07f) walk_toward(atan2f(-ex, ey) * 57.29578f, 1);
        if (onGround && dz > 0.12f && (now / 150) % 2 && s->low != 3) key(K_X);
        if (!onGround && me->physicsParams.flags & SITH_PF_FLY) { const float vz = me->physicsParams.vel.z; if (dz > 0.03f + (vz > 0 ? vz * 0.2f : 0)) key(K_X); else if (dz < -0.03f + (vz < 0 ? vz * 0.2f : 0)) key(K_C); }
        break;
    }
    case V_HANDS: /* the weapon put away */
        moveNote = "until"; fighting = 1;
        use_weapon(SITHBIN_FISTS);
        if (s->until.type ? cond_met(&s->until) : weapon_now() == SITHBIN_FISTS) advance();
        break;
    case V_WEAR: { /* something from the pockets */
        static uint32_t at;
        if (s->until.type ? cond_met(&s->until) : stepUses > 0) { advance(); break; }
        const int k = sithInventory_GetCurrentItem(me) == s->a ? K_ENTER : K_RBRACKET;
        if (now - at < 250 || (k == K_ENTER && stepUses && now - at < 3000)) break;
        key(k);
        if (held[k]) { want[k] = 0; at = now; if (k == K_ENTER) { ++stepUses; logline("uses item %d", s->a); } }
        break;
    }
    case V_JUMPTO: { /* a hand-placed running jump from here toward a point: after so many seconds, or this far from there */
        float h = yaw_to(s->x, s->y);
        if (!stepArrived && across(s)) { advance(); break; }
        if (!stepArrived) { if (look(h, 0) < 1) { stepArrived = 1; stepUsedAt = now; } break; }
        key(K_W); key(K_SHIFT); look(h, 0);
        if (s->hop > 0) {
            busyMoving = 1;
            if (stepArrived == 1 && dist2(s->x, s->y) < s->hop) { key(K_X); if (!onGround) { stepArrived = 2; stepUsedAt = now; logline("jumps from %.2f %.2f %.2f at %.2f", me->position.x, me->position.y, me->position.z, speed2d); } }
            if (stepArrived == 2 && now - stepUsedAt > 250 && onGround) advance();
            break;
        }
        if (now - stepUsedAt > (uint32_t)(s->limit * 1000)) key(K_X);
        if (now - stepUsedAt > 600 && onGround) advance();
        break;
    }
    case V_DASH: /* straight over a floor that is on the move */
        moveNote = "dash"; fighting = 0;
        if (s->low) { /* crawling along walls: as far as it goes */
            static uint32_t heldAt;
            if (!stepArrived || speed2d > 0.05f) { stepArrived = 1; heldAt = now; }
            if (s->low < 2 || now / 450 % 2) key(K_C); /* a hole too low to stand in and too high to crawl through: down and up again until he slips in */
            if (dist2(s->x, s->y) < 0.04f || (now - heldAt > (s->low < 2 ? 300u : 6000u) && age > 500)) { advance(); break; }
            if (look(yaw_to(s->x, s->y), 0) < 12) key(K_W);
            break;
        }
        if ((dist2(s->x, s->y) < 0.15f && fabsf(me->position.z - s->z) < 0.3f) || (lifted() && me->position.z > s->z)) { advance(); break; }
        steer(s->x, s->y, 1);
        { /* something in the way: under it first (the lintel of a half open door), then over it (a lip) */
            static uint32_t freeAt, duckTill;
            static int ducked;
            if (!stepArrived) { stepArrived = 1; freeAt = now; duckTill = now; ducked = 0; }
            if (!onGround || speed2d > 0.45f || age < 300) { if ((int32_t)(now - freeAt) > 0) freeAt = now; }
            else if ((int32_t)(now - freeAt) > 80) {
                if (!ducked) { ducked = 1; duckTill = now + 700; freeAt = duckTill; }
                else { key(K_X); if (held[K_X]) { want[K_X] = 0; ducked = 0; freeAt = now + 500; } }
            }
            if ((int32_t)(duckTill - now) > 0) key(K_C);
        }
        if (age > (s->limit > 0 ? s->limit : 8) * 1000) rebase("held up");
        break;
    case V_LEAP: { /* off an edge at a measured pace, and steered on the way down */
        const float pace = s->r > 0 ? s->r : 0.82f, left = dist2(s->x, s->y);
        moveNote = "leap"; busyMoving = 1; fighting = 0;
        if (!onGround) stepArrived = 1; /* off the floor since: wherever he comes down around there is fine */
        else if (s->on >= 0 && stepArrived) { /* unless it is to be on one thing and no other */
            const int near = fabsf(me->position.z - s->z) < 0.03f && left < 0.12f; /* on its edge */
            if (near || ((me->attach_flags & (SITH_ATTACH_THING | SITH_ATTACH_THINGFACE)) && me->attachedThing == &W->aThings[s->on])) { busyMoving = 0; advance(); break; }
            busyMoving = 0;
            int k = stepIdx - 1;
            logline("comes down beside it, at %.2f %.2f %.2f", me->position.x, me->position.y, me->position.z);
            while (k > 0 && steps[k].verb == V_LEAP && !((me->attach_flags & (SITH_ATTACH_THING | SITH_ATTACH_THINGFACE)) && steps[k].on >= 0 && me->attachedThing == &W->aThings[steps[k].on])) --k;
            set_step(steps[k].verb == V_LEAP ? k + 1 : k); break; /* from where he still stands, or from the ground */
        }
        if (onGround && fabsf(me->position.z - s->z) < (Main_bMotsCompat && (s->hop > 0 || !stepArrived) ? 0.07f : 0.25f) && left < (standing && can_move(standing) ? 0.16f : stepArrived ? 0.35f : 0.1f) && (age > 300 || left < 0.1f)) { busyMoving = 0; advance(); break; }
        if (s->low && stepArrived && onGround && left < 1 && me->position.z < s->z + 0.25f) { busyMoving = 0; advance(); break; } /* down is down */
        if (age > (s->limit > 0 ? s->limit : 8) * 1000) { busyMoving = 0; rebase("held up"); break; }
        if (look(yaw_to(s->x, s->y), 0) > 4 && onGround && speed2d < 0.2f) break;
        if (!onGround) { air_steer(s->x, s->y, s->z - nav.standHeight, NULL); break; }
        if (pace > 0.55f || speed2d < pace) key(K_W); /* slower than a walk: in little pushes */
        if (speed2d < pace && pace > 0.55f) key(K_SHIFT);
        if (s->hop > 0 && left <= s->hop) key(K_X);
        break;
    }
    case V_MOUNT:
        if (mount(s) == 1) { busyMoving = 0; advance(); break; }
        if (hopGo && now - hopAt > 5000) { hopGo = 0; rebase("missed it"); }
        else if (!hopGo && onGround && age > 1000 && dist2(s->x, s->y) > (s->r > 0 ? s->r : 0.3f) + 0.5f) rebase("not there any more"); /* fell off, or the belt took him along */
        else if (!hopGo && age > (s->limit > 0 ? s->limit * 1000 : 60000)) rebase("nothing came");
        break;
    case V_STAY: {
        moveNote = "ride"; busyMoving = 0;
        if (cond_met(&s->until)) { advance(); break; }
        if (!standing || !can_move(standing)) { if (onGround && age > 700) rebase("came off"); break; }
        settle(standing->position.x, standing->position.y, 0.05f);
        if (s->limit > 0 && age > s->limit * 1000) advance();
        break;
    }
    case V_DISMOUNT:
        if (dismount(s) == 1) { busyMoving = 0; if (dist2(s->x, s->y) < 0.7f && fabsf(me->position.z - s->z) < 0.4f) advance(); else rebase("landed elsewhere"); }
        else if (age > 6000) { hopGo = 0; busyMoving = 0; rebase("could not get off"); }
        break;
    case V_CROSS: {
        int r = cross(s);
        if (r == 1) advance(); else if (r < 0) rebase("fell short");
        else if (!hopGo && age > (s->limit > 0 ? s->limit * 1000 : 60000)) rebase("nothing came");
        break;
    }
    case V_PRESS: key(s->a); if (age > 200) advance(); break;
    case V_RESPAWN: /* no way back from where he is: rejoin the other player the way any player would */
        if (!s->b) { s->b = 1; s->a = mine->deaths; }
        if (!mate || !other->alive || mine->deaths != s->a) { if (mine->deaths != s->a) s->a = -1; advance(); } /* once only */
        else { if (!quitting) { logline("nothing more to do here, rejoining the other player"); quitting = now; } escaping(); }
        break;
    case V_END: at_the_end(); break;
    default: advance();
    }
}

/* ---- screens between levels ---- */

/* Mysteries of the Sith: what to buy with the stars won on the way, on the screen that asks
   between two levels. Jump comes first: a higher jump is another way round. */
static const struct { int bin, upto; float x, y; } POWERS_TO_BUY[] = { /* and where its button is */
    {SITHBIN_F_JUMP, 3, 0.25f, 0.275f}, {SITHBIN_F_PULL, 2, 0.484f, 0.275f}, {SITHBIN_F_JUMP, 4, 0.25f, 0.275f},
    {SITHBIN_F_PULL, 4, 0.484f, 0.275f}, {SITHBIN_F_PERSUASION, 1, 0.72f, 0.275f}, /* the guardian of the swamp asks for that one */
    {SITHBIN_F_HEALING, 4, 0.72f, 0.3375f}, {SITHBIN_F_SEEING, 4, 0.25f, 0.4f},
};
static int power_to_buy(void)
{
    if (!Main_bMotsCompat || sithPlayer_GetInvItemAmount(SITHBIN_SPEND_STARS) < 1) return -1;
    for (unsigned i = 0; i < sizeof(POWERS_TO_BUY) / sizeof(POWERS_TO_BUY[0]); ++i)
        if (sithPlayer_GetInvItemAmount(POWERS_TO_BUY[i].bin) < POWERS_TO_BUY[i].upto && (jkPlayer_playerInfos[playerThingIdx].aItems[POWERS_TO_BUY[i].bin].state & SITHINVENTORY_ITEM_FOUND)) return i;
    return -1;
}

static void run_menus(void)
{
    static uint32_t at; static int phase, lastGui = -1, lastMenu = -1, missed;
    uint32_t t = SDL_GetTicks();
    int gui = jkSmack_currentGuiState, menu = jkGuiRend_IsMenuActive();
    if (gui != lastGui || menu != lastMenu) { logline("screen gui %d menu %d", gui, menu); lastGui = gui; lastMenu = menu; at = t; phase = 0; missed = 0; }
    if (phase == 1) { if (t - at > 120) { stdAgent_PilotKey(K_ENTER, 0); stdAgent_PilotKey(K_ESC, 0); phase = 0; at = t; } return; }
    if (phase == 2) { if (t - at > 120) { stdAgent_PilotButton(1, 0); phase = 0; at = t; } return; }
    if (t - at < 1200) return;
    int k = menu ? K_ENTER : K_ESC;
    if (gui == 5 && !menu) return;
    jkCoopVoteState vote; jkCoop_GetVoteState(&vote);
    if (menu && vote.active && !vote.resolved) { /* the light side or the dark: the pointer onto the button for it, and a click */
        static int looked;
        const char* side = getenv("OPENJKDF2_PILOT_SIDE"); /* "dark", or "dark light": the host's vote and the client's */
        if (side && role && strchr(side, ' ')) side = strchr(side, ' ') + 1;
        const int dark = side && !strncmp(side, "dark", 4);
        if (vote.localVote == (dark ? JK_COOP_VOTE_DARK : JK_COOP_VOTE_LIGHT)) return;
        if (jkGuiRend_GetHoveredId() == (dark ? 46 : 45)) { logline("votes for the %s side", dark ? "dark" : "light"); stdAgent_PilotButton(1, 1); journal("button", 1, 1); phase = 2; at = t; return; }
        stdAgent_PilotPoint(looked ? (looked % 9 + 1) / 10.0f : dark ? 0.266f : 0.734f, looked ? (looked / 9 % 9 + 1) / 10.0f : 0.62f);
        journal("point", looked, 0); ++looked; at = t - 1000;
        return;
    }
    const int buy = menu ? power_to_buy() : -1;
    if (buy >= 0 && missed < 3) {
        if (jkGuiRend_GetHoveredId() == POWERS_TO_BUY[buy].bin) {
            logline("buys power %d, level %.0f, with %.0f stars", POWERS_TO_BUY[buy].bin, sithPlayer_GetInvItemAmount(POWERS_TO_BUY[buy].bin) + 1, sithPlayer_GetInvItemAmount(SITHBIN_SPEND_STARS));
            stdAgent_PilotButton(1, 1); journal("button", 1, 1); phase = 2; at = t; missed = 0; return;
        }
        stdAgent_PilotPoint(POWERS_TO_BUY[buy].x + 0.012f * missed, POWERS_TO_BUY[buy].y + 0.012f * missed);
        journal("point", buy, 0); ++missed; at = t - 1000;
        return;
    }
    stdAgent_PilotKey(k, 1); journal("menu", k, 1);
    phase = 1; at = t; missed = 0;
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

/* For working on one stretch of a map: OPENJKDF2_PILOT_START="step x y z
   [uSURFACE] [iBIN=N] [wSECONDS]" begins there with those switches used, items
   held and time given for things to move. It
   says so in the log, so such a run can never pass for a playthrough. */
static uint32_t testUseAt; static char testRest[200];
static void test_start(void)
{
    static int done;
    const char* t = getenv("OPENJKDF2_PILOT_START");
    float x, y, z; int step, n = 0;
    if (!t || done || sscanf(t, "%d %f %f %f%n", &step, &x, &y, &z, &n) != 4) return;
    done = 1;
    logline("TEST START at step %d. This is not a playthrough.", step);
    rdVector3 q = {x, y, z}; SithSector* s = sithSector_FindSectorAtPos(W, &q);
    if (s) {
        sithThing_DetachThing(me);
        me->position = q; sithThing_SetSector(me, s, 0);
        sithPhysics_ResetThingMovement(me); sithPhysics_FindFloor(me, 1);
    } else logline("TEST START: no room there, so where the level put him");
    snprintf(testRest, sizeof(testRest), "%s", t + n);
    set_step(step);
}
static int test_switches(void)
{
    static int testLevel = -1;
    if (!testRest[0]) return now < testUseAt;
    if (testLevel == levelsSeen) return 0;
    if (!testUseAt) { testUseAt = now + 500; return 1; }
    if (now < testUseAt) return 1;
    testUseAt = now + 700;
    char* p = testRest; while (*p == ' ') ++p;
    char* e = p; while (*e && *e != ' ') ++e;
    if (*p == 'u') { sithCog_SurfaceSendMessage(&W->surfaces[atoi(p + 1)], me, SITH_MESSAGE_ACTIVATE); logline("TEST use %d", atoi(p + 1)); }
    else if (*p == 'i') { int b = 0; float v = 0; sscanf(p + 1, "%d=%f", &b, &v); sithInventory_SetInventory(me, b, v); sithInventory_SetInventoryAvailable(me, b, v > 0); sithInventory_SetCarries(me, b, v > 0); logline("TEST item %d = %.0f", b, v); }
    else if (*p == 'w') testUseAt = now + (uint32_t)(atof(p + 1) * 1000);
    else if (*p == 'h') { me->actorParams.health = (float)atof(p + 1); logline("TEST health %.0f", me->actorParams.health); }
    else if (*p == 'l') { logline("TEST the level is lost"); if (!role) jkCoop_OnEndLevel(0); testLevel = levelsSeen; } /* what follows is for the next one */
    memmove(testRest, e, strlen(e) + 1);
    if (!testRest[0]) { forget_path(); stepSince = now; }
    return 1;
}

/* Rooms, things and surfaces are remembered by number, and the next level gives the
   same numbers to others: a room that had a draught on one level would be waited for
   on the next one, for ever. */
static void forget_level(void)
{
    memset(gust, 0, sizeof(gust)); memset(post, 0, sizeof(post)); memset(noBoard, 0, sizeof(noBoard));
    memset(doorUse, 0, sizeof(doorUse)); memset(doorTries, 0, sizeof(doorTries)); blockedDoor = -1;
    memset(overGaveUp, 0, sizeof(overGaveUp)); overMover = -1;
    memset(moverId, 0, sizeof(moverId));
    shotFor = -1; numAims = numHits = 0; scanAt = 0; shutBehind.type = 0;
    if (dud) memset(dud, 0, dudCap * sizeof(*dud));
    forget_path();
}

static int begin_level(void)
{
    snprintf(levelName, sizeof(levelName), "%s", W->map_jkl_fname);
    char* dot = strrchr(levelName, '.');
    if (dot) *dot = 0;
    for (char* c = levelName; *c; ++c) if (*c >= 'A' && *c <= 'Z') *c += 32;
    numThingsAtLoad = W->numThingsLoaded;
    free(signAtLoad); signAtLoad = calloc(numThingsAtLoad + 1, sizeof(*signAtLoad));
    for (int i = 0; i < numThingsAtLoad; ++i) signAtLoad[i] = W->aThings[i].signature;
    ++levelsSeen; forget_level();
    logline("level %s things %d difficulty %d", levelName, W->numThingsLoaded, jkCoop_GetDifficulty());
    free(avoidSec); avoidSec = calloc(W->numSectors + 1, 1);
    free(hurtSec); hurtSec = calloc(W->numSectors + 1, 1);
    free(locked); locked = calloc(W->numThingsLoaded + 1, 1);
    free(lockedAt); lockedAt = calloc(W->numThingsLoaded + 1, sizeof(*lockedAt));
    memset(ignoreUntil, 0, sizeof(ignoreUntil)); memset(errandSkip, 0, sizeof(errandSkip)); errand = -1; errandAt = 0;
    memset(oddSince, 0, sizeof(oddSince)); memset(oddTold, 0, sizeof(oddTold));
    memset(callDead, 0, sizeof(callDead)); rideLink = -1; memset(manualLift, 0, sizeof(manualLift)); rushing = quiet = 0;
    detour = -1; leaving = 0; escapes = escapesAtMove = 0; quitting = 0; escapeUntil = 0;
    foe = -1; grantAt = 0; stuckSince = now; inTheWay = -1;
    int ok = load_nav(levelName);
    if (ok) { free(linkFails); linkFails = calloc(nav.numLinks + 1, 1); free(belt); belt = calloc(nav.numNodes + 1, 1); beltAt = 0; free(linkShut); linkShut = calloc(nav.numLinks + 1, sizeof(*linkShut)); free(linkBarred); linkBarred = calloc(nav.numLinks + 1, 1); free(blockUntil); blockUntil = calloc(nav.numNodes + 1, sizeof(*blockUntil)); }
    memset(locks, 0, sizeof(locks)); memset(stoppedAt, 0, sizeof(stoppedAt)); memset(stayedAt, 0, sizeof(stayedAt)); memset(runsAlone, 0, sizeof(runsAlone)); memset(wasMoving, 0, sizeof(wasMoving));
    load_plan(levelName);
    int hash = 0;
    for (char* c = levelName; *c; ++c) hash = hash * 31 + *c;
    mine->level = hash; mine->atSync = 0;
    bestStep = hisBest = goneBack = 0; bestAt = hisAt = now; bestDeaths = mine->deaths;
    set_step(0);
    if (ok) test_start();
    return ok;
}

static void play(void)
{
    static SithWorld* lastWorld; static char lastName[64]; static uint32_t deadAt, lastBeat, lastNow, beganAt; static int dead, ready;
    if (!logFile) { if (!sithNet_isMulti) return; open_files(); }
    const int inWorld = jkMain_bLevelActive && sithWorld_g_pCurrentWorld && sithWorld_bLoaded && sithPlayer_g_pLocalPlayerThing && sithPlayer_g_pLocalPlayerThing->sector && !(g_submodeFlags & 8u);
    if (!inWorld || jkGuiRend_IsMenuActive() || jkSmack_currentGuiState != 5) {
        if (!inWorld) { lastWorld = NULL; ready = 0; if (shared) { mine->level = 0; mine->atSync = 0; } } /* or a level that begins again would take his step from before for the one he is at */
        memset(want, 0, sizeof(want)); push_inputs();
        run_menus();
        return;
    }
    W = sithWorld_g_pCurrentWorld; me = sithPlayer_g_pLocalPlayerThing;
    if (W != lastWorld || strcmp(lastName, W->map_jkl_fname) || sithTime_g_msecGameTime + clockBase < now) clockBase = now + 1000 - sithTime_g_msecGameTime; /* or "until" times from the last level would hold for minutes */
    now = sithTime_g_msecGameTime + clockBase;
    if (W != lastWorld || strcmp(lastName, W->map_jkl_fname)) {
        lastWorld = W; snprintf(lastName, sizeof(lastName), "%s", W->map_jkl_fname);
        ready = begin_level(); dead = 0; beganAt = now;
        jkPlayer_fpslimit = 60;
    }
    if (now == lastNow) return; /* no new game frame since the last look */
    if (getenv("OPENJKDF2_PILOT_TRACE")) {
        static uint32_t since; static int n, hist[8]; static uint64_t wall0;
        const uint32_t dt = now - lastNow; int b = dt <= 17 ? 0 : dt <= 25 ? 1 : dt <= 40 ? 2 : dt <= 60 ? 3 : dt <= 100 ? 4 : dt <= 160 ? 5 : dt <= 250 ? 6 : 7;
        if (dt < 5000) { ++n; ++hist[b]; }
        if (now - since > 10000) { logline("frames %d: <=17 %d <=25 %d <=40 %d <=60 %d <=100 %d <=160 %d <=250 %d more %d; ticks %llu", n, hist[0], hist[1], hist[2], hist[3], hist[4], hist[5], hist[6], hist[7], (unsigned long long)(SDL_GetTicks() - wall0)); wall0 = SDL_GetTicks(); n = 0; memset(hist, 0, sizeof(hist)); since = now; }
    }
    lastNow = now;
    if (now - beganAt < 600) { memset(want, 0, sizeof(want)); push_inputs(); return; } /* the first frames are long ones: no key held through them */
    pilot_bind();
    find_mate();
    rdVector3 pyr; rdMatrix_ExtractAngles34(&me->orient, &pyr);
    yaw = pyr.y; pitch = me->actorParams.headPYR.x;
    speed2d = hypotf(me->physicsParams.vel.x, me->physicsParams.vel.y);
    follow_turn();
    onGround = me->attach_flags != 0;
    standing = (me->attach_flags & (SITH_ATTACH_THING | SITH_ATTACH_THINGFACE)) ? me->attachedThing : NULL;
    if (standing && carrierOf[thing_id(standing) & 4095] && !spawned(thing_id(standing))) standing = &W->aThings[carrierOf[thing_id(standing) & 4095] - 1];
    if (standing && can_move(standing) && thing_id(standing) < numThingsAtLoad && lift_runs(thing_id(standing))) { mine->lift = thing_id(standing) + 1; mine->aboard = 1; liftAt = now; }
    else { mine->aboard = 0; if (now - liftAt > 300) mine->lift = 0; }
    ++mine->beat;
    mine->alive = alive(me); mine->x = me->position.x; mine->y = me->position.y; mine->z = me->position.z;
    if (!alive(me)) {
        if (!dead) { dead = 1; deadAt = now; ++mine->deaths; forget_path(); logline("died at %.2f %.2f %.2f sector %d step %d", me->position.x, me->position.y, me->position.z, (int)(me->sector - W->aSectors), stepIdx); }
        /* Fire asks for a respawn, as it does for anyone. */
        if (now - deadAt > 2600 && (now / 250) % 3 == 0) key(K_CTRL);
        push_inputs();
        return;
    }
    if (dead) { dead = 0; quitting = 0; escapesAtMove = escapes; stuckAt = me->position; stuckSince = now; logline("respawned at %.2f %.2f %.2f sector %d", me->position.x, me->position.y, me->position.z, (int)(me->sector - W->aSectors)); if (ready) rebase("respawn"); }
    { /* A scene, or something that has hold of him: nothing he presses does anything until it lets go. */
        static uint32_t heldSince, toldAt; static int was;
        const int grip = me->actorParams.flags & (SITH_AF_CONTROLSDISABLED | SITH_AF_COMBO_FREEZE);
        if (grip && !was) { heldSince = toldAt = now; logline("held in place at %.2f %.2f %.2f sector %d, flags %x", me->position.x, me->position.y, me->position.z, (int)(me->sector - W->aSectors), me->actorParams.flags); }
        else if (!grip && was) logline("free again after %.1f s", (now - heldSince) * 0.001f);
        else if (grip && now - toldAt > 30000) { toldAt = now; logline("still held after %.0f s, flags %x", (now - heldSince) * 0.001f, me->actorParams.flags); }
        was = grip;
        if (grip) { stuckAt = me->position; stuckSince = now; }
    }
    if (ready) {
        allowance();
        if (test_switches()) { push_inputs(); return; }
        compare_views();
        track_movers();
        watch_wind();
        watch_lifts(numThingsAtLoad);
        note_wounds();
        use_bacta();
        use_healing();
        /* Eyes on the landing, not on a target, in the middle of a jump. */
        int hold = 0;
        look_for_mines();
        if (linkState >= 2 || busyMoving || (gusty(me->sector - W->aSectors) && current(me->sector - W->aSectors) < 0.6f)) fighting = 0; else { hold = combat(); if (!hold) hold = clear_mines(); }
        if (linkState >= 2 || busyMoving || (standing && standing->moveType == SITH_MT_PATH && mover_moving(standing) && !hold)) hold = 0;
        if (hold && !(me->sector->flags & SITH_SECTOR_UNDERWATER)) { stuckAt = me->position; stuckSince = now; moveNote = "fight"; }
        else {
            look_back();
            run_plan();
            share_way();
            if (shutBehind.type && !quitting && mate && other->alive && other->level == mine->level && other->step > stepIdx && dist3(&mate->position, &me->position) > 1.5f && cond_met(&shutBehind)) {
                logline("the way is shut behind the other: rejoining him"); shutBehind.type = 0; quitting = now;
            }
            { /* Up against something too high to step on, on his way to where a jump begins: a hop, and if that is no use, away from there. */
                static rdVector3 pushAt; static uint32_t pushSince; static int hops;
                if (!onGround || !want[K_W] || linkState != 1 || dist3(&pushAt, &me->position) > 0.04f) { if (dist3(&pushAt, &me->position) > 0.2f) hops = 0; pushAt = me->position; pushSince = now; }
                else if (now - pushSince > 1200) {
                    pushSince = now;
                    if (++hops % 4) key(K_X); else start_escape();
                }
            }
            { /* Whatever holds him, and whatever he has tried: on the same spot for long though he wants to be elsewhere. */
                static const char* const WAITS[] = {"wait", "until", "sync", "ride", "follow", "wait lift", "after you", "end", "hop", "swim", "aside", "air", NULL};
                static rdVector3 longAt; static uint32_t longSince; int waits = stepArrived || foe >= 0 || quitting != 0 || (me->actorParams.flags & (SITH_AF_CONTROLSDISABLED | SITH_AF_COMBO_FREEZE)) != 0;
                for (int i = 0; WAITS[i]; ++i) waits |= !strcmp(moveNote, WAITS[i]);
                if (waits || dist3(&longAt, &me->position) > 0.15f) { longAt = me->position; longSince = now; }
                else if (now - longSince > 40000) { longSince = now; quitting = now; logline("nothing helps at %.2f %.2f %.2f sector %d (%s): starting over from a respawn", me->position.x, me->position.y, me->position.z, (int)(me->sector - W->aSectors), moveNote); }
            }
            if (strcmp(moveNote, "wait") && strcmp(moveNote, "until") && strcmp(moveNote, "sync") && strcmp(moveNote, "ride") && strcmp(moveNote, "follow") && strcmp(moveNote, "wait lift") && strcmp(moveNote, "after you") && strcmp(moveNote, "end") && strcmp(moveNote, "hop") && strcmp(moveNote, "door") && strcmp(moveNote, "aside") && !stepArrived && !linkState) unstick();
            else { stuckAt = me->position; stuckSince = now; }
            keep_place();
        }
    }
    /* Whatever he was about to do: not over an edge by accident. */
    if (alive(me) && ready && onGround && speed2d > 0.3f && !linkState && exitLink < 0 && squeezeLink < 0 && !busyMoving && (!strcmp(moveNote, "fight") || !strcmp(moveNote, "until") || !strcmp(moveNote, "wait") || !strcmp(moveNote, "sync") || !strcmp(moveNote, "switch") || !strcmp(moveNote, "wait lift") || !strcmp(moveNote, "after you") || (!strcmp(moveNote, "walk") && (rushing || fighting || narrow)))) {
        const float reach = !strcmp(moveNote, "walk") ? speed2d * speed2d * 0.125f + speed2d * 0.05f + 0.04f : speed2d * 0.26f + 0.02f; /* on his way only at the last moment: as far as he slides with the brakes on */
        const rdVector3* v = &me->physicsParams.vel; const rdVector3 d = {v->x / speed2d, v->y / speed2d, 0};
        if (pilot_walk_drops(&me->position, me->sector, me->position.x + d.x * reach, me->position.y + d.y * reach)) brake();
    }
    static int tracing = -1; static uint32_t traceAt;
    if (tracing < 0) tracing = getenv("OPENJKDF2_PILOT_TRACE") ? atoi(getenv("OPENJKDF2_PILOT_TRACE")) : 0;
    if (tracing && (narrow || linkState || exitLink >= 0 || tracing > 2) && now - traceAt > (tracing == 2 ? 0 : 70) && (pathN || tracing > 2)) {
        traceAt = now;
        char ks[12]; int kn = 0;
        if (want[K_W]) ks[kn++] = 'W'; if (want[K_A]) ks[kn++] = 'A'; if (want[K_S]) ks[kn++] = 'S'; if (want[K_D]) ks[kn++] = 'D'; if (want[K_X]) ks[kn++] = 'X'; if (want[K_C]) ks[kn++] = 'C'; if (want[K_SHIFT]) ks[kn++] = 'r'; if (want[K_CAPS]) ks[kn++] = 's';
        ks[kn] = 0;
        const PilotNode* q = pathN ? &nodes[path[pathAt < pathN ? pathAt : pathN - 1]] : &nodes[0];
        logline("~ %.3f %.3f %.3f v %.2f %.2f %.2f yaw %.0f/%.0f %s keys %s path %d node %.2f %.2f %.2f link %d fight %d on %.2f%s", me->position.x, me->position.y, me->position.z, me->physicsParams.vel.x, me->physicsParams.vel.y, me->physicsParams.vel.z, yaw, pitch, moveNote, ks, pathAt, q->p.x, q->p.y, q->p.z, linkState, fighting, me->attach_flags & SITH_ATTACH_SURFACE && me->attachedSurface ? me->attachedSurface->surfaceInfo.face.normal.z : me->attach_flags ? 1.0 : 0.0, me->physicsParams.flags & SITH_PF_ONWATERSURFACE ? " surface" : "");
        if (tracing > 3) logline("  acc %.2f %.2f %.2f thrust %.2f + %.2f flags %x af %x up %.2f %.2f %.2f mass %.0f drag %.2f h %.3f dt %.5f", me->physicsParams.acceleration.x, me->physicsParams.acceleration.y, me->physicsParams.acceleration.z, me->actorParams.maxThrust, me->actorParams.extraSpeed, me->physicsParams.flags, me->actorParams.flags, me->orient.uvec.x, me->orient.uvec.y, me->orient.uvec.z, me->physicsParams.mass, me->physicsParams.surfDrag, me->physicsParams.height, sithTime_g_frameTimeFlex);
    }
    push_inputs();
    if (now - lastBeat > 2000) {
        lastBeat = now;
        char ks[24]; int kn = 0;
        static const struct { int k; char c; } KN[] = {{K_W, 'W'}, {K_A, 'A'}, {K_S, 'S'}, {K_D, 'D'}, {K_X, 'X'}, {K_C, 'C'}, {K_SHIFT, 'r'}, {K_CAPS, 's'}, {K_SPACE, 'U'}};
        for (unsigned i = 0; i < sizeof(KN) / sizeof(KN[0]); ++i) if (held[KN[i].k]) ks[kn++] = KN[i].c;
        if (heldFire) ks[kn++] = '0' + heldFire;
        ks[kn] = 0;
        logline("at %.2f %.2f %.2f sec %d hp %.0f step %d %s path %d/%d foe %d mate %d hp %.0f fl %x v %.2f yaw %.0f keys %s", me->position.x, me->position.y, me->position.z, (int)(me->sector - W->aSectors), me->actorParams.health, stepIdx, moveNote, pathAt, pathN, foe, mate ? (int)(mate->sector ? mate->sector - W->aSectors : -1) : -2, mate ? mate->actorParams.health : 0, mate ? mate->flags : 0, speed2d, yaw, ks);
        if (Main_bMotsCompat && have(SITHBIN_FORCEMANA) > 0 && ++powerTold % 5 == 0) logline("Force energy %.0f", have(SITHBIN_FORCEMANA));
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
