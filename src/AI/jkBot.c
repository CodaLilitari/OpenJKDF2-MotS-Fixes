/*
 * Ordinary-client multiplayer bot input driver, reconstructed October 2026.
 * Copyright (C) OpenJKDF2 contributors.
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose without fee is hereby granted.
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION
 * OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN
 * CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 *
 * Reads the local client world and produces normal movement, weapon-selection,
 * primary-fire, jump and activate inputs. Physics, COGs, pickups, ammunition,
 * combat, networking and respawn remain the original game's responsibility.
 */
#include "AI/jkBot.h"
#include "AI/jkBotMots.h"
#include "AI/jkBotSbx.h"
#include "AI/jkBotLoadout.h"
#include "AI/jkBotBrainModel.h"
#include "Engine/sithCollision.h"
#include "Engine/sithIntersect.h"
#include "Gameplay/sithInventory.h"
#include "Gameplay/sithPlayer.h"
#include "World/sithWorld.h"
#include "World/sithSector.h"
#include "World/sithSoundClass.h"
#include "World/sithSurface.h"
#include "World/jkPlayer.h"
#include "World/sithTemplate.h"
#include "Gameplay/sithTime.h"
#include "AI/jkBotBehavior.h"
#include "globals.h"
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define BOT_NODES 8192
/* Ordinary edges keep their old cap; two more slots are reserved for running jumps. */
#define BOT_PLAIN_EDGES 22
#define BOT_EDGES 24
#define BOT_RUNJUMPS 384
#define BOT_CANDIDATES 48
#define BOT_PATH 256
#define BOT_FOOT_HEIGHT 0.120114f
#define BOT_STEP_UP 0.25f
#define BOT_MAX_DROP 1.70f
#define BOT_DEG 57.295779513f
#define BOT_CONFINE_SAMPLES 24
/* Stock strafe thrust is 0.7 of forward thrust; both keys together push
   hardest when the body is turned atan(0.7) away from the direction moved. */
/* Typical swimming speed in units per second, measured in live matches;
   used only to judge whether a swim fits in one breath. */
/* Measured swimming rates: sinking is slow, a held ascent quicker, level fastest. */
#define BOT_SWIM_DOWN 0.27f
#define BOT_SWIM_UP 0.45f
#define BOT_SWIM_LEVEL 0.55f
#define BOT_SWIM_PITCHED 0.60f
#define BOT_FAILED_CROSSINGS 8
#define BOT_STRAFE_GAIN 0.7f
#define BOT_DIAGONAL_ANGLE 0.6107260f
#define BOT_DIAGONAL_GAIN 1.2206556f

typedef struct BotEdge { int to; flex_t cost; uint16_t drop, c3Doors; } BotEdge;
typedef struct BotNode {
    rdVector3 pos;
    SithSector *sector;
    int item, nEdges;
    BotEdge edges[BOT_EDGES];
    flex_t visited, avoidUntil;
} BotNode;

static struct {
    int enabled, joined;
    int sabersOnly, fistsPeace, forceEnabled, competitiveForce, elite, traceForce, fairPerception;
    flex_t nextForceTrace, nextSpeedProbe, nextFireTrace;
    int tracedFireMode;
    char behaviorFile[4096];
    flex_t nextBehavior, frameDt, frameSmooth, physicsStep, forceThreatUntil, forceStart, forceUntil, nextForce, grippedUntil, nextGripLog;
    int forceBin, forceTarget, forceCancel, forceEffectBin, forceEffectTarget, forceAvoid, forceJumpTap, forceJumpTrade;
    struct { uint32_t idx, netId, guid, signature; } gripTarget;
    flex_t gripHoldStart, gripSuperNext;
    int gripSuperHold;
    int blindCheckSlot, wasBlind; flex_t blindCheckAt;
    int forceDmgCheckSlot; flex_t forceDmgCheckAt, forceDmgCheckHp;
    int throwPlannedCrates, throwCheckSlot, throwCheckKills, throwCheckSuicides, throwCheckCrates;
    flex_t throwPlannedMass, throwCheckAt, throwCheckHp, throwCheckMana, nextThrowAt;
    unsigned char enemyWasAlive[JKPLAYER_NUM_INFOS];
    flex_t enemyDeadAt[JKPLAYER_NUM_INFOS], enemySpawnedAt[JKPLAYER_NUM_INFOS];
    flex_t fragOverwatchUntil;
    int lastKillCount;
    int cbtDuckActive, edgeBrakeTicks;
    flex_t cbtDuckHoldUntil, peekDuckUntil, duckDodgeUntil, nextDuckDodge, nextEdgeBrake;
    flex_t saberSwingAt, saberSnapNext;
    int saberSwingHeavy, saberSwingDir, saberSwingSnapped, saberWantThrust;
    flex_t disarmStealUntil, disarmedUntil;
    unsigned prevHeavyMask;
    flex_t muzzleBlockSince, muzzleBlockAt;
    int muzzleBlockWeapon;
    flex_t kiteAirUntil, nextKiteJump, nextSplashHop, splashHopUntil;
    flex_t nextCornerSplash, nextRailSticky, nextPrefire, nextSaberHop;
    BotPeer peers[JKPLAYER_NUM_INFOS];
    flex_t seenSlotAt[JKPLAYER_NUM_INFOS];
    rdVector3 seenSlotPos[JKPLAYER_NUM_INFOS];
    rdVector3 seenSlotVel[JKPLAYER_NUM_INFOS];
    flex_t lastSawAnyEnemyAt;
    flex_t saberGuardUntil;
    rdVector3 saberGuardPos;
    int saberGuardActive;
    flex_t saberGuardWaitSince, saberReleaseUntil;
    int saberTapTicks;
    char name[32];
    uint32_t random;
    flex_t now, nextLog, nextScan, nextPlan, nextSelect, nextJump, nextUse;
    flex_t reactionUntil, seenAt, deadAt, stuckAt, nextRecovery;
    flex_t previousHealth, hurtUntil;
    flex_t axes[INPUT_FUNC_MAX];
    flex_t rawTurn, rawPitch; /* degrees this frame, through the mouse-look path */
    unsigned char keys[INPUT_FUNC_MAX], previous[INPUT_FUNC_MAX], presses[INPUT_FUNC_MAX];
    SithWorld *world;
    BotNode nodes[BOT_NODES];
    int nNodes, buildNode, graphDone, graphEdges;
    uint32_t targetNetId, targetSignature;
    int targetSlot, targetGuid, goal, route[BOT_PATH], routeCount, routePos;
    int wasDead, recoverySide, followingRoute, routeAim, routeMode, hintWalkActive;
    flex_t hintWalkAt;
    int stalledNode, stalledGoal;
    flex_t routeStallTime;
    rdVector3 seenPos, progressPos;
    int armItem, armNode, armDirect; /* one-based thing and optional approach node */
    flex_t armAt; /* when the current pickup was chosen */
    int speedWhy; /* why the last Speed probe failed (telemetry) */
    uint32_t armGuid, armSignature;
    rdVector3 armPosition;
    BotNode armContact;
    flex_t armNext;
    int armPackProbe, armAnchorProbe;
    /* Trace: the last verdict logged for each recent dropped pack. */
    struct { uint32_t guid; const char *why; } packTrace[8]; int packTraceNext, packNear, packTested;
    flex_t goalSetAt, strafeUntil;
    int strafeSide;
    /* This tick's movement intent; Bot_Move turns it into ordinary inputs. */
    int moveRun, moveBoost;
    flex_t boostedAt;
    struct {
        rdVector3 at[BOT_CONFINE_SAMPLES];
        int count, next, strikes, holding;
        flex_t nextSample, lastStrike, holdReset;
    } confine;
    /* Ways into water that recently cost a wasted dive. */
    struct { SithSector *bank, *water; flex_t until; } crossings[BOT_FAILED_CROSSINGS];
    int entryFrom, entryTo, airReturn; /* one-based route nodes of the last entry */
    int crossing; flex_t crossingAt;   /* the current swim was judged to reach another bank */
    flex_t dodgeBy; int dodges;        /* an explosive shot is due to arrive at this time */
    int slipNode, wasDrySupported;     /* one-based dry node of the leg that slipped into water */
    /* Force Pull on an item: one-based thing; phase 1 aim, 2 hold, 3 catch. */
    int pullItem, pullPhase, pullItemLast; uint32_t pullItemGuid;
    flex_t pullPhaseUntil, nextItemPull, pullItemLastUntil; rdVector3 pullItemPos;
    /* A pull on a player: did the gun leave the target's hands? */
    int pullCheckSlot, pullCheckWeapon; flex_t pullCheckAt;
    /* Seconds since the last BOT_MOVE line, for reading a trial. */
    struct {
        int asked, refused, moved, wasWet;
        flex_t alive, wet, steps, wanted, fast, diagonal, blocked, wetSince, pitched, airFire;
        int uses, conc[2]; flex_t concDist[2], lastPower;
        int pulls, disarms, pullCancels, itemPulls, itemCaught, heavySwitch, mines, hazardNodes, thermals, thermalNoArc, grips, jumpMisses, exitYields, loose;
        flex_t speedNo[6];
        /* always_run: seconds walked, by reason: footing, no floor ahead
           (pit, ledge, water's edge), water ahead, a ledge drop ahead, and
           arriving at a jump, drop or lift leg. */
        flex_t runNo[5], trapNearest, gateWait; int runWhy, braking, lipSteps, trapsSprung, trapEscapes, trapBusy, trapOpen, trapsDisarmed, fieldsOpened, liftCalls, liftSteps, liftHops, deadEndUses, saberHeavy, saberLight; flex_t legAxis, legSquare;
        flex_t thermalHeld, aimError, aimTime, onTarget, wetFire, speedUp;
        flex_t heavy, heavyUnsafe;
        flex_t saberBlockSec, sightUp;
        int saberBlockDraws, trapBaits, sightCasts, saberGuardWaits, saberFlankSwings;
        int superGrips, lightningCasts, blindCasts, protectCasts;
        int railFloorSplash, surfaceSplash, cornerSplash, railSticky;
        int evadeSteps, evadeJumps, kiteJumps, kiteShots, prefires, saberGuardBaits, respawnPreRoutes;
        int fjCeilCapped, fjCeilTrade;
        int throwCasts, throwCrates, throwCancels, throwHits, throwKills;
        int fullHpHealthRoutes, hgAnchorTicks, hgShots, spawnOverwatch, spawnMines, ctfSpawnAvoids;
        int cbtPeeks, cbtDucks, edgeBrakes;
        int saberQuickCombo, saberSnapReach, saberYawSweeps, saberHeavySnaps;
    } tele;
} bot;

/* numThings is the highest used index, not the allocation length. */
static int Bot_ThingCount(void)
{
    SithWorld *world=bot.world;
    if (!world || !world->aThings || world->numThings<0 || world->numThingsLoaded<=0) return 0;
    int last=world->numThings;
    if (last>=world->numThingsLoaded) last=world->numThingsLoaded-1;
    return last+1;
}

static flex_t Bot_Min(flex_t a, flex_t b) { return a<b ? a : b; }
static flex_t Bot_Max(flex_t a, flex_t b) { return a>b ? a : b; }
static flex_t Bot_Clamp(flex_t v, flex_t a, flex_t b) { return Bot_Min(b,Bot_Max(a,v)); }
static rdVector3 Bot_Sub(rdVector3 a, rdVector3 b)
{ rdVector3 v={a.x-b.x,a.y-b.y,a.z-b.z}; return v; }
static flex_t Bot_Dot(rdVector3 a, rdVector3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
static flex_t Bot_Len(rdVector3 a) { return sqrtf(Bot_Dot(a,a)); }
static flex_t Bot_Distance(rdVector3 a, rdVector3 b) { return Bot_Len(Bot_Sub(a,b)); }
static flex_t Bot_Horizontal(rdVector3 a) { return sqrtf(a.x*a.x+a.y*a.y); }
static rdVector3 Bot_Mix(rdVector3 a, rdVector3 b, flex_t t)
{ rdVector3 v={a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t}; return v; }
static int Bot_CtfOpponent(SithThing *self,int slot);
static int Bot_HasHeavierGun(SithThing *self);
static void Bot_NoteEnemySeen(int slot, rdVector3 pos, int visual);
static int botMidairFireCommit=1;
static int botTrapBaitBias=1;
static int botForceSightUpkeep=1;
static int Bot_IsSplashWeaponThing(const SithThing *w);
static int Bot_MotsKtfyActive(void);
static SithThing *Bot_MotsKtfyCarrier(void);
static int Bot_MotsInForceBubble(const SithThing *thing);
static void Bot_MotsBindKtfy(void);
static void Bot_MotsKtfyUpdateObjective(SithThing *self, const flex_t *distance);
static int Bot_MotsSelfPersonality(const SithThing *self);
static int Bot_MotsPeerPersonality(const SithThing *peer);
static int Bot_MotsTargetFrozen(const SithThing *target);
static int Bot_MotsIsMagsealDeflectedWeapon(int weapon);
static int Bot_MotsScopeSettling(const SithThing *self, const SithThing *target, flex_t distance);
static int Bot_MotsOnEweb(const SithThing *t);
static int Bot_MotsCarboniteImmune(const SithThing *target);
static int Bot_RequestWeaponSelect(SithThing *self, int chosenBin);
static int Bot_MotsPendingHeavySelect(void);
static int Bot_MotsHasWeapon(SithThing *self, int weapon);
static int Bot_MotsHasHeavierGun(SithThing *self);
static int Bot_MotsHasAnyRangedGun(SithThing *self);
static int Bot_MotsDestructionSafe(SithThing *self, SithThing *target, flex_t aimError);
static int Bot_MotsPullAllowedNow(int isItemPull, const SithThing *target);
static void Bot_MotsNotePullAttempt(void);
static int Bot_MotsGripAllowedNow(void);
static void Bot_MotsNoteGripAttempt(void);
static int Bot_MotsSelectWeapon(SithThing *self, flex_t distance);
static int Bot_MotsOrdnanceTick(SithThing *self, SithThing *target);
static int Bot_MotsForceCombat(SithThing *self, SithThing *target, flex_t aimError);
static int Bot_MotsSeeingAllowed(const SithThing *self);
static void Bot_MotsResetState(void);
#ifdef JKBOT_SBX_ACTIVE
static int Bot_SbxActive(void);
static int Bot_SbxNavJumpActive(void);
static void Bot_SbxOnForceRequested(int bin);
static void Bot_SbxCountNavForceJump(void);
static void Bot_SbxOnNavForceJumpStart(rdVector3 startPos, rdVector3 landingPos, flex_t flight, flex_t hold);
static void Bot_SbxConfigure(void);
static void Bot_SbxResetLife(void);
static void Bot_SbxResetState(void);
static int Bot_SbxDetect(void);
static int Bot_SbxSectorHazard(const SithSector *s);
static void Bot_SbxOnNewWorld(void);
static void Bot_SbxSeedTerrainNodes(void);
static int Bot_SbxHasWeapon(SithThing *self, int weapon);
static int Bot_SbxHasSaberThrow(SithThing *self);
static void Bot_SbxMaintainLoadout(SithThing *self);
static int Bot_SbxLedgeFlankBias(SithThing *self, SithThing *target);
static int Bot_SbxFireSaber(SithThing *self, SithThing *target, int weapon, flex_t error, flex_t distance);
static void Bot_SbxCombatAim(SithThing *self, SithThing *target);
static int Bot_SbxForceCombat(SithThing *self, SithThing *target, flex_t aimError);
static void Bot_SbxPostMoveTick(SithThing *self, SithThing *target);
static void Bot_SbxLogTelemetry(SithThing *self);
static flex_t Bot_SbxDestructionTemplateInfo(int rank, int *shooterImmuneOut);
/* Consolidated Seam 1-4 functions in src/AI/jkBotSbxLoco.inc */
static BotNavPhysicsProfile Bot_SbxNavPhysicsProfile(void);
static int Bot_SbxSectorHasActiveThrust(const SithSector *sec);
static int Bot_SbxVoidReserveBlocks(SithThing *self, int bin);
static int Bot_SbxDropIsTrueHazard(const SithThing *self, rdVector3 pos, SithSector *hint, flex_t *outDrop, SithSector **outFloorSec);
static int Bot_SbxDropSafeForHealth(const SithThing *self, flex_t dropDz);
static int Bot_SbxDropArcClear(BotNode *a, BotNode *b, flex_t *duration);
static int Bot_SbxMflipForceJump(BotNode *a, BotNode *b, int rank, flex_t *duration, flex_t *holdOut);
static flex_t Bot_SbxEffectiveWalkDrop(const SithThing *self, int allowDrop, int *sprintDropOk);
static int Bot_SbxNearLethalDropDir(SithThing *self, rdVector3 pos, SithSector *hint, rdVector3 dir, flex_t probeRadius);
static int Bot_SbxNearLethalDrop(SithThing *self, rdVector3 pos, SithSector *hint, flex_t probeRadius);
static int Bot_SbxUnplannedHazardDrop(SithThing *self, rdVector3 pos, SithSector *sector, rdVector3 dir, flex_t dist, int allowDrop, flex_t maxDrop);
static int Bot_SbxGroundCorridor(SithThing *self, rdVector3 direction, int allowDrop, flex_t lookahead, int sprint, rdVector3 *blockedAt);
static int Bot_SbxClampCombatMove(SithThing *self, rdVector3 d, flex_t forward, flex_t lateral, rdVector3 *moveOut);
static flex_t Bot_SbxRunway(SithThing *self, int run, int diagonal);
static int Bot_SbxPitJumpOut(SithThing *self, rdVector3 desired);
static int Bot_SbxRunSafeDrop(SithThing *self, rdVector3 desired, int diagonal, int allowDrop);
static void Bot_SbxGuardGround(SithThing *self);
static void Bot_SbxTryMovementSpeed(SithThing *self);
static void Bot_SbxSampleMoveFast(SithThing *self, SithThing *target);
static void Bot_SbxTrackSafePos(SithThing *self);
static int Bot_SbxLedgeRecovery(SithThing *self);
static void Bot_SbxAerialTick(SithThing *self);
static void Bot_SbxNoteCombat(SithThing *self, SithThing *target);
static int Bot_SbxSelectObjective(SithThing *self);
static int Bot_SbxObjectiveFallbackNode(SithThing *self, const flex_t *distance);
static int Bot_SbxPursuitFallbackNode(SithThing *self, int start, const flex_t *distance, int *slotOut);
#endif
#include "AI/jkBotTactics.inc"
#include "AI/jkBotBehavior.inc"
#include "AI/jkBotBrain.inc"

static uint32_t Bot_Random(void)
{
    uint32_t x=bot.random;
    x^=x<<13; x^=x>>17; x^=x<<5;
    bot.random=x ? x : 0x93b2b1d1u;
    return bot.random;
}
static flex_t Bot_Unit(void) { return (Bot_Random()&65535u)/65535.0f; }
static int Bot_CrossingFailed(const SithSector *bank,const SithSector *water)
{
    for (int i=0;i<BOT_FAILED_CROSSINGS;i++)
        if (bot.crossings[i].until>bot.now && bot.crossings[i].bank==bank && bot.crossings[i].water==water) return 1;
    return 0;
}

static void Bot_RememberCrossing(SithSector *bank,SithSector *water)
{
    int slot=0;
    for (int i=0;i<BOT_FAILED_CROSSINGS;i++) {
        if (bot.crossings[i].bank==bank && bot.crossings[i].water==water) { slot=i; break; }
        if (bot.crossings[i].until<bot.crossings[slot].until) slot=i;
    }
    bot.crossings[slot].bank=bank; bot.crossings[slot].water=water;
    bot.crossings[slot].until=bot.now+BT(DIVE_RETRY);
}

/* Routine avoid times never shorten an escalated confinement tabu. */
static void Bot_AvoidNode(BotNode *node,flex_t seconds)
{
    flex_t until=bot.now+seconds;
    if (BT(CONFINE_SECONDS)>0 && node->avoidUntil>until) return;
    node->avoidUntil=until;
}
static int Bot_SectorSafe(SithSector *s)
{
    return s && !(s->flags&(SITH_SECTOR_FALLDEATH|SITH_SECTOR_NOACTORENTER))
#ifdef JKBOT_SBX_ACTIVE
        && !Bot_SbxSectorHazard(s)
#endif
    ;
}
static SithSector *Bot_SectorAt(rdVector3 *p, SithSector *hint)
{
    if (hint && sithIntersect_IsSphereInSector(p,0.0f,hint)) return hint;
    return sithSector_FindSectorAtPos(bot.world,p);
}

static int Bot_IsLiftThing(const SithThing *thing);
static int Bot_StandingLiftFloor(SithThing *self, rdVector3 pos, rdVector3 *floorOut, SithSector **secOut);
static flex_t Bot_CeilingHeightAt(SithThing *self, rdVector3 pos, SithSector *hint, flex_t maxProbe);
static int Bot_AnyLethalTrapDrop(SithThing *self, rdVector3 probe, SithSector *hint);
static inline BotNavPhysicsProfile Bot_ActiveNavPhysicsProfile(void)
{
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) return Bot_SbxNavPhysicsProfile();
#endif
    return jkBotSbx_NavPhysicsProfile(0, 0);
}
static inline flex_t Bot_MaxDropLimit(void)
{
    flex_t lim=Bot_ActiveNavPhysicsProfile().maxSafeFall;
    if (!Main_bMotsCompat && lim<1.95f) lim=1.95f;
    return lim;
}
static inline int Bot_DropSafeForHealth(const SithThing *self, flex_t dropDz)
{
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) return Bot_SbxDropSafeForHealth(self, dropDz);
#endif
    if (!self || self->actorParams.health<=0.0f) return 0;
    if (dropDz<=1.30f) return 1;
    if (dropDz<=1.70f) return self->actorParams.health>=30.0f;
    if (dropDz<=1.95f) return self->actorParams.health>=55.0f;
    return !Main_bMotsCompat && dropDz<=2.12f && self->actorParams.health>=70.0f;
}
static int Bot_DoorPocketBridge(rdVector3 probe, SithSector *hint, rdVector3 *standingOut, SithSector **sectorOut);
static void Bot_ThrustColumnMove(SithThing *self, int inCombat);
static void Bot_AvoidOverheadLiftCrush(SithThing *self);
#ifdef JKBOT_MOTS_ACTIVE
static int Bot_IsFallDeathLiftSector(const SithSector *sec, flex_t z);
static void Bot_RibPocketEscapeMove(SithThing *self, int inCombat);
#endif

static int Bot_StaticFixture(const SithThing *thing)
{
    if (!thing || thing->type!=SITH_THING_COG || thing->collide!=SITH_COLLIDE_FACE ||
        (thing->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED|SITH_TF_DEAD))) return 0;
    return thing->moveType==SITH_MT_NONE ||
        (thing->moveType==SITH_MT_PATH && thing->trackParams.loadedFrames>=0 &&
         thing->trackParams.loadedFrames<2 && !(thing->trackParams.flags&3));
}

/* Horizontal sliding floor doors (e.g. Bespin sec 60 3x3door_1 under the
   concrifle) act as solid floors when closed and drop cleanly to the shaft
   floor when opened; vertical wall doors never pass hitNorm.z >= 0.55. */
static int Bot_StandableFloorDoor(const SithThing *thing)
{
    if (!thing || thing->type!=SITH_THING_COG || thing->collide!=SITH_COLLIDE_FACE ||
        !(thing->flags&SITH_TF_STANDABLE) ||
        (thing->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED|SITH_TF_DEAD))) return 0;
    if (thing->moveType!=SITH_MT_PATH || thing->trackParams.loadedFrames!=2 ||
        !thing->trackParams.aFrames || Bot_IsLiftThing(thing)) return 0;
    const SithPathFrame *frames=thing->trackParams.aFrames;
    return fabsf(frames[0].pos.z-frames[1].pos.z)<0.08f &&
        Bot_Horizontal(Bot_Sub(frames[1].pos,frames[0].pos))>=0.05f;
}

/* True ONLY when sec has active non-zero thrust (e.g. m5 antigrav +5.0 Z or
   live m4_reactorthrust +8.0 Z). Inert USETHRUST sectors with thrust==(0,0,0)
   (e.g. Bespin m4 sec 102/155 while idle) behave as ordinary dry ground. */
static int Bot_SectorHasActiveThrust(const SithSector *sec)
{
    return sec && (sec->flags&SITH_SECTOR_USETHRUST) && Bot_Len(sec->thrust)>=0.1f;
}

static int Bot_SectorUnstable(const SithSector *sec)
{
    return sec && ((sec->flags&SITH_SECTOR_NOGRAVITY) || Bot_SectorHasActiveThrust(sec));
}

static int Bot_SectorNonDryGround(const SithSector *sec)
{
    return sec && ((sec->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_NOGRAVITY)) ||
                   Bot_SectorHasActiveThrust(sec));
}

/* True ONLY when a solid world wall/surface blocks the segment from->to BEFORE
   any unsafe sector adjoin (never mistakes a FALLDEATH adjoin for a wall). */
static int Bot_WallBetween(SithThing *self, SithSector *sector, rdVector3 from, rdVector3 to, flex_t radius)
{
    rdVector3 direction=Bot_Sub(to,from);
    flex_t distance=Bot_Len(direction);
    if (!sector || distance<0.001f) return 0;
    direction.x/=distance; direction.y/=distance; direction.z/=distance;
    sithCollision_SearchForCollisions(sector,self,&from,&direction,distance,radius,RAYCAST_200);
    SithCollision *hit;
    int hitWall=0;
    while ((hit=sithCollision_PopStack())!=NULL) {
        if (hit->distance>distance-0.008f) continue;
        if ((hit->type&SITHCOLLISION_ADJOINCROSS) && hit->surface &&
            hit->surface->pAdjoin && !Bot_SectorSafe(hit->surface->pAdjoin->sector)) {
            hitWall=0; break;
        }
        if (hit->type&SITHCOLLISION_WORLD) { hitWall=1; break; }
    }
    sithCollision_DecreaseStackLevel();
    return hitWall;
}

static int Bot_SectorIsSealedThrustCap(const SithSector *sec, SithSector **belowThrustOut)
{
    if (!sec || !sec->surfaces) return 0;
    int hasThrust=((sec->flags&SITH_SECTOR_USETHRUST) && sec->thrust.z>0.5f) ? 1 : 0;
    if (hasThrust) return 0;
    int latMove=0, hasBottomThrust=0;
    SithSector *belowTs=NULL;
    for (unsigned int i=0;i<sec->numSurfaces;i++) {
        const SithSurface *s=&sec->surfaces[i];
        if (!s->pAdjoin || !(s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) ||
            (s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) || !s->pAdjoin->sector)
            continue;
        rdVector3 n=s->surfaceInfo.face.normal;
        if (Bot_Horizontal(n)>=0.45f) {
            latMove++;
        } else if (n.z>0.65f && (s->pAdjoin->sector->flags&SITH_SECTOR_USETHRUST) &&
                   s->pAdjoin->sector->thrust.z>0.5f) {
            hasBottomThrust=1;
            belowTs=s->pAdjoin->sector;
        }
    }
    if (!jkBotMots_IsSealedCapAboveThrust(hasThrust,latMove,hasBottomThrust)) return 0;
    if (belowThrustOut) *belowThrustOut=belowTs;
    return 1;
}

#ifdef JKBOT_MOTS_ACTIVE
static int Bot_InRecessedRibPocket(rdVector3 pos, SithSector *sec, rdVector3 *channelPtOut)
{
    if (!Main_bMotsCompat || !bot.world || !bot.world->aVertices || !sec || !sec->surfaces ||
        (sec->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY)))
        return 0;
    flex_t minZ=1e20f, maxZ=-1e20f, maxPortalWidth=0.0f;
    int numMoveAdjoins=0, hasSlantedRib=0;
    rdVector3 c[2]={{0,0,0},{0,0,0}}, n0={0,0,0}, n1={0,0,0};
    for (unsigned int i=0;i<sec->numSurfaces;i++) {
        const SithSurface *s=&sec->surfaces[i];
        const rdFace *f=&s->surfaceInfo.face;
        if (!f->numVertices || !f->vertexPosIdx) continue;
        flex_t pMinX=1e20f, pMaxX=-1e20f, pMinY=1e20f, pMaxY=-1e20f;
        rdVector3 fc={0,0,0};
        unsigned int validV=0;
        for (unsigned int k=0;k<f->numVertices;k++) {
            int vi=f->vertexPosIdx[k];
            if (vi<0 || vi>=bot.world->numVertices) continue;
            rdVector3 v=bot.world->aVertices[vi];
            if (v.z<minZ) minZ=v.z;
            if (v.z>maxZ) maxZ=v.z;
            if (v.x<pMinX) pMinX=v.x;
            if (v.x>pMaxX) pMaxX=v.x;
            if (v.y<pMinY) pMinY=v.y;
            if (v.y>pMaxY) pMaxY=v.y;
            fc.x+=v.x; fc.y+=v.y; fc.z+=v.z;
            validV++;
        }
        if (!validV || maxZ-minZ>0.455f) return 0;
        if (s->pAdjoin && (s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) &&
            !(s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY)) {
            /* Open floor hatch / ramp-top mouth from below (e.g. rats.jkl Sec 86<-85):
               vertical transition landing, never a dead-end wall rib pocket. */
            if (f->normal.z>=0.75f) return 0;
            if (Bot_Horizontal(f->normal)>=0.65f) {
                fc.x/=(flex_t)validV; fc.y/=(flex_t)validV; fc.z/=(flex_t)validV;
                flex_t w=sqrtf((pMaxX-pMinX)*(pMaxX-pMinX)+(pMaxY-pMinY)*(pMaxY-pMinY));
                if (w>maxPortalWidth) maxPortalWidth=w;
                if (numMoveAdjoins<2) c[numMoveAdjoins]=fc;
                if (numMoveAdjoins==0) n0=f->normal;
                else if (numMoveAdjoins==1) n1=f->normal;
                numMoveAdjoins++;
                if (numMoveAdjoins>2) return 0;
            }
        } else if (!s->pAdjoin && (s->flags&SITH_SURFACE_HAS_COLLISION) &&
                   f->normal.z<-0.20f && f->normal.z>-0.92f) {
            hasSlantedRib=1;
        }
    }
    flex_t secH=maxZ-minZ;
    if (!(secH>0.05f && secH<=0.455f) || numMoveAdjoins<1 || numMoveAdjoins>2) return 0;
    if (numMoveAdjoins==2) {
        if (!jkBotMots_RibChannelCollinear(c[0].x,c[0].y,n0.x,n0.y,c[1].x,c[1].y,n1.x,n1.y))
            return 0;
        /* Arched tunnels / vaulted mouse-holes (e.g. rats.jkl Sec 87 & 89) have
           slanted arch facets but zero side recess beyond their portal jambs. */
        flex_t cdx=c[1].x-c[0].x, cdy=c[1].y-c[0].y, clen2=cdx*cdx+cdy*cdy, secMaxPerp=0.0f;
        for (unsigned int i=0;i<sec->numSurfaces;i++) {
            const rdFace *f=&sec->surfaces[i].surfaceInfo.face;
            if (!f->numVertices || !f->vertexPosIdx) continue;
            for (unsigned int k=0;k<f->numVertices;k++) {
                int vi=f->vertexPosIdx[k];
                if (vi<0 || vi>=bot.world->numVertices) continue;
                rdVector3 v=bot.world->aVertices[vi];
                flex_t t=clen2>1e-6f ? Bot_Clamp(((v.x-c[0].x)*cdx+(v.y-c[0].y)*cdy)/clen2,0.0f,1.0f) : 0.5f;
                flex_t px=c[0].x+cdx*t, py=c[0].y+cdy*t;
                flex_t d=sqrtf((v.x-px)*(v.x-px)+(v.y-py)*(v.y-py));
                if (d>secMaxPerp) secMaxPerp=d;
            }
        }
        if (secMaxPerp<=0.5f*maxPortalWidth+0.05f) return 0;
    }
    float projX=pos.x, projY=pos.y;
    int isPocket=jkBotMots_RibPocketClassify(secH,numMoveAdjoins,hasSlantedRib,
                                             c[0].x,c[0].y,c[1].x,c[1].y,
                                             maxPortalWidth,pos.x,pos.y,&projX,&projY,NULL);
    if (channelPtOut) {
        if (numMoveAdjoins==1) {
            flex_t nh=Bot_Horizontal(n0);
            if (nh>0.45f) {
                projX=c[0].x-n0.x/nh*0.18f;
                projY=c[0].y-n0.y/nh*0.18f;
            }
        }
        *channelPtOut=(rdVector3){projX,projY,pos.z};
    }
    return isPocket;
}
#endif

static int Bot_InUpwardThrustColumn(const SithThing *self, SithSector **thrustSecOut)
{
    if (!self || !self->sector || self->attach_flags) return 0;
    if ((self->sector->flags&SITH_SECTOR_USETHRUST) && self->sector->thrust.z>0.5f) {
        if (thrustSecOut) *thrustSecOut=self->sector;
        return 1;
    }
    if (Bot_SectorIsSealedThrustCap(self->sector,thrustSecOut)) return 1;
    static const flex_t drops[]={0.35f,0.90f,1.60f,2.30f};
    for (unsigned i=0;i<sizeof(drops)/sizeof(drops[0]);i++) {
        rdVector3 p={self->position.x,self->position.y,self->position.z-drops[i]};
        SithSector *s=Bot_SectorAt(&p,self->sector);
        if (s && (s->flags&SITH_SECTOR_USETHRUST) && s->thrust.z>0.5f) {
            if (thrustSecOut) *thrustSecOut=s;
            return 1;
        }
    }
    return 0;
}

/* Every collision query owns and balances one stack level. */
static int Bot_Clear(SithThing *self, SithSector *sector, rdVector3 from,
                     rdVector3 to, flex_t radius, int staticOnly)
{
    rdVector3 direction=Bot_Sub(to,from);
    flex_t distance=Bot_Len(direction);
    SithCollision *hit;
    int clear=1;
    if (!sector) return 0;
    if (distance<0.001f) return 1;
    direction.x/=distance; direction.y/=distance; direction.z/=distance;
    sithCollision_SearchForCollisions(sector,staticOnly ? NULL : self,&from,&direction,
        distance,radius,RAYCAST_200|(staticOnly ? RAYCAST_2000 : 0));
    while ((hit=sithCollision_PopStack())!=NULL) {
        if (hit->distance>distance-0.008f) continue;
        if (staticOnly && (hit->type&SITHCOLLISION_THING) && !Bot_StaticFixture(hit->pThingCollided)) continue;
        /* Ordinary physics prevents body overlap. A melee player must be
           allowed to approach its opponent inside the steering probe radius. */
        if (!staticOnly && self && self->actorParams.pPlayer &&
            (Bot_IsMeleeWeapon(self->actorParams.pPlayer->curWeaponID)
#ifdef JKBOT_SBX_ACTIVE
             || (Bot_SbxActive() && jkBotSbx_IsSaberWeapon(self->actorParams.pPlayer->curWeaponID))
#endif
            ) &&
            bot.targetSlot>=0 && bot.targetSlot<(int)jkPlayer_maxPlayers &&
            bot.targetSlot<JKPLAYER_NUM_INFOS && (hit->type&SITHCOLLISION_THING) &&
            hit->pThingCollided==jkPlayer_playerInfos[bot.targetSlot].pLocalPlayer) continue;
        if ((hit->type&SITHCOLLISION_WORLD) ||
            ((hit->type&SITHCOLLISION_THING) && hit->pThingCollided!=self &&
             hit->pThingCollided && hit->pThingCollided->type!=SITH_THING_ITEM &&
             hit->pThingCollided->type!=SITH_THING_WEAPON &&
             hit->pThingCollided->type!=SITH_THING_PARTICLE)) { clear=0; break; }
        if ((hit->type&SITHCOLLISION_ADJOINCROSS) && hit->surface &&
            hit->surface->pAdjoin && !Bot_SectorSafe(hit->surface->pAdjoin->sector)
#ifdef JKBOT_MOTS_ACTIVE
            && !(Main_bMotsCompat && Bot_IsFallDeathLiftSector(hit->surface->pAdjoin->sector,
                                                               from.z+direction.z*hit->distance))
#endif
           ) { clear=0; break; }
    }
    sithCollision_DecreaseStackLevel();
    return clear;
}

/* A shallow water bed can carry a standing player with the player's origin in
   air. Require a measured dry-to-water crossing and a solid, walkable bottom.
   BGJ's shallow channel is 0.031 units deep; ordinary standing foot height
   is 0.120. Half a foot height leaves clearance for a dry body on slopes. */
static int Bot_ShallowBed(SithSurface *s, flex_t immersion, SithSector *body)
{
    const int mask=SITH_SURFACE_FLOOR|SITH_SURFACE_HAS_COLLISION|SITH_SURFACE_WATER;
    return s && !s->pAdjoin && (s->flags&mask)==mask &&
        !(s->flags&(SITH_SURFACE_VERYDEEPWATER|SITH_SURFACE_ICY|SITH_SURFACE_VERYICY)) &&
        Bot_SectorSafe(s->pSector) && (s->pSector->flags&SITH_SECTOR_UNDERWATER) &&
        !Bot_SectorUnstable(s->pSector) && Bot_SectorSafe(body) &&
        !(body->flags&SITH_SECTOR_UNDERWATER) && !Bot_SectorUnstable(body) &&
        immersion>=0.0f && immersion<=BOT_FOOT_HEIGHT*0.5f;
}

static int Bot_FloorProbe(rdVector3 p, SithSector *hint, flex_t depth,
                          rdVector3 *standing, SithSector **outSector,
                          SithSurface *required, int platform, int *fixture, int rayFlags)
{
    rdVector3 down={0,0,-1};
    SithCollision *hit;
    SithSector *sector=Bot_SectorAt(&p,hint);
    int found=0;
    flex_t waterEntry=-1.0f;
    if (!Bot_SectorSafe(sector) && !(platform && sector && (sector->flags&SITH_SECTOR_FALLDEATH) &&
        !(sector->flags&SITH_SECTOR_NOACTORENTER))) return 0;
    /* A stationary mesh can overhang its owner sector across an adjoin. */
    sithCollision_SearchForCollisions(sector,NULL,&p,&down,depth,0.0f,
        RAYCAST_200|RAYCAST_800|RAYCAST_2000|rayFlags);
    while ((hit=sithCollision_PopStack())!=NULL) {
        if ((hit->type&SITHCOLLISION_ADJOINCROSS) && hit->surface && hit->surface->pAdjoin) {
            SithSector *from=hit->surface->pSector, *to=hit->surface->pAdjoin->sector;
            if (!Bot_SectorSafe(to)) break;
            if (!(to->flags&SITH_SECTOR_UNDERWATER) ||
                Bot_SectorUnstable(from) || Bot_SectorUnstable(to))
                waterEntry=-1.0f;
            else if (!(from->flags&SITH_SECTOR_UNDERWATER))
                waterEntry=hit->distance;
        }
        SithSector *supportSector=NULL;
        SithSurface *surface=NULL;
        SithThing *mesh=NULL;
        if (hit->type&SITHCOLLISION_WORLD) {
            surface=hit->surface;
            if (!surface || hit->hitNorm.z<0.55f || (surface->flags&SITH_SURFACE_VERYDEEPWATER)) break;
            supportSector=surface->pSector;
        } else if ((hit->type&SITHCOLLISION_THING) &&
                   (Bot_StaticFixture(hit->pThingCollided) || Bot_StandableFloorDoor(hit->pThingCollided))) {
            /* Stock catwalks/crates and closed horizontal floor doors can carry
               standing players (hitNorm.z >= 0.55 filters out vertical wall doors). */
            if (hit->hitNorm.z<0.55f || (rayFlags && !(hit->pThingCollided->flags&SITH_TF_STANDABLE))) continue;
            mesh=hit->pThingCollided; supportSector=mesh->sector;
        } else continue;
        *standing=p; standing->z=p.z-hit->distance+BOT_FOOT_HEIGHT;
        /* The standing point can belong to the adjacent sector even when
           its support fixture is stored in the other sector's thing list. */
        *outSector=Bot_SectorAt(standing,supportSector);
        if (required && surface!=required) break;
        if (surface && (surface->flags&SITH_SURFACE_WATER) &&
            (waterEntry<0.0f || !Bot_ShallowBed(surface,hit->distance-waterEntry,*outSector))) break;
        found=Bot_SectorSafe(*outSector);
        if (!found && platform && *outSector && ((*outSector)->flags&SITH_SECTOR_FALLDEATH) &&
            !((*outSector)->flags&SITH_SECTOR_NOACTORENTER) && mesh && (mesh->flags&SITH_TF_STANDABLE)) found=1;
        if (found && fixture) *fixture=mesh ? (int)(mesh-bot.world->aThings) : -1;
        break;
    }
    sithCollision_DecreaseStackLevel();
    return found;
}

static int Bot_StandingFloor(rdVector3 p, SithSector *hint, flex_t depth,
                             rdVector3 *standing, SithSector **outSector,
                             int platform, int *fixture, int rayFlags)
{
    return Bot_FloorProbe(p,hint,depth,standing,outSector,NULL,platform,fixture,rayFlags);
}

static int Bot_FloorHit(rdVector3 p, SithSector *hint, flex_t depth,
                        rdVector3 *standing, SithSector **outSector, SithSurface *required)
{
    return Bot_FloorProbe(p,hint,depth,standing,outSector,required,0,NULL,0);
}

static int Bot_FloorWithFlags(rdVector3 p, SithSector *hint, flex_t depth,
                              rdVector3 *standing, SithSector **outSector, int rayFlags)
{
    return Bot_StandingFloor(p,hint,depth,standing,outSector,0,NULL,rayFlags);
}

static int Bot_Floor(rdVector3 p, SithSector *hint, flex_t depth,
                     rdVector3 *standing, SithSector **outSector)
{
    return Bot_StandingFloor(p,hint,depth,standing,outSector,0,NULL,0);
}

/* Stock JK1 respawn can leave SITH_PF_ONWATERSURFACE (0x100000) stuck ON after
   dying on a water surface, even after respawning on dry land. Only treat the
   flag as active when the actor is actually in an underwater sector, attached
   to a water surface, or floating directly above an underwater sector. */
static int Bot_ForceReady(SithThing *self,int bin,flex_t cost);

static int Bot_ActuallyOnWaterSurface(SithThing *self)
{
    if (!self || !(self->physicsParams.flags&SITH_PF_ONWATERSURFACE)) return 0;
    if (!self->sector || (self->sector->flags&SITH_SECTOR_UNDERWATER)) return 1;
    if ((self->attach_flags&SITH_ATTACH_SURFACE) && self->attachedSurface &&
        (self->attachedSurface->flags&(SITH_SURFACE_WATER|SITH_SURFACE_VERYDEEPWATER))) return 1;
    if (self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) return 0;
    rdVector3 p=self->position, flr; SithSector *fsec=NULL;
    p.z+=0.03f;
    if (Bot_Floor(p,self->sector,BOT_FOOT_HEIGHT+0.20f,&flr,&fsec))
        return (fsec && (fsec->flags&SITH_SECTOR_UNDERWATER)) ? 1 : 0;
    rdVector3 below={self->position.x,self->position.y,self->position.z-(BOT_FOOT_HEIGHT+0.15f)};
    SithSector *belowSec=Bot_SectorAt(&below,self->sector);
    return (belowSec && (belowSec->flags&SITH_SECTOR_UNDERWATER)) ? 1 : 0;
}

static int Bot_RequestForce(SithThing *self,int bin,flex_t holdSeconds,int targetSlot);

#include "AI/jkBotCompanion.inc"
#include "AI/jkBotNavigation.inc"

static int Bot_CtfOpponent(SithThing *self,int slot)
{
    if (!nav.ctf) return 1;
    return self->actorParams.pPlayer && self->actorParams.pPlayer->teamNum>0 &&
        jkPlayer_playerInfos[slot].teamNum>0;
}

/* Force Jump shares Persuasion's twinkle flag. Only Persuasion also sets
   the invisible actor flag. Both arrive in the ordinary thing-state update. */
static int Bot_Persuaded(const SithThing *peer)
{
    return (peer->jkFlags&JKFLAG_PERSUASION) && (peer->actorParams.flags&SITH_AF_INVISIBLE);
}

static int Bot_EnemyAllowed(SithThing *self, int slot)
{
    /* A blinded client cannot use world coordinates for perfect gun aiming. */
    if (self->actorParams.flags&SITH_AF_BLIND) return 0;
    if (!Bot_EnemyBase(self,slot) || Bot_IsPeaceful(self,slot)) return 0;
    SithThing *t=jkPlayer_playerInfos[slot].pLocalPlayer;
    if (Bot_Persuaded(t) &&
        !sithInventory_IsInventoryActivated(self,SITHBIN_F_SEEING)) return 0;
    return 1;
}

/* Disable pickup/ammo autoswitch in stock JK controls so walking over lesser
   weapons never hijacks prioritized heavy guns (Concussion / Rail / Repeater). */
static void Bot_EnforceNoPickupAutoSwitch(void)
{
    if (!bot.enabled) return;
    sithWeapon_bAutoPickup=0;
    sithWeapon_bMultiAutoPickup=0;
    sithWeapon_bAutoReload=0;
    sithWeapon_bMultiAutoReload=0;
}

static void Bot_NoteEnemySeen(int slot, rdVector3 pos, int visual)
{
    if (slot<0 || slot>=JKPLAYER_NUM_INFOS) return;
    bot.seenSlotAt[slot]=bot.now;
    bot.seenSlotPos[slot]=pos;
    if (visual) bot.lastSawAnyEnemyAt=bot.now;
}

/* The elite gun controller may use synchronized positions even under Blind or
   Persuasion unless opt-in fairPerception mode is enabled. */
static int Bot_KineticEnemyAllowed(SithThing *self,int slot)
{
    if (!bot.elite || bot.fairPerception) return Bot_EnemyAllowed(self,slot);
    return Bot_EnemyBase(self,slot) && !Bot_IsPeaceful(self,slot);
}

static int Bot_VisibleTarget(SithThing *self,SithThing *target)
{
    rdVector3 delta=Bot_Sub(target->position,self->position);
    flex_t distance=Bot_Len(delta);
    return distance>0.0001f && distance<=20.0f &&
        Bot_Dot(delta,self->orient.lvec)>=-0.12f*distance && sithCollision_HasLOS(self,target,0);
}

static void Bot_UpdatePerception(SithThing *self)
{
    int sightOn=sithInventory_IsInventoryActivated(self,SITHBIN_F_SEEING);
    int blind=(self->actorParams.flags&SITH_AF_BLIND)!=0;
    if (blind && !bot.wasBlind) {
        int bestSlot=-1; flex_t bestDist=5.5f;
        for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
            if (!Bot_EnemyBase(self,(int)i) || Bot_IsPeaceful(self,(int)i)) continue;
            SithThing *t=jkPlayer_playerInfos[i].pLocalPlayer;
            if (!t) continue;
            flex_t d=Bot_Distance(self->position,t->position);
            if (d<=bestDist && sithCollision_HasLOS(self,t,0)) {
                rdVector3 toMe=Bot_Sub(self->position,t->position);
                if (d<0.1f || Bot_Dot(toMe,t->orient.lvec)>0.35f*d) {
                    bestDist=d; bestSlot=(int)i;
                }
            }
        }
        if (bestSlot>=0) {
            BotPeer *bp=Bot_Peer(bestSlot);
            if (bp) bp->knownBlinder=1;
        }
    }
    bot.wasBlind=blind;
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        if (!Bot_EnemyBase(self,(int)i) || Bot_IsPeaceful(self,(int)i)) continue;
        SithThing *t=jkPlayer_playerInfos[i].pLocalPlayer;
        if (!t) continue;
        if (sightOn) {
            Bot_NoteEnemySeen((int)i,t->position,1);
            bot.seenSlotVel[i]=t->physicsParams.vel;
        } else if (!blind && !Bot_Persuaded(t) && Bot_VisibleTarget(self,t)) {
            Bot_NoteEnemySeen((int)i,t->position,1);
            bot.seenSlotVel[i]=t->physicsParams.vel;
        }
    }
}

/* Competitive clients may use synchronized world knowledge to acquire in
   any direction. In fairPerception mode, require direct FOV LOS, active Force
   Sight, recent hearing/hurt memory, or hurt scan. */
static int Bot_CanAcquire(SithThing *self,SithThing *target)
{
    if (!bot.elite) return Bot_VisibleTarget(self,target);
    if (!isfinite(Bot_Distance(self->position,target->position)) || !sithCollision_HasLOS(self,target,0)) return 0;
    if (!bot.fairPerception) return 1;
    if (Bot_VisibleTarget(self,target) || sithInventory_IsInventoryActivated(self,SITHBIN_F_SEEING) ||
        bot.now<bot.hurtUntil) return 1;
    int slot=Bot_PlayerSlot(target);
    return slot>=0 && slot<JKPLAYER_NUM_INFOS &&
        bot.seenSlotAt[slot]>0 && bot.now-bot.seenSlotAt[slot]<=3.0f;
}

static SithThing *Bot_UpdateTarget(SithThing *self)
{
    if ((!bot.elite || bot.fairPerception) && (self->actorParams.flags&SITH_AF_BLIND) &&
        !sithInventory_IsInventoryActivated(self,SITHBIN_F_SEEING)) {
        bot.targetSlot=-1; bot.nextScan=bot.now+(bot.elite ? 0.06f : 0.18f); return NULL;
    }
    SithThing *target=NULL;
    if (Bot_KineticEnemyAllowed(self,bot.targetSlot)) {
        target=jkPlayer_playerInfos[bot.targetSlot].pLocalPlayer;
        if ((int)target->guid!=bot.targetGuid || target->signature!=bot.targetSignature ||
            jkPlayer_playerInfos[bot.targetSlot].playerNetId!=bot.targetNetId || !Bot_CanAcquire(self,target)) {
            target=NULL; bot.targetSlot=-1;
        }
    }
    if (bot.now>=bot.nextScan) {
        bot.nextScan=bot.now+(bot.elite ? 0.06f : 0.18f);
        int bestSlot=-1;
        flex_t best=1e20f;
        for (unsigned int i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
            if (!Bot_KineticEnemyAllowed(self,(int)i)) continue;
            SithThing *t=jkPlayer_playerInfos[i].pLocalPlayer;
            if (!Bot_CanAcquire(self,t)) continue;
            flex_t d=Bot_Distance(t->position,self->position);
            int isCarrier=Bot_ObjectiveCarrier(t);
            flex_t carrierWeight=(Main_bMotsCompat && nav.ktfy) ? 0.22f : (nav.ctf ? 0.10f : 0.40f);
            flex_t score=d*(t==target ? 0.65f : 1.0f)*(isCarrier ? carrierWeight : 1.0f)*(Bot_Disarmed(t) ? 0.55f : 1.0f);
            if (nav.ctf && !isCarrier && self->actorParams.pPlayer &&
                self->actorParams.pPlayer->teamNum>=1 && self->actorParams.pPlayer->teamNum<=2) {
                SithThing *ownBase=Bot_NavThing(nav.base[self->actorParams.pPlayer->teamNum-1]);
                if (ownBase && Bot_Horizontal(Bot_Sub(t->position,ownBase->position))<8.5f &&
                    fabsf(t->position.z-ownBase->position.z)<6.5f)
                    score*=0.45f;
            }
            if (Main_bMotsCompat && Bot_MotsTargetFrozen(t)) score*=0.18f;
            if (companion.policy.mode && companion.policy.net==jkPlayer_playerInfos[i].playerNetId &&
                companion.policy.guid==t->guid && companion.policy.signature==t->signature) score*=0.45f;
            if (score<best) { best=score; bestSlot=(int)i; }
        }
        if (bestSlot>=0) {
            SithThing *next=jkPlayer_playerInfos[bestSlot].pLocalPlayer;
            if (next!=target) bot.reactionUntil=bot.now+(bot.elite ?
                0.08f+Bot_Unit()*0.04f : 0.22f+Bot_Unit()*0.20f);
            bot.targetSlot=bestSlot; bot.targetGuid=(int)next->guid;
            bot.targetSignature=next->signature; bot.targetNetId=jkPlayer_playerInfos[bestSlot].playerNetId;
            bot.seenPos=next->position; bot.seenAt=bot.now; target=next;
        } else if (!target || bot.now-bot.seenAt>1.7f) {
            bot.targetSlot=-1; target=NULL;
        }
    }
    return target;
}

#define JKBOT_HAS_SABER_TRACK 1
static int botSaberTrack=1;
static int Bot_DropIsLethal(rdVector3 sh, SithSector *hint);
static int Bot_NearLethalDropDir(SithThing *self, rdVector3 pos, SithSector *hint, rdVector3 dir, flex_t probeRadius);
static int Bot_NearLethalDrop(SithThing *self, rdVector3 pos, SithSector *hint, flex_t probeRadius);
static int Bot_IntentionalWaterLeg(const SithThing *self);
static int Bot_UnplannedCliffOrWaterDropEx(SithThing *self, rdVector3 pos, SithSector *sector,
                                           rdVector3 dir, flex_t dist, int allowDrop, flex_t maxDrop);
static int Bot_UnplannedCliffOrWaterDrop(SithThing *self, rdVector3 pos, SithSector *sector,
                                         rdVector3 dir, flex_t dist);
static int Bot_SafeDirection(SithThing *self, rdVector3 direction, int allowDrop, flex_t remaining, rdVector3 *blockedAt);
static int Bot_ActiveCompetitiveGrip(SithThing *self);
#include "AI/jkBotCombat.inc"

static flex_t Bot_Aim(SithThing *self, rdVector3 at, int combat)
{
    rdVector3 d=Bot_Sub(at,self->position);
    flex_t horizontal=Bot_Horizontal(d);
    if (horizontal<0.001f) return 180.0f;
    flex_t yaw=-atan2f(Bot_Dot(d,self->orient.rvec),Bot_Dot(d,self->orient.lvec))*BOT_DEG;
    flex_t pitch=atan2f(d.z,horizontal)*BOT_DEG-self->actorParams.headPYR.x;
    flex_t yawRate=Bot_Max(45.0f,self->actorParams.maxRotVelocity);
    /* turn_rate: turn the way a mouse does. The stock look code applies a
       mouse delta as this frame's rotation, with no rate limit of its own;
       the keyboard path caps yaw at maxRotVelocity (200 deg/s) and pitch at
       90 deg/s. The bot turns up to turn_rate degrees a second, straight
       onto the point. During a mid-air kite snap-180, allow 3600 deg/s! */
    if (BT(TURN_RATE)>0 && (!combat || !bot.routeAim)) {
        flex_t rate=(bot.now<bot.kiteAirUntil || bot.now<bot.splashHopUntil) ? Bot_Max(BT(TURN_RATE),3600.0f) : BT(TURN_RATE);
        flex_t step=rate*Bot_Max(bot.frameDt,0.001f);
        bot.rawTurn=Bot_Clamp(yaw,-step,step); bot.rawPitch=Bot_Clamp(pitch,-step,step);
        bot.axes[INPUT_FUNC_TURN]=bot.axes[INPUT_FUNC_PITCH]=0;
        return Bot_Max(fabsf(yaw),fabsf(pitch));
    }
    /* A committed traversal owns the heading. Combat still measures the
       physical aim error for weapon and Force eligibility on this frame. */
    if (!combat || !bot.routeAim) {
        bot.axes[INPUT_FUNC_TURN]=Bot_Clamp(yaw*(combat ? 5.0f : 4.0f)/yawRate,-0.90f,0.90f);
        bot.axes[INPUT_FUNC_PITCH]=Bot_Clamp(pitch*4.0f/90.0f,-0.8f,0.8f);
    }
    return Bot_Max(fabsf(yaw),fabsf(pitch));
}

static int botGroundFailDrop;
static int botGroundWantDuck;

/* Return overhead floor-to-ceiling clearance at pos using a slim body-sphere
   probe (r = 0.65 * moveSize) so tight crate-tops and sloped soffits are
   detected accurately; returns 1e6f when clear or underwater. */
static flex_t Bot_CeilingHeightAt(SithThing *self, rdVector3 pos, SithSector *hint, flex_t maxProbe)
{
    if (!hint || (hint->flags&SITH_SECTOR_UNDERWATER)) return 1e6f;
    rdVector3 probe=pos, flr; SithSector *fsec=NULL;
    probe.z+=0.04f;
    if (!Bot_Floor(probe,hint,0.45f,&flr,&fsec) || !fsec || (fsec->flags&SITH_SECTOR_UNDERWATER)) return 1e6f;
    flex_t groundZ=flr.z-BOT_FOOT_HEIGHT;
    flex_t r=(self && isfinite(self->moveSize) && self->moveSize>=0.02f && self->moveSize<=0.25f)
        ? self->moveSize*0.65f : 0.04f;
    rdVector3 start={flr.x,flr.y,groundZ+0.05f}, up={0,0,1};
    SithSector *sSec=Bot_SectorAt(&start,fsec);
    if (!sSec) return 1e6f;
    sithCollision_SearchForCollisions(sSec,NULL,&start,&up,maxProbe,r,RAYCAST_200|RAYCAST_2000);
    flex_t clearH=1e6f;
    SithCollision *hit;
    while ((hit=sithCollision_PopStack())!=NULL) {
        if ((hit->type&SITHCOLLISION_WORLD) ||
            ((hit->type&SITHCOLLISION_THING) && Bot_StaticFixture(hit->pThingCollided))) {
            clearH=hit->distance+r+0.05f;
            break;
        }
    }
    sithCollision_DecreaseStackLevel();
    return clearH;
}

/* True ONLY when already inside a ceiling strictly below standing clearance (<0.215u),
   so dry-land DUCK escapes tight crate-tops/sloped beams without ever firing in
   normal standing rooms (>=0.220u). */
static int Bot_LowCeilingAt(SithThing *self, rdVector3 pos, SithSector *hint)
{
    return Bot_CeilingHeightAt(self,pos,hint,0.20f)<0.215f;
}

/* True ONLY when dropping straight down from sh enters a SITH_SECTOR_FALLDEATH
   sector or plunges >2.50u with no safe floor/water/lift beneath. Safe balconies,
   water pools (m10), and moving lifts (bgj/c2/c3) return 0. */
static int Bot_DropIsLethal(rdVector3 sh, SithSector *hint)
{
    SithSector *sec=Bot_SectorAt(&sh,hint);
    if (!sec) return 0;
    if (sec->flags&SITH_SECTOR_FALLDEATH) return 1;
    if (sec->flags&SITH_SECTOR_UNDERWATER) return 0;
    rdVector3 down={0,0,-1};
    int lethal=1;
    sithCollision_SearchForCollisions(sec,NULL,&sh,&down,BOT_FOOT_HEIGHT+2.55f,0.0f,
        RAYCAST_200|RAYCAST_800|RAYCAST_2000);
    SithCollision *hit;
    while ((hit=sithCollision_PopStack())!=NULL) {
        if ((hit->type&SITHCOLLISION_ADJOINCROSS) && hit->surface && hit->surface->pAdjoin) {
            SithSector *to=hit->surface->pAdjoin->sector;
            if (!to) continue;
            if (to->flags&SITH_SECTOR_FALLDEATH) { lethal=1; break; }
            if (to->flags&SITH_SECTOR_UNDERWATER) { lethal=0; break; }
            continue;
        }
        if (hit->type&SITHCOLLISION_WORLD) {
            SithSurface *s=hit->surface;
            if (s && (s->flags&(SITH_SURFACE_WATER|SITH_SURFACE_VERYDEEPWATER))) { lethal=0; break; }
            if (s && s->pSector && (s->pSector->flags&SITH_SECTOR_FALLDEATH)) { lethal=1; break; }
            lethal=(hit->distance-BOT_FOOT_HEIGHT > 2.15f);
            break;
        }
        if ((hit->type&SITHCOLLISION_THING) && hit->pThingCollided) {
            SithThing *t=hit->pThingCollided;
            if (hit->hitNorm.z>=0.55f &&
                ((t->flags&SITH_TF_STANDABLE) || Bot_StaticFixture(t) || t->moveType==SITH_MT_PATH)) {
                lethal=(hit->distance-BOT_FOOT_HEIGHT > 2.15f);
                break;
            }
        }
    }
    sithCollision_DecreaseStackLevel();
    return lethal;
}

/* True when a true lethal drop (FALLDEATH or >2.50u dry void) lies ahead along
   heading dir (forward and ±35 deg cone) within probeRadius. */
static int Bot_NearLethalDropDir(SithThing *self, rdVector3 pos, SithSector *hint,
                                 rdVector3 dir, flex_t probeRadius)
{
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) return Bot_SbxNearLethalDropDir(self,pos,hint,dir,probeRadius);
#endif
    if (!self || !hint || (hint->flags&SITH_SECTOR_UNDERWATER)) return 0;
    flex_t h=Bot_Horizontal(dir);
    if (h<0.01f) return 0;
    flex_t ux=dir.x/h, uy=dir.y/h;
    rdVector3 p0=pos; p0.z+=0.03f;
    static const flex_t angs[3]={0.0f,0.61f,-0.61f};
    static const flex_t scales[3]={1.0f,0.85f,0.85f};
    for (int i=0;i<3;i++) {
        flex_t c=cosf(angs[i]), s=sinf(angs[i]), r=probeRadius*scales[i];
        flex_t dx=ux*c-uy*s, dy=ux*s+uy*c;
        if (Main_bMotsCompat && r>0.45f) {
            rdVector3 prev=p0;
            for (flex_t d=0.38f;;d+=0.38f) {
                flex_t cur=d<r ? d : r;
                rdVector3 sh={p0.x+dx*cur,p0.y+dy*cur,p0.z};
                if (!Bot_Clear(self,hint,prev,sh,self->moveSize*0.65f,0)) break;
                if (Bot_DropIsLethal(sh,hint)) return 1;
                prev=sh;
                if (cur>=r-0.001f) break;
            }
        } else {
            rdVector3 sh={p0.x+dx*r,p0.y+dy*r,p0.z};
            if (Bot_Clear(self,hint,p0,sh,self->moveSize*0.65f,0) && Bot_DropIsLethal(sh,hint)) return 1;
        }
    }
    return 0;
}

/* True when a true lethal drop (FALLDEATH or >2.50u dry void) lies within
   probeRadius around pos (used for jump/drop landing nodes). */
static int Bot_NearLethalDrop(SithThing *self, rdVector3 pos, SithSector *hint, flex_t probeRadius)
{
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) return Bot_SbxNearLethalDrop(self,pos,hint,probeRadius);
#endif
    if (!self || !hint || (hint->flags&SITH_SECTOR_UNDERWATER)) return 0;
    rdVector3 p0=pos; p0.z+=0.03f;
    static const flex_t dirs[8][2]={
        {1,0},{-1,0},{0,1},{0,-1},
        {0.7071f,0.7071f},{-0.7071f,0.7071f},{0.7071f,-0.7071f},{-0.7071f,-0.7071f}
    };
    int nDirs=Main_bMotsCompat ? 8 : 4;
    for (int i=0;i<nDirs;i++) {
        if (Main_bMotsCompat && probeRadius>0.45f) {
            rdVector3 prev=p0;
            for (flex_t d=0.38f;;d+=0.38f) {
                flex_t cur=d<probeRadius ? d : probeRadius;
                rdVector3 sh={p0.x+dirs[i][0]*cur,p0.y+dirs[i][1]*cur,p0.z};
                if (!Bot_Clear(self,hint,prev,sh,self->moveSize*0.65f,0)) break;
                if (Bot_DropIsLethal(sh,hint)) return 1;
                prev=sh;
                if (cur>=probeRadius-0.001f) break;
            }
        } else {
            rdVector3 sh={p0.x+dirs[i][0]*probeRadius,p0.y+dirs[i][1]*probeRadius,p0.z};
            if (Bot_Clear(self,hint,p0,sh,self->moveSize*0.65f,0) && Bot_DropIsLethal(sh,hint)) return 1;
        }
    }
    return 0;
}

/* True when the bot is already wet or actively executing an intentional water
   route/dive/supply entry (so planned swims on m10, m_boss17, and c3 stay 100%
   reachable while accidental dry-land slips into water are blocked). */
static int Bot_IntentionalWaterLeg(const SithThing *self)
{
    if (!self || !self->sector || (self->sector->flags&SITH_SECTOR_UNDERWATER)) return 1;
    if (nav.waterExitUntil>0 || nav.seekingSurface || nav.crossingEntry) return 1;
    if (bot.followingRoute &&
        (bot.routeMode==BOT_ROUTE_SWIM || bot.routeMode==BOT_ROUTE_WATER_ENTRY || bot.routeMode==BOT_ROUTE_WATER_EXIT))
        return 1;
    if (bot.followingRoute && bot.routePos<bot.routeCount) {
        int nextN=bot.route[bot.routePos];
        if (nextN>=0 && nextN<bot.nNodes && bot.nodes[nextN].sector &&
            (bot.nodes[nextN].sector->flags&SITH_SECTOR_UNDERWATER))
            return 1;
    }
    if (nav.runPhase>0 && nav.runActive>0 && nav.runActive<=nav.runCount &&
        nav.runEdges[nav.runActive-1].dive)
        return 1;
    if (bot.armItem>0 && bot.armDirect && bot.armContact.sector &&
        (bot.armContact.sector->flags&SITH_SECTOR_UNDERWATER))
        return 1;
    return 0;
}

/* True when heading dir has continuous clear, dry, non-lethal, non-step-down
   floor along center (0) and parallel +/-halfWidth rails for dist ahead.
   Allows centered running on narrow unrailed catwalks (e.g. 0.30u wide)
   where +/-35 deg whiskers or +/-0.26u shoulder probes overhang the void. */
static int Bot_BridgeRailClear(SithThing *self, rdVector3 pos, SithSector *hint,
                               rdVector3 dir, flex_t dist, flex_t halfWidth)
{
    if (!self || !hint || (hint->flags&SITH_SECTOR_UNDERWATER)) return 0;
    flex_t h=Bot_Horizontal(dir);
    if (h<0.01f || !(dist>0.0f)) return 0;
    flex_t ux=dir.x/h, uy=dir.y/h;
    flex_t px=-uy, py=ux;
    int allowWater=Bot_IntentionalWaterLeg(self);
    int steps=(int)ceilf(dist/0.12f);
    if (steps<2) steps=2;
    flex_t step=dist/(flex_t)steps;
    static const flex_t railSigns[3]={0.0f,-1.0f,1.0f};
    int maxSteps=steps;
    for (int ri=0;ri<3;ri++) {
        flex_t off=railSigns[ri]*halfWidth;
        rdVector3 start={pos.x+px*off,pos.y+py*off,pos.z+0.03f};
        if (ri>0 && !Bot_Clear(self,hint,(rdVector3){pos.x,pos.y,pos.z+0.03f},start,self->moveSize*0.55f,0)) {
            if (Bot_WallBetween(self,hint,(rdVector3){pos.x,pos.y,pos.z+0.03f},start,self->moveSize*0.55f))
                continue;
            return 0;
        }
        rdVector3 prev=start;
        SithSector *curSec=hint;
        flex_t prevZ=pos.z;
        int limit=(ri==0) ? steps : maxSteps;
        for (int i=1;i<=limit;i++) {
            flex_t d=step*(flex_t)i;
            rdVector3 p={start.x+ux*d,start.y+uy*d,prevZ+0.03f}, floor;
            SithSector *fsec=NULL;
            if (!Bot_Clear(self,curSec,prev,p,self->moveSize*0.60f,0)) {
                /* A genuine solid wall (e.g. Bespin lower elevator room doorway
                   ahead of a 0.50u walkway) stops forward coasting safely before
                   any void; never treat a FALLDEATH adjoin as a solid wall! */
                if (Bot_WallBetween(self,curSec,prev,p,self->moveSize*0.60f)) {
                    if (ri==0) {
                        if (i<2) return 0;
                        maxSteps=i-1;
                    }
                    break;
                }
                return 0;
            }
#ifdef JKBOT_SBX_ACTIVE
            if (Bot_SbxActive() ? Bot_SbxDropIsTrueHazard(self,p,curSec,NULL,NULL)
                                : Bot_DropIsLethal(p,curSec)) return 0;
#else
            if (Bot_DropIsLethal(p,curSec)) return 0;
#endif
            if (!Bot_Floor(p,curSec,BOT_FOOT_HEIGHT+0.35f,&floor,&fsec)) return 0;
            if (Bot_SectorLethalTrap(self,floor,fsec)) return 0;
            if (Bot_SectorUnstable(fsec)) return 0;
            if (!allowWater && fsec && (fsec->flags&SITH_SECTOR_UNDERWATER)) return 0;
            if (fabsf(floor.z-prevZ)>Bot_Max(BOT_STEP_UP,step*1.55f+0.02f)) return 0;
            prev=(rdVector3){p.x,p.y,floor.z+0.03f};
            prevZ=floor.z;
            if (fsec) curSec=fsec;
        }
    }
    return 1;
}

/* Aligned narrow-catwalk forward run (!diagonal, halfWidth>=moveSize+0.012,
   |v_perp|<=0.22) and medium-bridge strafe-run (diagonal, halfWidth=0.165,
   |v_perp|<=0.14). */
static int Bot_BridgeRunAligned(SithThing *self, rdVector3 pos, SithSector *hint,
                                rdVector3 dir, flex_t dist, int diagonal)
{
    flex_t h=Bot_Horizontal(dir);
    if (!self || h<0.01f) return 0;
    flex_t ux=dir.x/h, uy=dir.y/h;
    flex_t vPerp=fabsf(-uy*self->physicsParams.vel.x+ux*self->physicsParams.vel.y);
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) {
        flex_t hw=diagonal ? 0.12f : Bot_Max(self->moveSize*0.70f,0.045f);
        flex_t maxPerp=diagonal ? 0.30f : 0.45f;
        return vPerp<=maxPerp && Bot_BridgeRailClear(self,pos,hint,dir,Bot_Min(dist,0.42f),hw);
    }
#endif
    flex_t maxRailD=(self->actorParams.extraSpeed>0.01f) ? 0.80f : 0.55f;
    if (diagonal)
        return vPerp<=0.14f && Bot_BridgeRailClear(self,pos,hint,dir,Bot_Clamp(dist,0.45f,maxRailD),0.165f);
    flex_t hw=Bot_Max(self->moveSize+0.012f,0.077f);
    flex_t maxFwdRail=(self->actorParams.extraSpeed>0.01f) ? 0.65f : 0.45f;
    return vPerp<=0.22f && Bot_BridgeRailClear(self,pos,hint,dir,Bot_Clamp(dist,0.35f,maxFwdRail),hw);
}

/* True when standing directly on a static solid 3DO fixture (e.g. a crate or
   walkstruct), allowing safe 0-HP dry step-offs (<=0.55u) back onto dry floor. */
static int Bot_OnStaticFixture(const SithThing *self)
{
    return self && (self->attach_flags&SITH_ATTACH_THINGFACE) &&
        self->attachedThing && Bot_StaticFixture(self->attachedThing);
}

/* General steep-drop & unplanned-water cliff guard (100% stock JK1 geometry):
   returns 1 if stepping along dir up to dist drops floor height by > maxDrop
   (when !allowDrop) OR enters SITH_SECTOR_UNDERWATER from dry land when the
   active route leg is NOT an intentional water entry. Solid walls/railings
   that block movement before the edge return 0. */
static int Bot_UnplannedCliffOrWaterDropEx(SithThing *self, rdVector3 pos, SithSector *sector,
                                           rdVector3 dir, flex_t dist, int allowDrop, flex_t maxDrop)
{
    if (!self || !sector || (sector->flags&SITH_SECTOR_UNDERWATER)) return 0;
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive())
        return Bot_SbxUnplannedHazardDrop(self, pos, sector, dir, dist, allowDrop, maxDrop);
#endif
    if (!allowDrop && maxDrop<0.55f && (Bot_OnStaticFixture(self) || nav.crouchEscapeUntil>bot.now))
        maxDrop=0.55f;
    flex_t h=Bot_Horizontal(dir);
    if (h<0.01f || dist<=0.0f) return 0;
    flex_t ux=dir.x/h, uy=dir.y/h;
    flex_t refZ=pos.z;
    if (self->physicsParams.flags&SITH_PF_CROUCHING) {
        rdVector3 p0=pos, flr0; SithSector *fsec0=NULL;
        p0.z+=0.04f;
        if (Bot_Floor(p0,sector,0.35f,&flr0,&fsec0)) refZ=flr0.z;
    }
    int allowWater=Bot_IntentionalWaterLeg(self);
    int steps=(int)ceilf(dist/0.12f);
    if (steps<1) steps=1;
    flex_t step=dist/(flex_t)steps;
    rdVector3 prev=pos;
    SithSector *prevSec=sector;
    for (int i=1;i<=steps;i++) {
        rdVector3 p={pos.x+ux*step*(flex_t)i,pos.y+uy*step*(flex_t)i,prev.z+0.04f};
        if (!Bot_Clear(self,prevSec,prev,p,self->moveSize*0.65f,0)) return 0;
        SithSector *pSec=Bot_SectorAt(&p,prevSec);
        if (!allowWater && pSec && (pSec->flags&SITH_SECTOR_UNDERWATER)) return 1;
        flex_t probeDepth=allowDrop ? (BOT_MAX_DROP+0.30f) : (BOT_FOOT_HEIGHT+maxDrop+0.12f);
        rdVector3 flr; SithSector *fsec=NULL;
        int okFlr=Bot_Floor(p,pSec ? pSec : prevSec,probeDepth,&flr,&fsec);
        if (!okFlr || p.z-flr.z>(Main_bMotsCompat ? 0.36f : 0.035f)) {
            rdVector3 brFloor; SithSector *brSec=NULL;
            if (Bot_DoorPocketBridge(p,pSec ? pSec : prevSec,&brFloor,&brSec)) {
                flr=brFloor; fsec=brSec; okFlr=1;
            }
        }
        if (!okFlr || Bot_SectorLethalTrap(self,flr,fsec)) {
            return 1;
        }
        if ((allowDrop || maxDrop>0.60f) && Bot_DropIsLethal(p,pSec ? pSec : prevSec)) return 1;
        if (!allowWater && fsec && (fsec->flags&SITH_SECTOR_UNDERWATER)) return 1;
        if (refZ-flr.z>(allowDrop ? BOT_MAX_DROP : maxDrop)) return 1;
        prev=flr; prevSec=fsec;
    }
    return 0;
}

static int Bot_UnplannedCliffOrWaterDrop(SithThing *self, rdVector3 pos, SithSector *sector,
                                         rdVector3 dir, flex_t dist)
{
    int allowDrop=(bot.followingRoute && bot.routeMode==BOT_ROUTE_DROP &&
                   self && self->actorParams.health>=30.0f);
    return Bot_UnplannedCliffOrWaterDropEx(self,pos,sector,dir,dist,allowDrop,0.38f);
}

static int Bot_GroundCorridor(SithThing *self, rdVector3 direction, int allowDrop,
                              flex_t lookahead, int sprint, rdVector3 *blockedAt)
{
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) return Bot_SbxGroundCorridor(self,direction,allowDrop,lookahead,sprint,blockedAt);
#endif
    botGroundFailDrop=0;
    botGroundWantDuck=0;
    flex_t length=Bot_Horizontal(direction);
    if (length<0.001f) return 0;
    direction.x/=length; direction.y/=length; direction.z=0;
    rdVector3 to=self->position;
    to.x+=direction.x*lookahead; to.y+=direction.y*lookahead;
    *blockedAt=to;
    /* Follow supporting ground in short segments. A horizontal sweep on a
       walkable uphill ramp intersects its floor, and a long downward probe
       can start underneath that floor. Each small ray starts above the next
       supported surface without inventing clearance above a low ceiling. */
    int steps=(int)ceilf(lookahead/0.075f);
    flex_t step=lookahead/steps;
    flex_t supportedZ=self->position.z;
    if (self->physicsParams.flags&SITH_PF_CROUCHING) {
        rdVector3 p0=self->position, flr0; SithSector *fsec0=NULL;
        p0.z+=0.04f;
        if (Bot_Floor(p0,self->sector,0.35f,&flr0,&fsec0)) supportedZ=flr0.z;
    }
    flex_t startZ=supportedZ;
    int falling=0;
    int allowWater=Bot_IntentionalWaterLeg(self);
    int selfDry=self->sector && !(self->sector->flags&SITH_SECTOR_UNDERWATER) &&
        !(self->physicsParams.flags&SITH_PF_ONWATERSURFACE);
    rdVector3 previous=self->position;
    SithSector *hint=self->sector;
    int fixtureStepOff=!sprint && (Bot_OnStaticFixture(self) || nav.crouchEscapeUntil>bot.now);
    flex_t maxWalkDrop=allowDrop ? BOT_MAX_DROP : (fixtureStepOff ? 0.55f : 0.28f);
    flex_t floorProbe=allowDrop ? (BOT_MAX_DROP+0.3f) : (fixtureStepOff ? 0.75f : 0.43f);
    for (int i=1;i<=steps;i++) {
        rdVector3 p=Bot_Mix(self->position,to,(flex_t)i/steps), floor;
        SithSector *sector;
        p.z=previous.z+0.04f;
        int haveFloor=Bot_Floor(p,hint,floorProbe,&floor,&sector);
        rdVector3 liftFloor; SithSector *liftSec=NULL;
        if (Bot_StandingLiftFloor(self,p,&liftFloor,&liftSec) &&
            (!haveFloor || liftFloor.z>floor.z)) {
            floor=liftFloor; sector=liftSec; haveFloor=1;
        }
        if (!haveFloor || p.z-floor.z>(Main_bMotsCompat ? 0.36f : 0.035f)) {
            rdVector3 brFloor; SithSector *brSec=NULL;
            if (Bot_DoorPocketBridge(p,hint,&brFloor,&brSec)) {
                floor=brFloor; sector=brSec; haveFloor=1;
            }
        }
        if (!haveFloor ||
            Bot_SectorLethalTrap(self,floor,sector) ||
            (selfDry && !allowWater && sector && (sector->flags&SITH_SECTOR_UNDERWATER))) {
            botGroundFailDrop=1; return 0;
        }
        if (sector && !(self->sector->flags&SITH_SECTOR_USETHRUST) &&
            (sector->flags&SITH_SECTOR_USETHRUST) && sector->thrust.z>0.5f &&
            !(bot.followingRoute && bot.routeMode==BOT_ROUTE_JUMP))
            return 0;
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat && sector &&
            !Bot_InRecessedRibPocket(self->position,self->sector,NULL) &&
            Bot_InRecessedRibPocket(floor,sector,NULL))
            return 0;
#endif
        if (sprint && (Bot_SectorNonDryGround(sector) ||
            supportedZ-floor.z>step*1.55f+0.01f)) return 0;
        /* Floor normals already require z>=.55; 1.55 bounds the rise/run
           of those supported slopes, with only a small rounding allowance. */
        if (floor.z-supportedZ>Bot_Min(BOT_STEP_UP,step*1.55f+0.01f) ||
            floor.z-startZ>lookahead*1.55f+0.01f) return 0;
        if (startZ-floor.z>maxWalkDrop) { botGroundFailDrop=1; return 0; }
        if (Bot_CeilingHeightAt(self,floor,sector,0.32f)<0.27f &&
            Bot_CeilingHeightAt(self,self->position,self->sector,0.32f)>=0.27f) {
            botGroundFailDrop=1; return 0;
        }
        if (startZ-floor.z>0.16f &&
            Bot_CeilingHeightAt(self,self->position,self->sector,0.36f)>=0.32f &&
            Bot_CeilingHeightAt(self,floor,sector,0.36f)<0.32f) {
            botGroundFailDrop=1; return 0;
        }
        rdVector3 sweep=floor;
        /* At a ledge the player first clears the edge horizontally, then
           falls. A diagonal body sweep would cut through the upper floor. */
        if (supportedZ-floor.z>step*1.55f+0.01f) falling=1;
        if (falling && floor.z<previous.z) sweep.z=previous.z;
        if (!Bot_Clear(self,hint,previous,sweep,self->collideSize*0.85f,0)) {
            if (sprint || (!(self->physicsParams.flags&SITH_PF_CROUCHING) &&
                !Bot_LowCeilingAt(self,self->position,self->sector) &&
                nav.crouchEscapeUntil<=bot.now)) return 0;
            /* Escape-only crouch corridor when already under a tight ceiling. */
            rdVector3 cSweep=sweep;
            cSweep.z=floor.z-BOT_FOOT_HEIGHT+self->moveSize+0.01f;
            rdVector3 cPrev=previous;
            if (!(self->physicsParams.flags&SITH_PF_CROUCHING) && cPrev.z>cSweep.z) cPrev.z=cSweep.z;
            SithSector *cSec=Bot_SectorAt(&cPrev,hint);
            if (!cSec || !Bot_Clear(self,hint,previous,cPrev,0.02f,0) ||
                !Bot_Clear(self,cSec,cPrev,cSweep,self->collideSize*0.80f,0)) return 0;
            botGroundWantDuck=1;
            sweep=cSweep;
        }
        supportedZ=floor.z; previous=sweep; hint=sector;
    }
    /* The short probes allow contact at their endpoints. For Speed, also
       sweep the full player body continuously across the proposed runway. */
    return !sprint || Bot_Clear(self,self->sector,self->position,previous,self->moveSize,0);
}

static int Bot_SafeDirection(SithThing *self, rdVector3 direction, int allowDrop,
                             flex_t remaining, rdVector3 *blockedAt)
{
    /* Probe beyond stopping distance, not merely the next frame. */
    flex_t lookahead=0.20f+Bot_Min(0.16f,Bot_Horizontal(self->physicsParams.vel)*0.15f);
    lookahead=Bot_Min(lookahead,Bot_Max(0.08f,remaining));
    return Bot_GroundCorridor(self,direction,allowDrop,lookahead,0,blockedAt);
}

/* The stock ground controls add forward thrust (halved backward) and 0.7
   strafe thrust without normalizing the sum. Choose the two ordinary axes
   whose sum points exactly along the wanted direction with the largest
   magnitude the axes allow. Without the diagonal the magnitude is held to one
   forward key's worth. Air and water controls do not halve backward thrust. */
static void Bot_ThrustAxes(SithThing *self,rdVector3 desired,int diagonal)
{
    flex_t c=Bot_Dot(desired,self->orient.lvec), s=Bot_Dot(desired,self->orient.rvec);
    flex_t n=sqrtf(c*c+s*s);
    if (n<0.001f) return;
    c/=n; s/=n;
    flex_t gain=c<0 && self->attach_flags ? 0.5f : 1.0f, k=diagonal ? BOT_DIAGONAL_GAIN : 1.0f;
    if (fabsf(c)>0.0001f) k=Bot_Min(k,gain/fabsf(c));
    if (fabsf(s)>0.0001f) k=Bot_Min(k,BOT_STRAFE_GAIN/fabsf(s));
    bot.axes[INPUT_FUNC_FORWARD]=Bot_Clamp(k*c/gain,-1.0f,1.0f);
    bot.axes[INPUT_FUNC_SLIDE]=Bot_Clamp(k*s/BOT_STRAFE_GAIN,-1.0f,1.0f);
}

/* The run key doubles ground thrust and the diagonal adds a fifth more, so
   stopping takes proportionally more room. Ground speed settles at thrust
   over surface drag, and a coasting actor travels its speed over that drag.
   Returns the floor to check ahead: that coasting distance at the speed the
   bot is about to reach plus a quarter unit, or 0 on footing that is not
   ordinary dry ground. */
static flex_t Bot_Runway(SithThing *self,int run,int diagonal)
{
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) return Bot_SbxRunway(self,run,diagonal);
#endif
    flex_t drag=self->physicsParams.surfDrag;
    flex_t thrust=self->actorParams.maxThrust+self->actorParams.extraSpeed;
    int grounded=(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE))!=0;
    if (!grounded && !bot.keys[INPUT_FUNC_JUMP] && !bot.keys[INPUT_FUNC_DUCK] &&
        self->physicsParams.vel.z<=0.85f && self->physicsParams.vel.z>=-2.20f) {
        /* Preserve Always-Run sprint across slope/curb/step-down skims when
           actively moving over nearby safe floor (while keeping stationary
           unattached actors at 0). */
        flex_t hSpeed=Bot_Horizontal(self->physicsParams.vel);
        rdVector3 p=self->position, flr; SithSector *fsec=NULL;
        p.z+=0.03f;
        if (fabsf(self->physicsParams.vel.z)<0.55f &&
            Bot_Floor(p,self->sector,BOT_FOOT_HEIGHT+0.12f,&flr,&fsec) &&
            fabsf(flr.z-self->position.z)<0.10f &&
            (hSpeed>0.02f || fabsf(self->physicsParams.vel.z)>0.01f)) {
            grounded=1;
        } else if ((hSpeed>0.05f || fabsf(self->physicsParams.vel.z)>0.02f) &&
                   Bot_Floor(p,self->sector,BOT_FOOT_HEIGHT+0.45f,&flr,&fsec) &&
                   !Bot_SectorLethalTrap(self,flr,fsec) &&
                   !Bot_SectorNonDryGround(fsec)) {
            grounded=1;
        }
    }
    if (!grounded || !(drag>=1.0f) || !(thrust>0) ||
        (self->physicsParams.flags&(SITH_PF_CROUCHING|SITH_PF_200000)) ||
        Bot_ActuallyOnWaterSurface(self) ||
        (self->actorParams.flags&SITH_AF_IMMOBILE) ||
        Bot_SectorNonDryGround(self->sector) ||
        ((self->attach_flags&SITH_ATTACH_SURFACE) && self->attachedSurface &&
         (self->attachedSurface->flags&(SITH_SURFACE_VERYDEEPWATER|
                                        SITH_SURFACE_ICY|SITH_SURFACE_VERYICY)))) return 0;
    if ((self->attach_flags&SITH_ATTACH_SURFACE) && self->attachedSurface &&
        (self->attachedSurface->flags&SITH_SURFACE_WATER)) {
        rdVector3 probe=self->position, standing; SithSector *body;
        probe.z+=0.02f;
        if (!Bot_FloorHit(probe,self->sector,BOT_FOOT_HEIGHT+0.06f,&standing,&body,self->attachedSurface))
            return 0;
    }
    flex_t top=thrust*(run ? 2.0f : 1.0f)*(diagonal ? BOT_DIAGONAL_GAIN : 1.0f)/drag;
    flex_t speed=Bot_Max(top,Bot_Horizontal(self->physicsParams.vel));
    return Bot_Clamp(0.18f+speed/drag*0.85f,0.35f,1.65f);
}

/* Allow the run or the diagonal only with a continuous, drop-free,
   full-body-clear floor for the whole runway. */
static int Bot_RunClear(SithThing *self,rdVector3 desired,int run,int diagonal)
{
    rdVector3 blocked;
    flex_t runway=Bot_Runway(self,run,diagonal);
    return runway>0 && Bot_GroundCorridor(self,desired,0,runway,1,&blocked);
}

/* always_run: humans keep Always Run = ON along walkways, ramps, bridges, and
   planned step-downs/water-entries, only refusing sprint when heading into a
   true lethal FALLDEATH pit / hurting trap within stopping runway, OR right at
   an immediate unplanned cliff/water lip (<=0.26u) without a turn node before it. */
static int Bot_RunSafeDrop(SithThing *self,rdVector3 desired,int diagonal,int allowDrop)
{
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) return Bot_SbxRunSafeDrop(self,desired,diagonal,allowDrop);
#endif
    flex_t runway=Bot_Runway(self,1,diagonal), length=Bot_Horizontal(desired);
    bot.tele.runWhy=0;
    if (!(runway>0) || length<0.001f) return 0;
    rdVector3 direction={desired.x/length,desired.y/length,0}, previous=self->position;
    if (Bot_NearLethalDropDir(self,self->position,self->sector,direction,0.34f) &&
        !Bot_BridgeRunAligned(self,self->position,self->sector,direction,runway,diagonal)) {
        bot.tele.runWhy=1; return 0;
    }
    int allowWater=Bot_IntentionalWaterLeg(self);
    /* When following a dry route whose active node sits closer than runway,
       never downshift for a non-lethal edge beyond the turn node! */
    flex_t nonLethalDist=0.26f;
    if (bot.followingRoute && bot.routePos<bot.routeCount) {
        int nextN=bot.route[bot.routePos];
        if (nextN>=0 && nextN<bot.nNodes) {
            rdVector3 toN=Bot_Sub(bot.nodes[nextN].pos,self->position);
            flex_t dn=Bot_Horizontal(toN);
            if (dn>0.02f && (toN.x*direction.x+toN.y*direction.y)/dn>0.50f)
                nonLethalDist=Bot_Min(nonLethalDist,Bot_Max(0.10f,dn));
        }
    }
    int steps=(int)ceilf(runway/0.075f);
    flex_t step=runway/steps, slope=step*1.55f+0.01f, supportedZ=self->position.z, ledges=0;
    SithSector *hint=self->sector;
    for (int i=1;i<=steps;i++) {
        flex_t distAhead=step*(flex_t)i;
        rdVector3 p=self->position, floor; SithSector *sector;
        p.x+=direction.x*distAhead; p.y+=direction.y*distAhead; p.z=previous.z+0.02f;
        /* A wall or a step up first: there is nothing to fall from. */
        if (!Bot_Clear(self,hint,previous,p,self->collideSize*0.85f,0)) return 1;
        /* True lethal abyss or trap anywhere inside stopping runway stops sprint! */
        if (Bot_DropIsLethal(p,hint)) { bot.tele.runWhy=1; return 0; }
        flex_t maxProbe=allowDrop ? (BOT_MAX_DROP+0.35f) : 1.65f;
        if (!Bot_Floor(p,hint,maxProbe,&floor,&sector)) {
            if (!allowDrop && distAhead<=nonLethalDist) { bot.tele.runWhy=1; return 0; }
            return 1;
        }
        if (Bot_SectorLethalTrap(self,floor,sector)) { bot.tele.runWhy=1; return 0; }
        if ((sector->flags&SITH_SECTOR_NOGRAVITY) ||
            (Bot_SectorHasActiveThrust(sector) &&
             !(bot.followingRoute && bot.routeMode==BOT_ROUTE_JUMP && sector->thrust.z>0.5f))) {
            bot.tele.runWhy=2; return 0;
        }
        if (sector->flags&SITH_SECTOR_UNDERWATER) {
            if (!allowWater && distAhead<=nonLethalDist) { bot.tele.runWhy=2; return 0; }
            return 1;
        }
        if (floor.z-supportedZ>Bot_Min(BOT_STEP_UP,slope)) return 1;
        int steppedDown=0;
        if (supportedZ-floor.z>slope) {
            steppedDown=1;
            ledges+=supportedZ-floor.z;
            if (!allowDrop && ledges>0.38f && distAhead<=nonLethalDist) { bot.tele.runWhy=3; return 0; }
        }
        /* Never sprint onto an unrailed ledge/overhang bordering a true FALLDEATH
           abyss (e.g. m4 sec 88 over sec 87, m2 sec 78 over sec 79), unless
           aligned cleanly along a continuous catwalk/bridge corridor. */
        if ((steppedDown || i==steps) &&
            Bot_NearLethalDropDir(self,floor,sector,direction,0.28f) &&
            !Bot_BridgeRunAligned(self,floor,sector,direction,Bot_Max(0.35f,runway-distAhead),diagonal)) {
            bot.tele.runWhy=1; return 0;
        }
        supportedZ=floor.z; previous=floor; hint=sector;
    }
    return 1;
}

static int Bot_RunSafe(SithThing *self,rdVector3 desired,int diagonal)
{
    flex_t dropDz=(bot.followingRoute && bot.routePos>=0 && bot.routePos<bot.routeCount &&
                   bot.route[bot.routePos]>=0 && bot.route[bot.routePos]<bot.nNodes && self)
                  ? (self->position.z-bot.nodes[bot.route[bot.routePos]].pos.z) : 99.0f;
    int allowDrop=(bot.followingRoute && bot.routeMode==BOT_ROUTE_DROP &&
                   Bot_DropSafeForHealth(self,dropDz));
    return Bot_RunSafeDrop(self,desired,diagonal,allowDrop);
}

/* Whether a run is allowed along this direction now. */
static int Bot_RunAllowedDrop(SithThing *self,rdVector3 desired,int diagonal,int allowDrop)
{
    return BT_ON(ALWAYS_RUN) ? Bot_RunSafeDrop(self,desired,diagonal,allowDrop) :
                               Bot_RunClear(self,desired,1,diagonal);
}

static int Bot_RunAllowed(SithThing *self,rdVector3 desired,int diagonal)
{
    return Bot_RunAllowedDrop(self,desired,diagonal,0);
}

/* The surface or thing the last Bot_UseTarget met, if it met one. */
static SithSurface *botUseSurface;
static SithThing *botUseThing;
static int Bot_TrapButton(const SithSurface *surface);
static int Bot_TrapThing(const SithThing *thing);

/* The stock activate test, without its side effects: from the eye, along
   the view, moveSize+0.1 ahead, a COG-linked surface or a captured thing
   that is not an item or a weapon. */
static int Bot_UseTarget(SithThing *self)
{
    rdVector3 eye=self->position, look=self->orient.lvec;
    if (self->type==SITH_THING_ACTOR || self->type==SITH_THING_PLAYER) {
        /* Head pitch tilts the view about the body's right axis. */
        flex_t pitch=self->actorParams.headPYR.x/BOT_DEG, c=cosf(pitch), s=sinf(pitch);
        look.x=self->orient.lvec.x*c+self->orient.uvec.x*s;
        look.y=self->orient.lvec.y*c+self->orient.uvec.y*s;
        look.z=self->orient.lvec.z*c+self->orient.uvec.z*s;
        eye.x+=self->actorParams.eyeOffset.x; eye.y+=self->actorParams.eyeOffset.y; eye.z+=self->actorParams.eyeOffset.z;
    }
    SithSector *sector=Bot_SectorAt(&eye,self->sector);
    botUseSurface=NULL; botUseThing=NULL;
    if (!sector) return 0;
    int found=0;
    sithCollision_SearchForCollisions(sector,self,&eye,&look,self->moveSize+0.1f,0.025f,RAYCAST_2);
    SithCollision *hit;
    while ((hit=sithCollision_PopStack())) {
        if ((hit->type&SITHCOLLISION_WORLD) && hit->surface && (hit->surface->flags&SITH_SURFACE_COG_LINKED)) {
            botUseSurface=hit->surface; found=1; break;
        }
        if ((hit->type&SITHCOLLISION_THING) && hit->pThingCollided && hit->pThingCollided->type!=SITH_THING_ITEM &&
            hit->pThingCollided->type!=SITH_THING_WEAPON && (hit->pThingCollided->flags&SITH_TF_CAPTURED)) {
            botUseThing=hit->pThingCollided; found=1; break;
        }
    }
    sithCollision_DecreaseStackLevel();
    return found;
}

static int Bot_StepIntoMine(SithThing *self, rdVector3 dir, flex_t dist)
{
    if (!self || !BT_ON(HAZARD_AVOID) || nav.nHazards<=0) return 0;
    flex_t hl=Bot_Horizontal(dir);
    if (hl<0.001f) return 0;
    dir.x/=hl; dir.y/=hl; dir.z=0;
    flex_t step=Bot_Clamp(dist,0.18f,0.45f);
    rdVector3 next={self->position.x+dir.x*step,self->position.y+dir.y*step,self->position.z};
    for (int i=0;i<nav.nHazards;i++) {
        const BotHazard *h=&nav.hazards[i];
        if (!h->mine) continue;
        flex_t guard=h->trigger+self->collideSize+0.30f;
        flex_t curD=Bot_Distance(self->position,h->pos);
        flex_t nextD=Bot_Distance(next,h->pos);
        rdVector3 seg=Bot_Sub(next,self->position);
        flex_t len2=Bot_Dot(seg,seg);
        flex_t t=len2>1e-6f ? Bot_Clamp(Bot_Dot(Bot_Sub(h->pos,self->position),seg)/len2,0.0f,1.0f) : 0.0f;
        rdVector3 closest={self->position.x+seg.x*t,self->position.y+seg.y*t,self->position.z+seg.z*t};
        flex_t minD=Bot_Distance(closest,h->pos);
        if (nextD<guard && (nextD<curD-0.01f || minD<curD-0.01f)) return 1;
        if (curD>=guard && minD<guard) return 1;
    }
    return 0;
}

static void Bot_Move(SithThing *self, rdVector3 desired, int allowDrop)
{
    rdVector3 blocked;
    int fast=bot.moveRun, diagonal=bot.moveRun && bot.moveBoost;
    bot.moveRun=bot.moveBoost=0;
    flex_t len=Bot_Horizontal(desired);
    if (len<0.001f) return;
    desired.x/=len; desired.y/=len; desired.z=0;
    int wantDuck=0;
    int mineBlocked=Bot_StepIntoMine(self,desired,len);
    if (mineBlocked || !Bot_SafeDirection(self,desired,allowDrop,len,&blocked)) {
        int primaryDrop=mineBlocked ? 0 : botGroundFailDrop, dropCount=primaryDrop;
        int ctfJoin=nav.ctf && self->actorParams.pPlayer && self->actorParams.pPlayer->teamNum==0;
        if (!mineBlocked) Bot_ObserveBlock(self,desired);
        int ahead=!mineBlocked && !ctfJoin && bot.now>=bot.nextUse && (!BT_ON(BLIND_USE) || BT_ON(TRAP_AVOID)) && Bot_UseTarget(self);
        /* trap_avoid: a trap's switch is never pressed just to get past;
           never press start-room switches (Score Limit) while joining a CTF team. */
        if (!mineBlocked && !ctfJoin && bot.now>=bot.nextUse && (BT_ON(BLIND_USE) || ahead) &&
            !(BT_ON(TRAP_AVOID) && ahead && (Bot_TrapButton(botUseSurface) || Bot_TrapThing(botUseThing)))) {
            bot.keys[INPUT_FUNC_ACTIVATE]=1; bot.nextUse=bot.now+0.8f; bot.tele.uses++;
        }
        /* Steer around players/props/mines without blind strafing over ledges. */
        int found=0;
        static const flex_t angles[]={0.45f,-0.45f,0.85f,-0.85f};
        for (unsigned int i=0;i<sizeof(angles)/sizeof(angles[0]);i++) {
            flex_t a=angles[i]*(bot.recoverySide ? bot.recoverySide : 1);
            rdVector3 side={desired.x*cosf(a)-desired.y*sinf(a),desired.x*sinf(a)+desired.y*cosf(a),0};
            if (!Bot_StepIntoMine(self,side,len) &&
                !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,side,0.38f,0,0.38f) &&
                Bot_SafeDirection(self,side,0,len,&blocked)) {
                desired=side; found=1; wantDuck=botGroundWantDuck; break;
            }
            if (botGroundFailDrop) dropCount++;
        }
        int wantedFast=fast;
        if (!found || (Bot_NearLethalDropDir(self,self->position,self->sector,desired,0.30f) &&
                       !Bot_BridgeRunAligned(self,self->position,self->sector,desired,0.55f,0)))
            fast=diagonal=0;
        else if (diagonal && Bot_NearLethalDropDir(self,self->position,self->sector,desired,0.30f) &&
                 !Bot_BridgeRunAligned(self,self->position,self->sector,desired,0.65f,1))
            diagonal=0;
        if (!found) {
            int fullFallback=0;
            /* Closed sliding/airlock doors (e.g. C3_SASCOLORED.COG / 00_DOOR.COG)
               close their sector adjoins, causing Bot_SafeDirection to stop short
               of sithPlayerActions_Activate reach (moveSize+0.10). Step gently up
               to a captured non-lift path thing directly ahead and activate it. */
            SithThing *doorAhead=NULL; flex_t doorDist=0.45f;
            if (!mineBlocked) for (int ti=0;ti<Bot_ThingCount();ti++) {
                SithThing *t=&bot.world->aThings[ti];
                if (t->type==SITH_THING_FREE || (t->flags&SITH_TF_DESTROYED) ||
                    t->moveType!=SITH_MT_PATH || !(t->flags&SITH_TF_CAPTURED) ||
                    !t->trackParams.aFrames || t->trackParams.loadedFrames<2) continue;
                int isLift=0;
                for (int li=0;li<nav.liftCount && !isLift;li++) isLift=(nav.lifts[li].thing==ti);
                if (isLift) continue;
                rdVector3 toDoor=Bot_Sub(t->position,self->position);
                flex_t dh=Bot_Horizontal(toDoor);
                flex_t maxDoorZ=Main_bMotsCompat ? 1.55f : 0.45f;
                if (dh<0.04f || dh>=doorDist || fabsf(toDoor.z)>maxDoorZ) continue;
                if ((toDoor.x*desired.x+toDoor.y*desired.y)/dh<0.65f) continue;
                doorDist=dh; doorAhead=t;
            }
            if (doorAhead) {
                rdVector3 doorAim=doorAhead->position;
                if (Main_bMotsCompat && fabsf(doorAim.z-self->position.z)>0.22f)
                    doorAim.z=self->position.z;
                if (Main_bMotsCompat) bot.routeAim=1;
                Bot_Aim(self,doorAim,0);
                Bot_ThrustAxes(self,desired,0);
                bot.axes[INPUT_FUNC_FORWARD]*=0.55f; bot.axes[INPUT_FUNC_SLIDE]*=0.55f;
                bot.keys[INPUT_FUNC_FAST]=0;
                if (doorDist<0.28f && bot.now>=bot.nextUse && !bot.previous[INPUT_FUNC_ACTIVATE] &&
                    !(BT_ON(TRAP_AVOID) && Bot_UseTarget(self) && (Bot_TrapButton(botUseSurface) || Bot_TrapThing(botUseThing)))) {
                    bot.keys[INPUT_FUNC_ACTIVATE]=1; bot.nextUse=bot.now+0.8f; bot.tele.uses++;
                }
                return;
            }
            rdVector3 p=self->position, floor; SithSector *sector;
            p.z+=0.10f;
            int underfoot=Bot_Floor(p,self->sector,0.4f,&floor,&sector);
            int onDropRim=!underfoot || primaryDrop || dropCount>=3;
            int lowPocket=Main_bMotsCompat && Bot_CeilingHeightAt(self,self->position,self->sector,0.42f)<0.46f;
            if (!mineBlocked && self->attach_flags && bot.now>=bot.nextJump && underfoot && !onDropRim && !lowPocket) {
                bot.keys[INPUT_FUNC_JUMP]=1; bot.nextJump=bot.now+1.5f;
            }
#ifdef JKBOT_SBX_ACTIVE
            if (!mineBlocked && Bot_SbxActive() && Bot_SbxPitJumpOut(self,desired)) return;
#endif
            /* lip_escape & obstacle sidestep: standing on a lip/drop rim OR clipped
               against a wall corner/door jamb where all 5 forward/49-deg probes
               failed. Search wider safe radial headings so the bot never freezes
               motionless on dry ground! */
            if (!self->attach_flags) return;
            if (BT_ON(LIP_ESCAPE) && onDropRim) {
                for (int i=1;i<=8 && !found;i++) for (int sign=-1;sign<=1 && !found;sign+=2) {
                    flex_t a=sign*i*(flex_t)(M_PI/8);
                    rdVector3 side={desired.x*cosf(a)-desired.y*sinf(a),desired.x*sinf(a)+desired.y*cosf(a),0};
                    if (!Bot_StepIntoMine(self,side,len) &&
                        !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,side,0.34f,0,0.38f) &&
                        Bot_SafeDirection(self,side,0,len,&blocked)) { desired=side; found=1; fullFallback=1; }
                }
                if (!found) {
                    static const flex_t probeDepths[]={0.14f,0.10f,0.07f};
                    for (unsigned pi=0;pi<sizeof(probeDepths)/sizeof(probeDepths[0]) && !found;pi++) {
                        flex_t depth=probeDepths[pi];
                        for (int i=1;i<=8 && !found;i++) for (int sign=-1;sign<=1 && !found;sign+=2) {
                            flex_t a=sign*i*(flex_t)(M_PI/8);
                            rdVector3 side={desired.x*cosf(a)-desired.y*sinf(a),desired.x*sinf(a)+desired.y*cosf(a),0};
                            if (!Bot_StepIntoMine(self,side,depth) &&
                                Bot_GroundCorridor(self,side,0,depth,0,&blocked)) { desired=side; found=1; }
                        }
                    }
                }
                if (found) bot.tele.lipSteps++;
            } else {
                static const flex_t wideAngles[]={1.25f,-1.25f,1.65f,-1.65f,2.10f,-2.10f,2.60f,-2.60f,3.14159f};
                flex_t probeLen=Bot_Min(len,0.28f);
                flex_t wideCliff=Main_bMotsCompat ? Bot_Clamp(probeLen+0.04f,0.18f,0.34f) : 0.34f;
                unsigned maxW=(mineBlocked || Main_bMotsCompat) ? (unsigned)(sizeof(wideAngles)/sizeof(wideAngles[0])) : 6u;
                for (unsigned wi=0;wi<maxW && !found;wi++) {
                    flex_t a=wideAngles[wi]*(bot.recoverySide ? bot.recoverySide : 1);
                    rdVector3 side={desired.x*cosf(a)-desired.y*sinf(a),desired.x*sinf(a)+desired.y*cosf(a),0};
                    if (!Bot_StepIntoMine(self,side,probeLen) &&
                        !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,side,wideCliff,0,0.38f) &&
                        Bot_SafeDirection(self,side,0,probeLen,&blocked)) { desired=side; found=1; fullFallback=1; }
                }
                if (!found) {
                    static const flex_t shortDepths[]={0.16f,0.10f,0.06f};
                    rdVector3 toCenter=Bot_Sub(self->sector->center,self->position); toCenter.z=0;
                    flex_t cLen=Bot_Horizontal(toCenter);
                    for (unsigned di=0;di<sizeof(shortDepths)/sizeof(shortDepths[0]) && !found;di++) {
                        flex_t depth=shortDepths[di];
                        flex_t shortCliff=Bot_Clamp(depth+0.08f,0.15f,0.26f);
                        if (cLen>0.03f && (toCenter.x*desired.x+toCenter.y*desired.y)>-0.10f*cLen) {
                            rdVector3 cDir={toCenter.x/cLen,toCenter.y/cLen,0};
                            if (!Bot_StepIntoMine(self,cDir,depth) &&
                                !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,cDir,shortCliff,0,0.38f) &&
                                Bot_SafeDirection(self,cDir,0,depth,&blocked)) { desired=cDir; found=1; break; }
                        }
                        for (int ri=1;ri<=8 && !found;ri++) for (int sign=-1;sign<=1 && !found;sign+=2) {
                            flex_t a=(flex_t)(sign*ri)*(flex_t)(M_PI/8);
                            rdVector3 side={desired.x*cosf(a)-desired.y*sinf(a),desired.x*sinf(a)+desired.y*cosf(a),0};
                            if (!Bot_StepIntoMine(self,side,depth) &&
                                !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,side,shortCliff,0,0.38f) &&
                                Bot_SafeDirection(self,side,0,depth,&blocked)) { desired=side; found=1; }
                        }
                    }
                }
            }
            if (!found) return;
            /* Preserve Always-Run on full-corridor sidesteps around pillars/peers/
               corners (Bot_RunAllowedDrop below still enforces stopping runway!). */
            if (fullFallback && wantedFast && BT_ON(ALWAYS_RUN) &&
                (!Bot_NearLethalDropDir(self,self->position,self->sector,desired,0.30f) ||
                 Bot_BridgeRunAligned(self,self->position,self->sector,desired,0.55f,0)))
                fast=1;
            wantDuck=botGroundWantDuck;
        }
    } else {
        wantDuck=botGroundWantDuck;
    }
    if (!wantDuck && !(self->sector->flags&SITH_SECTOR_UNDERWATER) &&
        (Bot_LowCeilingAt(self,self->position,self->sector) || nav.crouchEscapeUntil>bot.now))
        wantDuck=1;
    if (wantDuck && !(self->sector->flags&SITH_SECTOR_UNDERWATER)) {
        bot.keys[INPUT_FUNC_DUCK]=1;
        fast=diagonal=0;
    }
    fast=fast && BT_ON(RUN);
    diagonal=diagonal && BT_ON(STRAFE_RUN) && BT_ON(EXACT_THRUST);
    bot.tele.moved=1; bot.tele.asked|=fast;
    if (diagonal && !Bot_RunAllowedDrop(self,desired,1,allowDrop)) diagonal=0;
    if (fast && !diagonal && !Bot_RunAllowedDrop(self,desired,0,allowDrop)) { fast=0; bot.tele.refused=1; }
    if (fast) bot.keys[INPUT_FUNC_FAST]=1;
    if (diagonal) bot.boostedAt=bot.now;
    if (BT_ON(EXACT_THRUST)) Bot_ThrustAxes(self,desired,diagonal);
    else {
        bot.axes[INPUT_FUNC_FORWARD]=Bot_Clamp(Bot_Dot(desired,self->orient.lvec),-0.65f,1.0f);
        bot.axes[INPUT_FUNC_SLIDE]=Bot_Clamp(Bot_Dot(desired,self->orient.rvec),-1.0f,1.0f);
    }
}

/* =========================================================================
   Stock JK1 Force Jump Ceiling & Fall-Damage Physics Safety:
   - force_jump.cog: maxDuration = rank * 0.35; if (dur < 0.15 || dur > maxDuration)
     dur = maxDuration; jumpVel = dur + 2.5 added to vel.z.
   - sithPhysics_UpdatePlayerPhysics: vel *= (1 - airDrag*dt); vel.z -= g*dt.
   - sithCollision_CollideHurt (line 1162) & FallHurt (line 588):
     v_hit = -dot(vel, hitNorm); if (v_hit > 2.5) dmg = (v_hit - 2.5)^2 * 45;
     if (dmg > 1.0) DamageThing(self, self, dmg, SITH_DAMAGE_FALL) -> 100% raw HP
     (bypasses item_shields.cog and force_protection.cog).
   ========================================================================= */
static flex_t Bot_StockImpactDamage(flex_t impactVel)
{
    if (impactVel<=2.5f) return 0.0f;
    flex_t dmg=(impactVel-2.5f)*(impactVel-2.5f)*45.0f;
    return dmg>1.0f ? dmg : 0.0f;
}

static flex_t Bot_SafeForceJumpMinHold(void)
{
    /* Guarantee DeactivateBin >= 0.15s despite frameDt jitter so controlled
       Force Jumps never hit force_jump.cog's <0.15s tap-to-max-rank cliff. */
    flex_t dt=bot.frameDt>0.02f ? bot.frameDt : 0.02f;
    return Bot_Clamp(0.15f+dt+0.02f,0.19f,0.30f);
}

static flex_t Bot_ProbeCeilingUp(SithThing *self, rdVector3 origin, SithSector *sec,
                                 flex_t maxDist, rdVector3 *normOut)
{
    rdVector3 up={0,0,1};
    rdVector3 bestNorm={0,0,-1};
    flex_t best=maxDist;
    if (!self || !sec) { if (normOut) *normOut=bestNorm; return 0.0f; }
    flex_t r=(self->moveSize>=0.02f && self->moveSize<=0.25f) ? self->moveSize : 0.065f;
    sithCollision_SearchForCollisions(sec,NULL,&origin,&up,maxDist,r,
                                      RAYCAST_200|RAYCAST_800|RAYCAST_2000);
    SithCollision *hit;
    while ((hit=sithCollision_PopStack())!=NULL) {
        if (hit->type&SITHCOLLISION_ADJOINCROSS) {
            if (hit->surface && hit->surface->pAdjoin &&
                !Bot_SectorSafe(hit->surface->pAdjoin->sector)) {
                if (hit->distance<best) { best=hit->distance; bestNorm=(rdVector3){0,0,-1}; }
                break;
            }
            continue;
        }
        if ((hit->type&SITHCOLLISION_WORLD) ||
            ((hit->type&SITHCOLLISION_THING) && Bot_StaticFixture(hit->pThingCollided))) {
            if (hit->distance<best) {
                best=hit->distance;
                rdVector3 n=hit->hitNorm;
                if (Bot_Len(n)<0.1f && (hit->type&SITHCOLLISION_WORLD) && hit->surface)
                    n=hit->surface->surfaceInfo.face.normal;
                if (Bot_Len(n)<0.1f) n=(rdVector3){0,0,-1};
                bestNorm=n;
            }
            break;
        }
    }
    sithCollision_DecreaseStackLevel();
    if (best<0.0f) best=0.0f;
    if (normOut) *normOut=bestNorm;
    return best;
}

static flex_t Bot_MeasureCeilingClearance(SithThing *self, rdVector3 horizVel, rdVector3 *normOut)
{
    const flex_t maxProbe=1.85f;
    rdVector3 bestNorm={0,0,-1};
    if (!self || !self->sector) { if (normOut) *normOut=bestNorm; return 0.0f; }
    flex_t r=(self->moveSize>=0.02f && self->moveSize<=0.25f) ? self->moveSize : 0.065f;
    flex_t best=Bot_ProbeCeilingUp(self,self->position,self->sector,maxProbe,&bestNorm);
    if (Bot_Horizontal(horizVel)>0.15f && best>0.02f) {
        const flex_t times[2]={0.22f,0.44f};
        for (int k=0;k<2;k++) {
            rdVector3 p={self->position.x+horizVel.x*times[k],
                         self->position.y+horizVel.y*times[k],self->position.z};
            if (!Bot_Clear(self,self->sector,self->position,p,r,1)) break;
            SithSector *psec=Bot_SectorAt(&p,self->sector);
            if (!Bot_SectorSafe(psec)) break;
            rdVector3 n={0,0,-1};
            flex_t h=Bot_ProbeCeilingUp(self,p,psec,maxProbe,&n);
            if (h<best) { best=h; bestNorm=n; }
        }
    }
    if (normOut) *normOut=bestNorm;
    return best;
}

static void Bot_SimulateJumpArc(SithThing *self, flex_t jumpVel, flex_t ceilClear,
                                rdVector3 ceilNorm, flex_t evalAtAirTime,
                                flex_t *apexOut, flex_t *zAtTimeOut,
                                flex_t *ceilHitVelOut, flex_t *ceilDmgOut,
                                flex_t *landDmgOut)
{
    const flex_t dt=0.01f;
    flex_t g=(bot.world && bot.world->gravity>0.1f) ? bot.world->gravity : 4.0f;
    if (self && (self->physicsParams.flags&SITH_PF_PARTIALGRAVITY)) g*=0.5f;
    flex_t drag=(self && isfinite(self->physicsParams.airDrag) && self->physicsParams.airDrag>=0.0f)
                ? self->physicsParams.airDrag : 0.5f;
    flex_t decay=Bot_Max(0.0f,1.0f-drag*dt);
    flex_t vx=self ? self->physicsParams.vel.x : 0.0f;
    flex_t vy=self ? self->physicsParams.vel.y : 0.0f;
    flex_t vz=(self ? self->physicsParams.vel.z : 0.0f)+jumpVel;
    flex_t z=0.0f, zMax=0.0f, zAt=0.0f, ceilHitVel=0.0f, ceilDmg=0.0f, landDmg=0.0f;
    int evalDone=(evalAtAirTime<=0.0f);
    if (ceilClear<=0.005f && vz>0.0f) {
        flex_t vn=-(vx*ceilNorm.x+vy*ceilNorm.y+vz*ceilNorm.z);
        if (vn<0.0f) vn=vz;
        ceilHitVel=vn;
        ceilDmg=Bot_StockImpactDamage(vn);
        vz=0.0f;
    }
    for (int step=1;step<=350;step++) {
        flex_t t=step*dt;
        vx*=decay; vy*=decay;
        vz=vz*decay-g*dt;
        flex_t nz=z+vz*dt;
        if (vz>0.0f && nz>=ceilClear) {
            flex_t vn=-(vx*ceilNorm.x+vy*ceilNorm.y+vz*ceilNorm.z);
            if (vn<0.0f) vn=vz;
            if (vn>ceilHitVel) {
                ceilHitVel=vn;
                flex_t cd=Bot_StockImpactDamage(vn);
                if (cd>ceilDmg) ceilDmg=cd;
            }
            z=ceilClear;
            if (z>zMax) zMax=z;
            vz=-0.0001f*vz;
        } else {
            z=nz;
            if (z>zMax) zMax=z;
        }
        if (!evalDone && t>=evalAtAirTime) {
            zAt=Bot_Max(0.0f,z);
            evalDone=1;
        }
        if (vz<0.0f && z<=0.0f) {
            landDmg=Bot_StockImpactDamage(-vz);
            if (!evalDone) { zAt=0.0f; evalDone=1; }
            break;
        }
    }
    if (apexOut) *apexOut=zMax;
    if (zAtTimeOut) *zAtTimeOut=zAt;
    if (ceilHitVelOut) *ceilHitVelOut=ceilHitVel;
    if (ceilDmgOut) *ceilDmgOut=ceilDmg;
    if (landDmgOut) *landDmgOut=landDmg;
}

/* Highest controlled non-tap Force Jump hold (s) with zero ceiling impact damage
   (v_hit <= 2.42 u/s safety margin below 2.50 u/s) and optional zero flat-ground
   landing damage. Returns 0.0 if even minHold would hit the ceiling dangerously. */
static flex_t Bot_SafeMaxForceJumpHold(SithThing *self, flex_t ceilClear,
                                       rdVector3 ceilNorm, int allowLandingDmg)
{
    if (!self) return 0.0f;
    int rank=(int)sithInventory_GetInventory(self,SITHBIN_F_JUMP);
    if (rank<1) return 0.0f;
    if (rank>4) rank=4;
    flex_t maxDur=rank*0.35f;
    flex_t minHold=Bot_SafeForceJumpMinHold();
    if (minHold>maxDur) minHold=maxDur;
    flex_t best=0.0f;
    for (int i=0;i<=26;i++) {
        flex_t h=minHold+(maxDur-minHold)*((flex_t)i/26.0f);
        flex_t chv=0.0f, cdmg=0.0f, ldmg=0.0f;
        Bot_SimulateJumpArc(self,2.5f+h,ceilClear,ceilNorm,0.0f,NULL,NULL,&chv,&cdmg,&ldmg);
        if (chv<=2.42f && cdmg<=0.0f && (allowLandingDmg || ldmg<=0.0f)) best=h;
        else break;
    }
    return best;
}

#include "AI/jkBotRunJump.inc"
#include "AI/jkBotNavigate.inc"
#include "AI/jkBotHearing.inc"

static int botTacticsV2ForceConserve;

#include "AI/jkBotForce.inc"
#include "AI/jkBotOrdnance.inc"
#include "AI/jkBotMots.inc"
#include "AI/jkBotSbx.inc"
#include "AI/jkBotSbxLoco.inc"

/* =========================================================================
   v147 Terminator Combat Primitives (100% general stock mechanics):
   - 360-deg incoming projectile evasion (explosive jump + bolt sidestep)
   - Around-the-corner cover splash & sound-driven choke pre-firing
   - Rail Detonator secondary (FIRE2) proximity/sticky trap placement
   - Saber-rusher diagonal kite -> Snap-180 Force-Jump Conc/Rail air blast
   - Hop-elevated downward splash & overhead saber jump-slash
   ========================================================================= */

typedef struct {
    int kind;             /* 0=none, 1=bolt, 2=explosive */
    int wantJump;         /* 1 if projectile threatens floor/body vertically */
    int lateralOk;        /* 1 if evadeDir is clear and safe */
    flex_t eta;           /* predicted time to impact (s) */
    flex_t impDist;       /* distance from self to predicted impact (u) */
    flex_t blastRange;    /* explosion blast range (u) */
    flex_t blastDamage;   /* explosion max damage */
    flex_t directDamage;  /* direct hit weapon damage */
    flex_t miss;          /* closest approach distance to projectile ray */
    int damageType;       /* explosion damageclass bitmask (4=fire, 8=magic) */
    rdVector3 impPos;     /* predicted impact position */
    rdVector3 evadeDir;   /* best safe horizontal escape vector */
} BotEvadeThreat;

/* Exact stock JK1 blast falloff (sithExplosion.c:89-90) + shield/Protection/Absorb
   mitigation (item_shields.cog, force_protection.cog, force_absorb.cog) -> raw HP loss. */
static flex_t Bot_StockBlastHpLoss(SithThing *self, flex_t dist, flex_t range,
                                   flex_t maxDmg, flex_t directDmg, flex_t miss, int damageType)
{
    if (!self) return 0.0f;
    flex_t collide=(self->collideSize>0.01f) ? self->collideSize : 0.065f;
    flex_t raw=0.0f;
    if (range>0.05f && dist<=range+collide) {
        flex_t v3=Bot_Max(0.0f,dist-collide)/range;
        flex_t scale=Bot_Clamp(1.0f-v3*v3,0.25f,1.0f);
        raw+=scale*maxDmg;
    }
    if (miss<=collide+0.08f && directDmg>0.0f) raw+=directDmg;
    if (raw<=0.0f) return 0.0f;
    if ((damageType&8) && sithInventory_IsInventoryActivated(self,SITHBIN_F_ABSORB))
        return 0.0f;
    if ((damageType&(2|4|8|16)) && sithInventory_IsInventoryActivated(self,SITHBIN_F_PROTECTION)) {
        flex_t armor=sithInventory_GetInventory(self,SITHBIN_FORCEARMOR);
        if (armor>0.0f) {
            if (armor>=raw) return 0.0f;
            raw-=armor;
        }
    }
    if (damageType&(2|4)) {
        flex_t shields=sithInventory_GetInventory(self,SITHBIN_SHIELDS);
        if (shields>0.0f) {
            flex_t left=shields-raw;
            if (left>=50.0f) return 0.0f;
            if (shields>50.0f) { raw-=(shields-50.0f); left=50.0f; }
            if (left<0.0f) left=0.0f;
            raw=raw*(1.0f-left/50.0f);
        }
    }
    return Bot_Max(0.0f,raw);
}

/* Plan a ceiling-aware, stock-physics-faithful jump decision:
   - modeOut: 0=no jump, 1=normal jump (INPUT_FUNC_JUMP), 2=Force Jump (holdOut)
   - Normal / kite / splash / overhead hops (allowCeilingTrade==0): NEVER allow
     ceiling impact damage (v_hit <= 2.42 u/s) or flat-ground landing fall damage.
   - Explosive dodge (allowCeilingTrade==1, threat!=NULL): compares total raw HP
     loss across lateral-only, normal jump, controlled zero-damage Force Jumps,
     and emergency tap/high Force Jump; permits a ceiling-bumping jump ONLY when
     no zero-self-damage option matches it AND ceilDmg+landDmg < avoidedBlastHpDmg
     without suiciding against non-lethal damage. */
static int Bot_PlanSafeForceJump(SithThing *self, flex_t desiredApex,
                                 const BotEvadeThreat *threat, int allowCeilingTrade,
                                 flex_t minMana,
                                 int *modeOut, flex_t *holdOut,
                                 flex_t *ceilDmgOut, flex_t *avoidedDmgOut)
{
    if (modeOut) *modeOut=0;
    if (holdOut) *holdOut=0.0f;
    if (ceilDmgOut) *ceilDmgOut=0.0f;
    if (avoidedDmgOut) *avoidedDmgOut=0.0f;
    if (!self || !self->sector) return 0;
    rdVector3 horizVel={self->physicsParams.vel.x,self->physicsParams.vel.y,0};
    if (threat && threat->lateralOk && Bot_Horizontal(threat->evadeDir)>0.05f) {
        flex_t sp=self->physicsParams.maxVelocity>0.2f ? self->physicsParams.maxVelocity : 1.0f;
        if (sithInventory_IsInventoryActivated(self,SITHBIN_F_SPEED)) sp*=1.8f;
        flex_t dl=Bot_Horizontal(threat->evadeDir);
        horizVel=(rdVector3){threat->evadeDir.x/dl*sp,threat->evadeDir.y/dl*sp,0};
    }
    rdVector3 ceilNorm={0,0,-1};
    flex_t H=Bot_MeasureCeilingClearance(self,horizVel,&ceilNorm);
    flex_t jumpSp=(self->actorParams.jumpSpeed>0.1f) ? self->actorParams.jumpSpeed : 1.5f;
    if (self->physicsParams.flags&SITH_PF_CROUCHING) jumpSp*=0.7f;
    flex_t normApex=0.0f, normZAt=0.0f, normChv=0.0f, normCdmg=0.0f, normLdmg=0.0f;
    Bot_SimulateJumpArc(self,jumpSp,H,ceilNorm,threat ? threat->eta : 0.0f,
                        &normApex,&normZAt,&normChv,&normCdmg,&normLdmg);

    int rank=(int)sithInventory_GetInventory(self,SITHBIN_F_JUMP);
    if (rank>4) rank=4;
    flex_t needMana=Bot_Max(Bot_ForceCost(self,SITHBIN_F_JUMP),minMana);
    int canFJ=bot.forceEnabled && rank>=1 && bot.forceBin<0 && bot.now>=bot.nextForce &&
        !Bot_ActiveCompetitiveGrip(self) &&
        !Bot_NearLethalDrop(self,self->position,self->sector,Main_bMotsCompat ? 1.25f : 0.95f) &&
        Bot_ForceReady(self,SITHBIN_F_JUMP,needMana);
    flex_t maxDur=rank*0.35f;
    flex_t minHold=Bot_SafeForceJumpMinHold();
    if (minHold>maxDur) minHold=maxDur;

    if (!threat || !allowCeilingTrade) {
        /* Routine / combat hop: strictly 0 ceiling dmg & 0 flat-ground landing dmg. */
        if (H<=0.04f) return 0;
        if (canFJ) {
            flex_t maxSafeHold=Bot_SafeMaxForceJumpHold(self,H,ceilNorm,0);
            flex_t chosenHold=0.0f, chosenApex=0.0f;
            if (maxSafeHold>=minHold) {
                for (int i=0;i<=20;i++) {
                    flex_t h=minHold+(maxSafeHold-minHold)*((flex_t)i/20.0f);
                    flex_t ap=0.0f, chv=0.0f, cd=0.0f, ld=0.0f;
                    Bot_SimulateJumpArc(self,2.5f+h,H,ceilNorm,0.0f,&ap,NULL,&chv,&cd,&ld);
                    if (chv<=2.42f && cd<=0.0f && ld<=0.0f) {
                        chosenHold=h; chosenApex=ap;
                        if (ap>=desiredApex) break;
                    }
                }
            }
            if (chosenHold>=minHold && chosenApex>normApex+0.08f) {
                if (modeOut) *modeOut=2;
                if (holdOut) *holdOut=chosenHold;
                return 2;
            }
        }
        /* Ceiling too low for Force Jump to beat normal jump (or Force unavailable):
           use normal jump (0 mana, 0 ceiling damage) if there is headroom. */
        if (normApex>0.06f && normChv<=2.42f && normCdmg<=0.0f) {
            if (modeOut) *modeOut=1;
            return 1;
        }
        return 0;
    }

    /* Explosive-dodge cost-benefit evaluator (threat != NULL && allowCeilingTrade). */
    rdVector3 basePos=self->position;
    if (threat->lateralOk && Bot_Horizontal(threat->evadeDir)>0.05f) {
        flex_t sp=self->physicsParams.maxVelocity>0.2f ? self->physicsParams.maxVelocity : 1.0f;
        if (sithInventory_IsInventoryActivated(self,SITHBIN_F_SPEED)) sp*=1.6f;
        flex_t latShift=Bot_Min(0.85f,sp*threat->eta*0.75f);
        flex_t dl=Bot_Horizontal(threat->evadeDir);
        basePos.x+=threat->evadeDir.x/dl*latShift;
        basePos.y+=threat->evadeDir.y/dl*latShift;
    }
    rdVector3 dGround=Bot_Sub(basePos,threat->impPos);
    flex_t horizDist=Bot_Horizontal(dGround);
    flex_t baseDz=dGround.z;

    /* Candidate 0: stay grounded (lateral sidestep only). */
    flex_t dist0=sqrtf(horizDist*horizDist+baseDz*baseDz);
    flex_t loss0=Bot_StockBlastHpLoss(self,dist0,threat->blastRange,threat->blastDamage,
                                      threat->directDamage,threat->miss,threat->damageType);
    int bestSafeMode=0; flex_t bestSafeHold=0.0f; flex_t bestSafeLoss=loss0;

    /* Candidate 1: normal jump (launches at t=0, 0 mana, 0 self-damage). */
    if (normChv<=2.42f && normCdmg<=0.0f) {
        flex_t dz1=baseDz+normZAt;
        flex_t dist1=sqrtf(horizDist*horizDist+dz1*dz1);
        flex_t miss1=(normZAt>0.16f) ? Bot_Max(threat->miss,normZAt) : threat->miss;
        flex_t loss1=Bot_StockBlastHpLoss(self,dist1,threat->blastRange,threat->blastDamage,
                                          threat->directDamage,miss1,threat->damageType);
        if (loss1<bestSafeLoss-1.5f) {
            bestSafeMode=1; bestSafeHold=0.0f; bestSafeLoss=loss1;
        }
    }

    /* Candidate 2: controlled non-tap Force Jumps (hold in [minHold .. maxDur]).
       Note force_jump.cog launches on key release at t=hold, leaving (eta - hold) air time! */
    int bestTradeMode=0; flex_t bestTradeHold=0.0f;
    flex_t bestTradeLoss=1e9f, bestTradeSelfDmg=0.0f;
    flex_t hp=self->actorParams.health;

    if (canFJ) {
        for (int i=0;i<=12;i++) {
            flex_t h=minHold+(maxDur-minHold)*((flex_t)i/12.0f);
            flex_t airT=threat->eta-h;
            if (airT<=0.02f) continue;
            flex_t ap=0.0f, zAt=0.0f, chv=0.0f, cd=0.0f, ld=0.0f;
            Bot_SimulateJumpArc(self,2.5f+h,H,ceilNorm,airT,&ap,&zAt,&chv,&cd,&ld);
            flex_t selfDmg=cd+ld;
            flex_t dz=baseDz+zAt;
            flex_t dist=sqrtf(horizDist*horizDist+dz*dz);
            flex_t missAdj=(zAt>0.16f) ? Bot_Max(threat->miss,zAt) : threat->miss;
            flex_t blastLoss=Bot_StockBlastHpLoss(self,dist,threat->blastRange,threat->blastDamage,
                                                  threat->directDamage,missAdj,threat->damageType);
            flex_t totalLoss=selfDmg+blastLoss;
            if (chv<=2.42f && selfDmg<=0.0f) {
                if (totalLoss<bestSafeLoss-2.0f) {
                    bestSafeMode=2; bestSafeHold=h; bestSafeLoss=totalLoss;
                }
            } else {
                int lethalSafe=(selfDmg<hp-5.0f) || (bestSafeLoss>=hp && totalLoss<hp);
                if (lethalSafe && totalLoss<bestTradeLoss) {
                    bestTradeMode=2; bestTradeHold=h; bestTradeLoss=totalLoss; bestTradeSelfDmg=selfDmg;
                }
            }
        }
        /* Candidate 3: emergency fast-tap Force Jump (hold=0.06s < 0.15s -> stock
           force_jump.cog launches at t=0.06s with full rank impulse 2.5+maxDur).
           Used ONLY when ceiling is clear OR ceiling-bonk trade strictly saves HP! */
        flex_t tapHold=0.06f;
        flex_t airT=threat->eta-tapHold;
        if (airT>0.02f) {
            flex_t ap=0.0f, zAt=0.0f, chv=0.0f, cd=0.0f, ld=0.0f;
            Bot_SimulateJumpArc(self,2.5f+maxDur,H,ceilNorm,airT,&ap,&zAt,&chv,&cd,&ld);
            flex_t selfDmg=cd+ld;
            flex_t dz=baseDz+zAt;
            flex_t dist=sqrtf(horizDist*horizDist+dz*dz);
            flex_t missAdj=(zAt>0.16f) ? Bot_Max(threat->miss,zAt) : threat->miss;
            flex_t blastLoss=Bot_StockBlastHpLoss(self,dist,threat->blastRange,threat->blastDamage,
                                                  threat->directDamage,missAdj,threat->damageType);
            flex_t totalLoss=selfDmg+blastLoss;
            if (chv<=2.42f && selfDmg<=0.0f) {
                if (totalLoss<bestSafeLoss-2.0f) {
                    bestSafeMode=2; bestSafeHold=tapHold; bestSafeLoss=totalLoss;
                }
            } else {
                int lethalSafe=(selfDmg<hp-5.0f) || (bestSafeLoss>=hp && totalLoss<hp);
                if (lethalSafe && totalLoss<bestTradeLoss) {
                    bestTradeMode=2; bestTradeHold=tapHold; bestTradeLoss=totalLoss; bestTradeSelfDmg=selfDmg;
                }
            }
        }
    }

    /* Permit a ceiling/fall-damage Force Jump ONLY if it strictly beats every
       zero-self-damage option (ceilDmg+landDmg < avoidedBlastHpDmg, margin >= 3 HP). */
    if (bestTradeMode==2 && bestTradeLoss<bestSafeLoss-3.0f) {
        if (modeOut) *modeOut=2;
        if (holdOut) *holdOut=bestTradeHold;
        if (ceilDmgOut) *ceilDmgOut=bestTradeSelfDmg;
        if (avoidedDmgOut) *avoidedDmgOut=bestSafeLoss-(bestTradeLoss-bestTradeSelfDmg);
        bot.tele.fjCeilTrade++;
        return 2;
    }
    if (modeOut) *modeOut=bestSafeMode;
    if (holdOut) *holdOut=bestSafeHold;
    if (avoidedDmgOut) *avoidedDmgOut=Bot_Max(0.0f,loss0-bestSafeLoss);
    return bestSafeMode;
}

/* Scan all active hostile projectiles approaching self (360-deg):
   - Against explosives (+concbullet, +raildet, +force_dest_p*, +thermal):
     returns BotEvadeThreat with exact blast parameters, predicted impact,
     and perpendicular lateral escape vector so Bot_PlanSafeForceJump can choose
     between lateral sidestep, normal jump, safe capped Force Jump, or
     cost-justified emergency ceiling-bump Force Jump.
   - Against narrow bolts (+bryarbolt, +stlaser, +crossbowbolt3, +repeaterball,
     +force_lightning): outputs perpendicular Force-Speed sidestep vector. */
static int Bot_EvadeProjectiles(SithThing *self, BotEvadeThreat *threatOut)
{
    if (threatOut) memset(threatOut,0,sizeof(*threatOut));
    if (!bot.elite || !self || !self->sector || !bot.world || !bot.world->aThings ||
        Bot_SectorNonDryGround(self->sector)) return 0;
    BotEvadeThreat best={0};
    best.eta=1e9f;
    int nThings=Bot_ThingCount();
    for (int i=0;i<nThings;i++) {
        SithThing *w=&bot.world->aThings[i];
        if (w->type!=SITH_THING_WEAPON || !w->sector ||
            (w->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED))) continue;
        SithThing *owner=w;
        for (int hop=0;owner && owner->type!=SITH_THING_PLAYER && hop<4;hop++) {
            if (!owner->pParent || owner->pParent==owner ||
                owner->parentSignature!=owner->pParent->signature) { owner=NULL; break; }
            owner=owner->pParent;
        }
        if (owner==self) continue;
        if (owner && owner->type==SITH_THING_PLAYER && !Bot_EnemyBase(self,Bot_PlayerSlot(owner))) continue;
        flex_t speed=Bot_Len(w->physicsParams.vel);
        if (!isfinite(speed) || speed<0.5f) continue;
        rdVector3 toMe=Bot_Sub(self->position,w->position);
        flex_t dist=Bot_Len(toMe);
        if (!isfinite(dist) || dist<0.05f || dist>18.0f) continue;
        rdVector3 velDir={w->physicsParams.vel.x/speed,w->physicsParams.vel.y/speed,w->physicsParams.vel.z/speed};
        flex_t along=Bot_Dot(toMe,velDir);
        if (along<=0.0f) continue;
        flex_t eta=along/speed;
        if (eta>=0.75f) continue;
        /* Flag Force projectiles (+force_dest_p*, +force_lightning) so Absorb/Protection flashes frame-1! */
        if ((w->weaponParams.damageType&8u) ||
            (w->weaponParams.pExplosionTemplate && (w->weaponParams.pExplosionTemplate->explosionParams.damageType&8u))) {
            if (Bot_Dot(toMe,toMe)-along*along<2.2f*2.2f)
                bot.forceThreatUntil=Bot_Max(bot.forceThreatUntil,bot.now+3.5f);
        }
        flex_t miss2=Bot_Max(0.0f,Bot_Dot(toMe,toMe)-along*along);
        flex_t miss=sqrtf(miss2);
        int isSplash=Bot_IsSplashWeaponThing(w);
        if (isSplash) {
            SithThing *we=w->weaponParams.pExplosionTemplate;
            SithThing *be=w->weaponParams.fleshHitTemplate;
            flex_t blast=we ? we->explosionParams.range : 0.8f;
            flex_t blastDmg=we ? we->explosionParams.damage : 80.0f;
            int dmgType=(we && we->explosionParams.damageType) ? we->explosionParams.damageType : 4;
            if (be && be->type==SITH_THING_EXPLOSION) {
                if (isfinite(be->explosionParams.range)) blast=Bot_Max(blast,be->explosionParams.range);
                if (isfinite(be->explosionParams.damage)) blastDmg=Bot_Max(blastDmg,be->explosionParams.damage);
                if (be->explosionParams.damageType) dmgType|=be->explosionParams.damageType;
            }
            if (!(blast>0.05f) || !isfinite(blast)) blast=0.8f;
            if (!(blastDmg>1.0f) || !isfinite(blastDmg)) blastDmg=80.0f;
            flex_t thresh=blast+0.14f;
            /* Predict where the explosive shell actually impacts floor/wall. */
            rdVector3 imp={w->position.x+velDir.x*along,w->position.y+velDir.y*along,w->position.z+velDir.z*along};
            flex_t impEta=eta;
            sithCollision_SearchForCollisions(w->sector,NULL,&w->position,&velDir,along+2.5f,0.0f,RAYCAST_200|RAYCAST_2000);
            SithCollision *hit;
            while ((hit=sithCollision_PopStack())!=NULL) {
                if ((hit->type&SITHCOLLISION_WORLD) ||
                    ((hit->type&SITHCOLLISION_THING) && Bot_StaticFixture(hit->pThingCollided))) {
                    imp=(rdVector3){w->position.x+velDir.x*hit->distance,
                                    w->position.y+velDir.y*hit->distance,
                                    w->position.z+velDir.z*hit->distance};
                    impEta=hit->distance/speed;
                    break;
                }
            }
            sithCollision_DecreaseStackLevel();
            flex_t impDist=Bot_Distance(self->position,imp);
            if (miss>=thresh && impDist>=thresh) continue;
            if (impEta>=0.52f || (best.kind==2 && impEta>=best.eta)) continue;
            /* Perpendicular escape away from predicted impact + away from walls/pits. */
            flex_t vh=Bot_Horizontal(velDir);
            rdVector3 perp=vh>0.05f ? (rdVector3){-velDir.y/vh,velDir.x/vh,0} : (rdVector3){self->orient.rvec.x,self->orient.rvec.y,0};
            rdVector3 awayImp=Bot_Sub(self->position,imp); awayImp.z=0;
            if (perp.x*awayImp.x+perp.y*awayImp.y<0.0f) { perp.x=-perp.x; perp.y=-perp.y; }
            rdVector3 cand[3]={perp,{-perp.x,-perp.y,0},awayImp};
            rdVector3 chosen={0,0,0};
            int ok=0;
            for (int ci=0;ci<3 && !ok;ci++) {
                rdVector3 blk;
                if (Bot_Horizontal(cand[ci])>0.05f &&
                    !Bot_NearLethalDropDir(self,self->position,self->sector,cand[ci],0.38f) &&
                    !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,cand[ci],0.45f,0,0.38f) &&
                    Bot_SafeDirection(self,cand[ci],0,0.45f,&blk)) {
                    chosen=cand[ci]; ok=1;
                }
            }
            int canJump=(impEta<0.52f && (self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) &&
                         !Bot_NearLethalDrop(self,self->position,self->sector,0.42f));
            if (ok || canJump) {
                best.kind=2; best.wantJump=canJump; best.lateralOk=ok;
                best.eta=impEta; best.impDist=impDist; best.blastRange=blast;
                best.blastDamage=blastDmg;
                best.directDamage=(isfinite(w->weaponParams.damage) && w->weaponParams.damage>0.0f) ? w->weaponParams.damage : 0.0f;
                best.miss=miss; best.damageType=dmgType;
                best.impPos=imp; best.evadeDir=chosen;
            }
        } else {
            /* Narrow bolts: only evade genuinely close intercepting shots
               (hitbox 0.065u + margin = 0.18u, eta < 0.35s) so stray bolts
               never stall diagonal sprint or Force Speed! */
            if (best.kind==2 || eta>=0.35f || miss>=0.18f || eta>=best.eta) continue;
            if (!Bot_Clear(self,w->sector,w->position,self->position,0.0f,1)) continue;
            flex_t vh=Bot_Horizontal(velDir);
            if (vh<0.05f) continue;
            rdVector3 perp={-velDir.y/vh,velDir.x/vh,0};
            rdVector3 closest={w->position.x+velDir.x*along,w->position.y+velDir.y*along,w->position.z+velDir.z*along};
            rdVector3 off=Bot_Sub(self->position,closest);
            if (perp.x*off.x+perp.y*off.y<0.0f) { perp.x=-perp.x; perp.y=-perp.y; }
            rdVector3 blk;
            if (!Bot_NearLethalDropDir(self,self->position,self->sector,perp,0.35f) &&
                !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,perp,0.42f,0,0.38f) &&
                Bot_SafeDirection(self,perp,0,0.35f,&blk)) {
                best.kind=1; best.wantJump=0; best.lateralOk=1; best.eta=eta; best.evadeDir=perp;
            } else {
                perp.x=-perp.x; perp.y=-perp.y;
                if (!Bot_NearLethalDropDir(self,self->position,self->sector,perp,0.35f) &&
                    !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,perp,0.42f,0,0.38f) &&
                    Bot_SafeDirection(self,perp,0,0.35f,&blk)) {
                    best.kind=1; best.wantJump=0; best.lateralOk=1; best.eta=eta; best.evadeDir=perp;
                }
            }
        }
    }
    if (best.kind && threatOut) *threatOut=best;
    return best.kind;
}

/* Helper to inspect explosive weapon parameters (Concussion or Rail). */
static int Bot_ExplosiveParams(SithThing *self, int weapon, flex_t *blastOut, flex_t *radiusOut, flex_t *muzzleRightOut)
{
    if (!Bot_IsExplosiveWeapon(weapon) || weapon==JKBM_SEEKER) return 0;
    if (!Bot_HasWeapon(self,weapon)) return 0;
    SithThing *proj=sithTemplate_GetTemplate(Bot_IsConcussionWeapon(weapon) ? "+concbullet" : "+raildet");
    if (!proj) {
        if (!Main_bMotsCompat) return 0;
        *blastOut=Bot_IsConcussionWeapon(weapon) ? 0.80f : 0.50f;
        *radiusOut=0.015f;
        *muzzleRightOut=Bot_IsConcussionWeapon(weapon) ? 0.0200f : 0.0214f;
        return 1;
    }
    SithThing *wall=proj->weaponParams.pExplosionTemplate;
    SithThing *body=proj->weaponParams.fleshHitTemplate;
    if (!wall || !body || wall->type!=SITH_THING_EXPLOSION || body->type!=SITH_THING_EXPLOSION ||
        !isfinite(wall->explosionParams.range) || !isfinite(body->explosionParams.range)) return 0;
    flex_t blast=Bot_Max(wall->explosionParams.range,body->explosionParams.range);
    if (!(blast>0.05f) || !isfinite(blast)) return 0;
    *blastOut=blast;
    *radiusOut=proj->moveSize;
    *muzzleRightOut=Bot_IsConcussionWeapon(weapon) ? 0.0200f : 0.0214f;
    return 1;
}

/* Aim and fire Concussion/Rail at a verified visible splash point.
   Returns 2 if trigger pressed this tick, 1 if turning onto it, 0 if unsafe. */
static int Bot_FireSplashAtPoint(SithThing *self, int weapon, rdVector3 impact,
                                 flex_t blast, flex_t radius, flex_t muzzleRight, int alternate)
{
    if (bot.sabersOnly || Bot_HeavyGrounded(self,weapon) || Bot_PeacefulNear(self,self->position,8.0f)) return 0;
    if (!Bot_SplashPointSafe(self,impact,blast,radius,0.16f,muzzleRight)) return 0;
    flex_t err=Bot_Aim(self,impact,1);
    if (err>=4.5f) return 1;
    rdMatrix34 aim=self->orient;
    rdMatrix_PreRotate34(&aim,&self->actorParams.headPYR);
    flex_t safeDist=blast+self->collideSize+radius+0.14f;
    rdVector3 bEnd={self->position.x+aim.lvec.x*safeDist,
                    self->position.y+aim.lvec.y*safeDist,
                    self->position.z+aim.lvec.z*safeDist};
    int barrelStaticOnly=!Main_bMotsCompat;
    if (!Bot_Clear(self,self->sector,self->position,bEnd,radius,barrelStaticOnly)) return 1;
    rdVector3 muzzle={self->position.x+aim.lvec.x*0.15f+aim.rvec.x*muzzleRight,
                      self->position.y+aim.lvec.y*0.15f+aim.rvec.y*muzzleRight,
                      self->position.z+aim.lvec.z*0.15f+aim.rvec.z*muzzleRight};
    SithSector *mSec=Bot_SectorAt(&muzzle,self->sector);
    rdVector3 mEnd={muzzle.x+aim.lvec.x*(safeDist-0.15f),
                    muzzle.y+aim.lvec.y*(safeDist-0.15f),
                    muzzle.z+aim.lvec.z*(safeDist-0.15f)};
    if (!mSec || !Bot_Clear(self,mSec,muzzle,mEnd,radius,barrelStaticOnly)) return 1;
    int key=alternate ? INPUT_FUNC_FIRE2 : INPUT_FUNC_FIRE1;
    if (!bot.previous[alternate ? INPUT_FUNC_FIRE1 : INPUT_FUNC_FIRE2]) {
        bot.keys[key]=1;
        return 2;
    }
    return 1;
}

/* Around-the-corner / behind-cover splash when enemy ducked out of LOS (<1.2s stale). */
static int Bot_TryCornerSplash(SithThing *self)
{
    if (!bot.elite || bot.sabersOnly || bot.routeAim || bot.now<bot.nextCornerSplash) return 0;
    int weapon=sithInventory_GetCurrentWeapon(self);
    flex_t blast=0, radius=0, muzzleRight=0;
    if (!Bot_ExplosiveParams(self,weapon,&blast,&radius,&muzzleRight)) return 0;
    if (Bot_IsConcussionWeapon(weapon) && sithInventory_GetInventory(self,SITHBIN_POWER)<16) return 0;
    if (Bot_IsRailWeapon(weapon) && sithInventory_GetInventory(self,SITHBIN_RAILCHARGES)<2) return 0;
    if (Bot_HeavyGrounded(self,weapon)) return 0;
    int bestSlot=-1; flex_t bestAge=1.2f;
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        if (!Bot_KineticEnemyAllowed(self,(int)i) || bot.seenSlotAt[i]<=0.0f) continue;
        flex_t age=bot.now-bot.seenSlotAt[i];
        if (age<0.0f || age>=bestAge) continue;
        SithThing *t=jkPlayer_playerInfos[i].pLocalPlayer;
        if (!t || sithCollision_HasLOS(self,t,0)) continue;
        flex_t d=Bot_Distance(self->position,bot.seenSlotPos[i]);
        if (d<blast+0.55f || d>7.0f) continue;
        bestAge=age; bestSlot=(int)i;
    }
    if (bestSlot<0) return 0;
    flex_t dt=Bot_Min(0.35f,bestAge);
    rdVector3 pred={bot.seenSlotPos[bestSlot].x+bot.seenSlotVel[bestSlot].x*dt,
                    bot.seenSlotPos[bestSlot].y+bot.seenSlotVel[bestSlot].y*dt,
                    bot.seenSlotPos[bestSlot].z};
    SithSector *pSec=Bot_SectorAt(&pred,NULL);
    if (!pSec) { pred=bot.seenSlotPos[bestSlot]; pSec=Bot_SectorAt(&pred,NULL); }
    if (!pSec) return 0;
    if (!Bot_Clear(NULL,pSec,bot.seenSlotPos[bestSlot],pred,0.04f,1)) pred=bot.seenSlotPos[bestSlot];
    rdVector3 bestImpact={0,0,0}; flex_t bestDist=1e9f; int found=0;
    if (Bot_FindSurfaceSplash(self,pred,pSec,blast,radius,0.18f,muzzleRight,&bestImpact,&bestDist)) found=1;
    /* Also probe visible floor tiles stepping from behind-cover pred toward self. */
    rdVector3 toMe=Bot_Sub(self->position,pred); flex_t len=Bot_Horizontal(toMe);
    if (len>0.1f) {
        toMe.x/=len; toMe.y/=len; toMe.z=0;
        static const flex_t fracs[]={0.22f,0.38f,0.52f,0.65f};
        for (unsigned fi=0;fi<sizeof(fracs)/sizeof(fracs[0]);fi++) {
            flex_t step=blast*fracs[fi];
            if (step>=bestDist) break;
            rdVector3 probe={pred.x+toMe.x*step,pred.y+toMe.y*step,pred.z+0.05f}, flr;
            SithSector *fSec=NULL;
            if (!Bot_Floor(probe,pSec,blast*0.55f,&flr,&fSec)) continue;
            flr.z+=2*radius+0.001f-BOT_FOOT_HEIGHT;
            flex_t sd=Bot_Distance(flr,pred);
            if (sd<=blast*0.68f && sd<bestDist && Bot_SplashPointSafe(self,flr,blast,radius,0.18f,muzzleRight)) {
                bestImpact=flr; bestDist=sd; found=1;
            }
        }
    }
    if (!found) return 0;
    int res=Bot_FireSplashAtPoint(self,weapon,bestImpact,blast,radius,muzzleRight,0);
    if (res==2) {
        bot.nextCornerSplash=bot.now+0.50f;
        bot.tele.cornerSplash++;
    }
    return res;
}

/* Rail Detonator secondary (FIRE2): drop a safe sticky/proximity charge on the
   doorway/wall/floor behind us when retreating or pursued out of LOS (<3.5u). */
static int Bot_TryRailSticky(SithThing *self)
{
    if (!bot.elite || bot.sabersOnly || bot.routeAim || bot.now<bot.nextRailSticky) return 0;
    if (Main_bMotsCompat && sithInventory_IsInventoryActivated(self,SITHBIN_F_SPEED)) return 0;
    int railBin=Main_bMotsCompat ? JKBM_RAIL : SITHBIN_RAIL_DETONATOR;
    if (sithInventory_GetCurrentWeapon(self)!=railBin ||
        sithInventory_GetInventory(self,SITHBIN_RAILCHARGES)<2 ||
        Bot_HeavyGrounded(self,railBin)) return 0;
    flex_t blast=0, radius=0, muzzleRight=0;
    if (!Bot_ExplosiveParams(self,railBin,&blast,&radius,&muzzleRight)) return 0;
    int pursuer=-1; flex_t bestD=3.5f;
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        if (!Bot_KineticEnemyAllowed(self,(int)i) || bot.seenSlotAt[i]<=0.0f) continue;
        if (bot.now-bot.seenSlotAt[i]>2.5f) continue;
        SithThing *t=jkPlayer_playerInfos[i].pLocalPlayer;
        if (!t) continue;
        flex_t d=Bot_Distance(self->position,bot.seenSlotPos[i]);
        int retreating=(self->actorParams.health<55.0f);
        if (d<bestD && (retreating || !sithCollision_HasLOS(self,t,0))) { bestD=d; pursuer=(int)i; }
    }
    if (pursuer<0) return 0;
    rdVector3 toE=Bot_Sub(bot.seenSlotPos[pursuer],self->position);
    flex_t h=Bot_Horizontal(toE);
    if (h<1.15f) return 0;
    toE.x/=h; toE.y/=h; toE.z=0;
    static const flex_t dists[]={1.35f,1.80f,2.25f};
    for (unsigned di=0;di<sizeof(dists)/sizeof(dists[0]);di++) {
        if (dists[di]>=h+0.4f) break;
        rdVector3 p={self->position.x+toE.x*dists[di],self->position.y+toE.y*dists[di],self->position.z+0.05f}, flr;
        SithSector *fSec=NULL;
        if (!Bot_Floor(p,self->sector,0.85f,&flr,&fSec)) continue;
        flr.z+=2*radius+0.001f-BOT_FOOT_HEIGHT;
        if (!Bot_SplashPointSafe(self,flr,blast,radius,0.16f,muzzleRight)) continue;
        int res=Bot_FireSplashAtPoint(self,railBin,flr,blast,radius,muzzleRight,1);
        if (res==2) {
            bot.nextRailSticky=bot.now+2.6f;
            bot.tele.railSticky++;
        }
        if (res) return res;
    }
    return 0;
}

/* Pre-fire visible doorway/choke/landing floor when ears hears an enemy footstep,
   weapon, lift, door or respawn closing within 5.5u and no ally is nearby. */
static int Bot_TrySoundPrefire(SithThing *self)
{
    if (!bot.elite || bot.sabersOnly || bot.routeAim || bot.now<bot.nextPrefire) return 0;
    int weapon=sithInventory_GetCurrentWeapon(self);
    flex_t blast=0, radius=0, muzzleRight=0;
    if (!Bot_ExplosiveParams(self,weapon,&blast,&radius,&muzzleRight)) return 0;
    if (Bot_IsConcussionWeapon(weapon) && sithInventory_GetInventory(self,SITHBIN_POWER)<16) return 0;
    if (Bot_IsRailWeapon(weapon) && sithInventory_GetInventory(self,SITHBIN_RAILCHARGES)<2) return 0;
    if (Bot_HeavyGrounded(self,weapon)) return 0;
    BotHeard *r=Bot_Attention();
    if (!r || r->cue.kind==BOT_HEARD_PROJECTILE || bot.now-r->last>0.55f || r->cue.strength<0.25f) return 0;
    flex_t d=Bot_Distance(self->position,r->cue.position);
    if (d<blast+0.60f || d>5.5f) return 0;
    if (Bot_ProtectedNear(self,r->cue.position,blast+1.0f)) return 0;
    SithSector *cSec=Bot_SectorAt(&r->cue.position,self->sector);
    if (!cSec) return 0;
    rdVector3 impact={0,0,0}, flr; SithSector *fSec=NULL;
    rdVector3 probe=r->cue.position; probe.z+=0.08f;
    int found=0;
    if (Bot_Floor(probe,cSec,0.75f,&flr,&fSec)) {
        flr.z+=2*radius+0.001f-BOT_FOOT_HEIGHT;
        if (Bot_SplashPointSafe(self,flr,blast,radius,0.18f,muzzleRight)) { impact=flr; found=1; }
    }
    if (!found) {
        flex_t sDist=1e9f;
        if (Bot_FindSurfaceSplash(self,r->cue.position,cSec,blast,radius,0.18f,muzzleRight,&impact,&sDist))
            found=1;
    }
    if (!found) return 0;
    int res=Bot_FireSplashAtPoint(self,weapon,impact,blast,radius,muzzleRight,0);
    if (res==2) {
        bot.nextPrefire=bot.now+1.1f;
        bot.tele.prefires++;
    }
    return res;
}

/* True when holding Conc/Rail (or any ranged gun vs Carbonite) and a close rusher is closing inside 3.6u. */
/* Returns 1 for Saber/Carbonite rusher kiting, 2 for close/mid gun-vs-gun
   explosive kiting (sprint/Force-Jump away + 180-deg mid-air Conc/Rail splash). */
static int Bot_ShouldSaberKite(SithThing *self, SithThing *target, int weapon, flex_t distance)
{
    if (!bot.elite || bot.sabersOnly || !target || !target->playerInfo) return 0;
    if (!Bot_HasWeapon(self,weapon) || Bot_ActiveCompetitiveGrip(self)) return 0;
    if (!self->sector || Bot_SectorNonDryGround(self->sector)) return 0;
    if (distance>3.6f || distance<0.05f) return 0;
    int enemyWep=Bot_WeaponFromModel(target->playerInfo->rd_thing.model3);
    int enemyCarb=(Main_bMotsCompat && enemyWep==JKBM_CARBONITE);
    rdVector3 toMe=Bot_Sub(self->position,target->position);
    rdVector3 rel=Bot_Sub(target->physicsParams.vel,self->physicsParams.vel);
    flex_t closing=Bot_Dot(rel,toMe)/distance;
    if (enemyCarb) {
        if (Bot_IsMeleeWeapon(weapon) || weapon==JKBM_CARBONITE || weapon==JKBM_EWEB) return 0;
        return (distance<2.4f || closing>-0.15f) ? 1 : 0;
    }
    if (!Bot_IsExplosiveWeapon(weapon)) return 0;
    if (Bot_IsSaberWeapon(enemyWep)) {
        return (distance<2.2f || closing>-0.15f) ? 1 : 0;
    }
    /* Gun-vs-gun Force-Jump explosive kite: when holding Conc/Rail in FF at
       close/mid range (1.15..3.40u) under pressure (enemy explosive/repeater,
       recent damage, <85 HP, or enemy closing), Force-Jump away over dry floor
       and snap-180 mid-air for downward splash! */
    if (!bot.forceEnabled || sithInventory_GetInventory(self,SITHBIN_F_JUMP)<1) return 0;
    if (distance<1.15f || distance>3.40f) return 0;
    int pressured=Bot_IsExplosiveWeapon(enemyWep) ||
        enemyWep==SITHBIN_REPEATER ||
        (Main_bMotsCompat && enemyWep==JKBM_REPEATER) ||
        bot.now<bot.hurtUntil || self->actorParams.health<85.0f || closing>0.05f;
    return pressured ? 2 : 0;
}

/* water_fight: a heavy gun kicks its shooter back 80 force units. Hold it
   through the run-up and the jump, and while the swimmer has all but
   settled on the launch spot; any other gun, or any other moment, fires. */
static int Bot_ExitHoldsFire(SithThing *self,int weapon)
{
    if (!Bot_CombatJumpRecoilGun(weapon) || nav.waterExitUntil<=0) return 0;
    rdVector3 off=Bot_Sub(nav.waterExitStart,self->position);
    int settling=!nav.waterExitPhase && (self->physicsParams.flags&SITH_PF_ONWATERSURFACE) &&
        Bot_Horizontal(off)<0.06f && Bot_Horizontal(self->physicsParams.vel)<0.15f;
    return nav.waterExitPhase==1 || nav.waterExitPhase==2 || settling;
}

static void Bot_ContinueWaterExit(SithThing *self,SithThing *target)
{
    /* Finish or cancel existing powers through the ordinary Force controls.
       A required look-away or held key takes precedence over the jump. */
    Bot_ForceTick(self,NULL,180.0f);
    if (bot.forceAvoid || bot.forceCancel || bot.forceBin>=0) {
        nav.waterExitUntil=0; bot.goal=-1; bot.nextPlan=0;
        return;
    }
    /* water_fight: choose the gun and the shot first, so the climb out can
       look as near the shot as its thrust allows; then shoot when on it. */
    int weapon=0; flex_t distance=0; BotGunShot shot={0};
    nav.exitLookValid=0;
    if (BT_ON(WATER_FIGHT) && target && sithCollision_HasLOS(self,target,0)) {
        distance=Bot_Distance(self->position,target->position);
        weapon=Bot_SelectWeapon(self,distance);
        shot=Bot_ChooseGunShot(self,target,weapon);
        nav.exitLook=shot.aim; nav.exitLookValid=1;
        bot.seenPos=target->position; bot.seenAt=bot.now;
    }
    Bot_Navigate(self);
    if (!nav.exitLookValid) return;
    nav.exitLookValid=0;
    flex_t error=Bot_Aim(self,shot.aim,1); /* measures only: the exit owns the turn */
    if (!Bot_ExitHoldsFire(self,weapon)) Bot_FireGunShot(self,target,weapon,&shot,error,distance);
}

/* Equipment goals keep a stock thing identity and a verified contact, never
   a permanent graph node for a dropped pack. The graph supplies approach legs. */
enum { BOT_EQUIP_PROBES=4 };
typedef struct BotEquipmentRank { int index; flex_t score; } BotEquipmentRank;

static void Bot_RankEquipment(BotEquipmentRank *ranks,int index,flex_t score)
{
    for (int i=0;i<BOT_EQUIP_PROBES;i++) if (score>ranks[i].score) {
        for (int j=BOT_EQUIP_PROBES-1;j>i;j--) ranks[j]=ranks[j-1];
        ranks[i]=(BotEquipmentRank){index,score}; break;
    }
}

/* Append one bounded geometry probe for a rotating candidate. Dense groups of
   drops or anchors on the other side of a wall cannot monopolize every scan. */
static void Bot_RankPackProbe(BotEquipmentRank *ranks,int index,flex_t score,int cursor)
{
    Bot_RankEquipment(ranks,index,score);
    BotEquipmentRank *next=&ranks[BOT_EQUIP_PROBES];
    if (!next->score || ((index>cursor)==(next->index>cursor) ? index<next->index : index>cursor))
        *next=(BotEquipmentRank){index,score};
}

static void Bot_RotatePackProbe(BotEquipmentRank *ranks,int *cursor)
{
    BotEquipmentRank *extra=&ranks[BOT_EQUIP_PROBES];
    if (!extra->score) return;
    *cursor=extra->index;
    for (int i=0;i<BOT_EQUIP_PROBES;i++)
        if (ranks[i].score && ranks[i].index==extra->index) { extra->score=0; break; }
}

static int Bot_SupplyOrder(void)
{ return companion.policy.mode==CP_RESOURCE || companion.policy.mode==CP_RECOVER; }

static flex_t Bot_EquipmentValue(SithThing *self,int index)
{
    SithThing *item=Bot_NavThing(index);
    if (!item || item->type!=SITH_THING_ITEM || !Bot_SectorSafe(item->sector) ||
        (item->flags&SITH_TF_DEAD)) return 0;
    if (item->flags&SITH_TF_DISABLED) {
        if (Bot_Transient(item)) return 0;
        return Bot_RespawnPreRouteValue(self,index);
    }
    if (Bot_LivePack(item)) return Bot_PackValue(self,item);
    if (Bot_LooseWeapon(item)) return Bot_LooseValue(self,item);
    BotPickupKind k=Bot_PickupType(item);
    if (k.kind==BOT_ITEM_WEAPON && (Bot_IsPistolWeapon(k.bin) || Bot_IsSaberWeapon(k.bin))) return 0;
    if (k.kind==BOT_ITEM_AMMO && !Bot_UsesAmmo(self,k.bin)) return 0;
    flex_t value=Bot_ItemValue(self,index);
    if (value<=0) return 0;
    /* A short supply of the heavy weapon's own ammunition is worth chasing
       even after the first rail or concussion shot becomes available. */
    int ammo=k.kind==BOT_ITEM_WEAPON ? k.ammo : k.kind==BOT_ITEM_AMMO ? k.bin : 0;
    int railBin=Main_bMotsCompat ? JKBM_RAIL : SITHBIN_RAIL_DETONATOR;
    int concBin=Main_bMotsCompat ? JKBM_CONC : SITHBIN_CONCUSSION_RIFLE;
    if ((ammo==SITHBIN_RAILCHARGES && sithInventory_GetInventory(self,railBin)>0 &&
         sithInventory_GetInventory(self,ammo)<4) ||
        (Main_bMotsCompat && ammo==JKBM_SEEKRAILS && sithInventory_GetInventory(self,JKBM_SEEKER)>0 &&
         sithInventory_GetInventory(self,ammo)<4) ||
        (Main_bMotsCompat && ammo==JKBM_CARBPELLETS && sithInventory_GetInventory(self,JKBM_CARBONITE)>0 &&
         sithInventory_GetInventory(self,ammo)<5) ||
        (ammo==SITHBIN_POWER && sithInventory_GetInventory(self,concBin)>0 &&
         sithInventory_GetInventory(self,ammo)<32)) value=Bot_Max(value,10.0f);
    return value;
}

/* A submerged pickup must clear the dive threshold to be worth the water. */
static flex_t Bot_GearValue(SithThing *self,int index)
{
    flex_t value=Bot_EquipmentValue(self,index);
    SithThing *item=Bot_NavThing(index);
    return value>0 && value<BT(DIVE_MIN_VALUE) && item && item->sector &&
        (item->sector->flags&SITH_SECTOR_UNDERWATER) ? 0 : value;
}

static int Bot_EquipmentSpan(SithThing *self,BotNode *from,BotNode *to)
{
    flex_t d=Bot_Distance(from->pos,to->pos);
    if (d>2.0f || !Bot_SectorSafe(from->sector) || !Bot_SectorSafe(to->sector)) return 0;
    if ((from->sector->flags^to->sector->flags)&SITH_SECTOR_UNDERWATER) return 0;
    if (from->sector->flags&SITH_SECTOR_UNDERWATER)
        return from->sector==to->sector && Bot_WaterClear(from->sector,from->pos,to->pos,self->moveSize);
    if (d<0.001f) return from->sector==to->sector;
    int drop=0;
    return Bot_WalkableSpan(from,to,&drop,0.001f) && !drop;
}

static int Bot_AtEquipment(SithThing *self,SithThing *item)
{
    if (item->collide==SITH_COLLIDE_SPHERE && item->collideSize>0)
        return Bot_Distance(self->position,item->position)<self->moveSize+item->collideSize &&
               sithCollision_HasLOS(self,item,0);
    return Bot_Distance(self->position,item->position)<0.025f;
}

/* How much a pickup already chosen is favoured over the others. resupply:
   for the first 2.5 seconds after the choice, half again, so the bot does
   not turn back and forth at a waterline as path costs change. */
static flex_t Bot_ArmHold(void)
{
    return BT_ON(RESUPPLY) && bot.now-bot.armAt<2.5f ? 1.5f : 1.15f;
}

static void Bot_ClearEquipment(const char *reason)
{
    if (bot.armItem && bot.traceForce)
        fprintf(stderr,"BOT_GEAR name=%s t=%.2f event=clear item=%d guid=%u signature=%u reason=%s\n",
            bot.name,(double)bot.now,bot.armItem-1,bot.armGuid,bot.armSignature,reason);
    if (bot.armItem && !bot.armDirect && bot.goal==bot.armNode-1) {
        bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
    }
    bot.armItem=bot.armNode=bot.armDirect=0;
}

static int Bot_WetSupply(const SithThing *self,const SithThing *item)
{
    return self->sector && (self->sector->flags&SITH_SECTOR_UNDERWATER) &&
        item && item->sector && (item->sector->flags&SITH_SECTOR_UNDERWATER);
}

static void Bot_ReturnFromDive(const char *reason)
{
    nav.supplyApproach.enteredForGear=0;
    nav.diveEscape=BOT_DIVE_AIR;
    Bot_ClearEquipment(reason);
    bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
}

/* Stock TOUCHED can synchronously destroy the thing or leave it active
   pending a host ACK. Decide while the planned identity is still live. */
void jkBot_ObserveItemTouch(SithThing *player,const SithThing *item)
{
    /* Stock TOUCHED is issued before the server's TAKEN comes back. Once
       the pickup is within reach, clear the lip of a moving lift before
       it carries the body into the alcove ceiling. */
    if (bot.enabled && bot.joined && nav.shelfLift>0 && nav.shelfLift<=nav.liftCount &&
        bot.world==sithWorld_g_pCurrentWorld && player && player==sithPlayer_g_pLocalPlayerThing &&
        item && item==Bot_NavThing(nav.shelfItem-1) &&
        player->attachedThing==Bot_NavThing(nav.lifts[nav.shelfLift-1].thing)) {
        nav.shelfBackUntil=bot.now+0.85f; nav.dismountUntil=bot.now+12.0f;
        nav.ledgeUntil=0; nav.shelfItem=0;
    }
    if (!bot.enabled || !bot.joined || !sithNet_isMulti || !bot.armItem || !Bot_EquipmentMode() ||
        bot.world!=sithWorld_g_pCurrentWorld || !player || player!=sithPlayer_g_pLocalPlayerThing ||
        bot.wasDead || (player->flags&SITH_TF_DEAD) || player->actorParams.health<=0 ||
        player->actorParams.endurance<4000 || !Bot_WetSupply(player,item) ||
        item!=Bot_NavThing(bot.armItem-1) || item->guid!=bot.armGuid || item->signature!=bot.armSignature) return;
    Bot_ReturnFromDive("return-after-contact");
}

static void Bot_RememberFailedApproach(void)
{
    if (!nav.supplyApproach.enteredForGear || bot.now-nav.supplyApproach.enteredAt<BOT_COSTLY_DIVE_SECONDS) return;
    BotFailedApproach *freeEntry=NULL;
    for (int i=0;i<BOT_FAILED_APPROACHES;i++) {
        BotFailedApproach *entry=&nav.supplyApproach.failed[i];
        if (entry->bank==nav.supplyApproach.bank && entry->water==nav.supplyApproach.water) {
            freeEntry=entry; break;
        }
        if (entry->until<=bot.now) freeEntry=entry;
    }
    if (!freeEntry) return;
    nav.supplyApproach.latestRetry=bot.now+BOT_DIVE_RETRY_SECONDS;
    *freeEntry=(BotFailedApproach){nav.supplyApproach.bank,nav.supplyApproach.water,nav.supplyApproach.latestRetry};
    if (bot.traceForce)
        fprintf(stderr,"BOT_GEAR name=%s t=%.2f event=failed-approach bank=%u water=%u retry=%.2f\n",
            bot.name,(double)bot.now,freeEntry->bank->id,freeEntry->water->id,(double)freeEntry->until);
}

static void Bot_CheckGearDive(SithThing *self)
{
    int wet=(self->sector->flags&SITH_SECTOR_UNDERWATER)!=0;
    int plannedAirBank=nav.hadBreathDebt && !self->attach_flags && nav.diveEscape==BOT_DIVE_NONE &&
        nav.objective==BOT_OBJECTIVE_AIR && nav.objectiveRouteNode>=0 && nav.objectiveRouteNode==bot.goal;
    nav.hadBreathDebt=self->actorParams.endurance>0;
    if ((nav.diveEscape==BOT_DIVE_AIR || plannedAirBank) && !self->actorParams.endurance &&
        (!wet || (self->physicsParams.flags&SITH_PF_ONWATERSURFACE))) {
        nav.diveEscape=BOT_DIVE_BANK; nav.diveBank=bot.goal; nav.diveBankUntil=bot.now+6.0f;
    }
    if (nav.diveEscape==BOT_DIVE_BANK && ((!wet && self->attach_flags) || bot.now>=nav.diveBankUntil)) {
        nav.diveEscape=0; bot.armNext=bot.nextPlan=0;
    }
    SithThing *item=Bot_NavThing(bot.armItem-1);
    int wetSupply=Bot_WetSupply(self,item) && item->guid==bot.armGuid && item->signature==bot.armSignature;
    if (!wet && (self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE))) {
        nav.supplyApproach.bank=self->sector;
        nav.supplyApproach.water=NULL; nav.supplyApproach.enteredForGear=0;
    } else if (wet && nav.supplyApproach.bank && !nav.supplyApproach.water) {
        /* Remember the physical crossing even on a dry transit so an
           underwater gear rescan cannot divert the bot into its failed dive. */
        nav.supplyApproach.water=self->sector; nav.supplyApproach.enteredAt=bot.now;
        nav.supplyApproach.enteredForGear=wetSupply;
    }
    if (!wetSupply || !Bot_NeedsAir(self)) return;
    Bot_RememberFailedApproach();
    Bot_RememberFailedDive();
    Bot_ReturnFromDive("air-return");
}

/* Turning back for air before reaching the destination means that way into
   the water did not pay. Remember the entry so the planner prices it out,
   and set the destination aside, for dive_retry seconds. A bot that already
   has what it came for is on its way out and is left alone. */
static void Bot_CheckAirReturn(SithThing *self)
{
    if (!(self->sector->flags&SITH_SECTOR_UNDERWATER)) {
        if (bot.tele.wasWet) bot.entryFrom=bot.entryTo=bot.crossing=0; /* out again: that entry is spent */
        if (bot.crossing && bot.now-bot.crossingAt>2.0f) bot.crossing=0; /* never went in */
        bot.airReturn=0;
        return;
    }
    if (bot.airReturn || BT(DIVE_RETRY)<=0 || !Bot_NeedsAir(self)) return;
    bot.airReturn=1;
    if (nav.diveEscape) return;
    int known=bot.entryFrom>0 && bot.entryTo>0 && bot.entryFrom<=bot.nNodes && bot.entryTo<=bot.nNodes;
    if (known) Bot_RememberCrossing(bot.nodes[bot.entryFrom-1].sector,bot.nodes[bot.entryTo-1].sector);
    if (bot.goal>=0 && bot.goal<bot.nNodes && bot.nodes[bot.goal].avoidUntil<bot.now+BT(DIVE_RETRY))
        bot.nodes[bot.goal].avoidUntil=bot.now+BT(DIVE_RETRY);
    fprintf(stderr,"BOT_WATER name=%s t=%.2f event=air-return entry=%d goal=%d gear=%d seconds=%.1f\n",
        bot.name,(double)bot.now,known,bot.goal,bot.armItem-1,(double)(nav.waterSince>0 ? bot.now-nav.waterSince : 0));
    Bot_ClearEquipment("air-return");
    bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
}

/* pack_hunt: the contact kept for this pack, or NULL when it offers none. A
   pack that moved (a blast, a shove, a slide) starts over. */
static BotPackRoute *Bot_PackRoute(SithThing *self,SithThing *pack)
{
    BotPackRoute *r=NULL, *spare=&nav.packRoutes[0];
    for (int i=0;i<BOT_PACK_ROUTES;i++) {
        BotPackRoute *e=&nav.packRoutes[i];
        if (e->used>0 && e->guid==pack->guid) { r=e; break; }
        if (e->used<spare->used) spare=e;
    }
    if (r && Bot_Distance(r->pos,pack->position)>0.035f) r->used=0;
    if (!r || !(r->used>0)) {
        if (!r) r=spare;
        memset(r,0,sizeof(*r));
        if (!Bot_PackContact(self,pack,&r->end)) return NULL;
        r->guid=pack->guid; r->pos=pack->position;
    }
    r->used=Bot_Max(bot.now,0.001f);
    return r;
}

/* pack_hunt: try a few more graph nodes for a walk onto the pack's contact,
   nearest the pack first. The rotating probe this replaces tried nodes
   nearest the bot, which next to a ledge are the ones below it. */
static void Bot_GrowPackRoute(SithThing *self,BotPackRoute *r)
{
    if (r->exhausted || r->count>=BOT_PACK_APPROACHES) return;
    int list[BOT_PACK_CANDIDATES], n=0;
    flex_t tail[BOT_PACK_CANDIDATES];
    for (int i=0;i<bot.nNodes;i++) {
        flex_t d=Bot_Distance(bot.nodes[i].pos,r->end.pos);
        if (d>2.0f) continue;
        int k;
        if (n<BOT_PACK_CANDIDATES) k=n++;
        else if (d<tail[n-1]) k=n-1;
        else continue;
        while (k>0 && tail[k-1]>d) { list[k]=list[k-1]; tail[k]=tail[k-1]; k--; }
        list[k]=i; tail[k]=d;
    }
    for (int tests=0;r->tested<n && tests<BOT_PACK_TESTS && r->count<BOT_PACK_APPROACHES;tests++) {
        int candidate=list[r->tested++];
        if (Bot_EquipmentSpan(self,&bot.nodes[candidate],&r->end)) r->approach[r->count++]=candidate;
    }
    if (r->tested>=n) r->exhausted=1;
}

/* Trace: what the bot made of a dropped pack, logged when the verdict changes. */
static void Bot_TracePack(SithThing *self,int index,const char *why,flex_t value,flex_t score,flex_t best)
{
    SithThing *pack=Bot_NavThing(index);
    if (!bot.traceForce || !pack || !Bot_LivePack(pack)) return;
    int slot=-1;
    for (int i=0;i<8;i++) if (bot.packTrace[i].why && bot.packTrace[i].guid==pack->guid) { slot=i; break; }
    if (slot<0) {
        slot=bot.packTraceNext; bot.packTraceNext=(bot.packTraceNext+1)%8;
        bot.packTrace[slot].guid=pack->guid; bot.packTrace[slot].why=NULL;
    }
    if (bot.packTrace[slot].why==why) return;
    bot.packTrace[slot].why=why;
    static const char *const names[SITHBIN_RAILCHARGES+1]={
        [SITHBIN_BRYARPISTOL]="bryar",[SITHBIN_STORMTROOPER_RIFLE]="strifle",[SITHBIN_THERMAL_DETONATOR]="thermal",
        [SITHBIN_TUSKEN_PROD]="tusken",[SITHBIN_REPEATER]="repeater",[SITHBIN_RAIL_DETONATOR]="rail",
        [SITHBIN_SEQUENCER_CHARGE]="seq",[SITHBIN_CONCUSSION_RIFLE]="conc",[SITHBIN_LIGHTSABER]="saber",
        [SITHBIN_ENERGY]="energy",[SITHBIN_POWER]="power",[SITHBIN_RAILCHARGES]="railcharges"};
    char contents[160]=""; size_t used=0;
    int count=pack->itemParams.numBins;
    for (int i=0;i<count && i<(int)(sizeof(pack->itemParams.contents)/sizeof(pack->itemParams.contents[0]));i++) {
        int bin=pack->itemParams.contents[i].binIdx;
        if (bin<0 || bin>SITHBIN_RAILCHARGES || !names[bin] || used+24>sizeof(contents)) continue;
        used+=snprintf(contents+used,sizeof(contents)-used,"%s%s:%.0f",used ? "," : "",names[bin],
                       (double)pack->itemParams.contents[i].value);
    }
    rdVector3 above=pack->position; above.z+=BOT_FOOT_HEIGHT+0.02f;
    SithSector *probe=Bot_SectorAt(&above,pack->sector);
    fprintf(stderr,"BOT_PACK name=%s t=%.2f item=%d guid=%u why=%s value=%.1f score=%.2f best=%.2f dist=%.2f wet=%d health=%.0f held=%d near=%d tested=%d pos=%.3f,%.3f,%.3f sector=%d probe=%d probe_wet=%d vel=%.2f attach=%d contents=%s\n",
        bot.name,(double)bot.now,index,(unsigned)pack->guid,why,(double)value,(double)score,(double)best,
        (double)Bot_Distance(self->position,pack->position),(pack->sector->flags&SITH_SECTOR_UNDERWATER)!=0,
        (double)self->actorParams.health,sithInventory_GetCurrentWeapon(self),bot.packNear,bot.packTested,
        (double)pack->position.x,(double)pack->position.y,(double)pack->position.z,(int)pack->sector->id,
        probe ? (int)probe->id : -1,probe && (probe->flags&SITH_SECTOR_UNDERWATER),(double)Bot_Len(pack->physicsParams.vel),
        (int)pack->attach_flags,contents[0] ? contents : "-");
    fflush(stderr);
}

static void Bot_FindEquipment(SithThing *self)
{
    BotEquipmentRank racks[BOT_EQUIP_PROBES]={0},packs[BOT_EQUIP_PROBES+1]={0};
    BotGoalPaths all,restricted;
    const BotGoalPaths *safe=Bot_SearchGoalPaths(self,&all,&restricted);
    int deferDirect=safe!=&all && Bot_OnDeferredCrossing();
    BotNode here={.pos=self->position,.sector=self->sector}, contact={0};
    int anchor=-1, index=-1, direct=0;
    flex_t best=0;
    bot.armNext=bot.now+0.75f;
    for (int i=0;i<bot.nNodes;i++) {
        BotNode *node=&bot.nodes[i]; SithThing *item=Bot_NavThing(node->item);
        if (!item || !Bot_SectorSafe(item->sector) || Bot_Transient(item) || node->avoidUntil>bot.now || Bot_InLiftPit(node->pos) ||
            (!(item->flags&SITH_TF_DISABLED) && Bot_AtEquipment(self,item))) continue;
        if (item->collide==SITH_COLLIDE_SPHERE &&
            Bot_Distance(node->pos,item->position)>=self->moveSize+item->collideSize) continue;
        const BotGoalPaths *paths=safe!=&all && Bot_OptionalSupply(self,item) ? safe : &all;
        if (deferDirect && paths==safe) continue;
        int start=paths->start; const flex_t *distance=paths->distance;
        flex_t value=Bot_GearValue(self,node->item);
        if (value<=0) continue;
        flex_t range=Bot_Distance(here.pos,node->pos);
        flex_t cost=(start>=0 && distance[i]<1e19f) ? distance[i]+Bot_Distance(here.pos,bot.nodes[start].pos) : 1e20f;
        if (bot.armItem==node->item+1) value*=Bot_ArmHold();
        /* Keep a real graph route even when the nearest four apparent
           shortcuts prove to be in disconnected rooms. */
        if (cost<1e19f && i!=start) {
            flex_t score=value/(1.0f+0.28f*cost);
            if (score>best) { best=score; anchor=i; index=node->item; contact=*node; }
        }
        if (range<=2.0f) cost=Bot_Min(cost,range);
        if (cost>=1e19f) continue;
        Bot_RankEquipment(racks,i,value/(1.0f+0.28f*cost));
    }
    int seen[16], nSeen=0;
    bot.packNear=bot.packTested=0;
    const char *verdict[BOT_EQUIP_PROBES+1]={0}; flex_t verdictScore[BOT_EQUIP_PROBES+1]={0};
    int verdictNear[BOT_EQUIP_PROBES+1]={0}, verdictTested[BOT_EQUIP_PROBES+1]={0};
    for (int i=0;i<Bot_ThingCount();i++) {
        SithThing *item=&bot.world->aThings[i];
        if (!Bot_Transient(item)) continue;
        if (!Bot_SectorSafe(item->sector)) { Bot_TracePack(self,i,"unsafe-sector",0,0,0); continue; }
        if (deferDirect && Bot_OptionalSupply(self,item)) { Bot_TracePack(self,i,"deferred",0,0,0); continue; }
        flex_t value=Bot_GearValue(self,i);
        if (value<=0) { Bot_TracePack(self,i,"worthless",value,0,0); continue; }
        if (Bot_AtEquipment(self,item)) continue;
        if (bot.armItem==i+1) value*=Bot_ArmHold();
        if (nSeen<16) seen[nSeen++]=i;
        Bot_RankPackProbe(packs,i,value/(1.0f+0.28f*Bot_Distance(here.pos,item->position)),bot.armPackProbe);
    }
    Bot_RotatePackProbe(packs,&bot.armPackProbe);
    for (int rank=0;rank<BOT_EQUIP_PROBES && racks[rank].score>0;rank++) {
        int i=racks[rank].index;
        BotNode *node=&bot.nodes[i];
        const BotGoalPaths *paths=safe!=&all && Bot_OptionalSupply(self,Bot_NavThing(node->item)) ? safe : &all;
        int start=paths->start; const flex_t *distance=paths->distance;
        int walk=Bot_EquipmentSpan(self,&here,node);
        if (!walk && (start<0 || start==i || distance[i]>=1e19f)) continue;
        flex_t cost=walk ? Bot_Distance(here.pos,node->pos) : distance[i]+Bot_Distance(here.pos,bot.nodes[start].pos);
        flex_t score=Bot_GearValue(self,node->item)/(1.0f+0.28f*cost);
        if (bot.armItem==node->item+1) score*=Bot_ArmHold();
        if (score>best || (walk && score==best)) { best=score; anchor=i; index=node->item; contact=*node; direct=walk; }
    }
    for (int rank=0;rank<=BOT_EQUIP_PROBES && packs[rank].score>0;rank++) {
        int i=packs[rank].index; SithThing *pack=Bot_NavThing(i); BotNode end={0};
        verdict[rank]="no-contact";
        BotPackRoute *kept=NULL;
        if (BT_ON(PACK_HUNT)) {
            if (!(kept=Bot_PackRoute(self,pack))) continue;
            end=kept->end;
        } else if (!Bot_PackContact(self,pack,&end)) continue;
        verdict[rank]="no-approach";
        const BotGoalPaths *paths=safe!=&all && Bot_OptionalSupply(self,pack) ? safe : &all;
        int start=paths->start; const flex_t *distance=paths->distance;
        int walk=Bot_EquipmentSpan(self,&here,&end), approach=-1;
        flex_t cost=Bot_Distance(here.pos,end.pos);
        if (!walk && kept) {
            if (start<0) continue;
            Bot_GrowPackRoute(self,kept);
            verdictNear[rank]=kept->count; verdictTested[rank]=kept->tested;
            for (int k=0;k<kept->count;k++) {
                int candidate=kept->approach[k];
                if (distance[candidate]>=1e19f || bot.nodes[candidate].avoidUntil>bot.now) continue;
                if (candidate==start && !Bot_EquipmentSpan(self,&here,&bot.nodes[start])) continue;
                flex_t via=Bot_Distance(here.pos,bot.nodes[start].pos)+distance[candidate]+
                    Bot_Distance(bot.nodes[candidate].pos,end.pos);
                if (approach<0 || via<cost) { approach=candidate; cost=via; }
            }
            if (approach<0) continue;
        } else if (!walk) {
            BotEquipmentRank near[BOT_EQUIP_PROBES+1]={0};
            if (start<0) continue;
            for (int n=0;n<bot.nNodes;n++) {
                flex_t tail=Bot_Distance(bot.nodes[n].pos,end.pos);
                if (distance[n]<1e19f && bot.nodes[n].avoidUntil<=bot.now && tail<=2.0f) {
                    Bot_RankPackProbe(near,n,1.0f/(1.0f+distance[n]+tail),bot.armAnchorProbe);
                    verdictNear[rank]++;
                }
            }
            Bot_RotatePackProbe(near,&bot.armAnchorProbe);
            for (int n=0;n<=BOT_EQUIP_PROBES && near[n].score>0;n++) {
                int candidate=near[n].index;
                verdictTested[rank]++;
                if (candidate==start && !Bot_EquipmentSpan(self,&here,&bot.nodes[start])) continue;
                if (!Bot_EquipmentSpan(self,&bot.nodes[candidate],&end)) continue;
                approach=candidate;
                cost=Bot_Distance(here.pos,bot.nodes[start].pos)+distance[candidate]+Bot_Distance(bot.nodes[candidate].pos,end.pos);
                break;
            }
            if (approach<0) continue;
        }
        flex_t score=Bot_GearValue(self,i)/(1.0f+0.28f*cost);
        if (bot.armItem==i+1) score*=Bot_ArmHold();
        verdict[rank]="outscored"; verdictScore[rank]=score;
        if (score>best) { best=score; anchor=approach; index=i; contact=end; direct=walk; }
    }
    if (bot.traceForce) {
        for (int rank=0;rank<=BOT_EQUIP_PROBES && packs[rank].score>0;rank++) {
            int i=packs[rank].index;
            bot.packNear=verdictNear[rank]; bot.packTested=verdictTested[rank];
            Bot_TracePack(self,i,i==index ? "chosen" : verdict[rank],Bot_GearValue(self,i),verdictScore[rank],best);
        }
        for (int s=0;s<nSeen;s++) {
            int probed=0;
            for (int rank=0;rank<=BOT_EQUIP_PROBES && packs[rank].score>0;rank++) probed|=packs[rank].index==seen[s];
            bot.packNear=bot.packTested=0;
            if (!probed) Bot_TracePack(self,seen[s],"unranked",Bot_GearValue(self,seen[s]),0,best);
        }
    }
    if (index<0) { Bot_ClearEquipment("no-route"); return; }
    SithThing *item=Bot_NavThing(index);
    const BotGoalPaths *chosen=safe!=&all && Bot_OptionalSupply(self,item) ? safe : &all;
    if (!direct && !(chosen==&all && bot.armItem==index+1 && !bot.armDirect && bot.goal==anchor &&
                     bot.routePos<bot.routeCount)) {
        if (!Bot_SetRoute(chosen->start,anchor,chosen->parent)) { Bot_ClearEquipment("path-limit"); return; }
    } else if (direct && bot.armItem && !bot.armDirect) Bot_ClearEquipment("final-leg");
    if (bot.traceForce && (bot.armItem!=index+1 || bot.armNode!=anchor+1 || bot.armDirect!=direct))
        fprintf(stderr,"BOT_GEAR name=%s t=%.2f event=plan item=%d guid=%u signature=%u pack=%d anchor=%d direct=%d\n",
            bot.name,(double)bot.now,index,(unsigned)item->guid,(unsigned)item->signature,Bot_Transient(item),anchor,direct);
    if (bot.armItem!=index+1 && Bot_LooseWeapon(item)) {
        /* resupply: a pulled gun lasts four seconds; log each one chased. */
        bot.tele.loose++;
        fprintf(stderr,"BOT_GEAR name=%s t=%.2f event=loose item=%d weapon=%d dist=%.2f direct=%d\n",bot.name,(double)bot.now,
            index,Bot_PickupType(item).bin,(double)Bot_Distance(self->position,item->position),direct);
    }
    if (bot.armItem!=index+1 && (item->flags&SITH_TF_DISABLED)) bot.tele.respawnPreRoutes++;
    if (!direct) bot.nextPlan=bot.now+1.5f;
    if (bot.armItem!=index+1) bot.armAt=bot.now;
    bot.armNode=anchor+1; bot.armItem=index+1; bot.armDirect=direct;
    bot.armGuid=item->guid; bot.armSignature=item->signature; bot.armPosition=item->position;
    bot.armContact=contact; nav.pursuitNet=0;
}

static int Bot_ArmingMove(SithThing *self,flex_t enemyDistance)
{
    if (!Bot_EquipmentMode()) { Bot_ClearEquipment("mode"); return 0; }
    if (Bot_ObjectiveUrgent(self) || Bot_NavigationWaiting(self) || nav.seekingSurface ||
        nav.combatJumpUntil>bot.now || bot.nextRecovery>0 || enemyDistance<0.45f ||
        (!self->attach_flags && !(self->sector->flags&SITH_SECTOR_UNDERWATER))) return 0;
    SithThing *item=Bot_NavThing(bot.armItem-1);
    if (bot.armItem && item && self->actorParams.health>=99.5f &&
        Bot_PickupType(item).kind==BOT_ITEM_HEALTH && !Bot_WoundedEnemyNearItem(self,item->position))
        Bot_ClearEquipment("full-hp");
    if (bot.armItem && (!item || item->guid!=bot.armGuid || item->signature!=bot.armSignature ||
        Bot_Distance(item->position,bot.armPosition)>0.035f || Bot_GearValue(self,bot.armItem-1)<=0 ||
        (Bot_DeferSupplyApproaches(self) && Bot_OnDeferredCrossing() && Bot_OptionalSupply(self,item))))
        Bot_ClearEquipment("state-or-contact");
    else if (item && !(item->flags&SITH_TF_DISABLED) && Bot_AtEquipment(self,item)) {
        /* Physics can dispatch TOUCHED after this control frame; if a mode/class
           or cap COG leaves the item undisabled, avoid re-targeting its nodes. */
        if (Bot_WetSupply(self,item) && self->actorParams.endurance>=4000) return 0;
        int touchedIdx=bot.armItem-1;
        if (bot.armNode>0 && bot.armNode<=bot.nNodes) Bot_AvoidNode(&bot.nodes[bot.armNode-1],25.0f);
        for (int ni=0;touchedIdx>=0 && ni<bot.nNodes;ni++)
            if (bot.nodes[ni].item==touchedIdx) Bot_AvoidNode(&bot.nodes[ni],25.0f);
        Bot_ClearEquipment("state-or-contact");
    }
    if (bot.now>=bot.armNext) Bot_FindEquipment(self);
    if (!bot.armItem) return 0;
    /* Waiting near a pad for an imminent respawn: NEVER freeze motionless in
       combat or under fire (would drop run%/Speed and make us a sitting duck). */
    item=Bot_NavThing(bot.armItem-1);
    if (item && (item->flags&SITH_TF_DISABLED) && Bot_Distance(self->position,item->position)<0.35f) {
        if (bot.targetSlot>=0 || bot.now<bot.hurtUntil) return 0;
        int movedPatrol=0;
        flex_t baseAng=bot.now*4.0f;
        for (int pi=0;pi<4 && !movedPatrol;pi++) {
            flex_t ang=baseAng+(flex_t)pi*1.5707963f;
            rdVector3 patrol={cosf(ang),sinf(ang),0}, blk;
            if (!Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,patrol,0.34f,0,0.38f) &&
                Bot_SafeDirection(self,patrol,0,0.24f,&blk)) {
                bot.moveRun=1; bot.moveBoost=0;
                Bot_Move(self,patrol,0);
                movedPatrol=1;
            }
        }
        if (!movedPatrol) return 0;
        bot.followingRoute=1; bot.routeMode=BOT_ROUTE_WALK;
        return 1;
    }
    /* Reach the transient pack by its checked final span before the ordinary
       graph follower retires the approach node at its arrival radius. */
    if (!bot.armDirect && Bot_Transient(Bot_NavThing(bot.armItem-1)) && bot.armNode>0 &&
        Bot_Distance(self->position,bot.nodes[bot.armNode-1].pos)<0.22f) {
        BotNode here={.pos=self->position,.sector=self->sector};
        if (Bot_EquipmentSpan(self,&here,&bot.armContact)) {
            bot.armDirect=1; bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
        }
    }
    if (!bot.armDirect) {
        if (bot.armNode<1 || bot.goal!=bot.armNode-1 || bot.routePos>=bot.routeCount) {
            Bot_ClearEquipment("route-ended"); return 0;
        }
        Bot_Navigate(self);
        return 1;
    }
    rdVector3 to=bot.armContact.pos,delta=Bot_Sub(to,self->position),blocked;
    flex_t remaining=Bot_Horizontal(delta);
    int swim=(self->sector->flags&SITH_SECTOR_UNDERWATER)!=0;
    if ((swim || (remaining>=0.001f && Bot_SafeDirection(self,delta,0,remaining,&blocked))) &&
        Bot_NavDirectMove(self,to,swim)) {
        if (!swim && remaining<=0.035f) {
            rdVector3 direction={delta.x/remaining,delta.y/remaining,0};
            bot.axes[INPUT_FUNC_FORWARD]=0.4f*Bot_Dot(direction,self->orient.lvec);
            bot.axes[INPUT_FUNC_SLIDE]=0.4f*Bot_Dot(direction,self->orient.rvec);
        }
        /* always_run: strafe-run onto the pickup unless the coast past it is
           unsafe; body contact anywhere along the way takes it. */
        if (!swim && BT_ON(ALWAYS_RUN) && remaining>0.12f) {
            bot.tele.moved=bot.tele.asked=1;
            if (BT_ON(STRAFE_RUN) && BT_ON(EXACT_THRUST) && Bot_RunSafe(self,delta,1)) {
                bot.keys[INPUT_FUNC_FAST]=1; bot.boostedAt=bot.now;
                Bot_ThrustAxes(self,delta,1);
            } else if (Bot_RunSafe(self,delta,0)) bot.keys[INPUT_FUNC_FAST]=1;
            else bot.tele.refused=1;
        }
        bot.followingRoute=1; bot.routeMode=swim ? BOT_ROUTE_SWIM : BOT_ROUTE_WALK;
        if (swim) { bot.routeAim=1; Bot_Aim(self,to,0); }
        return 1;
    }
    if (bot.armNode>0 && bot.armNode<=bot.nNodes) Bot_AvoidNode(&bot.nodes[bot.armNode-1],18.0f);
    for (int ni=0;bot.armItem>0 && ni<bot.nNodes;ni++)
        if (bot.nodes[ni].item==bot.armItem-1) Bot_AvoidNode(&bot.nodes[ni],18.0f);
    Bot_ClearEquipment("blocked"); return 0;
}

static flex_t Bot_EngagementForward(int melee,flex_t distance)
{
    if (Main_bMotsCompat && !companion.policy.mode && sithPlayer_g_pLocalPlayerThing) {
        SithThing *self=sithPlayer_g_pLocalPlayerThing;
        SithThing *target=(bot.targetSlot>=0 && bot.targetSlot<JKPLAYER_NUM_INFOS) ?
            jkPlayer_playerInfos[bot.targetSlot].pLocalPlayer : NULL;
        int curW=sithInventory_GetCurrentWeapon(self);
        if (curW==JKBM_EWEB) return 0.0f;
        if (target && Bot_MotsTargetFrozen(target) &&
            (curW==JKBM_CARBONITE || curW==JKBM_SABER || curW==JKBM_FISTS ||
             Bot_MotsIsMagsealDeflectedWeapon(curW)))
            return distance>0.20f ? 1.0f : 0.0f;
        if (curW==JKBM_CARBONITE)
            return distance>1.30f ? 0.90f : distance<0.55f ? -0.45f : 0.0f;
        if (target && Bot_MotsScopeSettling(self,target,distance))
            return 0.0f;
        jkBotMotsProfile prof=Bot_MotsPersonalityProfile(Bot_MotsSelfPersonality(self));
        if (prof.sniper && !melee)
            return distance<prof.preferMin ? -0.75f : distance>prof.preferMax ? 0.45f : 0.0f;
    }
    if (!companion.policy.mode) {
#ifdef JKBOT_SBX_ACTIVE
        if (Bot_SbxActive() && melee && sithPlayer_g_pLocalPlayerThing) {
            int curW=sithInventory_GetCurrentWeapon(sithPlayer_g_pLocalPlayerThing);
            if (curW==JKBSBX_WEAP_LONG) {
                /* Long Saber (0.246 JKU 2x reach): fight at extended sweet spot
                   (0.28..0.42 JKU) instead of crowding inside short-saber range. */
                if (distance<0.24f) return -0.35f;
                if (distance<0.36f) return 0.20f;
                return 1.0f;
            }
        }
#endif
        if (!melee && bot.elite && bot.forceEnabled && bot.competitiveForce && !bot.sabersOnly &&
            sithPlayer_g_pLocalPlayerThing && bot.targetSlot>=0 && bot.targetSlot<JKPLAYER_NUM_INFOS) {
            SithThing *self=sithPlayer_g_pLocalPlayerThing;
            SithThing *target=jkPlayer_playerInfos[bot.targetSlot].pLocalPlayer;
            int curW=sithInventory_GetCurrentWeapon(self);
            if (target && sithInventory_GetInventory(self,SITHBIN_F_GRIP)>0 &&
                !Bot_EnemyProtected(target) && !Bot_EnemyAbsorbing(target)) {
                if (bot.forceBin==SITHBIN_F_GRIP)
                    return distance>0.65f ? 0.90f : 0.0f;
                if (Bot_ActiveCompetitiveGrip(self))
                    return distance>0.85f ? 0.65f : 0.0f;
                if ((!Bot_IsExplosiveWeapon(curW) || !Bot_PullWeapon(target)) &&
                    distance>0.65f && distance<=2.05f &&
                    Bot_ForceReady(self,SITHBIN_F_GRIP,Bot_ForceCost(self,SITHBIN_F_GRIP))) {
                    return distance>0.92f ? 0.80f : distance>0.78f ? 0.35f : 0.0f;
                }
            }
        }
        return melee ? 1.0f : distance>BT(GUN_FAR) ? 0.5f : distance<BT(GUN_NEAR) ? -0.5f : 0.0f;
    }
    flex_t range=companion.policy.range;
    if (!range) {
        if (companion.policy.mode==CP_RECOVER) range=4.0f;
        else if (companion.policy.mode==CP_PRESSURE) range=melee ? 0.25f : 1.0f;
        else range=melee ? 0.3f : 2.0f;
    }
    range*=1.15f-0.30f*companion.policy.risk;
    if (distance>range*1.15f) return melee ? 1.0f : 0.5f+0.3f*companion.policy.risk;
    if (distance<range*0.75f) return -0.65f;
    return 0;
}

static void Bot_LightningTrapDists(SithThing *self, SithThing *target, flex_t *armedSelfDist, flex_t *targetTrapDist);
static int Bot_TrapBaitMove(SithThing *self, SithThing *target, rdVector3 *moveOut);
static int Bot_TrapBusyForBait(void);

#include "red_policy.inc"
#include "red_tactics_v2.inc"
#include "red_custom.h"
static int transferLoadedModel;

/* True when an active, needed Super Shield (or Full Shield vest at low shields)
   sits within maxDist so armed combat bots never skip it. */
static int Bot_NearbySuperShield(SithThing *self, flex_t maxDist, flex_t maxDz)
{
    if (!self) return 0;
    for (int n=0;n<bot.nNodes;n++) {
        int idx=bot.nodes[n].item;
        if (idx<0 || bot.nodes[n].avoidUntil>bot.now) continue;
        SithThing *it=Bot_NavThing(idx);
        if (!it || (it->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED)) || nav.unavailable[idx]) continue;
        if (maxDz>0.0f && fabsf(it->position.z-self->position.z)>maxDz) continue;
        if (Bot_Distance(self->position,it->position)>maxDist) continue;
        BotPickupKind pk=Bot_PickupType(it);
        if (pk.kind==BOT_ITEM_SUPERSHIELD && Bot_GearValue(self,idx)>=18.0f) return 1;
        if (pk.kind==BOT_ITEM_SHIELD && pk.ammo && Bot_GearValue(self,idx)>=12.0f &&
            Bot_Distance(self->position,it->position)<=Bot_Min(maxDist,1.60f)) return 1;
    }
    return 0;
}

/* Head-0 pickup_vs_fight teacher: commit to fighting (0) when armed with a
   loaded strong gun (Concussion/Rail/Repeater), healthy (>=45 HP and >=70
   HP+shields), and facing an opponent in direct LOS within 3.5 units — unless
   a top-tier missing upgrade/health (GearValue>=10) sits right beside us (<0.85u)
   or an active Super Shield sits within 2.8u. */
static int Bot_TeacherPickup(SithThing *self, SithThing *target, flex_t distance)
{
    if (!target) return 1;
    if (Bot_NearbySuperShield(self,2.80f,0.0f) && distance>=0.45f) return 1;
    if (distance<0.45f) return 0;
    int hasStrongLoaded=Main_bMotsCompat ?
        (Bot_HasWeapon(self,JKBM_CONC) || Bot_HasWeapon(self,JKBM_SEEKER) ||
         Bot_HasWeapon(self,JKBM_RAIL) || Bot_HasWeapon(self,JKBM_SCOPE) ||
         Bot_HasWeapon(self,JKBM_CARBONITE) ||
         (Bot_HasWeapon(self,JKBM_REPEATER) && sithInventory_GetInventory(self,JKBM_POWER)>=12)) :
        (Bot_HasWeapon(self,SITHBIN_CONCUSSION_RIFLE) ||
         Bot_HasWeapon(self,SITHBIN_RAIL_DETONATOR) ||
         (Bot_HasWeapon(self,SITHBIN_REPEATER) && sithInventory_GetInventory(self,SITHBIN_POWER)>=12));
    flex_t effHp=self->actorParams.health+sithInventory_GetInventory(self,SITHBIN_SHIELDS);
    if (hasStrongLoaded && self->actorParams.health>=45.0f && effHp>=70.0f && distance<=3.5f) {
        int nearTop=0;
        int curItem=bot.armItem>0 ? bot.armItem-1 :
            (bot.goal>=0 && bot.goal<bot.nNodes ? bot.nodes[bot.goal].item : -1);
        if (curItem>=0) {
            SithThing *it=Bot_NavThing(curItem);
            if (it && !nav.unavailable[curItem] &&
                Bot_Distance(self->position,it->position)<0.85f &&
                Bot_GearValue(self,curItem)>=10.0f) nearTop=1;
        }
        if (!nearTop) {
            for (int n=0;n<bot.nNodes && !nearTop;n++) {
                int idx=bot.nodes[n].item;
                if (idx<0 || bot.nodes[n].avoidUntil>bot.now) continue;
                SithThing *it=Bot_NavThing(idx);
                if (!it || nav.unavailable[idx] || Bot_Distance(self->position,it->position)>=0.85f) continue;
                if (Bot_GearValue(self,idx)>=10.0f) nearTop=1;
            }
        }
        if (!nearTop) return 0;
    }
    return 1;
}

/* Evaluate RED_TACTICS_V3 (or V2) heads and update defensive saber guard,
   mid-air fire commit, trap bait bias, and Force Sight upkeep controls. */
static void Bot_EvalTacticsPolicy(SithThing *self, SithThing *target, flex_t distance,
                                  int weapon, int *outIncoming, rdVector3 *outThreatPos)
{
    int carrying=(nav.ctf && nav.objective==BOT_OBJECTIVE_RETURN);
    int melee=(weapon==SITHBIN_LIGHTSABER || weapon==SITHBIN_FISTS);
    int saberBin=SITHBIN_LIGHTSABER;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) {
        carrying=((nav.ctf || nav.ktfy) && nav.objective==BOT_OBJECTIVE_RETURN);
        melee=Bot_IsMeleeWeapon(weapon);
        saberBin=JKBM_SABER;
    }
#endif
    rdVector3 threatPos={0,0,0};
    int incoming=Bot_IncomingDeflectable(self,&threatPos);
    int splashThreat=Bot_EnemySplashThreat(self,target);
    flex_t armedTrapDist=20.0f, enemyTrapDist=20.0f;
    Bot_LightningTrapDists(self,target,&armedTrapDist,&enemyTrapDist);
    flex_t unseenSec=bot.lastSawAnyEnemyAt>0 ? Bot_Max(0.0f,bot.now-bot.lastSawAnyEnemyAt) : bot.now;
    int hasHeavierGun=Bot_HasHeavierGun(self);
    int canSaberGuard=!bot.sabersOnly && !hasHeavierGun && Bot_HasWeapon(self,saberBin) &&
        !(self->sector->flags&SITH_SECTOR_UNDERWATER) && !splashThreat;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat && canSaberGuard) {
        int tw=target && target->playerInfo ? Bot_WeaponFromModel(target->playerInfo->rd_thing.model3) : -1;
        canSaberGuard=jkBotMots_SaberGuardAllowed(bot.sabersOnly,carrying,hasHeavierGun,
                                                  Bot_MotsHasAnyRangedGun(self),
                                                  target ? Bot_IsMeleeWeapon(tw) : 0,
                                                  self->actorParams.health,distance);
    }
#endif
    int sightActive=sithInventory_IsInventoryActivated(self,SITHBIN_F_SEEING) ? 1 : 0;
    int hasSight=bot.forceEnabled && bot.competitiveForce &&
        sithInventory_IsInventoryAvailable(self,SITHBIN_F_SEEING) &&
        sithInventory_GetInventory(self,SITHBIN_F_SEEING)>0;
    flex_t manaNow=sithInventory_GetInventory(self,SITHBIN_FORCEMANA);

    int teacherPickup=Bot_TeacherPickup(self,target,distance);
    int teacherSaberAgg=target ? (melee && (distance<0.55f || self->actorParams.health>=60.0f)) : 0;
    int teacherForceOff=(bot.forceEnabled && manaNow>=45.0f);
    int teacherCarrierEvade=carrying;
    int teacherSaberBlock=canSaberGuard && incoming>0 &&
        (self->actorParams.health<55.0f || carrying || !hasHeavierGun);
    int teacherMidairFire=target ? ((!Bot_CombatJumpRecoilGun(weapon) || Bot_AirRecoilSafe(self)) &&
        !(self->actorParams.health<25.0f && !self->attach_flags)) : 0;
    int teacherTrapBait=(armedTrapDist<6.5f && enemyTrapDist<5.0f) ||
        (armedTrapDist>=20.0f && enemyTrapDist<5.0f);
    int teacherForceSight=hasSight && !sightActive &&
        ((bot.fairPerception && unseenSec>2.5f && manaNow>=45.0f) ||
         (!bot.fairPerception && manaNow>=120.0f && (!Bot_AbsorbDown(self) || manaNow>=240.0f)));

    RedV2_EvalCombat(self,target,distance,red.life,incoming,armedTrapDist,enemyTrapDist,unseenSec,
                     teacherPickup,teacherSaberAgg,teacherForceOff,teacherCarrierEvade,
                     teacherSaberBlock,teacherMidairFire,teacherTrapBait,teacherForceSight);
    botTacticsV2ForceConserve=(RedV2_HeadLoaded(2) && !redV2.acts[2]);
    botMidairFireCommit=RedV2_HeadLoaded(5) ? redV2.acts[5] : 1;
    botTrapBaitBias=RedV2_HeadLoaded(6) ? redV2.acts[6] : 1;
    botForceSightUpkeep=0; /* v145: revert proactive Force Sight upkeep */

    if (!canSaberGuard) {
        bot.saberGuardUntil=0; bot.saberGuardActive=0;
    } else {
        int wantGuard=RedV2_HeadLoaded(4) ? (redV2.acts[4] && incoming>0) : teacherSaberBlock;
        if (wantGuard) {
            if (bot.now>=bot.saberGuardUntil) {
                bot.tele.saberBlockDraws++;
                fprintf(stderr,"BOT_SABER_GUARD name=%s t=%.2f incoming=%d hp=%.0f dist=%.2f wep=%d\n",
                    bot.name,(double)bot.now,incoming,(double)self->actorParams.health,(double)distance,weapon);
                fflush(stderr);
            }
            bot.saberGuardUntil=bot.now+0.65f;
            bot.saberGuardPos=threatPos;
            bot.saberGuardActive=1;
        } else if (bot.now>=bot.saberGuardUntil) {
            bot.saberGuardActive=0;
        } else if (incoming>0) {
            bot.saberGuardPos=threatPos;
        }
    }
    if (outIncoming) *outIncoming=incoming;
    if (outThreatPos) *outThreatPos=threatPos;
}

static void Bot_Combat(SithThing *self, SithThing *target)
{
    int carrying=((nav.ctf || nav.ktfy) && nav.objective==BOT_OBJECTIVE_RETURN);
    int urgent=bot.nextRecovery>0 || Bot_ObjectiveUrgent(self) || Bot_NavigationWaiting(self) ||
        nav.combatJumpUntil>bot.now || nav.seekingSurface;
    int hasLos=sithCollision_HasLOS(self,target,0);
    if (!hasLos) {
        int inc=0; rdVector3 tpos={0,0,0};
        Bot_EvalTacticsPolicy(self,NULL,20.0f,sithInventory_GetCurrentWeapon(self),&inc,&tpos);
        if (urgent) Bot_Navigate(self);
        else if (!Bot_ArmingMove(self,1e20f)) Bot_Navigate(self);
        flex_t occlDist=(Main_bMotsCompat && bot.seenAt>0.0f && bot.now-bot.seenAt<3.5f)
            ? Bot_Distance(self->position,bot.seenPos) : 2.0f;
        Bot_SelectWeapon(self,occlDist);
        if (!urgent && !bot.routeAim) {
            if (!Bot_TryCornerSplash(self)) Bot_TryRailSticky(self);
        }
        if (bot.now<bot.saberGuardUntil && !bot.routeAim &&
            !bot.keys[INPUT_FUNC_FIRE1] && !bot.keys[INPUT_FUNC_FIRE2])
            Bot_Aim(self,bot.saberGuardPos,1);
        Bot_ForceTick(self,NULL,180.0f); return;
    }
    bot.seenPos=target->position; bot.seenAt=bot.now;
    int tSlot=Bot_PlayerSlot(target);
    if (tSlot>=0 && tSlot<JKPLAYER_NUM_INFOS) {
        bot.seenSlotAt[tSlot]=bot.now;
        bot.seenSlotPos[tSlot]=target->position;
        bot.seenSlotVel[tSlot]=target->physicsParams.vel;
    }
    rdVector3 d=Bot_Sub(target->position,self->position);
    flex_t distance=Bot_Len(d);
    int incoming=0; rdVector3 threatPos={0,0,0};
    Bot_EvalTacticsPolicy(self,target,distance,sithInventory_GetCurrentWeapon(self),&incoming,&threatPos);
    int weapon=Bot_SelectWeapon(self,distance);
    int isSaber=Bot_IsSaberWeapon(weapon);
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) isSaber=jkBotSbx_IsSaberWeapon(weapon);
#endif
    int melee=Bot_IsMeleeWeapon(weapon) || isSaber;
    bot.saberWantThrust=0;
    BotGunShot shot=Bot_ChooseGunShot(self,target,weapon);
    int hgAnchor=!urgent && !carrying && Bot_HighGroundAnchorActive(self,target,weapon,distance,&shot);
    int teacherPickup=Bot_TeacherPickup(self,target,distance);
    if (hgAnchor && !Bot_Starved(self)) {
        /* Hold elevated ridge/balcony instead of dropping off for optional low-ground
           pickups; only yield if a top-tier pickup sits right beside us at this height. */
        int sameLvlTop=0;
        for (int n=0;n<bot.nNodes && !sameLvlTop;n++) {
            int idx=bot.nodes[n].item;
            if (idx<0 || bot.nodes[n].avoidUntil>bot.now) continue;
            SithThing *it=Bot_NavThing(idx);
            if (!it || nav.unavailable[idx] || fabsf(it->position.z-self->position.z)>=0.25f ||
                Bot_Distance(self->position,it->position)>=1.15f) continue;
            if (Bot_GearValue(self,idx)>=10.0f) sameLvlTop=1;
        }
        if (!sameLvlTop) teacherPickup=0;
    }
    /* When intercepting our stolen flag and already point-blank on the actual
       carrier with LOS, let close-quarters combat finish them cleanly instead of
       running past them; against non-carriers stay locked on the intercept route! */
    if (nav.ctf && nav.objective==BOT_OBJECTIVE_INTERCEPT && Bot_ObjectiveCarrier(target) &&
        distance<2.2f && bot.nextRecovery<=0 && !Bot_NavigationWaiting(self) &&
        nav.combatJumpUntil<=bot.now && !nav.seekingSurface) {
        urgent=0;
    }
    /* Head 3 (carrier_evade_sprint): when loaded and carrying the CTF flag,
       allow the policy to turn and duel a close pursuer (act==0) instead of
       blindly sprinting past them when distance < 1.25. */
    if (RedV2_HeadLoaded(3) && carrying && !redV2.acts[3] && distance<1.25f &&
        bot.nextRecovery<=0 && !Bot_NavigationWaiting(self) &&
        nav.combatJumpUntil<=bot.now && !nav.seekingSurface) {
        urgent=0;
    }
    if (urgent) Bot_Navigate(self);
    int routed=urgent;
    int needGunRoute=0;
    /* CTF run-and-gun: once armed with a real weapon and healthy, keep moving
       along CAPTURE/DEFEND routes while trading mid/long-range shots against
       non-carriers instead of stalling out in midfield skirmishes. */
    if (!routed && nav.ctf && !carrying && !Bot_ObjectiveCarrier(target) &&
        (nav.objective==BOT_OBJECTIVE_CAPTURE || nav.objective==BOT_OBJECTIVE_DEFEND) &&
        (Bot_HasHeavierGun(self) || bot.sabersOnly) && self->actorParams.health>=45.0f &&
        distance>3.2f && bot.nNodes>0) {
        Bot_Navigate(self);
        routed=(bot.goal>=0 || bot.routeAim);
    }
    if (!urgent && !routed) {
        int flatGunBreak=Bot_MotsNeedFlatGunBreakout(self,target);
        needGunRoute=Main_bMotsCompat && !bot.sabersOnly && !carrying && !Bot_HasHeavierGun(self) &&
            ((fabsf(d.z)>0.35f && (melee || !Bot_HasWeapon(self,weapon) || weapon==JKBM_BRYAR)) ||
             (melee && distance>1.45f) || !Bot_HasWeapon(self,weapon) || flatGunBreak);
        int teacher=needGunRoute ? 1 : teacherPickup;
        int supply=(RedV2_HeadLoaded(0) && !red.learned) ? redV2.acts[0] : Red_Choose(self,target,distance,teacher);
        if (hgAnchor && !teacherPickup) supply=0;
        /* Never skip an active nearby Super Shield (or close needed Full Shield vest)
           even when RedV2 Head 0 or high-ground anchor says fight. */
        int grabSuper=!carrying && Bot_NearbySuperShield(self,2.80f,hgAnchor ? 0.80f : 0.0f);
        /* In MotS, RedV2 head 0 was trained on JK1 bin IDs and outputs supply=1
           almost continuously, pulling armed bots onto 40-node cross-map hikes
           while staring at a live enemy! Once armed with any ranged gun and
           >=38 HP, stay in the fight and only grab pickups <=1.15u beside us! */
        int motsStayFight=Main_bMotsCompat && !carrying && !needGunRoute && !grabSuper &&
            Bot_MotsHasAnyRangedGun(self) && self->actorParams.health>=38.0f;
        if (motsStayFight) supply=0;
        if (needGunRoute || grabSuper) supply=1;
        flex_t armingDistance=(needGunRoute || grabSuper) ? Bot_Max(distance,0.50f)
            : (motsStayFight ? 1.15f : (supply ? Bot_Max(distance,0.45f) : 0.0f));
        routed=Bot_ArmingMove(self,armingDistance);
        if (!routed && (Bot_SupplyOrder() || ((Bot_EquipmentMode() || (needGunRoute && !flatGunBreak)) && supply)) && bot.nNodes>0) {
            Bot_Navigate(self);
            routed=Main_bMotsCompat
                ? ((bot.followingRoute &&
                    (fabsf(bot.axes[INPUT_FUNC_FORWARD])+fabsf(bot.axes[INPUT_FUNC_SLIDE])>0.02f ||
                     nav.liftWaitAt>0 || nav.liftStep)) || bot.routeAim)
                : (bot.goal>=0 || bot.routeAim);
        }
        /* Melee/saber across an elevation cliff or canyon gap (e.g. BGJ Ship
           vs East Cliff): direct charge stalls at the ledge lip, so route via
           the nav graph (ramp, drop, or NF strafe-run jump) instead! */
        if (!routed && melee && bot.nNodes>0 && distance>0.55f) {
            rdVector3 toTgt={d.x,d.y,0};
            flex_t th=Bot_Horizontal(toTgt);
            int targetHigher=(d.z>0.32f);
            flex_t chaseDropCap=(!Main_bMotsCompat && d.z<-0.30f && self->actorParams.health>=40.0f)
                ? (self->actorParams.health>=70.0f ? 2.12f : (self->actorParams.health>=55.0f ? 1.95f : 1.55f)) : 0.45f;
            int gapBlocked=(th>0.25f &&
                Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,toTgt,Bot_Min(th,0.75f),0,chaseDropCap));
            if (targetHigher || gapBlocked) {
                Bot_Navigate(self);
                routed=(bot.followingRoute &&
                        (fabsf(bot.axes[INPUT_FUNC_FORWARD])+fabsf(bot.axes[INPUT_FUNC_SLIDE])>0.02f ||
                         nav.liftWaitAt>0 || nav.liftStep || bot.routeMode==BOT_ROUTE_RUNJUMP)) ||
                       bot.routeAim;
            }
        }
    }
    /* water_fight: a level swim leg is swum looking at the fight, with the
       stroke solved for that view. A steep leg, a breath or a leg that has
       claimed the view keeps the route's own look. */
    int swimFight=BT_ON(WATER_FIGHT) && bot.routeMode==BOT_ROUTE_SWIM && !bot.routeAim &&
        bot.followingRoute && bot.routePos<bot.routeCount && bot.axes[INPUT_FUNC_PITCH]==0 &&
        !nav.seekingSurface && !Bot_NeedsAir(self) && distance<6.0f &&
        ((self->sector->flags&SITH_SECTOR_UNDERWATER) || Bot_ActuallyOnWaterSurface(self));
    if ((bot.routeMode==BOT_ROUTE_SWIM && !swimFight) || bot.routeMode==BOT_ROUTE_WATER_ENTRY) bot.routeAim=1;
    int guardingSaber=isSaber && bot.now<bot.saberGuardUntil;
    int trackSaber=isSaber && botSaberTrack;
    if (guardingSaber && incoming>0) {
        shot.aim=bot.saberGuardPos;
    } else if (trackSaber && Bot_Horizontal(d)<0.001f && fabsf(shot.aim.z-self->position.z)>0.001f) {
        shot.aim.x=self->position.x+0.002f*self->orient.lvec.x;
        shot.aim.y=self->position.y+0.002f*self->orient.lvec.y;
    }
    if (!guardingSaber && !trackSaber && !shot.blast && !shot.beam) {
        shot.aim.x+=sinf(bot.now*1.3f+(bot.random&255))*0.006f;
        shot.aim.y+=cosf(bot.now*1.1f+(bot.random&255))*0.006f;
    }
    /* Saber-rusher Kite Phase 1 vs Phase 2 (Snap-180 Force-Jump Conc/Rail Bait):
       when holding Conc/Rail and a saber rusher closes inside 3.6u, diagonally
       kite away at full speed (Phase 1), then Force-Jump and snap-180 mid-air
       once spacing >= 1.35u to blast their feet (Phase 2)! */
    int saberKite=!urgent && !carrying && !bot.routeAim && Bot_ShouldSaberKite(self,target,weapon,distance);
    int kiteSprintAway=0;
    rdVector3 kiteAwayDir={0,0,0};
    if (saberKite) {
        rdVector3 away={self->position.x-target->position.x,self->position.y-target->position.y,0};
        flex_t ah=Bot_Horizontal(away);
        if (ah>0.01f) {
            away.x/=ah; away.y/=ah;
            static const flex_t kang[]={0.0f,0.60f,-0.60f,1.10f,-1.10f,1.55f,-1.55f};
            for (unsigned ki=0;ki<sizeof(kang)/sizeof(kang[0]);ki++) {
                flex_t c=cosf(kang[ki]), s=sinf(kang[ki]);
                rdVector3 cand={away.x*c-away.y*s,away.x*s+away.y*c,0}, blk;
                if (!Bot_StepIntoMine(self,cand,0.45f) &&
                    !Bot_NearLethalDropDir(self,self->position,self->sector,cand,0.40f) &&
                    !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,cand,0.45f,0,0.38f) &&
                    Bot_SafeDirection(self,cand,0,0.45f,&blk)) {
                    kiteAwayDir=cand; break;
                }
            }
            if (Bot_Horizontal(kiteAwayDir)>0.05f) {
                /* Phase 1: open distance past kiteFloor using diagonal sprint (+41%
                   faster than backpedaling!), OR keep facing along the diagonal escape
                   vector while charging the kite Force-Jump on dry ground so takeoff
                   carries full forward+strafe momentum before snapping 180 mid-air! */
                int beamReady=shot.beam!=NULL && Bot_GunSafe(self,target,&shot,0.02f) && distance>=0.75f;
                int enemyCarb=Main_bMotsCompat && target->playerInfo &&
                    Bot_WeaponFromModel(target->playerInfo->rd_thing.model3)==JKBM_CARBONITE;
                flex_t kiteFloor=enemyCarb ? 1.60f : 1.35f;
                int kiteCharging=(bot.now<bot.kiteAirUntil && bot.forceBin==SITHBIN_F_JUMP &&
                    (self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) &&
                    (saberKite==1 || distance<1.95f));
                if (kiteCharging || (saberKite==1 && bot.now>=bot.kiteAirUntil && distance<kiteFloor && !beamReady)) {
                    kiteSprintAway=1;
                }
            }
        }
    }
    flex_t error=180.0f;
    if (kiteSprintAway) {
        /* Look at BOT_DIAGONAL_ANGLE off escape vector for maximum forward+strafe sprint speed! */
        flex_t c=cosf(BOT_DIAGONAL_ANGLE), s=sinf(BOT_DIAGONAL_ANGLE);
        rdVector3 diagLook={self->position.x+(kiteAwayDir.x*c-kiteAwayDir.y*s)*2.0f,
                            self->position.y+(kiteAwayDir.x*s+kiteAwayDir.y*c)*2.0f,
                            self->position.z};
        Bot_Aim(self,diagLook,1);
    } else if (!(Main_bMotsCompat && bot.routeAim &&
                 (nav.liftStep || bot.routeMode==BOT_ROUTE_LIFT ||
                  bot.routeMode==BOT_ROUTE_JUMP || bot.routeMode==BOT_ROUTE_FORCEJUMP ||
                  bot.routeMode==BOT_ROUTE_RUNJUMP || Bot_InUpwardThrustColumn(self,NULL)))) {
        error=Bot_Aim(self,shot.aim,1);
    }
    if (swimFight) Bot_SwimThrust(self,Bot_Sub(bot.nodes[bot.route[bot.routePos]].pos,self->position));
    bot.tele.aimError+=Bot_Min(error,90.0f)*bot.frameDt; bot.tele.aimTime+=bot.frameDt;
    if (error<3.0f) bot.tele.onTarget+=bot.frameDt;
    if (red.decision.pending) {
        if (routed) red.decision.owner=Red_RouteItem()==red.decision.item && bot.followingRoute ? "supply" : "route-other";
        red.decision.fwd=bot.axes[INPUT_FUNC_FORWARD]; red.decision.slide=bot.axes[INPUT_FUNC_SLIDE];
    }
    Bot_TryCombatJump(self,target);
    if (!kiteSprintAway) {
        Bot_FireGunShot(self,target,weapon,&shot,error,distance);
        if (isSaber) Bot_SaberSwingYawAccel(self,target);
        if (hgAnchor && (bot.keys[INPUT_FUNC_FIRE1] || bot.keys[INPUT_FUNC_FIRE2]) &&
            !bot.previous[INPUT_FUNC_FIRE1] && !bot.previous[INPUT_FUNC_FIRE2])
            bot.tele.hgShots++;
    }
    /* Launch Saber/Explosive Kite Force-Jump and Mid-Range Splash-Hop BEFORE
       Bot_ForceTick & Bot_EvadeProjectiles so Force-Jump isn't starved by
       routine Pull/Sight/Lightning cooldowns or early-returned bolt evasion! */
    if (saberKite && Bot_Horizontal(kiteAwayDir)>0.05f) {
        flex_t launchMinDist=(saberKite==2) ? 1.15f : 1.35f;
        int kiteCanLaunch=(distance>=launchMinDist && bot.now>=bot.kiteAirUntil && bot.now>=bot.nextKiteJump &&
            bot.now>=bot.nextJump && (self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) &&
            Bot_AirRecoilSafe(self) &&
            !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,kiteAwayDir,0.85f,0,0.45f) &&
            !Bot_NearLethalDrop(self,self->position,self->sector,Main_bMotsCompat ? 1.25f : 0.42f));
        if (kiteCanLaunch) {
            int gripThreat=(saberKite!=1 && distance<1.55f &&
                            sithInventory_GetInventory(self,SITHBIN_F_ABSORB)>0 &&
                            !sithInventory_IsInventoryActivated(self,SITHBIN_F_ABSORB));
            flex_t minMana=gripThreat ? 220.0f : (saberKite==1 ? 45.0f : 70.0f);
            int jMode=0; flex_t jHold=0.0f;
            Bot_PlanSafeForceJump(self,saberKite==1 ? 0.78f : 0.65f,NULL,0,minMana,&jMode,&jHold,NULL,NULL);
            int launched=0;
            if (jMode==2 && Bot_RequestForce(self,SITHBIN_F_JUMP,jHold,-1)) {
                launched=1;
                bot.kiteAirUntil=bot.now+jHold+0.90f;
            } else if (saberKite==1 && jMode>=1 && !bot.previous[INPUT_FUNC_JUMP]) {
                bot.keys[INPUT_FUNC_JUMP]=1; launched=1;
                bot.kiteAirUntil=bot.now+0.85f;
                if (bot.forceEnabled && bot.forceBin<0 && bot.now>=bot.nextForce &&
                    Bot_ForceReady(self,SITHBIN_F_JUMP,minMana)) bot.tele.fjCeilCapped++;
            }
            if (launched) {
                bot.nextKiteJump=bot.now+(saberKite==2 ? 3.2f : 1.8f);
                bot.nextJump=bot.now+0.9f;
                bot.tele.kiteJumps++;
            }
        }
    }
    if (!urgent && !carrying && !bot.routeAim && !hgAnchor && !melee &&
        bot.elite && !bot.sabersOnly && bot.forceEnabled &&
        Bot_IsExplosiveWeapon(weapon) && Bot_HasWeapon(self,weapon) &&
        distance>=1.60f && distance<=5.20f &&
        self->position.z<=target->position.z+0.25f &&
        bot.now>=bot.splashHopUntil && bot.now>=bot.nextSplashHop &&
        bot.now>=bot.kiteAirUntil && bot.now>=bot.nextJump &&
        (self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) &&
        !Bot_SectorNonDryGround(self->sector) &&
        Bot_AirRecoilSafe(self) &&
        !Bot_NearLethalDrop(self,self->position,self->sector,Main_bMotsCompat ? 1.25f : 0.45f)) {
        flex_t spMinMana=(distance<1.65f && sithInventory_GetInventory(self,SITHBIN_F_ABSORB)>0 &&
                          !sithInventory_IsInventoryActivated(self,SITHBIN_F_ABSORB)) ? 220.0f : 75.0f;
        int sjMode=0; flex_t sjHold=0.0f;
        Bot_PlanSafeForceJump(self,0.65f,NULL,0,spMinMana,&sjMode,&sjHold,NULL,NULL);
        if (sjMode==2 && Bot_RequestForce(self,SITHBIN_F_JUMP,sjHold,-1)) {
            bot.splashHopUntil=bot.now+sjHold+0.90f;
            bot.nextSplashHop=bot.now+3.6f;
            bot.nextJump=bot.now+0.9f;
            bot.tele.kiteJumps++;
        }
    }
    Bot_ForceTick(self,target,error);
    if (bot.pullItem && (bot.pullPhase==1 || bot.pullPhase==2)) {
        if (red.decision.pending) {
            red.decision.owner="item-pull";
            red.decision.fwd=bot.axes[INPUT_FUNC_FORWARD]; red.decision.slide=bot.axes[INPUT_FUNC_SLIDE];
        }
        return;
    }
    if (bot.forceAvoid || bot.forceCancel) {
        if (red.decision.pending) red.decision.owner="force";
        return;
    }
    if (bot.now>=bot.strafeUntil) {
        bot.strafeSide=(Bot_Random()&1u) ? 1 : -1;
        bot.strafeUntil=bot.now+1.1f+Bot_Unit()*1.0f;
    }
    /* Incoming-projectile evasion while continuously firing:
       - Explosives (kind==2): ceiling-aware cost-benefit jump + perpendicular escape.
       - Narrow bolts (kind==1): never override supply routes; blend perp with
         forward combat motion so diagonal sprint & Force Speed stay full speed! */
    int evadeKind=0;
    if (!urgent) {
        BotEvadeThreat threat;
        evadeKind=Bot_EvadeProjectiles(self,&threat);
        if (evadeKind==2 || (evadeKind==1 && !routed)) {
            if (threat.wantJump && bot.now>=bot.nextJump && nav.combatJumpUntil<=bot.now &&
                !(Main_bMotsCompat && Bot_NearLethalDrop(self,self->position,self->sector,1.25f))) {
                int jMode=0; flex_t jHold=0.0f, jCeilDmg=0.0f;
                Bot_PlanSafeForceJump(self,0.75f,&threat,1,20.0f,&jMode,&jHold,&jCeilDmg,NULL);
                int jumped=0;
                if (jMode==2 && Bot_RequestForce(self,SITHBIN_F_JUMP,jHold,-1)) {
                    bot.forceJumpTrade=(jCeilDmg>0.0f);
                    jumped=1;
                    if (!isSaber && Bot_IsExplosiveWeapon(weapon) && Bot_HasWeapon(self,weapon)) {
                        bot.kiteAirUntil=Bot_Max(bot.kiteAirUntil,bot.now+jHold+0.90f);
                        bot.tele.kiteJumps++;
                    }
                } else if (jMode==1 && !bot.previous[INPUT_FUNC_JUMP]) {
                    bot.keys[INPUT_FUNC_JUMP]=1; jumped=1;
                    if (bot.forceEnabled && bot.forceBin<0 && bot.now>=bot.nextForce &&
                        Bot_ForceReady(self,SITHBIN_F_JUMP,20.0f)) bot.tele.fjCeilCapped++;
                }
                if (jumped) {
                    bot.nextJump=bot.now+0.9f;
                    bot.tele.evadeJumps++;
                }
            }
            if (threat.lateralOk && Bot_Horizontal(threat.evadeDir)>0.05f) {
                rdVector3 evMove=threat.evadeDir;
                if (evadeKind==1) {
                    flex_t dh=Bot_Horizontal(d);
                    if (dh>0.05f) {
                        flex_t fwd=Bot_EngagementForward(melee,distance);
                        rdVector3 blend={evMove.x*0.72f+(d.x/dh)*fwd*0.68f,
                                         evMove.y*0.72f+(d.y/dh)*fwd*0.68f,0}, blk;
                        if (Bot_Horizontal(blend)>0.1f &&
                            !Bot_NearLethalDropDir(self,self->position,self->sector,blend,0.35f) &&
                            !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,blend,0.40f,0,0.38f) &&
                            Bot_SafeDirection(self,blend,0,0.35f,&blk))
                            evMove=blend;
                    }
                }
                if (!Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,evMove,0.40f,0,0.38f)) {
                    bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
                    bot.moveRun=bot.moveBoost=1;
                    Bot_Move(self,evMove,0);
                    bot.tele.evadeSteps++;
                    if (red.decision.pending) {
                        red.decision.owner="evade";
                        red.decision.fwd=bot.axes[INPUT_FUNC_FORWARD]; red.decision.slide=bot.axes[INPUT_FUNC_SLIDE];
                    }
                    return;
                }
            }
        }
    }
    /* Intentional combat crouch: pulse duck-dodge under flat upper-torso bolts OR
       high-ground crest-peek crouch between slow-weapon shots. Never fires on dry nav
       or against floor explosives (evadeKind==2); separately tagged via cbtDuckActive! */
    int wantCbtDuck=0;
    if (!urgent && !carrying && !melee) {
        if (Bot_CombatDuckDodge(self,evadeKind)) wantCbtDuck=2;
        else if (hgAnchor && Bot_CombatCrouchPeek(self,target,weapon,distance,evadeKind)) wantCbtDuck=1;
    }
    /* Active Saber/Explosive Kite escape movement during saber rusher defense
       or active Force-Jump charge/airborne escape window! */
    if (saberKite && Bot_Horizontal(kiteAwayDir)>0.05f &&
        (saberKite==1 || bot.now<bot.kiteAirUntil)) {
        bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
        bot.moveRun=bot.moveBoost=1;
        Bot_Move(self,kiteAwayDir,0);
        if (red.decision.pending) {
            red.decision.owner="saber-kite";
            red.decision.fwd=bot.axes[INPUT_FUNC_FORWARD]; red.decision.slide=bot.axes[INPUT_FUNC_SLIDE];
        }
        return;
    }
    /* Active Super-Grip movement: close to 0.20u for Saber 160-dmg heavy slash
       if holding Saber <0.55u, else kite backward past 1.35u keeping LOS while
       Super-Grip chains at unlimited range! */
    if (!urgent && Bot_ActiveCompetitiveGrip(self) && !melee && distance<1.55f) {
        rdVector3 away={self->position.x-target->position.x,self->position.y-target->position.y,0}, blk;
        if (Bot_Horizontal(away)>0.01f &&
            !Bot_NearLethalDropDir(self,self->position,self->sector,away,0.38f) &&
            !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,away,0.42f,0,0.38f) &&
            Bot_SafeDirection(self,away,0,0.40f,&blk)) {
            bot.moveRun=bot.moveBoost=1;
            Bot_Move(self,away,0);
            if (red.decision.pending) {
                red.decision.fwd=bot.axes[INPUT_FUNC_FORWARD]; red.decision.slide=bot.axes[INPUT_FUNC_SLIDE];
            }
            return;
        }
    }
    /* Preempt routine pickup routing when an armed lightning trap has an enemy
       within 5.0u and Head 6 approves, provided we are not urgent/low-HP/
       carrying the flag/running or escaping a trap. */
    rdVector3 baitMove;
    int canBait=(!melee || distance>0.65f) && !urgent && !carrying && !needGunRoute &&
        self->actorParams.health>=40.0f && !Bot_TrapBusyForBait();
    if (canBait && Bot_TrapBaitMove(self,target,&baitMove)) {
        bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
        bot.keys[INPUT_FUNC_FAST]=bot.keys[INPUT_FUNC_JUMP]=0;
        bot.moveRun=1; bot.moveBoost=0;
        Bot_Move(self,baitMove,0);
        if (red.decision.pending) {
            red.decision.owner="trap-bait";
            red.decision.fwd=bot.axes[INPUT_FUNC_FORWARD]; red.decision.slide=bot.axes[INPUT_FUNC_SLIDE];
        }
        return;
    }
    if (routed) {
        if (wantCbtDuck) {
            bot.keys[INPUT_FUNC_DUCK]=1; bot.keys[INPUT_FUNC_FAST]=0;
            bot.cbtDuckActive=wantCbtDuck; bot.cbtDuckHoldUntil=bot.now+0.12f;
        }
        return;
    }
    /* High-Ground Anchor & Strafe-Snipe Geometry Control: hold ridge/ledge lip
       and strafe side-to-side while firing downward Conc/Rail/Bow/Repeater!
       Never return with zero movement — if blocked on all ledge angles, fall
       through to active combat movement. */
    if (hgAnchor) {
        rdVector3 hgMove={0,0,0};
        if (Bot_HighGroundAnchorMove(self,target,&hgMove) && Bot_Horizontal(hgMove)>0.05f) {
            bot.tele.hgAnchorTicks++;
            bot.moveRun=!wantCbtDuck; bot.moveBoost=!wantCbtDuck;
            Bot_Move(self,hgMove,0);
            if (wantCbtDuck) {
                bot.keys[INPUT_FUNC_DUCK]=1; bot.keys[INPUT_FUNC_FAST]=0;
                bot.cbtDuckActive=wantCbtDuck; bot.cbtDuckHoldUntil=bot.now+0.12f;
            }
            if (red.decision.pending) {
                red.decision.owner="hg-anchor";
                red.decision.fwd=bot.axes[INPUT_FUNC_FORWARD]; red.decision.slide=bot.axes[INPUT_FUNC_SLIDE];
            }
            return;
        }
    }
    flex_t h=Bot_Horizontal(d);
    if (trackSaber && h<0.001f) {
        d=self->orient.lvec; h=Bot_Horizontal(d);
    }
    if (h>0.001f) {
        d.x/=h; d.y/=h; d.z=0;
        /* Doorframe right-muzzle stall fix: when Conc/Rail failed why=muzzle
           (right-offset 0.020u clipping a jamb), strafe LEFT immediately to
           clear the doorframe! */
        if (!melee && bot.muzzleBlockSince>0.0f && bot.now-bot.muzzleBlockAt<0.20f) {
            rdVector3 left={-self->orient.rvec.x,-self->orient.rvec.y,0}, blk;
            if (Bot_Horizontal(left)>0.05f &&
                !Bot_NearLethalDropDir(self,self->position,self->sector,left,0.35f) &&
                !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,left,0.38f,0,0.38f) &&
                Bot_SafeDirection(self,left,0,0.30f,&blk)) {
                bot.moveRun=1; bot.moveBoost=0;
                Bot_Move(self,left,0);
                if (red.decision.pending) {
                    red.decision.fwd=bot.axes[INPUT_FUNC_FORWARD]; red.decision.slide=bot.axes[INPUT_FUNC_SLIDE];
                }
                return;
            }
        }
        rdVector3 allyPos={0,0,0};
        if (melee && isSaber && Bot_SaberAllyHazard(self,&allyPos)) {
            /* Teammate is inside our saber sweep zone (FF-ON): hold swing and
               strafe/flank clear of the ally instead of swinging through them. */
            rdVector3 away=Bot_Sub(self->position,allyPos); away.z=0;
            flex_t ah=Bot_Horizontal(away);
            rdVector3 perp={-d.y,d.x,0};
            if (ah>0.01f && (perp.x*away.x+perp.y*away.y)<0) { perp.x=-perp.x; perp.y=-perp.y; }
            rdVector3 flank={perp.x*0.85f+(ah>0.01f ? away.x/ah*0.55f : 0.0f),
                             perp.y*0.85f+(ah>0.01f ? away.y/ah*0.55f : 0.0f),0};
            rdVector3 blocked;
            if (Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,flank,0.38f,0,0.38f) ||
                !Bot_SafeDirection(self,flank,0,0.28f,&blocked)) {
                flank=(rdVector3){-perp.x*0.85f+(ah>0.01f ? away.x/ah*0.55f : 0.0f),
                                  -perp.y*0.85f+(ah>0.01f ? away.y/ah*0.55f : 0.0f),0};
            }
            if (!Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,flank,0.38f,0,0.38f)) {
                bot.moveRun=1; bot.moveBoost=0;
                Bot_Move(self,flank,0);
                if (red.decision.pending) {
                    red.decision.fwd=bot.axes[INPUT_FUNC_FORWARD]; red.decision.slide=bot.axes[INPUT_FUNC_SLIDE];
                }
                return;
            }
        }
        if (melee && isSaber && distance<0.85f &&
            Bot_EnemySaberGuarding(self,target)) {
            /* Enemy is actively guarding frontally (0x2000 within +-45 deg):
               stay grounded (preserving run% and heavy-slash availability) and
               circle aggressively toward their open flank without backing into
               pillars or corners! */
            rdVector3 toSelf=Bot_Sub(self->position,target->position);
            flex_t sideDot=toSelf.x*target->orient.rvec.x+toSelf.y*target->orient.rvec.y;
            flex_t flankSign=fabsf(sideDot)>=0.01f ? (sideDot>=0.0f ? 1.0f : -1.0f) :
                (bot.strafeSide ? (flex_t)bot.strafeSide : 1.0f);
            flex_t radial=distance>0.32f ? 0.55f : 0.12f;
#ifdef JKBOT_SBX_ACTIVE
            if (Bot_SbxActive() && weapon==JKBSBX_WEAP_LONG)
                radial=distance>0.42f ? 0.55f : 0.10f;
#endif
            rdVector3 flank={target->orient.rvec.x*flankSign-target->orient.lvec.x*0.35f+d.x*radial,
                             target->orient.rvec.y*flankSign-target->orient.lvec.y*0.35f+d.y*radial,0};
            rdVector3 blocked;
            if (Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,flank,0.38f,0,0.38f) ||
                !Bot_SafeDirection(self,flank,0,0.30f,&blocked)) {
                flankSign=-flankSign;
                flank=(rdVector3){target->orient.rvec.x*flankSign-target->orient.lvec.x*0.35f+d.x*radial,
                                  target->orient.rvec.y*flankSign-target->orient.lvec.y*0.35f+d.y*radial,0};
            }
            if (!Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,flank,0.38f,0,0.38f)) {
                bot.moveRun=1; bot.moveBoost=0;
                Bot_Move(self,flank,0);
                if (red.decision.pending) {
                    red.decision.fwd=bot.axes[INPUT_FUNC_FORWARD]; red.decision.slide=bot.axes[INPUT_FUNC_SLIDE];
                }
                return;
            }
        }
        flex_t forward=Bot_EngagementForward(melee,distance);
        flex_t lateral=BT(COMBAT_STRAFE)*bot.strafeSide;
#ifdef JKBOT_SBX_ACTIVE
        if (Bot_SbxActive()) {
            int flankSide=Bot_SbxLedgeFlankBias(self,target);
            if (flankSide!=0) lateral=0.85f*(flex_t)flankSide;
        }
#endif
        rdVector3 move={0,0,0};
        flex_t saberClose=(RedV2_HeadLoaded(1) && melee) ? (redV2.acts[1] ? 0.13f : 0.24f) : 0.16f;
#ifdef JKBOT_SBX_ACTIVE
        if (Bot_SbxActive() && melee && weapon==JKBSBX_WEAP_LONG) saberClose=0.28f;
#endif
        if (trackSaber && distance<saberClose) {
            if (lateral) {
                move=(rdVector3){-d.y*lateral,d.x*lateral,0};
                rdVector3 blocked;
                if (Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,move,0.38f,0,0.38f) ||
                    !Bot_SafeDirection(self,move,0,Bot_Horizontal(move),&blocked)) {
                    move.x=-move.x; move.y=-move.y;
                }
                if (Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,move,0.38f,0,0.38f))
                    move=(rdVector3){0,0,0};
            } else {
                move=(rdVector3){-d.x*0.4f,-d.y*0.4f,0};
                if (Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,move,0.38f,0,0.38f))
                    move=(rdVector3){0,0,0};
            }
            bot.moveRun=bot.moveBoost=0;
        } else {
            if (melee && distance<saberClose) move=(rdVector3){0,0,0};
            else Bot_ClampCombatMoveAgainstCliff(self,d,forward,lateral,&move);
            /* A fight is where speed matters most; the corridor check still decides. */
            bot.moveRun=bot.moveBoost=1;
        }
        if (Bot_Horizontal(move)>0.001f) Bot_Move(self,move,0);
    }
    /* Apply thrust-clean saber FIRE1 initiation strictly on the <=0.08s press window
       so stock weap_saber.cog dispatches Forward Quick-Combo (0.25s, full run%) or
       Standing Snap (0.25 len) without throttling NF Sabers approach run%! */
    if (isSaber
#ifdef JKBOT_SBX_ACTIVE
        && !Bot_SbxActive()
#endif
        && bot.saberWantThrust>0 && bot.keys[INPUT_FUNC_FIRE1] &&
        !bot.previous[INPUT_FUNC_FIRE1] && bot.now-bot.saberSwingAt<=0.08f) {
        bot.axes[INPUT_FUNC_SLIDE]=0;
        if (bot.saberWantThrust==1) {
            bot.axes[INPUT_FUNC_FORWARD]=1.0f;
            bot.keys[INPUT_FUNC_FAST]=1;
        } else {
            bot.axes[INPUT_FUNC_FORWARD]=0.0f;
        }
    }
    if (wantCbtDuck) {
        bot.keys[INPUT_FUNC_DUCK]=1; bot.keys[INPUT_FUNC_FAST]=0;
        bot.cbtDuckActive=wantCbtDuck; bot.cbtDuckHoldUntil=bot.now+0.12f;
    }
    if (red.decision.pending) {
        red.decision.fwd=bot.axes[INPUT_FUNC_FORWARD]; red.decision.slide=bot.axes[INPUT_FUNC_SLIDE];
    }
}

/* dead_end: the bot has had no goal for two seconds and the node nearest it
   reaches almost nothing: a pit it fell into, with no leg out. Bespin's,
   under the main floor, ends on a pair of floor doors (00_door.cog) that
   open on use and drop a player into the room below; recovery only pressed
   use at what lay ahead. Stood on such a door, the bot looks straight down
   and presses use. 1: the escape owns the view and the use key. */
/* dead_end: where the pieces of the door the bot stands on part, from the
   door COG that moves them together (door0 to door3). 0: no such COG. */
static int Bot_DoorSeam(const SithThing *floor,rdVector3 *seam)
{
    static const char *pieces[]={"door0","door1","door2","door3"};
    int index=(int)(floor-bot.world->aThings);
    for (int c=0;c<bot.world->numCogs;c++) {
        sithCog *cog=&bot.world->aCogs[c];
        int ids[4], count=0, mine=0;
        for (int k=0;k<4;k++) {
            int id=Bot_CogReference(cog,pieces[k]);
            if (id<0 || id>=Bot_ThingCount()) continue;
            ids[count++]=id; mine|=id==index;
        }
        if (!mine || count<2) continue;
        *seam=(rdVector3){0,0,0};
        for (int k=0;k<count;k++) {
            seam->x+=bot.world->aThings[ids[k]].position.x; seam->y+=bot.world->aThings[ids[k]].position.y;
        }
        seam->x/=count; seam->y/=count; seam->z=0;
        return count;
    }
    return 0;
}

static int Bot_DeadEnd(SithThing *self)
{
    int hasItemGoal=(bot.goal>=0 && bot.goal<bot.nNodes && bot.nodes[bot.goal].item>=0);
    int onLift=(bot.routeMode==BOT_ROUTE_LIFT || nav.liftStep || nav.liftWaitAt>0 ||
        ((self->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE)) && Bot_IsLiftThing(self->attachedThing)));
    if (!BT_ON(DEAD_END) || !bot.graphDone || hasItemGoal || bot.armItem || onLift ||
        (nav.ctf && (nav.objective==BOT_OBJECTIVE_JOIN || nav.crossingEntry)) ||
        nav.waterExitUntil>0 || (self->sector->flags&SITH_SECTOR_UNDERWATER)) {
        nav.deadSince=0; nav.deadLogged=0; nav.deadSeamUntil=0; nav.deadDropUntil=0; return 0;
    }
    if (!self->attach_flags && nav.deadDropUntil<=bot.now) return 0;
    /* Keep thrusting horizontally in mid-air during a committed dead-end drop
       hop (e.g. clearing the 2x6catwalk side curb on Bespin sec 102) so the
       bot crosses the edge instead of hopping straight up and back down! */
    if (!self->attach_flags && nav.deadDropUntil>bot.now && self->actorParams.health>=35.0f) {
        rdVector3 aim={self->position.x+nav.deadDropDir.x,self->position.y+nav.deadDropDir.y,self->position.z};
        Bot_Aim(self,aim,0);
        Bot_ThrustAxes(self,nav.deadDropDir,0);
        bot.keys[INPUT_FUNC_FAST]=1;
        return 1;
    }
    int node=Bot_Nearest(self);
    static flex_t distance[BOT_NODES];
    static int parent[BOT_NODES];
    if ((bot.goal<0 && node!=nav.deadNode) || bot.now>=nav.deadCheckAt) {
        nav.deadNode=node; nav.deadCheckAt=bot.now+(bot.goal<0 ? 5.0f : 2.5f); nav.deadReach=0;
        if (node>=0) {
            Bot_PathDistances(self,node,distance,parent);
            for (int i=0;i<bot.nNodes;i++) nav.deadReach+=distance[i]<1e19f;
        }
    }
    if (node>=0 && nav.deadReach>Bot_Max(8,bot.nNodes/20)) {
        nav.deadSince=0; nav.deadLogged=0; nav.deadSeamUntil=0; nav.deadDropUntil=0; return 0;
    }
    if (!nav.deadSince) { nav.deadSince=bot.now; nav.deadDropUntil=0; return 0; }
    if (bot.now-nav.deadSince<1.6f) return 0;
    SithThing *floor=(self->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE)) ? self->attachedThing : NULL;
    int door=Bot_StandableFloorDoor(floor) && (floor->flags&SITH_TF_CAPTURED);
    int index=floor ? (int)(floor-bot.world->aThings) : -1;
    for (int k=0;door && k<nav.liftCount;k++) if (nav.lifts[k].thing==index) door=0;
    if (!nav.deadLogged) {
        nav.deadLogged=1;
        fprintf(stderr,"BOT_DEADEND name=%s t=%.2f event=found node=%d reach=%d of %d sector=%u pos=%.3f,%.3f,%.3f door=%d\n",
            bot.name,(double)bot.now,node,nav.deadReach,bot.nNodes,self->sector->id,(double)self->position.x,
            (double)self->position.y,(double)self->position.z,door ? index : -1);
        fflush(stderr);
    }
    /* Stranded on a high ledge with no Force Jump / door (e.g. Bespin NF
       sector 102 spawn or BGJ cliff shelves): step/hop off into a verified
       survivable non-falldeath drop that reaches the main graph instead of
       freezing 40-100s. Also drop even when an enemy is visible across the
       canyon if the bot cannot strike them from this dead-end island. */
    int deadTargetOutOfReach=(bot.targetSlot<0);
    if (!deadTargetOutOfReach && bot.targetSlot>=0 && bot.targetSlot<(int)jkPlayer_maxPlayers) {
        SithThing *dt=jkPlayer_playerInfos[bot.targetSlot].pLocalPlayer;
        if (dt && (bot.sabersOnly ? (Bot_Distance(self->position,dt->position)>1.35f ||
                                     dt->position.z<self->position.z-0.35f)
                                  : (dt->position.z<self->position.z-0.55f &&
                                     Bot_Horizontal(Bot_Sub(dt->position,self->position))>1.8f)))
            deadTargetOutOfReach=1;
    }
    if (!door && deadTargetOutOfReach && bot.nNodes>=32 && self->actorParams.health>=35.0f) {
        if (nav.deadDropUntil>bot.now) {
            rdVector3 aim={self->position.x+nav.deadDropDir.x,self->position.y+nav.deadDropDir.y,self->position.z};
            Bot_Aim(self,aim,0);
            Bot_ThrustAxes(self,nav.deadDropDir,0);
            bot.keys[INPUT_FUNC_FAST]=1;
            if (self->attach_flags &&
                (Bot_Horizontal(self->physicsParams.vel)<0.30f || Bot_OnStaticFixture(self)) &&
                bot.now>=bot.nextJump && !bot.previous[INPUT_FUNC_JUMP]) {
                bot.keys[INPUT_FUNC_JUMP]=1;
                bot.nextJump=bot.now+0.65f;
            }
            return 1;
        }
        if (self->attach_flags) {
            BotNavPhysicsProfile navProf=Bot_ActiveNavPhysicsProfile();
            rdVector3 bestDir={0,0,0};
            flex_t bestDrop=1e9f;
            SithSector *bestSec=NULL;
            static const flex_t radii[]={0.22f,0.38f,0.60f,0.85f};
            for (unsigned ri=0;ri<sizeof(radii)/sizeof(radii[0]) && !bestSec;ri++) {
                for (int i=0;i<16;i++) {
                    flex_t a=i*(flex_t)(M_PI/8);
                    rdVector3 dir={cosf(a),sinf(a),0};
                    rdVector3 probe={self->position.x+dir.x*radii[ri],self->position.y+dir.y*radii[ri],self->position.z};
                    if (!Bot_Clear(self,self->sector,self->position,probe,self->moveSize*0.85f,0)) continue;
                    rdVector3 fp=probe; fp.z+=0.05f;
                    rdVector3 dropFloor; SithSector *dropSec=NULL;
                    if (!Bot_Floor(fp,self->sector,navProf.deadEndDrop+0.25f,&dropFloor,&dropSec)) continue;
                    if (dropSec->flags&(SITH_SECTOR_FALLDEATH|SITH_SECTOR_NOACTORENTER|SITH_SECTOR_UNDERWATER)) continue;
                    if (Bot_SectorLethalTrap(self,dropFloor,dropSec) ||
                        Bot_AnyLethalTrapDrop(self,fp,self->sector)) continue;
#ifdef JKBOT_SBX_ACTIVE
                    if (Bot_SbxActive() && Bot_SbxDropIsTrueHazard(self,fp,self->sector,NULL,NULL)) continue;
#endif
                    if (Bot_InLiftShaftXY(dropFloor)) continue;
                    if (Main_bMotsCompat && Bot_NearLethalDrop(self,dropFloor,dropSec,0.65f)) continue;
                    flex_t drop=self->position.z-dropFloor.z;
                    flex_t minDrop=(node<0) ? -0.05f : 0.20f;
                    if (drop<minDrop || drop>navProf.deadEndDrop || drop>=bestDrop) continue;
                    int escapes=0;
                    for (int n=0;n<bot.nNodes && !escapes;n++) {
                        if (node>=0 && distance[n]<1e19f) continue;
                        if (fabsf(bot.nodes[n].pos.z-dropFloor.z)<0.55f &&
                            Bot_Horizontal(Bot_Sub(bot.nodes[n].pos,dropFloor))<1.6f) escapes=1;
                    }
                    if (escapes) { bestDrop=drop; bestDir=dir; bestSec=dropSec; }
                }
            }
            if (bestSec) {
                nav.deadDropUntil=bot.now+1.4f;
                nav.deadDropDir=bestDir;
                fprintf(stderr,"BOT_DEADEND name=%s t=%.2f event=drop drop=%.2f to_sector=%u\n",
                    bot.name,(double)bot.now,(double)bestDrop,bestSec->id);
                fflush(stderr);
                rdVector3 aim={self->position.x+bestDir.x,self->position.y+bestDir.y,self->position.z};
                Bot_Aim(self,aim,0);
                Bot_ThrustAxes(self,bestDir,0);
                bot.keys[INPUT_FUNC_FAST]=1;
                return 1;
            }
        }
    }
    /* A fight from the pit, or a recovery jump, does not restart the count;
       the door waits only while a reachable enemy is actively engaged (not when
       the enemy stands unreachable up on the pit rim, or after 4s stalled). */
    if (!door || (!deadTargetOutOfReach && bot.now-nav.deadSince<4.0f) || !self->attach_flags) return 0;
    /* Over the seam first, where the pieces part: a bot standing on one
       piece by the wall it slides into was carried into the wall and held
       the door half open, pressing use for a minute. */
    rdVector3 seam;
    if (!nav.deadSeamUntil) nav.deadSeamUntil=bot.now+2.0f;
    if (Bot_DoorSeam(floor,&seam)) {
        /* Stand over the seam where the two leaves part; ease in slowly so
           the bot stops smoothly over the seam without oscillating past it. */
        seam.z=self->position.z;
        flex_t seamDist=Bot_Horizontal(Bot_Sub(seam,self->position));
        if (seamDist>0.045f) {
            Bot_Aim(self,seam,0);
            if (!Bot_NavDirectMove(self,seam,0)) Bot_Move(self,Bot_Sub(seam,self->position),0);
            if (seamDist<0.14f) {
                bot.axes[INPUT_FUNC_FORWARD]*=0.45f;
                bot.axes[INPUT_FUNC_SLIDE]*=0.45f;
            }
            if (bot.now>nav.deadSeamUntil && bot.now>=bot.nextJump) { bot.keys[INPUT_FUNC_JUMP]=1; bot.nextJump=bot.now+1.5f; }
            return 1;
        }
    }
    /* Straight down; the stock look code stops the head at its limit
       (80 degrees for a player), from where the use ray reaches the floor. */
    rdVector3 below={self->position.x+self->orient.lvec.x*0.02f,self->position.y+self->orient.lvec.y*0.02f,self->position.z-1.0f};
    Bot_Aim(self,below,0);
    bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
    /* Over the seam the ray can meet the other piece: any piece will do. */
    int piece=0;
    if (bot.now>=bot.nextUse && !bot.previous[INPUT_FUNC_ACTIVATE] && Bot_UseTarget(self) && botUseThing) {
        piece=botUseThing==floor || (Bot_StandableFloorDoor(botUseThing) && (botUseThing->flags&SITH_TF_CAPTURED));
        for (int k=0;piece && k<nav.liftCount;k++) if (nav.lifts[k].thing==(int)(botUseThing-bot.world->aThings)) piece=0;
    }
    if (piece) {
        bot.keys[INPUT_FUNC_ACTIVATE]=1; bot.nextUse=bot.now+1.2f; bot.tele.uses++; bot.tele.deadEndUses++;
        /* Detach from SITH_ATTACH_THINGFACE with a small hop so the parting
           door leaf slides out from underfoot instead of carrying the player
           sideways into the shaft wall. */
        if (self->attach_flags) { bot.keys[INPUT_FUNC_JUMP]=1; bot.nextJump=bot.now+1.0f; }
        fprintf(stderr,"BOT_DEADEND name=%s t=%.2f event=door thing=%d\n",bot.name,(double)bot.now,(int)(botUseThing-bot.world->aThings));
        fflush(stderr);
    }
    return 1;
}

static void Bot_Recovery(SithThing *self)
{
    int recovering=bot.nextRecovery>0;
    if (recovering && bot.now>=bot.nextRecovery) bot.nextRecovery=0;
    int node=bot.followingRoute && bot.armDirect && bot.routeMode==BOT_ROUTE_WALK ? bot.armNode-1 :
        bot.followingRoute && bot.routePos<bot.routeCount ? bot.route[bot.routePos] : -1;
    /* Vertical jumps against a wall are not progress. A swimmer closing the
       vertical distance to its current submerged waypoint is making progress. */
    if (node!=bot.stalledNode) bot.progressPos.z=self->position.z;
    int swimProgress=nav.seekingSurface && self->position.z-bot.progressPos.z>0.04f;
    if (node>=0 && (self->sector->flags&SITH_SECTOR_UNDERWATER) &&
        bot.nodes[node].sector && (bot.nodes[node].sector->flags&SITH_SECTOR_UNDERWATER) &&
        (bot.keys[INPUT_FUNC_JUMP] || bot.keys[INPUT_FUNC_DUCK])) {
        flex_t z=bot.nodes[node].pos.z;
        swimProgress=fabsf(z-bot.progressPos.z)-fabsf(z-self->position.z)>0.04f;
    }
    if (Bot_NavigationWaiting(self) || nav.combatJumpUntil>bot.now || swimProgress ||
        Bot_Horizontal(Bot_Sub(self->position,bot.progressPos))>0.13f) {
        bot.progressPos=self->position; bot.stuckAt=bot.now; bot.routeStallTime=0;
        bot.stalledNode=node; bot.stalledGoal=bot.goal;
        return;
    }
    if (node<0 || node!=bot.stalledNode || bot.goal!=bot.stalledGoal) bot.routeStallTime=0;
    bot.stalledNode=node; bot.stalledGoal=bot.goal;
    if (node>=0) bot.routeStallTime+=bot.frameDt;
    if (bot.now-bot.stuckAt<2.0f || bot.nextRecovery>0) return;
    if (Bot_RecoveryForceJump(self,node,0)) {
        bot.stuckAt=bot.now; bot.routeStallTime=0;
        return;
    }
    /* Charge only the route actually driven across this failed interval.
       Movement on the deadline frame still belongs to recovery. */
    if (node>=0 && bot.routeStallTime+0.001f>=(recovering ? 1.5f : 2.0f)) {
        if (!bot.armDirect) Transfer_Observe(node,1);
        Bot_AvoidNode(&bot.nodes[node],6.0f);
        if (bot.goal>=0) Bot_AvoidNode(&bot.nodes[bot.goal],7.0f);
    }
    bot.routeStallTime=0;
    bot.recoverySide=(Bot_Random()&1u) ? 1 : -1; bot.nextRecovery=bot.now+1.5f;
    bot.goal=-1; bot.routeCount=0; bot.nextPlan=0;
    if (!(nav.ctf && self->actorParams.pPlayer && self->actorParams.pPlayer->teamNum==0) &&
        !(BT_ON(TRAP_AVOID) && Bot_UseTarget(self) && (Bot_TrapButton(botUseSurface) || Bot_TrapThing(botUseThing)))) {
        bot.keys[INPUT_FUNC_ACTIVATE]=1; bot.tele.uses++;
    }
    if ((self->attach_flags || bot.confine.strikes>0) && bot.now>=bot.nextJump &&
        bot.routeMode!=BOT_ROUTE_FORCEJUMP &&
        !(Main_bMotsCompat && Bot_NearLethalDrop(self,self->position,self->sector,1.25f))) {
        bot.keys[INPUT_FUNC_JUMP]=1; bot.nextJump=bot.now+1.5f;
    }
}

/* Bot_Recovery handles a bot that cannot move. This handles one that moves
   and still goes nowhere: failed water exits, a jump that keeps missing, two
   goals that undo each other. Positions are sampled across the window; if
   every sample lies within the radius of their centre while the bot is not
   waiting for something or fighting on dry ground, the bot is confined.
   Each escape gives up the current goal and avoids the places being tried.
   Repeats within 45 seconds double the avoid time and widen it to nearby
   places, so the next plan must lead somewhere else. In water the bot also
   takes the existing air-and-bank escape and remembers the dive as failed.
   A hold shorter than two seconds only pauses the sampling, so a bot bobbing
   between a bank and the water, or glimpsing an opponent, is still caught. */
static int Bot_HoldingPosition(SithThing *self)
{
    if (!bot.graphDone || bot.nNodes<1 || (self->actorParams.flags&SITH_AF_IMMOBILE)) return 1;
    if (nav.waitUntil>bot.now || nav.liftWaitAt>0 || nav.crossingEntry) return 1;
    if (nav.objectiveValid && (nav.objective==BOT_OBJECTIVE_DEFEND || nav.objective==BOT_OBJECTIVE_ESCORT)) return 1;
    if (self->sector->flags&SITH_SECTOR_UNDERWATER) return 0;
    if (Bot_InUpwardThrustColumn(self,NULL)) return 0;
    /* On dry ground a fight may stay put, and a bot the planner gave no
       destination has nothing to escape from. This runs after the planner. */
    return bot.targetSlot>=0 || (bot.goal<0 && !bot.armItem && !nav.diveEscape);
}

static void Bot_Avoid(int node,flex_t until)
{
    if (node>=0 && node<bot.nNodes && bot.nodes[node].avoidUntil<until) bot.nodes[node].avoidUntil=until;
}

static void Bot_Confinement(SithThing *self)
{
    flex_t window=BT(CONFINE_SECONDS), radius=BT(CONFINE_RADIUS);
    if (window<=0) { bot.confine.count=bot.confine.next=0; return; }
    if (Bot_HoldingPosition(self)) {
        if (!bot.confine.holding) { bot.confine.holding=1; bot.confine.holdReset=bot.now+2.0f; }
        else if (bot.now>=bot.confine.holdReset) bot.confine.count=bot.confine.next=0;
        return;
    }
    bot.confine.holding=0;
    if (bot.now<bot.confine.nextSample) return;
    bot.confine.nextSample=bot.now+window/BOT_CONFINE_SAMPLES;
    bot.confine.at[bot.confine.next]=self->position;
    bot.confine.next=(bot.confine.next+1)%BOT_CONFINE_SAMPLES;
    if (bot.confine.count<BOT_CONFINE_SAMPLES && ++bot.confine.count<BOT_CONFINE_SAMPLES) return;
    rdVector3 centre={0,0,0};
    for (int i=0;i<BOT_CONFINE_SAMPLES;i++) {
        centre.x+=bot.confine.at[i].x; centre.y+=bot.confine.at[i].y; centre.z+=bot.confine.at[i].z;
    }
    centre.x/=BOT_CONFINE_SAMPLES; centre.y/=BOT_CONFINE_SAMPLES; centre.z/=BOT_CONFINE_SAMPLES;
    for (int i=0;i<BOT_CONFINE_SAMPLES;i++) {
        if (Bot_Distance(bot.confine.at[i],centre)>radius) return;
    }
    if (bot.confine.strikes && bot.now-bot.confine.lastStrike>45.0f) bot.confine.strikes=0;
    if (bot.confine.strikes<5) bot.confine.strikes++;
    bot.confine.lastStrike=bot.now; bot.confine.count=bot.confine.next=0;
    int strikes=bot.confine.strikes;
    int wet=(self->sector->flags&SITH_SECTOR_UNDERWATER) || (self->physicsParams.flags&SITH_PF_ONWATERSURFACE);
    flex_t tabu=Bot_Min(120.0f,BT(TABU_SECONDS)*(flex_t)(1<<(strikes-1)));
    flex_t reach=strikes<2 ? 0.0f : strikes<3 ? 0.75f : 1.5f, until=bot.now+tabu;
    int node=bot.routePos<bot.routeCount ? bot.route[bot.routePos] : -1, goal=bot.goal;
    Bot_Avoid(node,until); Bot_Avoid(goal,until);
    if (nav.waterExitUntil>0) Bot_Avoid(nav.waterExitTo,until);
    if (bot.armItem && !bot.armDirect) Bot_Avoid(bot.armNode-1,until);
    for (int i=0;reach>0 && i<bot.nNodes;i++) {
        if (Bot_Distance(bot.nodes[i].pos,self->position)>reach) continue;
        /* Never area-tabu a cross-sector doorway anchor (except the active
           stalled node/goal already avoided above) so confinement inside a
           small room never blinds the bot to the room's exit portal. */
        int isPortalExit=0;
        if (i!=node && i!=goal && bot.nodes[i].item<0) {
            const BotNode *bn=&bot.nodes[i];
            for (int ei=0;ei<bn->nEdges;ei++) {
                int toIdx=bn->edges[ei].to;
                if (toIdx>=0 && toIdx<bot.nNodes && bot.nodes[toIdx].sector!=bn->sector) {
                    isPortalExit=1; break;
                }
            }
        }
        if (!isPortalExit) Bot_Avoid(i,until);
    }
    fprintf(stderr,"BOT_CONFINED name=%s t=%.2f sector=%u pos=%.3f,%.3f,%.3f wet=%d strikes=%d tabu=%.1f reach=%.2f node=%d goal=%d\n",
        bot.name,(double)bot.now,self->sector->id,(double)self->position.x,(double)self->position.y,
        (double)self->position.z,wet,strikes,(double)tabu,(double)reach,node,goal);
    fflush(stderr);
    if (wet) {
        SithThing *item=Bot_NavThing(bot.armItem-1);
        if (Bot_WetSupply(self,item) && item->guid==bot.armGuid && item->signature==bot.armSignature) {
            Bot_RememberFailedApproach();
            Bot_RememberFailedDive();
        }
        nav.diveEscape=BOT_DIVE_AIR;
    } else if (!nav.forceJumpPending) {
        /* Temporary crouch escape when confined under any tight ceiling (<0.26u)
           so a bot wedged under a low beam or crate top immediately ducks and slides out. */
        if (Bot_CeilingHeightAt(self,self->position,self->sector,0.24f)<0.26f)
            nav.crouchEscapeUntil=bot.now+2.0f;
        /* Dry-ground confinement escape (e.g. Bespin under-bridge sec 15):
           first try an immediate Force Jump up to a higher foothold; if boxed
           under an overhanging cross-beam, route directly to a nearby open-sky
           foothold so the bot steps out from under the bridge and jumps up. */
        if (Bot_RecoveryForceJump(self,-1,1)) {
            Bot_ClearEquipment("confined");
            bot.nextRecovery=0; bot.stuckAt=bot.now; bot.routeStallTime=0;
            return;
        }
        rdVector3 overhead={self->position.x,self->position.y,self->position.z+0.42f};
        if (!Bot_Clear(NULL,self->sector,self->position,overhead,self->moveSize*0.75f,1)) {
            int openNode=-1; flex_t bestDist=1e20f;
            for (int i=0;i<bot.nNodes;i++) {
                const BotNode *nd=&bot.nodes[i];
                if (!Bot_SectorSafe(nd->sector) || (nd->sector->flags&SITH_SECTOR_UNDERWATER) ||
                    nav.liftForNode[i]) continue;
                flex_t dh=Bot_Horizontal(Bot_Sub(nd->pos,self->position));
                if (dh<0.12f || dh>0.75f || fabsf(nd->pos.z-self->position.z)>0.22f) continue;
                rdVector3 sky={nd->pos.x,nd->pos.y,nd->pos.z+0.80f};
                if (!Bot_Clear(NULL,nd->sector,nd->pos,sky,self->moveSize*0.75f,1)) continue;
                if (!Bot_Clear(self,self->sector,self->position,nd->pos,self->moveSize*0.75f,1)) continue;
                if (dh<bestDist) { bestDist=dh; openNode=i; }
            }
            if (openNode>=0) {
                Bot_ClearEquipment("confined");
                bot.nodes[openNode].avoidUntil=0;
                bot.goal=openNode; bot.route[0]=openNode; bot.routeCount=1; bot.routePos=0;
                bot.nextPlan=bot.now+1.8f; bot.nextRecovery=0; bot.stuckAt=bot.now; bot.routeStallTime=0;
                return;
            }
        }
        /* No-Force (or out-of-mana) sunken-rim & fixture step-off escape: when
           confined on a static fixture or funnel/pit above a safe lower dry floor,
           drop down directly with BOT_ROUTE_DROP instead of pacing. */
        int onFix=Bot_OnStaticFixture(self);
        if (strikes>=2 || onFix) {
            BotNode here={.pos=self->position,.sector=self->sector};
            int dropNode=-1; flex_t bestDropDist=1e20f;
            flex_t minDropDz=onFix ? -0.22f : -0.35f;
            for (int i=0;i<bot.nNodes;i++) {
                BotNode *nd=&bot.nodes[i];
                if (!Bot_SectorSafe(nd->sector) || (nd->sector->flags&SITH_SECTOR_UNDERWATER) ||
                    nav.liftForNode[i]) continue;
                rdVector3 dd=Bot_Sub(nd->pos,self->position);
                flex_t dh=Bot_Horizontal(dd);
                flex_t dur=0;
                if (dd.z>minDropDz || dd.z<-Bot_MaxDropLimit() || dh>0.75f) continue;
                int ok=Bot_DropArcClear(&here,nd,&dur);
                if (!ok && onFix && dd.z>=-0.55f) {
                    rdVector3 topOver={nd->pos.x,nd->pos.y,self->position.z-0.05f};
                    rdVector3 cStart={self->position.x,self->position.y,self->position.z-0.05f};
                    ok=Bot_Clear(self,self->sector,cStart,topOver,0.04f,1) &&
                       Bot_Clear(NULL,nd->sector,topOver,nd->pos,0.04f,1);
                }
                if (!ok) continue;
                if (dh<bestDropDist) { bestDropDist=dh; dropNode=i; }
            }
            if (dropNode>=0) {
                Bot_ClearEquipment("confined");
                bot.nodes[dropNode].avoidUntil=0;
                bot.goal=dropNode; bot.route[0]=dropNode; bot.routeCount=1; bot.routePos=0;
                bot.followingRoute=1; bot.routeMode=BOT_ROUTE_DROP;
                nav.dropEscapeNode=dropNode+1; nav.dropEscapeUntil=bot.now+2.2f;
                bot.nextPlan=bot.now+2.2f; bot.nextRecovery=0; bot.stuckAt=bot.now; bot.routeStallTime=0;
                return;
            }
        }
    }
    nav.waterExitUntil=0; nav.seekingSurface=0; nav.jumpUntil=0;
    if (nav.forceJumpPending) {
        if (bot.forceBin==SITHBIN_F_JUMP) bot.forceUntil=bot.now;
        nav.forceJumpPending=0;
    }
    Bot_ClearEquipment("confined");
    bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0; bot.nextRecovery=0;
    bot.stuckAt=bot.now; bot.routeStallTime=0;
}

/* Movement accounting for trials: how much of each interval the bot was
   under water, moving on foot, asking to run, running, and refused a run by
   the corridor check. Entering water also logs what the bot was doing, which
   separates a planned dive from a fall. */
static void Bot_MoveTelemetry(SithThing *self)
{
    flex_t dt=bot.frameDt;
    int wet=(self->sector->flags&SITH_SECTOR_UNDERWATER)!=0;
    bot.tele.alive+=dt;
    if (wet) bot.tele.wet+=dt;
    if (bot.tele.moved) bot.tele.steps+=dt;
    if (bot.tele.asked) bot.tele.wanted+=dt;
    if (bot.tele.refused) {
        bot.tele.blocked+=dt;
        if (BT_ON(ALWAYS_RUN) && bot.tele.runWhy>=0 && bot.tele.runWhy<4) bot.tele.runNo[bot.tele.runWhy]+=dt;
    }
    if (bot.tele.braking && bot.tele.moved && !bot.keys[INPUT_FUNC_FAST]) bot.tele.runNo[4]+=dt;
    if (bot.keys[INPUT_FUNC_FAST]) bot.tele.fast+=dt;
    if (bot.boostedAt==bot.now) bot.tele.diagonal+=dt;
    {   /* The stock rifle COG spends eight cells on a shell and four on a
           beam: count shots by mode and range from what the shot cost. */
        flex_t power=sithInventory_GetInventory(self,SITHBIN_POWER),spent=bot.tele.lastPower-power;
        int shell=spent>7.5f && spent<8.5f, beam=spent>3.5f && spent<4.5f;
        if (sithInventory_GetCurrentWeapon(self)==SITHBIN_CONCUSSION_RIFLE && (shell || beam)) {
            SithThing *target=bot.targetSlot>=0 && bot.targetSlot<JKPLAYER_NUM_INFOS ? jkPlayer_playerInfos[bot.targetSlot].pLocalPlayer : NULL;
            bot.tele.conc[beam]++;
            bot.tele.concDist[beam]+=target ? Bot_Distance(self->position,target->position) : 0;
        }
        bot.tele.lastPower=power;
    }
    if (bot.pullCheckAt>0 && bot.now>=bot.pullCheckAt) {
        /* The stock victim answers a pull by dropping the gun and selecting fists. */
        int slot=bot.pullCheckSlot, after=-1;
        SithThing *t=slot>=0 && slot<JKPLAYER_NUM_INFOS ? jkPlayer_playerInfos[slot].pLocalPlayer : NULL;
        if (t && t->type==SITH_THING_PLAYER && !(t->flags&(SITH_TF_DEAD|SITH_TF_DESTROYED))) after=Bot_PullWeapon(t);
        if (after>=0 && after!=bot.pullCheckWeapon) bot.tele.disarms++;
        else if (!Main_bMotsCompat && after>0 && after==bot.pullCheckWeapon &&
            t && t->type==SITH_THING_PLAYER && !(t->flags&(SITH_TF_DEAD|SITH_TF_DESTROYED)) &&
            !(t->actorParams.flags&0x8u) &&
            Bot_Distance(self->position,t->position)<=Bot_ForceRange(self,SITHBIN_F_PULL)+0.60f) {
            /* Only treat kept Pull as Absorb when no loose +fp* gun was dropped
               nearby (rules out quick re-pickup of a duplicate rack) and cap
               heuristic inference to 6s so latency false-positives never mute Grip. */
            int sawLoose=0;
            for (int li=0;li<Bot_ThingCount();li++) {
                SithThing *lt=&bot.world->aThings[li];
                if (Bot_LooseWeapon(lt) &&
                    (Bot_Distance(lt->position,t->position)<=1.5f ||
                     Bot_Distance(lt->position,self->position)<=1.5f)) { sawLoose=1; break; }
            }
            if (!sawLoose) {
                BotPeer *peer=Bot_Peer(slot);
                if (peer && !peer->knownDark)
                    peer->absorbUntil=Bot_Max(peer->absorbUntil,bot.now+5.0f);
            }
        }
        fprintf(stderr,"BOT_PULL name=%s target=%d weapon=%d after=%d type=%d flags=%x health=%.0f event=%s\n",bot.name,slot,
            bot.pullCheckWeapon,after,t ? (int)t->type : -1,t ? (unsigned)t->flags : 0,t ? (double)t->actorParams.health : -1.0,
            after<0 ? "unknown" : after!=bot.pullCheckWeapon ? "disarm" : "kept");
        bot.pullCheckAt=0;
    }
    if (bot.blindCheckAt>0 && bot.now>=bot.blindCheckAt) {
        int slot=bot.blindCheckSlot;
        SithThing *t=(slot>=0 && slot<JKPLAYER_NUM_INFOS) ? jkPlayer_playerInfos[slot].pLocalPlayer : NULL;
        BotPeer *peer=slot>=0 ? Bot_Peer(slot) : NULL;
        if (peer && t && t->type==SITH_THING_PLAYER && !(t->flags&(SITH_TF_DEAD|SITH_TF_DESTROYED))) {
            if (!(t->actorParams.flags&SITH_AF_BLIND))
                peer->blindImmuneUntil=Bot_Max(peer->blindImmuneUntil,bot.now+22.0f);
            else
                peer->blindImmuneUntil=Bot_Max(peer->blindImmuneUntil,bot.now+10.0f);
        }
        bot.blindCheckAt=0;
    }
    if (bot.forceDmgCheckAt>0 && bot.now>=bot.forceDmgCheckAt) {
        int slot=bot.forceDmgCheckSlot;
        SithThing *t=(slot>=0 && slot<JKPLAYER_NUM_INFOS) ? jkPlayer_playerInfos[slot].pLocalPlayer : NULL;
        BotPeer *peer=slot>=0 ? Bot_Peer(slot) : NULL;
        if (!sithNet_isMulti && peer && !peer->knownDark &&
            t && t->type==SITH_THING_PLAYER && !(t->flags&(SITH_TF_DEAD|SITH_TF_DESTROYED)) &&
            t->actorParams.health>=bot.forceDmgCheckHp-0.5f && bot.forceDmgCheckHp>0.0f &&
            !(t->actorParams.flags&0x8u) && !Bot_EnemyProtected(t) &&
            Bot_Distance(self->position,t->position)<=1.65f && sithCollision_HasLOS(self,t,0)) {
            peer->absorbUntil=Bot_Max(peer->absorbUntil,bot.now+8.0f);
        }
        bot.forceDmgCheckAt=0;
    }
    if (bot.throwCheckAt>0 && bot.now>=bot.throwCheckAt) {
        int slot=bot.throwCheckSlot;
        SithThing *t=(slot>=0 && slot<JKPLAYER_NUM_INFOS) ? jkPlayer_playerInfos[slot].pLocalPlayer : NULL;
        int curKills=(self && self->actorParams.pPlayer) ? self->actorParams.pPlayer->numKills : 0;
        int killDelta=curKills-bot.throwCheckKills;
        int suicideDelta=(slot>=0 && slot<JKPLAYER_NUM_INFOS) ?
            (jkPlayer_playerInfos[slot].numSuicides-bot.throwCheckSuicides) : 0;
        int isDead=!t || (t->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED))!=0 ||
            (bot.throwCheckHp>0.0f && t->actorParams.health<=0.0f);
        flex_t hpAfter=(t && !isDead) ? t->actorParams.health : 0.0f;
        flex_t manaAfter=sithInventory_GetInventory(self,SITHBIN_FORCEMANA);
        int manaSpent=(bot.throwCheckMana-manaAfter)>15.0f;
        if (isDead || (bot.throwCheckHp>0.0f && hpAfter<bot.throwCheckHp-5.0f)) bot.tele.throwHits++;
        if (isDead) bot.tele.throwKills++;
        fprintf(stderr,"BOT_FORCE_THROW_RESULT name=%s t=%.2f target=%d crates=%d hp_before=%.0f hp_after=%.0f dead=%d kill_delta=%d suicide_delta=%d mana_before=%.0f mana_after=%.0f mana_spent=%d\n",
            bot.name,(double)bot.now,slot,bot.throwCheckCrates,(double)bot.throwCheckHp,
            (double)hpAfter,isDead,killDelta,suicideDelta,(double)bot.throwCheckMana,(double)manaAfter,manaSpent);
        fflush(stderr);
        bot.throwCheckAt=0;
    }
    if (!self->attach_flags && !wet && (bot.keys[INPUT_FUNC_FIRE1] || bot.keys[INPUT_FUNC_FIRE2])) bot.tele.airFire+=dt;
    if ((wet || (self->physicsParams.flags&SITH_PF_ONWATERSURFACE) || nav.waterExitUntil>0) &&
        (bot.keys[INPUT_FUNC_FIRE1] || bot.keys[INPUT_FUNC_FIRE2])) bot.tele.wetFire+=dt;
    if (sithInventory_IsInventoryActivated(self,SITHBIN_F_SPEED)) bot.tele.speedUp+=dt;
    if (sithInventory_IsInventoryActivated(self,SITHBIN_F_SEEING)) bot.tele.sightUp+=dt;
    if ((Bot_IsSaberWeapon(sithInventory_GetCurrentWeapon(self))
#ifdef JKBOT_SBX_ACTIVE
         || (Bot_SbxActive() && jkBotSbx_IsSaberWeapon(sithInventory_GetCurrentWeapon(self)))
#endif
        ) && bot.now<bot.saberGuardUntil &&
        !bot.keys[INPUT_FUNC_FIRE1] && !bot.keys[INPUT_FUNC_FIRE2]) bot.tele.saberBlockSec+=dt;
    if (wet!=bot.tele.wasWet) {
        if (wet) {
            bot.tele.wetSince=bot.now;
            fprintf(stderr,"BOT_WATER name=%s t=%.2f event=enter edge=%d goal=%d gear=%d pursuit=%d target=%d supported=%d speed=%.2f pos=%.3f,%.3f,%.3f\n",
                bot.name,(double)bot.now,bot.routeMode,bot.goal,bot.armItem-1,nav.pursuitNet!=0,bot.targetSlot,
                self->attach_flags!=0,(double)Bot_Horizontal(self->physicsParams.vel),
                (double)self->position.x,(double)self->position.y,(double)self->position.z);
        } else fprintf(stderr,"BOT_WATER name=%s t=%.2f event=leave seconds=%.1f\n",
            bot.name,(double)bot.now,(double)(bot.now-bot.tele.wetSince));
        bot.tele.wasWet=wet;
    }
}

#include "AI/jkBotTraps.inc"

int jkBot_IsEnabled(void) { return bot.enabled; }

/* Opt-in receipt from this client's own inventory. Bit zero denotes Jump (bin 21). */
static void Bot_TraceForce(SithThing *self)
{
    if (!bot.traceForce || bot.now<bot.nextForceTrace) return;
    bot.nextForceTrace=bot.now+0.5f;
    char stars[256];
    size_t used=0;
    unsigned active=0;
    int maxFp=Main_bMotsCompat ? SITHBIN_F_CHAINLIGHT : SITHBIN_F_DEADLYSIGHT;
    for (int bin=SITHBIN_F_JUMP;bin<=maxFp;bin++) {
        if (sithInventory_IsInventoryActivated(self,bin)) active|=1u<<(bin-SITHBIN_F_JUMP);
        int n=snprintf(stars+used,sizeof(stars)-used,"%s%.6g",used ? "," : "",
            (double)sithInventory_GetInventory(self,bin));
        if (n<0 || (size_t)n>=sizeof(stars)-used) return;
        used+=(size_t)n;
    }
    fprintf(stderr,"BOT_FORCE_STATE name=%s t=%.2f thing=%u guid=%u health=%.2f shields=%.2f mana=%.2f "
        "blind=%d immobile=%d stars=%s active=0x%x\n",
        bot.name,(double)bot.now,self->idx,self->guid,(double)self->actorParams.health,
        (double)sithInventory_GetInventory(self,SITHBIN_SHIELDS),
        (double)sithInventory_GetInventory(self,SITHBIN_FORCEMANA),
        !!(self->actorParams.flags&SITH_AF_BLIND),!!(self->actorParams.flags&SITH_AF_IMMOBILE),stars,active);
    fflush(stderr);
}

void jkBot_Configure(const char *name, const char *skin)
{
    (void)skin;
    memset(&bot,0,sizeof(bot)); memset(&nav,0,sizeof(nav)); Bot_MotsResetState(); bot.enabled=1; bot.tele.trapNearest=1e20f;
    botMidairFireCommit=1; botTrapBaitBias=1; botForceSightUpkeep=1;
    Bot_EnforceNoPickupAutoSwitch();
    Bot_ConfigureTactics();
    Companion_Configure();
    const char *saberTrack=getenv("JK_BOT_SABER_TRACK");
    botSaberTrack=!saberTrack || strcmp(saberTrack,"0")!=0;
    bot.forceEnabled=1; bot.fistsPeace=0; /* fists as peace: taken out for now */
    bot.competitiveForce=jkBotLoadout_Style(getenv("JK_BOT_FORCE_STYLE"))==JKBOT_STYLE_COMPETITIVE;
    bot.forceBin=bot.forceTarget=bot.forceEffectBin=bot.forceEffectTarget=-1;
    const char *elite=getenv("JK_BOT_ELITE");
    bot.elite=elite && (!strcmp(elite,"1") || !strcmp(elite,"0")) ? *elite=='1' : bot.competitiveForce;
    const char *fair=getenv("ADJOIN_FAIR_PERCEPTION");
    bot.fairPerception=fair && !strcmp(fair,"1");
    const char *trace=getenv("JK_BOT_TRACE_FORCE");
    bot.traceForce=trace && !strcmp(trace,"1");
    const char *settings=getenv("JK_BOT_BEHAVIOR_FILE");
    if (settings && strlen(settings)<sizeof(bot.behaviorFile))
        strcpy(bot.behaviorFile,settings);
    snprintf(bot.name,sizeof(bot.name),"%s",name ? name : "Bot_Player");
#ifdef JKBOT_SBX_ACTIVE
    Bot_SbxConfigure();
#endif
    Red_Configure(); RedV2_Configure(); transferLoadedModel=red.learned;
    bot.random=0x714a21fdu;
    for (const unsigned char *p=(const unsigned char *)bot.name;*p;p++) bot.random=(bot.random^*p)*16777619u;
    if (!bot.random) bot.random=1;
    bot.goal=bot.targetSlot=-1;
    Bot_ReloadBehavior();
    Bot_ReloadTactics();
    Bot_BrainConfigure();
}

void jkBot_OnJoined(void)
{
    Bot_EnforceNoPickupAutoSwitch();
    Bot_BrainOnJoined();
    Bot_ResetHearing();
    Bot_MotsResetState();
#ifdef JKBOT_SBX_ACTIVE
    Bot_SbxResetState();
#endif
    companion.identified=0;
    companion.heardAt=0; companion.heardKind=0;
    companion.hasPursuit=0; companion.pursuitTime=0;
    Companion_ResetPlan();
    Red_Marker("BOT_RED_JOIN"); red.live=0; redV2.nextLogAt=0;
    bot.joined=1; bot.world=NULL; bot.now=bot.nextForceTrace=bot.nextSpeedProbe=0;
    bot.frameSmooth=0;
    bot.tracedFireMode=-1; bot.nextFireTrace=0; bot.nextLog=10.0f;
    bot.nextBehavior=tactics.nextFile=tactics.lockedUntil=0;
    bot.boostedAt=0; memset(&bot.confine,0,sizeof(bot.confine));
    bot.targetSlot=-1; bot.goal=-1; bot.routeCount=bot.routePos=0;
    bot.wasDead=0; bot.nextScan=bot.nextPlan=bot.nextSelect=0;
    bot.nextJump=bot.nextUse=0;
    bot.reactionUntil=bot.seenAt=bot.deadAt=bot.stuckAt=bot.nextRecovery=0;
    bot.hurtUntil=0;
    bot.hintWalkActive=0; bot.hintWalkAt=0;
    bot.stalledNode=bot.stalledGoal=0; bot.routeStallTime=0;
    bot.armItem=bot.armNode=bot.armDirect=0; bot.armAt=bot.armNext=0;
    bot.goalSetAt=bot.strafeUntil=0;
    memset(bot.crossings,0,sizeof(bot.crossings));
    bot.entryFrom=bot.entryTo=bot.airReturn=0; bot.crossing=0; bot.crossingAt=0;
    bot.dodgeBy=0; bot.dodges=0; bot.slipNode=0; bot.wasDrySupported=0;
    bot.pullItem=bot.pullPhase=bot.pullItemLast=0; bot.pullItemGuid=0;
    bot.pullPhaseUntil=bot.nextItemPull=bot.pullItemLastUntil=0;
    bot.pullCheckSlot=bot.pullCheckWeapon=0; bot.pullCheckAt=0;
    memset(&bot.tele,0,sizeof(bot.tele));
    bot.forceBin=bot.forceTarget=bot.forceEffectBin=bot.forceEffectTarget=-1;
    bot.forceThreatUntil=bot.nextForce=bot.forceStart=bot.forceUntil=0;
    bot.grippedUntil=bot.nextGripLog=0;
    bot.forceJumpTap=bot.forceJumpTrade=0;
    memset(bot.peers,0,sizeof(bot.peers));
    memset(bot.seenSlotAt,0,sizeof(bot.seenSlotAt));
    memset(bot.seenSlotPos,0,sizeof(bot.seenSlotPos));
    memset(bot.seenSlotVel,0,sizeof(bot.seenSlotVel));
    bot.lastSawAnyEnemyAt=0; bot.saberGuardUntil=0; bot.saberGuardActive=0;
    bot.saberGuardWaitSince=bot.saberReleaseUntil=0; bot.saberTapTicks=0;
    bot.gripHoldStart=bot.gripSuperNext=0; bot.gripSuperHold=0;
    bot.blindCheckAt=0; bot.forceDmgCheckAt=0; bot.disarmStealUntil=0; bot.disarmedUntil=0; bot.prevHeavyMask=0;
    bot.throwPlannedCrates=0; bot.throwPlannedMass=0; bot.throwCheckAt=0; bot.nextThrowAt=0;
    memset(bot.enemyWasAlive,0,sizeof(bot.enemyWasAlive));
    memset(bot.enemyDeadAt,0,sizeof(bot.enemyDeadAt));
    memset(bot.enemySpawnedAt,0,sizeof(bot.enemySpawnedAt));
    bot.fragOverwatchUntil=0; bot.lastKillCount=0;
    bot.cbtDuckActive=0; bot.edgeBrakeTicks=0;
    bot.cbtDuckHoldUntil=bot.peekDuckUntil=bot.duckDodgeUntil=bot.nextDuckDodge=bot.nextEdgeBrake=0;
    bot.saberSwingAt=bot.saberSnapNext=0; bot.saberSwingHeavy=bot.saberSwingDir=bot.saberSwingSnapped=bot.saberWantThrust=0;
    bot.muzzleBlockSince=bot.muzzleBlockAt=0; bot.muzzleBlockWeapon=0;
    bot.kiteAirUntil=bot.nextKiteJump=bot.nextSplashHop=bot.splashHopUntil=0;
    bot.nextCornerSplash=bot.nextRailSticky=bot.nextPrefire=bot.nextSaberHop=0;
    memset(&nav,0,sizeof(nav)); nav.lastGoal=-1; nav.objectiveRouteNode=-1; nav.selectedEntry=-1;
    memset(&traps,0,sizeof(traps));
    transfer.nextState=transfer.nextExploreLog=0;
    memset(bot.axes,0,sizeof(bot.axes)); memset(bot.keys,0,sizeof(bot.keys));
    memset(bot.previous,0,sizeof(bot.previous)); memset(bot.presses,0,sizeof(bot.presses));
}

/* QOL respawn accepts a press followed by a release. quick_respawn: the
   stock control code ignores both until its death message is due (three
   seconds after death), so press on alternate frames from then on and the
   first release respawns. The old cadence waited 1.5 s, then pressed for
   0.18 s in every 1.4, which could miss the window by most of a second. */
static int Bot_RespawnPress(void)
{
    if (BT_ON(QUICK_RESPAWN)) {
        if (Main_bMotsCompat)
            return !bot.previous[INPUT_FUNC_ACTIVATE];
        return (sithControl_death_msgtimer==0 || (uint32_t)sithControl_death_msgtimer<=sithTime_g_msecGameTime) &&
            !bot.previous[INPUT_FUNC_ACTIVATE];
    }
    return bot.now-bot.deadAt>1.5f && fmodf(bot.now-bot.deadAt,1.4f)<0.18f;
}

#include "AI/jkBotRouteHints.inc"

void jkBot_Tick(flex_t dt)
{
    red.decision.pending=0; red.readMask=0;
    memcpy(bot.previous,bot.keys,sizeof(bot.keys));
    memset(bot.axes,0,sizeof(bot.axes)); memset(bot.keys,0,sizeof(bot.keys));
    bot.rawTurn=bot.rawPitch=0;
    memset(bot.presses,0,sizeof(bot.presses));
    if (!bot.enabled || !bot.joined || !sithNet_isMulti || (g_submodeFlags&8) ||
        !sithWorld_g_pCurrentWorld || !sithPlayer_g_pLocalPlayerThing || !sithPlayer_g_pLocalPlayer) return;
    if (Main_bMotsCompat && Video_dword_5528A0<120) ++Video_dword_5528A0;
    Bot_EnforceNoPickupAutoSwitch();
    if (!isfinite(dt) || dt<=0) return;
    bot.frameDt=Bot_Min(dt,0.25f); bot.now+=bot.frameDt;
    /* fjump_margin: the frame time averaged over about ten frames. */
    bot.frameSmooth=bot.frameSmooth>0 ? bot.frameSmooth+(bot.frameDt-bot.frameSmooth)*0.1f : bot.frameDt;
#ifdef FIXED_TIMESTEP_PHYS
    bot.physicsStep=DELTA_PHYSTICK_FPS;
#else
    bot.physicsStep=bot.frameDt;
#endif
    if (bot.now>=bot.nextBehavior) Bot_ReloadBehavior();
    if (bot.now>=tactics.nextFile) Bot_ReloadTactics();
    bot.moveRun=bot.moveBoost=0;
    bot.cbtDuckActive=0;
    bot.tele.asked=bot.tele.refused=bot.tele.moved=bot.tele.braking=0;
    SithThing *self=sithPlayer_g_pLocalPlayerThing;
    if (self->type!=SITH_THING_PLAYER || !self->sector || !self->actorParams.pPlayer) return;
    ++red.frame;
    Bot_TraceForce(self);
    if (bot.world!=sithWorld_g_pCurrentWorld) {
        Bot_ResetHearing();
        bot.world=sithWorld_g_pCurrentWorld;
        Companion_NewWorld();
        Hint_NewWorld();
        memset(bot.peers,0,sizeof(bot.peers));
        memset(bot.seenSlotAt,0,sizeof(bot.seenSlotAt));
        memset(bot.seenSlotPos,0,sizeof(bot.seenSlotPos));
        memset(bot.seenSlotVel,0,sizeof(bot.seenSlotVel));
        bot.lastSawAnyEnemyAt=0; bot.saberGuardUntil=0; bot.saberGuardActive=0;
        bot.forceBin=bot.forceTarget=bot.forceEffectBin=bot.forceEffectTarget=-1;
        bot.gripHoldStart=bot.gripSuperNext=0; bot.gripSuperHold=0;
        bot.blindCheckAt=0; bot.forceDmgCheckAt=0; bot.disarmStealUntil=0; bot.disarmedUntil=0; bot.prevHeavyMask=0;
        bot.throwPlannedCrates=0; bot.throwPlannedMass=0; bot.throwCheckAt=0; bot.nextThrowAt=0;
        memset(bot.enemyWasAlive,0,sizeof(bot.enemyWasAlive));
        memset(bot.enemyDeadAt,0,sizeof(bot.enemyDeadAt));
        memset(bot.enemySpawnedAt,0,sizeof(bot.enemySpawnedAt));
        bot.fragOverwatchUntil=0; bot.lastKillCount=0;
        bot.cbtDuckActive=0; bot.edgeBrakeTicks=0;
        bot.cbtDuckHoldUntil=bot.peekDuckUntil=bot.duckDodgeUntil=bot.nextDuckDodge=bot.nextEdgeBrake=0;
        bot.saberSwingAt=0; bot.saberSnapNext=0; bot.saberSwingHeavy=bot.saberSwingDir=bot.saberSwingSnapped=bot.saberWantThrust=0;
        bot.muzzleBlockSince=bot.muzzleBlockAt=0; bot.muzzleBlockWeapon=0;
        bot.kiteAirUntil=bot.nextKiteJump=bot.nextSplashHop=bot.splashHopUntil=0;
        bot.nextCornerSplash=bot.nextRailSticky=bot.nextPrefire=bot.nextSaberHop=0;
        bot.pullItem=bot.pullPhase=bot.pullItemLast=0; bot.pullCheckAt=0;
        bot.armNode=bot.armItem=bot.armDirect=0; bot.armNext=0;
        nav.combatJumpUntil=nav.nextCombatJump=0; nav.combatJumpAirborne=0;
        memset(bot.crossings,0,sizeof(bot.crossings)); bot.entryFrom=bot.entryTo=bot.airReturn=0; bot.crossing=0;
        memset(&traps,0,sizeof(traps));
        Bot_MotsResetState();
#ifdef JKBOT_SBX_ACTIVE
        Bot_SbxOnNewWorld();
#endif
        Bot_BuildNodes(self); bot.progressPos=self->position; bot.stuckAt=bot.now;
        fprintf(stderr,"BOT_WORLD_DEBRIS name=%s map=%s debris=%d spawns=%d\n",
            bot.name,bot.world->map_jkl_fname,Bot_WorldThrowableDebrisCount(),nav.spawnCount);
        fflush(stderr);
        Transfer_Context(self,1);
        if (!Custom_World(bot.world->map_jkl_fname,transfer.map,Transfer_Mode(nav.ctf,sithNet_MultiModeFlags))) {
            fprintf(stderr,"BOT_JOIN_REJECTED custom_world_mismatch\n"); exit(6);
        }
        bot.nextRecovery=bot.routeStallTime=0;
    } else {
        Transfer_Context(self,0);
    }
    red.learned=transferLoadedModel && transfer.applies;
    if (!bot.graphDone) Bot_BuildGraphStep();
    else if (BT_ON(RUN_JUMP)) Bot_RunJumpBuildStep(self);
    Bot_RunJumpWatch(self);
    Bot_ObservePeers(self);
    int dead=(self->flags&SITH_TF_DEAD)!=0 || self->actorParams.health<=0;
    if (dead) red.live=0;
    else if (!red.live) {
        red.live=1; ++red.life; red.acted=0;
        Red_Marker("BOT_RED_FIRST");
    }
    Companion_Tick(self,dead);
    Bot_MotsUpdateUnarmedTimer(self,dead);
    if (!dead && !bot.wasDead && bot.previousHealth>self->actorParams.health+0.5f) {
        bot.hurtUntil=bot.now+2.5f;
        bot.nextScan=0;
    }
    bot.previousHealth=self->actorParams.health;
    if (dead) {
        if (!bot.wasDead) { Bot_ResetHearing(); bot.deadAt=bot.now; bot.targetSlot=-1; bot.goal=-1; }
        if (Bot_RespawnPress()) bot.keys[INPUT_FUNC_ACTIVATE]=1;
    } else {
        if (bot.wasDead) {
            nav.waterExitUntil=0; nav.seekingSurface=0; bot.nextRecovery=0; bot.routeStallTime=0;
            nav.forceJumpPending=0; nav.jumpUntil=0; nav.runPhase=0; nav.runHeld=0; nav.liftStep=0; nav.deadSince=0; nav.deadLogged=0; nav.deadSeamUntil=0;
            /* A wait for a lift does not outlive a death: left set, it kept
               the confinement check and dead_end off after the respawn. */
            nav.liftWaitAt=0; nav.waitUntil=0; nav.hopUntil=0; nav.squareNode=0;
            nav.liftCallStep=0; nav.liftCallUntil=0; nav.breakPhase=0; nav.breakUntil=0; nav.surfExitUntil=0;
            nav.liftBoardedId=0; nav.liftBoardedAt=0;
    nav.crouchEscapeUntil=0; nav.dropEscapeUntil=0; nav.dropEscapeNode=0; nav.jumpWasForce=0; nav.runUpgradedForce=0;
            nav.mineClearUntil=0; nav.mineClearDir=(rdVector3){0,0,0};
            nav.ledgeTo=nav.shelfLift=nav.shelfItem=0; nav.ledgeUntil=nav.shelfBackUntil=nav.dismountUntil=0;
            nav.deadDropUntil=0; nav.stepJumpUntil=0; nav.mineChokeNext=0;
            nav.standoffSince=0; nav.standoffBreakUntil=0;
            bot.forceBin=bot.forceTarget=bot.forceEffectBin=bot.forceEffectTarget=-1;
            bot.forceCancel=0; bot.forceAvoid=0; bot.forceJumpTap=bot.forceJumpTrade=0;
            bot.pullItem=bot.pullPhase=0;
            bot.armNode=bot.armItem=bot.armDirect=0; bot.armNext=0;
            nav.combatJumpUntil=nav.nextCombatJump=0; nav.combatJumpAirborne=0;
            nav.hadBreathDebt=nav.diveEscape=0; nav.diveOverflowUntil=0;
            memset(nav.failedDives,0,sizeof(nav.failedDives));
            memset(&nav.supplyApproach,0,sizeof(nav.supplyApproach));
            bot.goal=-1; bot.routeCount=0; bot.nextPlan=0; bot.targetSlot=-1;
            memset(bot.seenSlotAt,0,sizeof(bot.seenSlotAt));
            memset(bot.seenSlotVel,0,sizeof(bot.seenSlotVel));
            bot.lastSawAnyEnemyAt=0; bot.saberGuardUntil=0; bot.saberGuardActive=0;
            bot.saberGuardWaitSince=0; bot.saberReleaseUntil=0; bot.saberTapTicks=0;
            bot.gripHoldStart=bot.gripSuperNext=0; bot.gripSuperHold=0;
            bot.blindCheckAt=0; bot.forceDmgCheckAt=0; bot.disarmStealUntil=0; bot.disarmedUntil=0; bot.prevHeavyMask=0;
            bot.throwPlannedCrates=0; bot.throwPlannedMass=0; bot.throwCheckAt=0; bot.nextThrowAt=0; bot.nextThrowAt=0;
            bot.cbtDuckActive=0; bot.edgeBrakeTicks=0;
            bot.cbtDuckHoldUntil=bot.peekDuckUntil=bot.duckDodgeUntil=bot.nextDuckDodge=bot.nextEdgeBrake=0;
            bot.saberSwingAt=0; bot.saberSnapNext=0; bot.saberSwingHeavy=bot.saberSwingDir=bot.saberSwingSnapped=bot.saberWantThrust=0;
            bot.muzzleBlockSince=bot.muzzleBlockAt=0; bot.muzzleBlockWeapon=0;
            bot.kiteAirUntil=bot.nextKiteJump=bot.nextSplashHop=bot.splashHopUntil=0;
            bot.nextCornerSplash=bot.nextRailSticky=bot.nextPrefire=bot.nextSaberHop=0;
            traps.use=traps.phase=traps.presses=0; traps.exitNode=-1;
            bot.hintWalkActive=0; bot.hintWalkAt=0.0f;
            Bot_MotsResetState();
#ifdef JKBOT_SBX_ACTIVE
            Bot_SbxResetLife();
#endif
            bot.progressPos=self->position; bot.stuckAt=bot.now;
            bot.confine.count=bot.confine.next=bot.confine.strikes=0;
            fprintf(stderr,"BOT_RESPAWN name=%s health=%.1f\n",bot.name,(double)self->actorParams.health);
            fflush(stderr);
        }
        /* Detect when an enemy Force-Pulls one of our heavy guns (Conc/Rail/
           Crossbow/Repeater) out of our inventory while alive so we immediately
           yank our dropped weapon right back into our hands! */
        {
            unsigned heavyMask=Main_bMotsCompat ?
                (((sithInventory_GetInventory(self,JKBM_CONC)>0) ? 1u : 0u) |
                 ((sithInventory_GetInventory(self,JKBM_RAIL)>0) ? 2u : 0u) |
                 ((sithInventory_GetInventory(self,JKBM_SEEKER)>0) ? 4u : 0u) |
                 ((sithInventory_GetInventory(self,JKBM_SCOPE)>0) ? 8u : 0u) |
                 ((sithInventory_GetInventory(self,JKBM_CARBONITE)>0) ? 16u : 0u) |
                 ((sithInventory_GetInventory(self,JKBM_REPEATER)>0) ? 32u : 0u)) :
                (((sithInventory_GetInventory(self,SITHBIN_CONCUSSION_RIFLE)>0) ? 1u : 0u) |
                 ((sithInventory_GetInventory(self,SITHBIN_RAIL_DETONATOR)>0) ? 2u : 0u) |
                 ((sithInventory_GetInventory(self,SITHBIN_TUSKEN_PROD)>0) ? 4u : 0u) |
                 ((sithInventory_GetInventory(self,SITHBIN_REPEATER)>0) ? 8u : 0u));
            if (!bot.wasDead && (bot.prevHeavyMask & ~heavyMask)) {
                bot.disarmedUntil=bot.now+3.5f;
                bot.nextItemPull=0;
            }
            bot.prevHeavyMask=heavyMask;
        }
        /* Combat and sound investigation can own many consecutive ticks. */
        if (self->sector->flags&SITH_SECTOR_UNDERWATER) {
            if (!nav.waterSince || bot.wasDead) nav.waterSince=bot.now;
        } else nav.waterSince=0;
        bot.followingRoute=bot.routeAim=0; bot.routeMode=-1;
        if (bot.armItem && !Bot_EquipmentMode()) Bot_ClearEquipment("mode");
        Bot_CheckGearDive(self);
        Bot_CheckAirReturn(self);
        int releasingPower=bot.forceBin>=0;
        Bot_CheckPursuit(self);
        Bot_TrackItemRespawns(self);
        Bot_UpdateAudioLoops(self);
        Bot_ScanHazards(self);
#ifdef JKBOT_SBX_ACTIVE
        if (!sbx.detected) Bot_SbxDetect();
        if (Bot_SbxActive()) { Bot_SbxMaintainLoadout(self); Bot_SbxTrackSafePos(self); }
#endif
        Bot_UpdatePerception(self);
        /* Refresh CTF flag/carrier/base state every tick so bots react with zero
           latency when a flag is taken, dropped, or raided even mid-skirmish. */
        if (nav.ctf && bot.graphDone) {
            int prevObj=nav.objective;
            Bot_UpdateObjective(self);
            if (nav.objective!=prevObj &&
                (nav.objective==BOT_OBJECTIVE_INTERCEPT || nav.objective==BOT_OBJECTIVE_RECOVER ||
                 nav.objective==BOT_OBJECTIVE_RETURN || nav.objective==BOT_OBJECTIVE_DEFEND))
                bot.nextPlan=0;
        }
        SithThing *target=Bot_UpdateTarget(self);
#ifdef JKBOT_SBX_ACTIVE
        if (Bot_SbxActive()) Bot_SbxNoteCombat(self,target);
        if (Bot_SbxActive() && Bot_SbxLedgeRecovery(self)) {
            Bot_SbxAerialTick(self);
            Bot_SbxSampleMoveFast(self,target);
            Bot_MoveTelemetry(self);
        } else
#endif
        {
        /* A run to a trap's switch owns the legs; at the switch, the view too. */
        int trap=nav.waterExitUntil>0 ? 0 : Bot_TrapTick(self);
        if (nav.waterExitUntil>0) Bot_ContinueWaterExit(self,target);
        else if (trap==2) Bot_SelectWeapon(self,2.0f);
        else if (target) {
            Bot_Combat(self,target);
            if (trap==1) {
                Bot_TrapLegs(self);
                if (red.decision.pending) red.decision.owner="trap";
            }
        }
        else if (trap==1) {
            int inc=0; rdVector3 tpos={0,0,0};
            Bot_EvalTacticsPolicy(self,NULL,20.0f,sithInventory_GetCurrentWeapon(self),&inc,&tpos);
            Bot_SelectWeapon(self,2.0f); Bot_TrapLegs(self);
            if (bot.now<bot.saberGuardUntil && !bot.routeAim) Bot_Aim(self,bot.saberGuardPos,1);
            Bot_ForceTick(self,NULL,180.0f);
        }
        else {
            int inc=0; rdVector3 tpos={0,0,0};
            Bot_EvalTacticsPolicy(self,NULL,20.0f,sithInventory_GetCurrentWeapon(self),&inc,&tpos);
            Bot_SelectWeapon(self,2.0f);
            int ctfArmedPush=nav.ctf &&
                (nav.objective==BOT_OBJECTIVE_CAPTURE || nav.objective==BOT_OBJECTIVE_DEFEND ||
                 nav.objective==BOT_OBJECTIVE_ESCORT) &&
                (Bot_HasHeavierGun(self) || bot.sabersOnly) && self->actorParams.health>=55.0f;
            int navUrgent=bot.nextRecovery>0 || nav.combatJumpUntil>bot.now || Bot_ObjectiveUrgent(self) ||
                Bot_SupplyOrder() || Bot_NavigationWaiting(self) || nav.seekingSurface;
            if (navUrgent || ctfArmedPush || (!Bot_ArmingMove(self,1e20f) && !Bot_InvestigateSound(self)))
                Bot_Navigate(self);
            /* Defenders already stationed on the flag still pivot toward nearby
               raider footsteps without leaving the tower. */
            if (ctfArmedPush && !navUrgent && nav.objective==BOT_OBJECTIVE_DEFEND && !bot.routeAim &&
                nav.objectiveValid && Bot_Horizontal(Bot_Sub(self->position,nav.objectivePos))<3.5f) {
                Bot_InvestigateSound(self);
            }
            if (!navUrgent && !bot.routeAim) {
                if (!Bot_TryCornerSplash(self) && !Bot_TryRailSticky(self))
                    Bot_TrySoundPrefire(self);
                BotEvadeThreat evThreat;
                if (Bot_EvadeProjectiles(self,&evThreat)==2) {
                    if (evThreat.wantJump && bot.now>=bot.nextJump && nav.combatJumpUntil<=bot.now &&
                        !(Main_bMotsCompat && Bot_NearLethalDrop(self,self->position,self->sector,1.25f))) {
                        int jMode=0; flex_t jHold=0.0f, jCeilDmg=0.0f;
                        Bot_PlanSafeForceJump(self,0.75f,&evThreat,1,20.0f,&jMode,&jHold,&jCeilDmg,NULL);
                        if (jMode==2 && Bot_RequestForce(self,SITHBIN_F_JUMP,jHold,-1)) {
                            bot.forceJumpTrade=(jCeilDmg>0.0f);
                            bot.nextJump=bot.now+0.9f; bot.tele.evadeJumps++;
                        } else if (jMode==1 && !bot.previous[INPUT_FUNC_JUMP]) {
                            bot.keys[INPUT_FUNC_JUMP]=1; bot.nextJump=bot.now+0.9f; bot.tele.evadeJumps++;
                            if (bot.forceEnabled && bot.forceBin<0 && bot.now>=bot.nextForce &&
                                Bot_ForceReady(self,SITHBIN_F_JUMP,20.0f)) bot.tele.fjCeilCapped++;
                        }
                    }
                    if (evThreat.lateralOk && Bot_Horizontal(evThreat.evadeDir)>0.05f &&
                        !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,evThreat.evadeDir,0.40f,0,0.38f)) {
                        bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
                        bot.moveRun=bot.moveBoost=1;
                        Bot_Move(self,evThreat.evadeDir,0);
                        bot.tele.evadeSteps++;
                    }
                }
            }
            if (bot.now<bot.saberGuardUntil && !bot.routeAim &&
                !bot.keys[INPUT_FUNC_FIRE1] && !bot.keys[INPUT_FUNC_FIRE2])
                Bot_Aim(self,bot.saberGuardPos,1);
            else if (nav.overwatchNode>=0 && nav.overwatchNode<bot.nNodes &&
                     bot.now<nav.overwatchUntil && !bot.routeAim &&
                     !bot.keys[INPUT_FUNC_FIRE1] && !bot.keys[INPUT_FUNC_FIRE2] &&
                     Bot_Distance(self->position,bot.nodes[nav.overwatchNode].pos)<0.50f)
                Bot_Aim(self,nav.overwatchPos,1);
            Bot_ForceTick(self,NULL,180.0f);
        }
        if (nav.waterExitUntil<=0 && Bot_TrapEscape(self) && bot.armItem) Bot_ClearEquipment("trap-escape");
        Bot_OrdnanceTick(self,target);
        Bot_Confinement(self);
        if (!Bot_DeadEnd(self)) Bot_Recovery(self);
        if (!releasingPower) Bot_TryMovementSpeed(self);
        bot.hintWalkActive=0;
        if (Hint_Walk(self)) { bot.hintWalkActive=1; bot.hintWalkAt=bot.now; }
        else if (Platform_Recover(self)) { bot.hintWalkActive=1; bot.hintWalkAt=bot.now; }
        if (!nav.waterExitUntil && Bot_InUpwardThrustColumn(self,NULL))
            Bot_ThrustColumnMove(self,target!=NULL);
#ifdef JKBOT_MOTS_ACTIVE
        else if (Main_bMotsCompat && self->attach_flags &&
                 Bot_InRecessedRibPocket(self->position,self->sector,NULL))
            Bot_RibPocketEscapeMove(self,target!=NULL);
#endif
        else if (self->attach_flags)
            Bot_AvoidOverheadLiftCrush(self);
        Bot_GuardGround(self);
        Bot_ReactorHoldSafe(self);
#ifdef JKBOT_SBX_ACTIVE
        if (Bot_SbxActive()) {
            Bot_SbxPostMoveTick(self,target);
            Bot_SbxAerialTick(self);
            Bot_SbxSampleMoveFast(self,target);
        }
#endif
        Bot_MoveTelemetry(self);
        }
    }
    Red_FinishDecision();
    Red_State(self,dead);
    Transfer_State(self);
    Companion_Publish(self,dead);
    bot.wasDead=dead;
    for (int i=0;i<INPUT_FUNC_MAX;i++) bot.presses[i]=bot.keys[i] && !bot.previous[i];
    if (!dead) Bot_TraceFireInput(self);
    if (bot.now>=bot.nextLog) {
        bot.nextLog=bot.now+10.0f;
        int next=bot.routePos<bot.routeCount ? bot.route[bot.routePos] : -1;
        fprintf(stderr,"BOT_STATUS name=%s t=%.1f sector=%u pos=%.3f,%.3f,%.3f health=%.1f weapon=%d target=%d goal=%d path=%d/%d kills=%d deaths=%d vz=%.3f pitch=%.1f next=%d edge=%d following=%d recover=%.2f exit=%d,%d,%d keys=%d,%d pf=%x dt=%.3f breath_ms=%u cbt_duck=%d\n",
            bot.name,(double)bot.now,self->sector->id,(double)self->position.x,(double)self->position.y,
            (double)self->position.z,(double)self->actorParams.health,sithInventory_GetCurrentWeapon(self),
            bot.targetSlot,bot.goal,bot.routePos,bot.routeCount,sithPlayer_g_pLocalPlayer->numKills,
            sithPlayer_g_pLocalPlayer->numKilled,(double)self->physicsParams.vel.z,
            (double)self->actorParams.headPYR.x,next,bot.routeMode,bot.followingRoute,
            (double)Bot_Max(0,bot.nextRecovery-bot.now),nav.waterExitUntil>0 ? nav.waterExitPhase : -1,
            nav.waterExitFrom,nav.waterExitTo,bot.keys[INPUT_FUNC_JUMP],bot.keys[INPUT_FUNC_DUCK],
            (unsigned)self->physicsParams.flags,(double)bot.frameDt,(unsigned)self->actorParams.endurance,
            (bot.cbtDuckActive || bot.now<=bot.cbtDuckHoldUntil) ? 1 : 0);
        fprintf(stderr,"BOT_MOVE name=%s t=%.1f alive=%.1f wet=%.1f on_foot=%.1f run_wanted=%.1f run=%.1f diagonal=%.1f run_refused=%.1f swim_pitched=%.1f crossing=%d confined=%d dodges=%d air_fire=%.1f uses=%d conc_shell=%d conc_shell_dist=%.2f conc_beam=%d conc_beam_dist=%.2f pulls=%d disarms=%d pull_cancels=%d item_pulls=%d item_caught=%d heavy=%.1f heavy_unsafe=%.1f heavy_switch=%d mines=%d hazard_nodes=%d thermals=%d thermal_held=%.1f thermal_noarc=%d grips=%d aim_err=%.1f aim_time=%.1f on_target=%.1f jump_misses=%d wet_fire=%.1f exit_yields=%d speed_up=%.1f loose=%d speed_no=%.1f,%.1f,%.1f,%.1f,%.1f,%.1f run_no=%.1f,%.1f,%.1f,%.1f,%.1f lip_steps=%d traps=%d trap_escapes=%d trap_open=%d trap_busy=%d trap_nearest=%.1f trap_disarms=%d fields_opened=%d gate_wait=%.1f lift_calls=%d lift_steps=%d lift_hops=%d dead_end_uses=%d leg_axis=%.1f leg_square=%.1f saber_heavy=%d saber_light=%d saber_block_sec=%.1f saber_block_draws=%d trap_baits=%d sight_up=%.1f sight_casts=%d saber_guard_waits=%d saber_flank_swings=%d super_grips=%d lightning=%d blinds=%d protects=%d rail_floor=%d surf_splash=%d corner_splash=%d rail_sticky=%d evade_steps=%d evade_jumps=%d kite_jumps=%d kite_shots=%d prefires=%d saber_baits=%d respawn_pre=%d fj_cap=%d fj_tr=%d fthrow=%d fthrow_cr=%d fthrow_can=%d fthrow_hit=%d fthrow_kill=%d fullhp_hp=%d hg_anc=%d hg_sh=%d sp_ow=%d sp_mine=%d ctf_sp=%d cbt_pk=%d cbt_dk=%d edg_brk=%d sab_qc=%d sab_sr=%d sab_ys=%d sab_hs=%d\n",
            bot.name,(double)bot.now,(double)bot.tele.alive,(double)bot.tele.wet,(double)bot.tele.steps,
            (double)bot.tele.wanted,(double)bot.tele.fast,(double)bot.tele.diagonal,(double)bot.tele.blocked,
            (double)bot.tele.pitched,bot.crossing,bot.confine.strikes,bot.dodges,(double)bot.tele.airFire,bot.tele.uses,
            bot.tele.conc[0],(double)(bot.tele.conc[0] ? bot.tele.concDist[0]/bot.tele.conc[0] : 0),
            bot.tele.conc[1],(double)(bot.tele.conc[1] ? bot.tele.concDist[1]/bot.tele.conc[1] : 0),
            bot.tele.pulls,bot.tele.disarms,bot.tele.pullCancels,bot.tele.itemPulls,bot.tele.itemCaught,
            (double)bot.tele.heavy,(double)bot.tele.heavyUnsafe,bot.tele.heavySwitch,bot.tele.mines,bot.tele.hazardNodes,bot.tele.thermals,
            (double)bot.tele.thermalHeld,bot.tele.thermalNoArc,bot.tele.grips,
            (double)(bot.tele.aimTime>0 ? bot.tele.aimError/bot.tele.aimTime : 0),(double)bot.tele.aimTime,(double)bot.tele.onTarget,bot.tele.jumpMisses,
            (double)bot.tele.wetFire,bot.tele.exitYields,(double)bot.tele.speedUp,bot.tele.loose,
            (double)bot.tele.speedNo[0],(double)bot.tele.speedNo[1],(double)bot.tele.speedNo[2],(double)bot.tele.speedNo[3],(double)bot.tele.speedNo[4],(double)bot.tele.speedNo[5],
            (double)bot.tele.runNo[0],(double)bot.tele.runNo[1],(double)bot.tele.runNo[2],(double)bot.tele.runNo[3],
            (double)bot.tele.runNo[4],bot.tele.lipSteps,bot.tele.trapsSprung,bot.tele.trapEscapes,bot.tele.trapOpen,bot.tele.trapBusy,
            (double)(bot.tele.trapNearest<1e19f ? bot.tele.trapNearest : -1.0f),bot.tele.trapsDisarmed,bot.tele.fieldsOpened,(double)bot.tele.gateWait,bot.tele.liftCalls,bot.tele.liftSteps,bot.tele.liftHops,bot.tele.deadEndUses,(double)bot.tele.legAxis,(double)bot.tele.legSquare,bot.tele.saberHeavy,bot.tele.saberLight,(double)bot.tele.saberBlockSec,bot.tele.saberBlockDraws,bot.tele.trapBaits,(double)bot.tele.sightUp,bot.tele.sightCasts,bot.tele.saberGuardWaits,bot.tele.saberFlankSwings,
            bot.tele.superGrips,bot.tele.lightningCasts,bot.tele.blindCasts,bot.tele.protectCasts,
            bot.tele.railFloorSplash,bot.tele.surfaceSplash,bot.tele.cornerSplash,bot.tele.railSticky,
            bot.tele.evadeSteps,bot.tele.evadeJumps,bot.tele.kiteJumps,bot.tele.kiteShots,
            bot.tele.prefires,bot.tele.saberGuardBaits,bot.tele.respawnPreRoutes,
            bot.tele.fjCeilCapped,bot.tele.fjCeilTrade,
            bot.tele.throwCasts,bot.tele.throwCrates,bot.tele.throwCancels,bot.tele.throwHits,bot.tele.throwKills,
            bot.tele.fullHpHealthRoutes,bot.tele.hgAnchorTicks,bot.tele.hgShots,bot.tele.spawnOverwatch,bot.tele.spawnMines,bot.tele.ctfSpawnAvoids,
            bot.tele.cbtPeeks,bot.tele.cbtDucks,bot.tele.edgeBrakes,
            bot.tele.saberQuickCombo,bot.tele.saberSnapReach,bot.tele.saberYawSweeps,bot.tele.saberHeavySnaps);
        bot.tele.alive=bot.tele.wet=bot.tele.steps=bot.tele.wanted=bot.tele.fast=bot.tele.diagonal=bot.tele.blocked=bot.tele.pitched=bot.tele.airFire=0; bot.dodges=0; bot.tele.uses=0;
        bot.tele.conc[0]=bot.tele.conc[1]=0; bot.tele.concDist[0]=bot.tele.concDist[1]=0;
        bot.tele.pulls=bot.tele.disarms=bot.tele.pullCancels=bot.tele.itemPulls=bot.tele.itemCaught=bot.tele.heavySwitch=0;
        bot.tele.heavy=bot.tele.heavyUnsafe=0; bot.tele.mines=bot.tele.hazardNodes=bot.tele.thermals=bot.tele.thermalNoArc=bot.tele.grips=0; bot.tele.thermalHeld=0;
        bot.tele.aimError=bot.tele.aimTime=bot.tele.onTarget=0; bot.tele.jumpMisses=0;
        bot.tele.wetFire=bot.tele.speedUp=0; bot.tele.exitYields=bot.tele.loose=0; memset(bot.tele.speedNo,0,sizeof(bot.tele.speedNo)); memset(bot.tele.runNo,0,sizeof(bot.tele.runNo)); bot.tele.lipSteps=bot.tele.trapsSprung=bot.tele.trapEscapes=bot.tele.trapOpen=bot.tele.trapBusy=0; bot.tele.trapNearest=1e20f;
        bot.tele.trapsDisarmed=bot.tele.fieldsOpened=0; bot.tele.gateWait=0; bot.tele.liftCalls=bot.tele.liftSteps=bot.tele.liftHops=bot.tele.deadEndUses=bot.tele.saberHeavy=bot.tele.saberLight=0; bot.tele.legAxis=bot.tele.legSquare=0;
        bot.tele.saberBlockSec=bot.tele.sightUp=0; bot.tele.saberBlockDraws=bot.tele.trapBaits=bot.tele.sightCasts=bot.tele.saberGuardWaits=bot.tele.saberFlankSwings=0;
        bot.tele.superGrips=bot.tele.lightningCasts=bot.tele.blindCasts=bot.tele.protectCasts=0;
        bot.tele.railFloorSplash=bot.tele.surfaceSplash=bot.tele.cornerSplash=bot.tele.railSticky=0;
        bot.tele.evadeSteps=bot.tele.evadeJumps=bot.tele.kiteJumps=bot.tele.kiteShots=0;
        bot.tele.prefires=bot.tele.saberGuardBaits=bot.tele.respawnPreRoutes=0;
        bot.tele.fjCeilCapped=bot.tele.fjCeilTrade=0;
        bot.tele.throwCasts=bot.tele.throwCrates=bot.tele.throwCancels=bot.tele.throwHits=bot.tele.throwKills=0;
        bot.tele.fullHpHealthRoutes=bot.tele.hgAnchorTicks=bot.tele.hgShots=bot.tele.spawnOverwatch=bot.tele.spawnMines=bot.tele.ctfSpawnAvoids=0;
        bot.tele.cbtPeeks=bot.tele.cbtDucks=bot.tele.edgeBrakes=0;
        bot.tele.saberQuickCombo=bot.tele.saberSnapReach=bot.tele.saberYawSweeps=bot.tele.saberHeavySnaps=0;
#ifdef JKBOT_SBX_ACTIVE
        if (Bot_SbxActive()) Bot_SbxLogTelemetry(self);
#endif
        fflush(stderr);
    }
}

flex_t jkBot_GetAxis(int functionId)
{
    flex_t value=functionId>=0 && functionId<INPUT_FUNC_MAX ? bot.axes[functionId] : 0.0f;
    Red_AxisRead(functionId,value);
    /* sithControl_PlayerMovementMots & sithControl_FreeCam both multiply
       INPUT_FUNC_SLIDE by -1 when Main_bMotsCompat is set! */
    if (Main_bMotsCompat && functionId==INPUT_FUNC_SLIDE) return -value;
    return value;
}

/* The mouse-look delta for this frame, in degrees. A key-axis turn set
   after the aim (look away, strafe turn, swim pitch) takes precedence. */
flex_t jkBot_GetRawAxis(int functionId)
{
    if (functionId==INPUT_FUNC_TURN) return bot.axes[INPUT_FUNC_TURN]==0 ? bot.rawTurn : 0.0f;
    if (functionId==INPUT_FUNC_PITCH) return bot.axes[INPUT_FUNC_PITCH]==0 ? bot.rawPitch : 0.0f;
    return 0.0f;
}

int jkBot_GetKey(int functionId, int *presses)
{
    if (presses) *presses=0;
    if (functionId<0 || functionId>=INPUT_FUNC_MAX) return 0;
    if (presses) { *presses=bot.presses[functionId]; bot.presses[functionId]=0; }
    return bot.keys[functionId];
}
