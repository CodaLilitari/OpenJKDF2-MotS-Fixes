/* Ordinary-input navigation; see jkBot.c for license.
 * The graph is made from the loaded map, not a map-name waypoint lookup.
 * CTF observes stock CTF_MAIN bindings and synchronized flag attachment state;
 * every team selection, pickup, return and capture still comes from movement
 * and the unchanged stock level COGs.
 */
#include <stdlib.h>
#define JKBOT_LIFT_LEDGE 1
#define JKBOT_GROUND_GUARD 1
#include "Primitives/rdModel3.h"

enum { BOT_ROUTE_WALK, BOT_ROUTE_DROP, BOT_ROUTE_JUMP, BOT_ROUTE_SWIM, BOT_ROUTE_LIFT, BOT_ROUTE_FORCEJUMP, BOT_ROUTE_WATER_ENTRY, BOT_ROUTE_WATER_EXIT, BOT_ROUTE_RUNJUMP,
       BOT_ROUTE_GATE /* a walk through a level's force field or breakable adjoin (jkBotTraps.inc) */ };
/* What a gate leg adds to a path now: 0 open, the walk by the switch on
   this side while the field is on, or below 0 when it cannot be crossed. */
static flex_t Bot_GateCost(int from,int to);
static int Bot_FieldBlocks(int from,int to);
static int Bot_GateBreakInfo(int from,int to,int *kindOut,rdVector3 *centerOut,rdVector3 *normalOut,int *sideOut,int *fieldOut);
static int Bot_GateBreakOpen(int field);
static void Bot_GateBreakFail(int field,int side);
static int Bot_InLiftPit(rdVector3 pos);
static int Bot_TrapLethalBlocked(int node);
static int Bot_TrapLethalEdgeBlocked(int from, int edgeIndex);
static int Bot_SectorLethalTrap(SithThing *self, rdVector3 pos, SithSector *sector);
static int Bot_ClosedFallbackField(int from, int to);
/* A jump released at running speed, solved when the graph is built. */
typedef struct {
    int from,to,speedRank,jumpRank;
    flex_t speed,hold,runway,sprint,seconds,failedUntil;
    rdVector3 launch; /* jumps out of water start here, on the surface */
    rdVector3 runDir; /* angled run-up direction when straight runway is tight */
    unsigned char boost,sped,force,dive,walk,surf,hasLaunch;
} BotRunJump;
enum { BOT_OBJECTIVE_NONE, BOT_OBJECTIVE_JOIN, BOT_OBJECTIVE_CAPTURE,
       BOT_OBJECTIVE_RETURN, BOT_OBJECTIVE_RECOVER, BOT_OBJECTIVE_ESCORT,
       BOT_OBJECTIVE_DEFEND, BOT_OBJECTIVE_INTERCEPT, BOT_OBJECTIVE_AIR };
enum { BOT_ITEM_UNKNOWN, BOT_ITEM_WEAPON, BOT_ITEM_AMMO, BOT_ITEM_BACTA, BOT_ITEM_HEALTH,
       BOT_ITEM_SHIELD, BOT_ITEM_MANA, BOT_ITEM_DAMAGE, BOT_ITEM_LIGHT,
       BOT_ITEM_DARK, BOT_ITEM_REVIVE, BOT_ITEM_PACK, BOT_ITEM_KEY,
       BOT_ITEM_SUPERSHIELD, BOT_ITEM_FLAG, BOT_ITEM_TOOL };

enum { BOT_DIVE_NONE, BOT_DIVE_AIR, BOT_DIVE_BANK };

enum { BOT_FAILED_DIVES = 8, BOT_DIVE_RETRY_SECONDS = 45, BOT_COSTLY_DIVE_SECONDS = 4 };
/* Each recorded approach consumes a distinct supported-bank excursion lasting
   at least four seconds. This holds every approach in one retry window. */
enum { BOT_FAILED_APPROACHES = 1 + BOT_DIVE_RETRY_SECONDS / BOT_COSTLY_DIVE_SECONDS };
typedef struct BotFailedApproach {
    SithSector *bank, *water;
    flex_t until;
} BotFailedApproach;
typedef struct BotDiveFailure {
    int item; /* one-based thing slot */
    uint32_t guid, signature;
    flex_t until;
} BotDiveFailure;

typedef struct BotPickupKind { int kind, bin, ammo; flex_t cap; } BotPickupKind;
typedef struct BotHazard { rdVector3 pos; SithSector *sector; flex_t blast, trigger, fuse; int mine, own; } BotHazard;
static int Bot_EdgeHazard(rdVector3 from, rdVector3 to);
static int Bot_JumpFailed(int from, int to);
typedef struct BotArc { flex_t pitch, flight, miss; rdVector3 impact; int ok; } BotArc;
typedef struct BotLift {
    int thing, node[2]; flex_t top, bottom, minX, maxX, minY, maxY, speed;
    /* lift_call: what sets it moving, from its level COG (jkBotTraps.inc):
       buttons to press, threshold adjoins to cross, and floor pressure plates. */
    int buttons, button[8], thresholds, threshold[4], plates, plate[4];
    int noCall[2], autoCycle; flex_t failUntil[2];
} BotLift;
typedef struct BotTeamEntry { int team, node, chute; rdVector3 inside; SithSector *sector, *insideSector; } BotTeamEntry;
typedef struct BotSpawnPoint { rdVector3 pos; SithSector *sector; int index, team; } BotSpawnPoint;
/* pack_hunt: where a dropped pack lies, its contact and the graph nodes it
   can be walked to from, kept while the pack stays put. */
enum { BOT_PACK_ROUTES=6, BOT_PACK_APPROACHES=3, BOT_PACK_TESTS=8, BOT_PACK_CANDIDATES=48 };
typedef struct BotPackRoute {
    uint32_t guid; rdVector3 pos; BotNode end;
    int approach[BOT_PACK_APPROACHES], count, tested, exhausted;
    flex_t used;
} BotPackRoute;
static struct {
    int ctf, flag[2], base[2], mark[2], requestedTeam;
    int ktfy, ktfyThing, ktfyPhase;
    rdVector3 ktfyHomePos;
    SithSector *ktfyHomeSector;
    int objective, objectiveThing, objectiveTeam, objectiveValid;
    rdVector3 objectivePos;
    SithSector *objectiveSector;
    int pursuitSlot;
    uint32_t pursuitNet, pursuitGuid, pursuitSignature;
    int objectiveRouteNode, itemNodes, missingItemNodes, truncated;
    int liftCount, liftForNode[BOT_NODES];
    BotLift lifts[64];
    uint32_t itemGuid[BOT_NODES];
    flex_t unavailableAt[BOT_NODES];
    flex_t itemObservedRespawn[BOT_NODES];
    unsigned char unavailable[BOT_NODES];
    unsigned char itemPrevDisabled[BOT_NODES];
    unsigned char breathable[BOT_NODES];
    flex_t waterSince, waitUntil, liftWaitAt, jumpUntil, jumpStarted, nextObjectiveLog;
    flex_t standoffSince, standoffBreakUntil; /* candidate: mutual-flag standoff timer & latch */
    flex_t jumpVelocity, maxRunSpeed;
    BotRunJump runEdges[BOT_RUNJUMPS];
    int runCount, runCursor, runPhase, runFrom, runTo, runAir, runHeld, runLogged, runFlight, runActive, runSalvage, runWeaveSide, runUpgradedForce;
    flex_t runUntil, runSeen, runRelease, runHealth, runSpedAt, runSwim;
    int forceJumpKnown, forceJumpPending;
    flex_t combatJumpUntil, nextCombatJump;
    int dodgeHop; rdVector3 dodgeFrom; SithSector *dodgeSector; /* this combat jump is a dodge in place */
    BotHazard hazards[24]; int nHazards; flex_t nextHazardScan, nextHazardLog;
    int watchItem, minePhase, mineCount; uint32_t watchGuid; rdVector3 watchPos, mineSpot, minePos;
    flex_t mineSpotUntil, minePhaseAt, mineChokeNext, ownMines[4];
    flex_t mineClearUntil; rdVector3 mineClearDir;
    int thermalPhase, thermalCount, thermalSlot; flex_t thermalAt, thermalHold, thermalRaised, nextThermal;
    BotArc thermalArc;
    int jumpFrom, jumpTo, jumpWasForce; /* the graph leg of the jump in flight, one-based */
    struct { int from, to, perm; flex_t until; } failedJumps[24];
    struct { int from, to, count; flex_t until, lastAt; } regJumpFails[32];
    int launchFrom, launchTo; flex_t launchUntil; /* fjump_standstill: stepping onto a launch spot */
    int combatJumpAirborne;
    int hadBreathDebt, diveEscape, diveBank;
    flex_t diveBankUntil, diveOverflowUntil;
    BotDiveFailure failedDives[BOT_FAILED_DIVES];
    struct {
        SithSector *bank, *water;
        flex_t enteredAt, latestRetry;
        int enteredForGear, lastResortGoal; /* one-based dry exploration goal */
        BotFailedApproach failed[BOT_FAILED_APPROACHES];
    } supplyApproach;
    int waterExitFrom, waterExitTo, waterExitPhase, seekingSurface;
    /* lift_call: the lift last watched, where it stood, since when; a step
       off onto a landing across a threshold. fjump_margin: a graph build.
       dead_end: since when the bot has had no goal, the node it stood
       nearest, how many nodes that one reaches, and when to count again. */
    int ledgeTo, shelfLift, shelfItem; flex_t ledgeUntil, shelfBackUntil, dismountUntil;
    int liftTrack, liftStep, liftBoardedId, fjBuild, deadNode, deadReach, deadLogged, liftsBound;
    int liftCallStep, breakPhase, breakField, dropEscapeNode;
    flex_t liftCallUntil, liftBoardedAt, breakUntil, surfExitUntil, crouchEscapeUntil, dropEscapeUntil;
    flex_t deadSince, deadCheckAt, deadSeamUntil, deadDropUntil, stepJumpUntil;
    rdVector3 deadDropDir;
    /* lift_hop: the deck's height and when it was read, its rate of climb,
       and until when a step out onto it is under way. */
    flex_t liftLastZ, liftLastAt, liftRate, hopUntil;
    /* leg_square: squaring onto the line of the leg to this node (+1), until. */
    int squareNode; flex_t squareUntil;
    rdVector3 liftSeen, liftStepAt, liftStepNormal;
    flex_t liftMovedAt, liftStepUntil;
    rdVector3 waterExitStart;
    flex_t waterExitUntil;
    rdVector3 exitLook; int exitLookValid; /* water_fight: the shot to look toward while climbing out */
    flex_t forceChargeUntil, forceFlight;
    rdVector3 jumpTarget;
    int loggedObjective, lastGoal, coverageTeam;
    BotTeamEntry entries[16];
    int entryCount, selectedEntry, crossingEntry;
    flex_t crossingUntil;
    BotPackRoute packRoutes[BOT_PACK_ROUTES];
    BotSpawnPoint spawns[32];
    int spawnCount, mineChokeIsSpawn;
    int chuteMouth[8], chuteCount;
    int overwatchNode;
    rdVector3 overwatchPos;
    flex_t overwatchUntil;
} nav;

static int Bot_RegJumpFailCount(int from, int to)
{
    if (from<0 || to<0) return 0;
    for (int i=0;i<32;i++) {
        if (nav.regJumpFails[i].from==from+1 && nav.regJumpFails[i].to==to+1)
            return nav.regJumpFails[i].count;
    }
    return 0;
}

static int Bot_RecordRegJumpFail(int from, int to)
{
    if (from<0 || to<0) return 0;
    int slot=-1, oldest=0;
    for (int i=0;i<32;i++) {
        if (nav.regJumpFails[i].from==from+1 && nav.regJumpFails[i].to==to+1) {
            slot=i;
            break;
        }
        if (nav.regJumpFails[i].from==0 && nav.regJumpFails[oldest].from!=0) oldest=i;
        else if (nav.regJumpFails[oldest].from!=0 && nav.regJumpFails[i].lastAt<nav.regJumpFails[oldest].lastAt) oldest=i;
    }
    if (slot>=0) {
        if (bot.now-nav.regJumpFails[slot].lastAt<0.5f) return nav.regJumpFails[slot].count;
        nav.regJumpFails[slot].count++;
        nav.regJumpFails[slot].lastAt=bot.now;
        nav.regJumpFails[slot].until=1e9f;
        return nav.regJumpFails[slot].count;
    }
    nav.regJumpFails[oldest].from=from+1;
    nav.regJumpFails[oldest].to=to+1;
    nav.regJumpFails[oldest].count=1;
    nav.regJumpFails[oldest].lastAt=bot.now;
    nav.regJumpFails[oldest].until=1e9f;
    return 1;
}

static void Bot_ClearRegJumpFail(int from, int to)
{
    if (from<0 || to<0) return;
    for (int i=0;i<32;i++) {
        if (nav.regJumpFails[i].from==from+1 && nav.regJumpFails[i].to==to+1) {
            nav.regJumpFails[i].from=0; nav.regJumpFails[i].to=0;
            nav.regJumpFails[i].count=0; nav.regJumpFails[i].until=0; nav.regJumpFails[i].lastAt=0;
        }
    }
}

static int Bot_NameIs(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        unsigned char ca=(unsigned char)*a++, cb=(unsigned char)*b++;
        if (ca>='A' && ca<='Z') ca+=(unsigned char)('a'-'A');
        if (cb>='A' && cb<='Z') cb+=(unsigned char)('a'-'A');
        if (ca!=cb) return 0;
    }
    return !*a && !*b;
}

static int Bot_CogReference(sithCog *cog, const char *name)
{
#ifndef COG_CRC32_SYMBOL_NAMES
    if (!cog || !cog->pSymbolTable || !cog->pSymbolTable->aSymbols) return -1;
    SithCogSymbolTable *table=cog->pSymbolTable;
    for (uint32_t i=0;i<table->numUsedSymbols && i<table->tableSize;i++) {
        SithCogSymbol *symbol=&table->aSymbols[i];
        if (symbol->pName && Bot_NameIs(symbol->pName,name) && symbol->val.type==COG_TYPE_INT)
            return (int)symbol->val.data[0];
    }
#else
    (void)cog; (void)name;
#endif
    return -1;
}

static SithThing *Bot_NavThing(int index)
{
    if (index<0 || index>=Bot_ThingCount()) return NULL;
    SithThing *thing=&bot.world->aThings[index];
    return thing->type!=SITH_THING_FREE && !(thing->flags&SITH_TF_DESTROYED) ? thing : NULL;
}

#include "AI/jkBotC3Door.h"

typedef struct {
    BotC3Opening opening;
    int thing, bin, paired;
    uint32_t signature;
} BotC3Door;
static struct {
    BotC3Door doors[6]; /* Four single doors and two keyed airlock interiors in stock C3. */
    int count, lastDenied;
} c3Access;

static int Bot_C3StockFile(const char *path, int length, const char *digest)
{
    stdFile_t file=std_g_pHS->fileOpen(path,"rb");
    if (!file) return 0;
    int verified=0;
    if (std_g_pHS->fileSize(file)==length) {
        void *data=malloc((size_t)length);
        if (data && std_g_pHS->fileRead(file,data,(size_t)length)==(size_t)length) {
            char actual[65];
            jkBotBrain_Sha256Hex(data,(size_t)length,actual);
            verified=!strcmp(digest,actual);
        }
        free(data);
    }
    std_g_pHS->fileClose(file);
    return verified;
}

static int Bot_C3OpeningFor(SithThing *door, BotC3Opening *opening)
{
    if (!door || door->moveType!=SITH_MT_PATH || door->trackParams.loadedFrames!=2 ||
        !door->trackParams.aFrames) return 0;
    rdVector3 closed=door->trackParams.aFrames[0].pos;
    SithSector *sector=Bot_SectorAt(&closed,door->sector);
    if (!sector) return 0;
    rdVector3 low={1e20f,1e20f,1e20f}, high={-1e20f,-1e20f,-1e20f};
    int faces=0;
    for (unsigned int i=0;i<sector->numSurfaces;++i) {
        SithSurface *surface=&sector->surfaces[i];
        if (!surface->pAdjoin) continue;
        rdFace *face=&surface->surfaceInfo.face;
        if (face->numVertices<3 || !face->vertexPosIdx) return 0;
        ++faces;
        for (unsigned j=0;j<face->numVertices;++j) {
            int v=face->vertexPosIdx[j];
            if (v<0 || v>=bot.world->numVertices) return 0;
            rdVector3 p=bot.world->aVertices[v];
            low.x=fminf(low.x,p.x); low.y=fminf(low.y,p.y); low.z=fminf(low.z,p.z);
            high.x=fmaxf(high.x,p.x); high.y=fmaxf(high.y,p.y); high.z=fmaxf(high.z,p.z);
        }
    }
    if (faces!=2) return 0;
    int axis=(high.y-low.y < high.x-low.x);
    flex_t thickness=axis ? high.y-low.y : high.x-low.x;
    if (thickness<=0 || thickness>.06f || high.z-low.z<.15f) return 0;
    *opening=(BotC3Opening){axis, axis ? (low.y+high.y)*.5f : (low.x+high.x)*.5f,
        axis ? low.x : low.y, axis ? high.x : high.y, low.z, high.z};
    return 1;
}

static void Bot_C3ReadDoors(void)
{
    memset(&c3Access,0,sizeof(c3Access));
    c3Access.lastDenied=-1;
#ifdef SITH_DEBUG_STRUCT_NAMES
    int stockC3=Bot_NameIs(bot.world->map_jkl_fname,"c3.jkl");
    int wbwC3=Main_bMotsCompat && Bot_NameIs(bot.world->map_jkl_fname,"br_ctf_challenge.jkl");
    if (!nav.ctf || (!stockC3 && !wbwC3)) return;
    /* A replacement with the same filename or edited scripts keeps ordinary routing. */
    if (stockC3) {
        if (!Bot_C3StockFile("jkl\\c3.jkl",3313579,"b4d804591cebebbd59f05ad42a8e059178dc468e24172bd6bc5b7d6ba1c2f0a7") ||
            !Bot_C3StockFile("cog\\ctf_doorred.cog",1614,"06ddfe25a196f1b3186ff18dab328b04924ea19eaf6d444d9c79efa4834f7d2b") ||
            !Bot_C3StockFile("cog\\ctf_doorgold.cog",1618,"cdba0dce328ba7a88e15eef79716886f882cd676a84d738444b3151034382338") ||
            !Bot_C3StockFile("cog\\c3_sascolored.cog",4414,"58f163a3b26e9f7103b06983b93fcecd9fc4a0215d1c8953f7e75bdfc9053bed")) return;
    } else {
        if (!Bot_C3StockFile("jkl\\br_ctf_challenge.jkl",4502623,"eceaa0605dc86c83ec7b22821da27cab71e4afc76cde56dc2d6869879f55f881") ||
            !Bot_C3StockFile("cog\\br_ctf_doorred.cog",1548,"925d6364d3b9d8b23553200b8a72c7ec69873ed5d9ac2a53afe43597decabfd8") ||
            !Bot_C3StockFile("cog\\br_ctf_doorgold.cog",1552,"9833ad189bfa3bd76dfa1f5a168a4bc46bcf6b17f454c8ca55e051582cef0df4") ||
            !Bot_C3StockFile("cog\\br_c3_sascolored.cog",4239,"deeaf520329390e137a6500c0596cb897107ae0583bc05e7cda49142936b52a0")) return;
    }
    for (int i=0;i<bot.world->numCogs && c3Access.count<6;++i) {
        sithCog *cog=&bot.world->aCogs[i];
        if (!cog->pScript) continue;
        const char *script=cog->pScript->aName;
        int paired=Bot_NameIs(script,"c3_sascolored.cog") || (Main_bMotsCompat && Bot_NameIs(script,"br_c3_sascolored.cog"));
        int bin=Bot_C3ScriptBin(script,paired ? Bot_CogReference(cog,"sas_color") : 0);
        if (!bin) continue;
        int index=Bot_CogReference(cog,paired ? "door_int" : "door");
        SithThing *thing=Bot_NavThing(index);
        BotC3Door *door=&c3Access.doors[c3Access.count];
        if (!Bot_C3OpeningFor(thing,&door->opening)) continue;
        door->thing=index; door->signature=thing->signature; door->bin=bin; door->paired=paired;
        ++c3Access.count;
    }
    fprintf(stderr,"BOT_C3_ACCESS name=%s event=bind doors=%d\n",bot.name,c3Access.count);
    if (c3Access.count!=6) c3Access.count=0;
#endif
}

static unsigned Bot_C3DeniedMask(SithThing *self)
{
    if (!c3Access.count) return 0;
    flex_t red=sithInventory_GetInventory(self,83), gold=sithInventory_GetInventory(self,84);
    unsigned blocked=0;
    for (int i=0;i<c3Access.count;++i) {
        BotC3Door *door=&c3Access.doors[i];
        SithThing *thing=Bot_NavThing(door->thing);
        if (!thing || thing->signature!=door->signature) continue;
        int open=thing->curframe==1 && !(thing->trackParams.flags&3);
        if (Bot_C3Denied(door->bin,door->paired,door->bin==83 ? red : gold,open)) blocked|=1u<<i;
    }
    if ((int)blocked!=c3Access.lastDenied) {
        fprintf(stderr,"BOT_C3_ACCESS name=%s event=access blocked=%u red=%.1f gold=%.1f\n",
                bot.name,blocked,(double)red,(double)gold);
        c3Access.lastDenied=(int)blocked;
    }
    return blocked;
}

static unsigned Bot_C3CrossingMask(rdVector3 a, rdVector3 b)
{
    unsigned mask=0;
    for (int i=0;i<c3Access.count;++i)
        if (Bot_C3Crosses(&c3Access.doors[i].opening,a,b)) mask|=1u<<i;
    return mask;
}

typedef struct {
    SithSector *sector;
    int thing, bin;
    uint32_t signature;
} BotCustomCtfKeyDoor;
static struct {
    BotCustomCtfKeyDoor doors[16];
    int count;
} ctfKeyDoors;

static void Bot_ReadCustomCtfDoors(void)
{
    memset(&ctfKeyDoors,0,sizeof(ctfKeyDoors));
    if (!nav.ctf || c3Access.count>0) return;
#ifdef SITH_DEBUG_STRUCT_NAMES
    for (int i=0;i<bot.world->numCogs && ctfKeyDoors.count<16;++i) {
        sithCog *cog=&bot.world->aCogs[i];
        if (!cog->pScript) continue;
        const char *script=cog->pScript->aName;
        int bin=Bot_C3ScriptBin(script,0);
        if (bin!=83 && bin!=84) continue;
        int index=Bot_CogReference(cog,"door");
        SithThing *thing=Bot_NavThing(index);
        if (!thing || !thing->sector || thing->moveType!=SITH_MT_PATH) continue;
        ctfKeyDoors.doors[ctfKeyDoors.count++]=(BotCustomCtfKeyDoor){
            .sector=thing->sector, .thing=index, .bin=bin, .signature=thing->signature
        };
    }
#endif
}

static int Bot_CustomCtfDoorClosedFor(SithThing *self, const BotCustomCtfKeyDoor *kd)
{
    if (!kd || !kd->sector) return 0;
    SithThing *d=Bot_NavThing(kd->thing);
    if (!d || d->signature!=kd->signature) return 0;
    if (d->curframe==1 && !(d->trackParams.flags&3)) return 0;
    return !self || sithInventory_GetInventory(self,kd->bin)!=1.0f;
}

static int Bot_CustomCtfDoorEdgeDenied(SithThing *self, const BotNode *a, const BotNode *b)
{
    if (!ctfKeyDoors.count || !a || !b) return 0;
    for (int i=0;i<ctfKeyDoors.count;++i) {
        const BotCustomCtfKeyDoor *kd=&ctfKeyDoors.doors[i];
        if (!Bot_CustomCtfDoorClosedFor(self,kd)) continue;
        if (a->sector==kd->sector || b->sector==kd->sector) return 1;
        rdVector3 mid=Bot_Mix(a->pos,b->pos,0.5f);
        if (Bot_SectorAt(&mid,a->sector)==kd->sector) return 1;
    }
    return 0;
}

static int Bot_CustomCtfDoorLockedThing(SithThing *self, const SithThing *thing)
{
    if (!ctfKeyDoors.count || !thing) return 0;
    for (int i=0;i<ctfKeyDoors.count;++i) {
        const BotCustomCtfKeyDoor *kd=&ctfKeyDoors.doors[i];
        if (thing==Bot_NavThing(kd->thing) && Bot_CustomCtfDoorClosedFor(self,kd)) return 1;
    }
    return 0;
}

static void Bot_ReadCtfBindings(void)
{
    nav.ctf=0;
    memset(&ctfKeyDoors,0,sizeof(ctfKeyDoors));
    for (int i=0;i<bot.world->numCogs;i++) {
        sithCog *cog=&bot.world->aCogs[i];
#ifdef SITH_DEBUG_STRUCT_NAMES
        if (!cog->pScript ||
            (!Bot_NameIs(cog->pScript->aName,"ctf_main.cog") &&
             !(Main_bMotsCompat && Bot_NameIs(cog->pScript->aName,"br_ctf_main.cog")))) continue;
#else
        continue; /* Do not guess a CTF contract without its script identity. */
#endif
        int red=Bot_CogReference(cog,"flag_red"), gold=Bot_CogReference(cog,"flag_gold");
        int redBase=Bot_CogReference(cog,"flag_ghost_red"), goldBase=Bot_CogReference(cog,"flag_ghost_gold");
        int redMark=Bot_CogReference(cog,"mark_red"), goldMark=Bot_CogReference(cog,"mark_gold");
        if (!Bot_NavThing(red) || !Bot_NavThing(gold) || !Bot_NavThing(redBase) || !Bot_NavThing(goldBase) ||
            red==gold || redMark<0 || goldMark<0 || redMark>=bot.world->numSectors || goldMark>=bot.world->numSectors) continue;
        nav.flag[0]=red; nav.flag[1]=gold; nav.base[0]=redBase; nav.base[1]=goldBase;
        nav.mark[0]=redMark; nav.mark[1]=goldMark; nav.ctf=1;
        fprintf(stderr,"BOT_CTF_BINDINGS map=%s red_flag=%d gold_flag=%d red_mark=%d gold_mark=%d team=%d\n",
            bot.world->map_jkl_fname,red,gold,redMark,goldMark,nav.requestedTeam);
        break;
    }
    if (nav.ctf) Bot_ReadCustomCtfDoors();
}

static SithThing *Bot_FlagCarrier(int team)
{
    if (!nav.ctf || team<1 || team>2) return NULL;
    SithThing *flag=Bot_NavThing(nav.flag[team-1]);
    if (!flag || !(flag->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE|SITH_ATTACH_NOMOVE))) return NULL;
    SithThing *carrier=flag->attachedThing;
    /* Compare pointers with real roster entries before dereferencing attachment. */
    for (unsigned int i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        SithPlayer *p=&jkPlayer_playerInfos[i];
        if ((p->flags&1) && p->playerNetId && p->pLocalPlayer && p->pLocalPlayer==carrier &&
            carrier->type==SITH_THING_PLAYER && !(carrier->flags&(SITH_TF_DEAD|SITH_TF_DESTROYED|SITH_TF_DISABLED))) return carrier;
    }
    return NULL;
}

static int Bot_MotsKtfyActive(void) { return nav.ktfy != 0; }

static int Bot_ObjectiveCarrier(SithThing *thing)
{
    if (!thing) return 0;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat && nav.ktfy) return Bot_MotsKtfyCarrier()==thing;
#endif
    return nav.ctf && (Bot_FlagCarrier(1)==thing || Bot_FlagCarrier(2)==thing);
}

/* The engine gives twenty seconds of air. A dive whose outcome is unknown
   turns back early; a swim already judged to reach the far bank may use
   most of the supply. */
static flex_t Bot_Breath(void)
{ return bot.crossing && BT(CROSSING_SECONDS)>BT(DIVE_SECONDS) ? BT(CROSSING_SECONDS) : BT(DIVE_SECONDS); }

static int Bot_NeedsAir(SithThing *self)
{
    /* air_health: the old rule turned back at once below 30 health, which
       made a wounded bot dip into the same pool again and again. */
    return self->sector && (self->sector->flags&SITH_SECTOR_UNDERWATER) &&
        (self->actorParams.health<BT(AIR_HEALTH) || self->actorParams.endurance>=1000.0f*Bot_Breath() ||
         (nav.waterSince>0 && bot.now-nav.waterSince>Bot_Breath()));
}

static int Bot_CtfEnemyNearBase(SithThing *self, const SithThing *base, flex_t horizRadius)
{
    if (!nav.ctf || !self || !base) return 0;
    int sightOn=sithInventory_IsInventoryActivated(self,SITHBIN_F_SEEING);
    for (unsigned int i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        if (!Bot_EnemyBase(self,(int)i) || Bot_IsPeaceful(self,(int)i)) continue;
        SithThing *et=jkPlayer_playerInfos[i].pLocalPlayer;
        if (!et || et->actorParams.health<=0) continue;
        rdVector3 epos;
        if (!bot.fairPerception || sightOn) epos=et->position;
        else if (bot.seenSlotAt[i]>0.0f && bot.now-bot.seenSlotAt[i]<=6.0f) epos=bot.seenSlotPos[i];
        else continue;
        if (Bot_Horizontal(Bot_Sub(epos,base->position))<horizRadius &&
            fabsf(epos.z-base->position.z)<6.5f)
            return 1;
    }
    return 0;
}

static int Bot_ObjectiveUrgent(SithThing *self)
{
    if (nav.diveEscape || Bot_NeedsAir(self)) return 1;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat && nav.ktfy) {
        if (nav.objective==BOT_OBJECTIVE_CAPTURE && nav.ktfyPhase==JKBM_KTFY_CONVERGE_HOME) return 1;
        return 0;
    }
#endif
    if (!nav.ctf || !self->actorParams.pPlayer) return 0;
    int team=self->actorParams.pPlayer->teamNum;
    if (team==0 || (team>=1 && team<=2 && Bot_FlagCarrier(3-team)==self)) return 1;
    /* Enemy carries our flag: never wander off for pickups/sounds or stop to
       duel non-carriers; relentlessly intercept until the flag is dropped. */
    if (nav.objective==BOT_OBJECTIVE_INTERCEPT && nav.objectiveValid) return 1;
    /* Our flag is dropped on the ground: rush to touch-return it immediately. */
    if (nav.objective==BOT_OBJECTIVE_RECOVER && nav.objectiveValid &&
        (self->actorParams.health>=35.0f || Bot_Distance(self->position,nav.objectivePos)<6.0f)) return 1;
    /* Close to grabbing the enemy flag, or armed and closing in: commit. */
    if (nav.objective==BOT_OBJECTIVE_CAPTURE && nav.objectiveValid &&
        (Bot_Distance(self->position,nav.objectivePos)<2.6f ||
         ((Bot_HasHeavierGun(self) || bot.sabersOnly) && self->actorParams.health>=45.0f &&
          Bot_Distance(self->position,nav.objectivePos)<7.5f))) return 1;
    /* Defender hurrying back to stop an active base raid: commit until on site. */
    if (nav.objective==BOT_OBJECTIVE_DEFEND && nav.objectiveValid && team>=1 && team<=2) {
        SithThing *base=Bot_NavThing(nav.base[team-1]);
        if (base && Bot_CtfEnemyNearBase(self,base,11.0f) &&
            Bot_Horizontal(Bot_Sub(self->position,base->position))>3.2f) return 1;
    }
    return 0;
}

static int Bot_NavigationWaiting(SithThing *self)
{
    (void)self;
    /* lift_call, lift_hop: a step off a deck or out onto one is finished
       even in a fight; strafing on a deck kept a bot riding a lift that
       never moved for half a minute. */
    return nav.waitUntil>bot.now || nav.jumpUntil>bot.now || nav.forceJumpPending || nav.waterExitUntil>bot.now || bot.pullPhase>0 ||
        (BT_ON(LIFT_CALL) && nav.liftStep) || (BT_ON(LIFT_HOP) && nav.hopUntil>bot.now);
}

static const char *Bot_ItemName(SithThing *item)
{
#ifdef SITH_DEBUG_STRUCT_NAMES
    if (item->pTemplate) return item->pTemplate->aName;
    return item->aName;
#else
    if (item->renderData.model3) return item->renderData.model3->filename;
    return "";
#endif
}

static BotPickupKind Bot_ClassifyPickup(const char *name)
{
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) {
        jkBotMotsPickup mp=Bot_MotsClassifyPickup(name);
        return (BotPickupKind){mp.kind,mp.bin,mp.ammo,(flex_t)mp.cap};
    }
#endif
    /* Stock template names and their original model basenames. No community
       replacements or localized display text are assumed. */
    static const struct { const char *name, *model; BotPickupKind pickup; } rows[]={
        {"bryarpistol","bryp.3do",{BOT_ITEM_WEAPON,SITHBIN_BRYARPISTOL,SITHBIN_ENERGY,500}},
        {"strifle","strp.3do",{BOT_ITEM_WEAPON,SITHBIN_STORMTROOPER_RIFLE,SITHBIN_ENERGY,500}},
        {"crossbow","bowp.3do",{BOT_ITEM_WEAPON,SITHBIN_TUSKEN_PROD,SITHBIN_POWER,500}},
        {"repeatergun","rptp.3do",{BOT_ITEM_WEAPON,SITHBIN_REPEATER,SITHBIN_POWER,500}},
        {"railgun","rldp.3do",{BOT_ITEM_WEAPON,SITHBIN_RAIL_DETONATOR,SITHBIN_RAILCHARGES,30}},
        {"concrifle","conp.3do",{BOT_ITEM_WEAPON,SITHBIN_CONCUSSION_RIFLE,SITHBIN_POWER,500}},
        {"lightsaber","sabp.3do",{BOT_ITEM_WEAPON,SITHBIN_LIGHTSABER,0,1}},
        {"detonator","detp.3do",{BOT_ITEM_AMMO,SITHBIN_THERMAL_DETONATOR,0,30}},
        {"singledetonator","detp_1.3do",{BOT_ITEM_AMMO,SITHBIN_THERMAL_DETONATOR,0,30}},
        {"seqcharge","seqp.3do",{BOT_ITEM_AMMO,SITHBIN_SEQUENCER_CHARGE,0,30}},
        {"singleseqcharge","seqp_1.3do",{BOT_ITEM_AMMO,SITHBIN_SEQUENCER_CHARGE,0,30}},
        {"energycell","ecel.3do",{BOT_ITEM_AMMO,SITHBIN_ENERGY,0,500}},
        {"powercell","pcel.3do",{BOT_ITEM_AMMO,SITHBIN_POWER,0,500}},
        {"railcharges","rcrg.3do",{BOT_ITEM_AMMO,SITHBIN_RAILCHARGES,0,30}},
        {"bactatank","bact.3do",{BOT_ITEM_BACTA,SITHBIN_BACTATANK,0,5}},
        {"healthpack","hepk.3do",{BOT_ITEM_HEALTH,0,0,100}},
        {"shieldrecharge","shld.3do",{BOT_ITEM_SHIELD,SITHBIN_SHIELDS,0,200}},
        {"fullshield","vest.3do",{BOT_ITEM_SHIELD,SITHBIN_SHIELDS,1,200}},
        {"supershield","vestl.3do",{BOT_ITEM_SUPERSHIELD,SITHBIN_SUPERSHIELDS,0,1}},
        {"manaboost","dark.3do",{BOT_ITEM_MANA,SITHBIN_FORCEMANA,0,400}},
        {"powerboost","boost.3do",{BOT_ITEM_DAMAGE,SITHBIN_POWERBOOST,0,2}},
        {"lightside","lite.3do",{BOT_ITEM_LIGHT,SITHBIN_S_LIGHT,0,1}},
        {"darkside","mana1.3do",{BOT_ITEM_DARK,SITHBIN_S_DARK,0,1}},
        {"revivepack","packrev.3do",{BOT_ITEM_REVIVE,SITHBIN_REVIVE,0,1}},
        {"+backpack","bpck.3do",{BOT_ITEM_PACK,0,0,1}},
        {"ctf_redkey","r-key.3do",{BOT_ITEM_KEY,SITHBIN_REDKEY,0,1}},
        {"ctf_goldkey","y-key.3do",{BOT_ITEM_KEY,SITHBIN_GOLDKEY,0,1}},
        {"ctf_redflag","flgr.3do",{BOT_ITEM_FLAG,81,0,1}},
        {"ctf_goldflag","flgy.3do",{BOT_ITEM_FLAG,82,0,1}},
        {"goggles","gogl.3do",{BOT_ITEM_TOOL,SITHBIN_IRGOGGLES,0,1}},
    };
    for (unsigned int i=0;i<sizeof(rows)/sizeof(rows[0]);i++)
        if (Bot_NameIs(name,rows[i].name) || Bot_NameIs(name,rows[i].model)) return rows[i].pickup;
    return (BotPickupKind){BOT_ITEM_UNKNOWN,0,0,0};
}

static BotPickupKind Bot_PickupType(SithThing *item)
{
    BotPickupKind kind=Bot_ClassifyPickup(Bot_ItemName(item));
    if (!kind.kind && item->renderData.model3) kind=Bot_ClassifyPickup(item->renderData.model3->filename);
    return kind;
}

static int Bot_DropIsLethal(rdVector3 sh, SithSector *hint);
#ifdef JKBOT_MOTS_ACTIVE
/* True when pos sits on a razor-thin (< 0.19u) unrailed beam suspended directly
   over lethal abyss drops on BOTH sides (narrower than 1.45x player diameter),
   while preserving real walkable catwalks and railed gantries (>= 0.20u wide or
   bounded by waist/shin guardrails such as mdm10_gantry's mdm10catwalk and
   gantry1/2/3). */
static int Bot_MotsSuspendedAbyssStrut(rdVector3 pos, SithSector *sec)
{
    if (!Main_bMotsCompat || !sec || (sec->flags&SITH_SECTOR_UNDERWATER)) return 0;
    rdVector3 pRail={pos.x,pos.y,pos.z-0.03f};
    rdVector3 pDrop={pos.x,pos.y,pos.z+0.03f};
    static const flex_t pairs[4][2]={{1,0},{0,1},{0.7071f,0.7071f},{0.7071f,-0.7071f}};
    const flex_t rad=0.095f;
    for (int i=0;i<4;i++) {
        rdVector3 rA={pRail.x+pairs[i][0]*rad,pRail.y+pairs[i][1]*rad,pRail.z};
        rdVector3 rB={pRail.x-pairs[i][0]*rad,pRail.y-pairs[i][1]*rad,pRail.z};
        rdVector3 pA={pDrop.x+pairs[i][0]*rad,pDrop.y+pairs[i][1]*rad,pDrop.z};
        rdVector3 pB={pDrop.x-pairs[i][0]*rad,pDrop.y-pairs[i][1]*rad,pDrop.z};
        if (Bot_Clear(NULL,sec,pRail,rA,0.035f,1) && Bot_Clear(NULL,sec,pDrop,pA,0.04f,1) && Bot_DropIsLethal(pA,sec) &&
            Bot_Clear(NULL,sec,pRail,rB,0.035f,1) && Bot_Clear(NULL,sec,pDrop,pB,0.04f,1) && Bot_DropIsLethal(pB,sec))
            return 1;
    }
    return 0;
}

/* True when dropping from fromPos down onto toPos has safe floor margin in all 8
   compass directions AND along forward coast overshoot (prevents 1.0u Force-Speed
   drops onto narrow ledges bordering SITH_SECTOR_FALLDEATH like Freezer Sec 7/227/229). */
static int Bot_MotsDropLandingSafe(rdVector3 fromPos, rdVector3 toPos, SithSector *toSec)
{
    if (!Main_bMotsCompat || !toSec || (toSec->flags&SITH_SECTOR_UNDERWATER)) return 1;
    rdVector3 p0=toPos; p0.z+=0.03f;
    flex_t fallDz=fromPos.z-toPos.z;
    static const flex_t dirs[8][2]={
        {1,0},{-1,0},{0,1},{0,-1},
        {0.7071f,0.7071f},{-0.7071f,0.7071f},{0.7071f,-0.7071f},{-0.7071f,-0.7071f}
    };
    flex_t ringR=(fallDz>0.35f) ? 0.82f : 0.58f;
    for (int pass=0;pass<2;pass++) {
        flex_t rad=(pass==0) ? 0.46f : ringR;
        for (int i=0;i<8;i++) {
            rdVector3 sh={p0.x+dirs[i][0]*rad,p0.y+dirs[i][1]*rad,p0.z};
            if (Bot_Clear(NULL,toSec,p0,sh,0.04f,1) && Bot_DropIsLethal(sh,toSec))
                return 0;
        }
    }
    rdVector3 d=Bot_Sub(toPos,fromPos); d.z=0;
    flex_t dh=Bot_Horizontal(d);
    if (dh>0.03f) {
        flex_t ux=d.x/dh, uy=d.y/dh;
        static const flex_t overs[4]={0.34f,0.66f,0.98f,1.28f};
        int nOvers=(fallDz>0.35f) ? 4 : 2;
        for (int k=0;k<nOvers;k++) {
            rdVector3 ov={p0.x+ux*overs[k],p0.y+uy*overs[k],p0.z};
            if (Bot_Clear(NULL,toSec,p0,ov,0.04f,1) && Bot_DropIsLethal(ov,toSec))
                return 0;
        }
    }
    return 1;
}
#endif

static int Bot_AddRawNodeEx(rdVector3 floor, SithSector *floorSector, int item,
                            flex_t dedupRadius, flex_t sphereRadius)
{
    if (bot.nNodes==BOT_NODES) { nav.truncated++; return -1; }
    if (!Bot_SectorSafe(floorSector) || !sithIntersect_IsSphereInSector(&floor,sphereRadius,floorSector)) return -1;
    if (Bot_SectorIsSealedThrustCap(floorSector,NULL)) return -1;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) {
        if (!(floorSector->flags&SITH_SECTOR_UNDERWATER) &&
            Bot_InRecessedRibPocket(floor,floorSector,NULL))
            return -1;
        if (item>=0 && (floorSector->flags&SITH_SECTOR_USETHRUST) && floorSector->thrust.z>0.5f)
            return -1;
        if (Bot_MotsSuspendedAbyssStrut(floor,floorSector))
            return -1;
    }
#endif
    for (int i=0;i<bot.nNodes;i++) {
        if (bot.nodes[i].sector==floorSector &&
            (item<0 || bot.nodes[i].item<0 || bot.nodes[i].item==item) &&
            Bot_Distance(bot.nodes[i].pos,floor)<(item>=0 ? 0.002f : dedupRadius)) {
            if (item>=0 && bot.nodes[i].item<0) bot.nodes[i].item=item;
            return i;
        }
    }
    int index=bot.nNodes++;
    BotNode *n=&bot.nodes[index];
    memset(n,0,sizeof(*n));
    n->pos=floor; n->sector=floorSector; n->item=item; n->visited=-120.0f;
    return index;
}

static int Bot_AddRawNode(rdVector3 floor, SithSector *floorSector, int item)
{
    return Bot_AddRawNodeEx(floor,floorSector,item,0.11f,0.02f);
}

static int Bot_AddNode(rdVector3 p, SithSector *sector, int item, flex_t depth)
{
    rdVector3 floor; SithSector *floorSector;
    if (!Bot_SectorSafe(sector)) return -1;
    if (sector->flags&SITH_SECTOR_UNDERWATER) {
        if (item>=0) {
            /* Raise underwater item nodes off flush floors when headroom
               permits so Bot_WaterClear(radius=0.065) clears the bed
               (e.g. m10 item 13 on floor z=-1.800 and item 65 in sec 68). */
            static const flex_t lifts[]={0.075f,0.045f,0.10f};
            for (unsigned k=0;k<sizeof(lifts)/sizeof(lifts[0]);k++) {
                rdVector3 lp={p.x,p.y,p.z+lifts[k]};
                if (Bot_SectorAt(&lp,sector)==sector &&
                    sithIntersect_IsSphereInSector(&lp,0.065f,sector)) {
                    int n=Bot_AddRawNode(lp,sector,item);
                    if (n>=0) return n;
                }
            }
        }
        int n=Bot_AddRawNode(p,sector,item);
        if (n>=0 || item<0) return n;
        /* Shallow water bed (e.g. m_boss17 0.031u river): a standing player's
           body center sits in the dry sector above the shallow bed. */
        rdVector3 up=p; up.z+=BOT_FOOT_HEIGHT+0.04f;
        SithSector *upSec=Bot_SectorAt(&up,sector);
        if (Bot_SectorSafe(upSec) && !(upSec->flags&SITH_SECTOR_UNDERWATER) &&
            Bot_Floor(up,upSec,0.35f,&floor,&floorSector)) {
            n=Bot_AddRawNode(floor,floorSector,item);
            if (n>=0) return n;
        }
        static const flex_t fallback[]={0.03f,0.068f};
        for (unsigned k=0;k<sizeof(fallback)/sizeof(fallback[0]);k++) {
            rdVector3 lp={p.x,p.y,p.z+fallback[k]};
            if (Bot_SectorAt(&lp,sector)==sector) {
                n=Bot_AddRawNode(lp,sector,item);
                if (n>=0) return n;
            }
        }
        return -1;
    }
    if (Bot_SectorIsSealedThrustCap(sector,NULL)) return -1;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) {
        rdVector3 chanPt;
        if (Bot_InRecessedRibPocket(p,sector,&chanPt)) {
            if (item>=0) return -1;
            p.x=chanPt.x; p.y=chanPt.y;
        }
    }
#endif
    p.z+=0.04f;
    if (!Bot_Floor(p,sector,depth,&floor,&floorSector)) return -1;
    int skipPit=(item<0);
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) skipPit=1;
#endif
    if (skipPit && Bot_InLiftPit(floor)) return -1;
    if (item<0) {
        /* Reject wedge spots and low crouch-only vents/slits (<0.212u headroom,
           e.g. Bespin sec 15 pinch, m2 0.20u vents, C3 sec 225/616 slits) where
           a standing player cannot fit upright. */
        rdVector3 head={floor.x,floor.y,floor.z+0.072f};
        if (!Bot_Clear(NULL,floorSector,floor,head,0.02f,1)) return -1;
    } else {
        /* Reject wall-flush exact pickup centers (<0.055u from a solid wall,
           e.g. rats.jkl Sec 148 powercells 0.030u off north wall) so
           Bot_AddPickupContacts supplies the legal moveSize stand-off node. */
        rdVector3 head={floor.x,floor.y,floor.z+0.055f};
        if (!Bot_Clear(NULL,floorSector,floor,head,0.055f,1)) return -1;
    }
    return Bot_AddRawNode(floor,floorSector,item);
}

/* Return a legal body center from which the stock item can be touched. */
static int Bot_PickupContactAt(SithThing *self,SithThing *item,rdVector3 probe,
                               flex_t reach,SithSector *covered,rdVector3 *position,SithSector **outSector)
{
    probe.z+=BOT_FOOT_HEIGHT+0.02f;
    SithSector *sector=Bot_SectorAt(&probe,item->sector);
    /* pack_hunt: a pickup floating just under a water surface sends that
       probe up into the air above it; it is reached from the water. */
    if (BT_ON(PACK_HUNT) && sector && item->sector && (item->sector->flags&SITH_SECTOR_UNDERWATER) &&
        !(sector->flags&SITH_SECTOR_UNDERWATER)) {
        probe.z=item->position.z; sector=Bot_SectorAt(&probe,item->sector);
    }
    if (!Bot_SectorSafe(sector) || sector==covered) return 0;
    rdVector3 pos;
    if (sector->flags&SITH_SECTOR_UNDERWATER) {
        pos=probe; pos.z=item->position.z+0.4f*reach;
        if (BT_ON(PACK_HUNT)) {
            /* pack_hunt: the swimmer's sphere must fit in the water. On a
               pool floor that height touches the floor, so lift it; just
               under the surface it breaks the surface, so go level or below. */
            static const flex_t heights[]={0.4f,0.20f,0.55f,0.7f,0.0f,-0.4f,-0.55f};
            for (unsigned k=0;k<sizeof(heights)/sizeof(heights[0]);k++) {
                pos.z=item->position.z+heights[k]*reach;
                if (Bot_Distance(pos,item->position)<=reach-0.003f &&
                    Bot_SectorAt(&pos,sector)==sector &&
                    sithIntersect_IsSphereInSector(&pos,self->moveSize,sector)) break;
            }
        }
        if (Bot_SectorAt(&pos,sector)!=sector) return 0;
    } else if (!Bot_Floor(probe,sector,0.45f,&pos,&sector)) return 0;
    if (sector && Bot_SectorIsSealedThrustCap(sector,NULL)) return 0;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat && sector &&
        (((sector->flags&SITH_SECTOR_USETHRUST) && sector->thrust.z>0.5f) ||
         (!(sector->flags&SITH_SECTOR_UNDERWATER) && Bot_InRecessedRibPocket(pos,sector,NULL))))
        return 0;
#endif
    if (sector==covered || !sithIntersect_IsSphereInSector(&pos,self->moveSize,sector) ||
        Bot_Distance(pos,item->position)>reach-0.003f) return 0;
    if (sector!=item->sector) {
        /* Ordinary collision searches neighboring thing lists only through
           movement adjoins. Overlapping disconnected rooms do not count. */
        SithSurfaceAdjoin *a=sector->adjoins;
        while (a && (a->sector!=item->sector || !(a->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) ||
                     (a->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY))) a=a->next;
        if (!a) return 0;
    }
    SithThing viewer={.sector=sector,.position=pos};
    if (!sithCollision_HasLOS(&viewer,item,0)) return 0;
    if (!Bot_Clear(NULL,sector,pos,item->position,0,1)) {
        rdVector3 lifted=item->position; lifted.z+=0.02f;
        if (Bot_SectorAt(&lifted,item->sector)!=item->sector ||
            !Bot_Clear(NULL,sector,pos,lifted,0,1)) return 0;
    }
    *position=pos; *outSector=sector;
    return 1;
}

/* The engine picks up spherical items by body overlap and physical touch LOS.
   A rack may fit the item but have no standing room for the player. */
static int Bot_AddPickupContacts(SithThing *self,SithThing *item,int index,int exact)
{
    if (item->collide!=SITH_COLLIDE_SPHERE || !Bot_SectorSafe(item->sector) ||
        !(self->moveSize>0 && item->collideSize>0)) return exact;
    if (Bot_SectorIsSealedThrustCap(item->sector,NULL)) return exact;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat &&
        (Bot_InLiftPit(item->position) ||
         (item->sector && (item->sector->flags&SITH_SECTOR_USETHRUST) && item->sector->thrust.z>0.5f) ||
         (item->sector && !(item->sector->flags&SITH_SECTOR_UNDERWATER) &&
          (Bot_InRecessedRibPocket(item->position,item->sector,NULL) ||
           Bot_MotsSuspendedAbyssStrut(item->position,item->sector)))))
        return exact;
#endif
    flex_t reach=self->moveSize+item->collideSize;
    if (!isfinite(reach) || reach>0.5f) return exact;
    struct { SithSector *sector; rdVector3 pos; flex_t separation; } choices[4];
    int count=0;
    SithSector *covered=NULL;
    if (exact>=0) {
        BotNode *n=&bot.nodes[exact];
        if (n->item==index && Bot_Distance(n->pos,item->position)<reach &&
            sithIntersect_IsSphereInSector(&n->pos,self->moveSize,n->sector)) covered=n->sector;
    }
    static const flex_t ringScale[]={0.55f,0.84f,0.97f};
    for (int ring=0;ring<3;ring++) for (int i=0;i<16;i++) {
        flex_t angle=i*0.39269908f, offset=reach*ringScale[ring];
        rdVector3 probe=item->position;
        probe.x+=cosf(angle)*offset; probe.y+=sinf(angle)*offset;
        rdVector3 pos; SithSector *sector;
        if (!Bot_PickupContactAt(self,item,probe,reach,covered,&pos,&sector)) continue;
        flex_t separation=Bot_Distance(pos,item->position);
        int k=0;
        while (k<count && choices[k].sector!=sector) k++;
        if (k==count) {
            if (count==4) continue;
            count++;
        } else if (choices[k].separation<=separation) continue;
        choices[k].sector=sector; choices[k].pos=pos; choices[k].separation=separation;
    }
    for (int i=0;i<count;i++) {
        int n=Bot_AddRawNode(choices[i].pos,choices[i].sector,index);
        if (n>=0 && exact<0) exact=n;
    }
#ifdef JKBOT_MOTS_ACTIVE
    /* Elevated KTFY Ysalamiri perched on ysalamiribranch.3do (e.g. k1.jkl sec 97,
       dz=0.141u > reach, static branch trunk at center): anchor a jump-touch floor
       ring just outside the branch trunk so the Ysalamiri is 100% graph-reachable! */
    if (Main_bMotsCompat && exact<0 && count==0 && Bot_PickupType(item).kind==BOT_ITEM_FLAG) {
        static const flex_t branchRadii[]={0.22f,0.30f,0.38f};
        for (unsigned r=0;r<sizeof(branchRadii)/sizeof(branchRadii[0]) && exact<0;r++) {
            for (int a=0;a<8 && exact<0;a++) {
                flex_t ang=a*0.78539816f;
                rdVector3 probe={item->position.x+cosf(ang)*branchRadii[r],
                                 item->position.y+sinf(ang)*branchRadii[r],
                                 item->position.z+0.04f};
                SithSector *psec=Bot_SectorAt(&probe,item->sector);
                if (!Bot_SectorSafe(psec) || (psec->flags&SITH_SECTOR_UNDERWATER)) continue;
                rdVector3 pos; SithSector *fsec=NULL;
                if (!Bot_Floor(probe,psec,0.55f,&pos,&fsec)) continue;
                if (!Bot_SectorSafe(fsec) || (fsec->flags&SITH_SECTOR_UNDERWATER) ||
                    Bot_InLiftPit(pos) || fabsf(pos.z-item->position.z)>0.38f ||
                    !sithIntersect_IsSphereInSector(&pos,self->moveSize,fsec)) continue;
                if (fsec!=item->sector) {
                    SithSurfaceAdjoin *adj=fsec->adjoins;
                    while (adj && (adj->sector!=item->sector || !(adj->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) ||
                                   (adj->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY))) adj=adj->next;
                    if (!adj) continue;
                }
                int n=Bot_AddRawNode(pos,fsec,index);
                if (n>=0) exact=n;
            }
        }
    }
#endif
    return exact;
}

/* A failed dive belongs to one replicated item incarnation. A reused slot
   or another supply in the same water remains independently eligible. */
static int Bot_FailedDive(const SithThing *item)
{
    if (!item) return 0;
    if (bot.now<nav.diveOverflowUntil && item->sector && (item->sector->flags&SITH_SECTOR_UNDERWATER)) return 1;
    for (int i=0;i<BOT_FAILED_DIVES;i++) {
        const BotDiveFailure *failure=&nav.failedDives[i];
        if (bot.now<failure->until && item->guid==failure->guid && item->signature==failure->signature &&
            item==Bot_NavThing(failure->item-1)) return 1;
    }
    return 0;
}

static void Bot_RememberFailedDive(void)
{
    BotDiveFailure *entry=NULL;
    for (int i=0;i<BOT_FAILED_DIVES;i++) {
        BotDiveFailure *failure=&nav.failedDives[i];
        if (failure->item==bot.armItem) { entry=failure; break; }
        if (failure->until<=bot.now) entry=failure;
    }
    flex_t until=bot.now+BOT_DIVE_RETRY_SECONDS;
    if (entry) *entry=(BotDiveFailure){bot.armItem,bot.armGuid,bot.armSignature,until};
    /* Preserve all live entries. When a new failure cannot fit, defer
       underwater supplies until that untracked failure has expired. */
    else nav.diveOverflowUntil=until;
}

static int Bot_LivePack(const SithThing *item)
{
    return item && item->type==SITH_THING_ITEM && (item->itemParams.flags&SITH_ITEM_BACKPACK) &&
           !(item->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED|SITH_TF_DEAD));
}

/* resupply: the stock Force Pull throws the victim's gun at the puller as a
   new pickup (+fpconcrifle and the like: takeable after 0.2 s, gone after 4 s,
   never respawned). It has no route node, like a dropped pack. A level pickup
   keeps the identity it had when the graph was built, so it is never loose.
   One still in flight is on its way to whoever pulled it; one sliding to a
   stop is fair game. */
static int Bot_LooseWeapon(const SithThing *item)
{
    if (!BT_ON(RESUPPLY) || !item || item->type!=SITH_THING_ITEM || (item->itemParams.flags&SITH_ITEM_BACKPACK) ||
        (item->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED|SITH_TF_DEAD)) || item->collide!=SITH_COLLIDE_SPHERE ||
        !(item->collideSize>0) || Bot_Len(item->physicsParams.vel)>0.25f) return 0;
    if (item->idx<BOT_NODES && nav.itemGuid[item->idx]==item->guid) return 0;
#ifdef SITH_DEBUG_STRUCT_NAMES
    /* The stock pull templates are all +fp<weapon>. */
    const char *name=Bot_ItemName((SithThing *)item);
    if (!((name[0]=='+') && (name[1]=='f' || name[1]=='F') && (name[2]=='p' || name[2]=='P'))) return 0;
#else
    if (!(item->idx<BOT_NODES && bot.graphDone)) return 0;
#endif
    BotPickupKind kind=Bot_PickupType((SithThing *)item);
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) return 0;
#endif
    return kind.kind==BOT_ITEM_WEAPON && !Bot_IsPistolWeapon(kind.bin) && !Bot_IsSaberWeapon(kind.bin);
}
/* resupply: an opponent holding only fists, typically just pulled. */
static int Bot_Disarmed(const SithThing *t)
{
    return BT_ON(RESUPPLY) && t && t->playerInfo &&
        Bot_IsFistsWeapon(Bot_WeaponFromModel(t->playerInfo->rd_thing.model3));
}
/* A pickup with no route node: a dropped pack or a loose gun. */
static int Bot_Transient(const SithThing *item) { return Bot_LivePack(item) || Bot_LooseWeapon(item); }

/* Dropped things have no permanent route node. Recompute a physical contact
   from the pack's current position, including packs that settle underwater. */
static int Bot_PackContact(SithThing *self,SithThing *pack,BotNode *contact)
{
    if (!Bot_Transient(pack) || pack->collide!=SITH_COLLIDE_SPHERE || !Bot_SectorSafe(pack->sector) ||
        !(self->moveSize>0 && pack->collideSize>0) ||
        Bot_SectorLethalTrap(self,pack->position,pack->sector)) return 0;
    flex_t reach=self->moveSize+pack->collideSize;
    if (!(reach<=0.5f)) return 0;
    flex_t best=1e20f;
    for (int i=-1;i<8;i++) {
        rdVector3 probe=pack->position;
        if (i>=0) {
            flex_t angle=i*0.78539816f;
            probe.x+=cosf(angle)*0.78f*reach; probe.y+=sinf(angle)*0.78f*reach;
        }
        rdVector3 pos; SithSector *sector;
        if (!Bot_PickupContactAt(self,pack,probe,reach,NULL,&pos,&sector)) continue;
        flex_t distance=Bot_Distance(self->position,pos);
        if (distance>=best) continue;
        *contact=(BotNode){.pos=pos,.sector=sector,.item=(int)pack->idx};
        if (i<0) return 1;
        best=distance;
    }
    return best<1e20f;
}

static int Bot_ItemCollectible(SithThing *self, SithThing *item)
{
    if (!self || !item || item->type!=SITH_THING_ITEM ||
        (item->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED))) return 0;
    BotPickupKind pk=Bot_PickupType(item);
    /* Stock pow_health.cog refuses +healthpack whenever health >= 100. */
    if (pk.kind==BOT_ITEM_HEALTH && self->actorParams.health>=99.5f) return 0;
    return 1;
}

static int Bot_PickupNeedsContact(SithThing *self,BotNode *node)
{
    SithThing *item=Bot_NavThing(node->item);
    if (!item || item->type!=SITH_THING_ITEM || item->collide!=SITH_COLLIDE_SPHERE ||
        (item->flags&SITH_TF_DISABLED) || (node->item<BOT_NODES && nav.itemGuid[node->item] &&
         item->guid!=nav.itemGuid[node->item])) return 0;
    if (!Bot_ItemCollectible(self,item)) return 0;
    flex_t reach=self->moveSize+item->collideSize;
    if (Bot_Distance(node->pos,item->position)>reach-0.002f) return 0;
    return Bot_Distance(self->position,item->position)>=reach || !sithCollision_HasLOS(self,item,0);
}

static int Bot_FaceCenter(SithSurface *surface, rdVector3 *center)
{
    rdFace *f=&surface->surfaceInfo.face;
    if (!f->numVertices || !f->vertexPosIdx) return 0;
    *center=(rdVector3){0,0,0};
    for (unsigned int j=0;j<f->numVertices;j++) {
        int vi=f->vertexPosIdx[j];
        if (vi<0 || vi>=bot.world->numVertices) return 0;
        rdVector3 v=bot.world->aVertices[vi];
        center->x+=v.x; center->y+=v.y; center->z+=v.z;
    }
    center->x/=f->numVertices; center->y/=f->numVertices; center->z/=f->numVertices;
    return 1;
}

static int Bot_AddPortalNode(SithSurface *surface)
{
    rdVector3 center;
    if (!surface->pAdjoin || !(surface->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) ||
        (surface->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) ||
        !Bot_SectorSafe(surface->pAdjoin->sector) || !Bot_FaceCenter(surface,&center)) return -1;
    rdFace *f=&surface->surfaceInfo.face;
    rdVector3 normal=f->normal;
    flex_t horizW=1e20f;
    if (!(surface->pSector->flags&SITH_SECTOR_UNDERWATER) && Bot_Horizontal(normal)>=0.50f &&
        f->numVertices>=3 && f->vertexPosIdx) {
        flex_t minX=1e20f, maxX=-1e20f, minY=1e20f, maxY=-1e20f;
        for (unsigned int j=0;j<f->numVertices;j++) {
            int vi=f->vertexPosIdx[j];
            if (vi<0 || vi>=bot.world->numVertices) continue;
            rdVector3 v=bot.world->aVertices[vi];
            if (v.x<minX) minX=v.x;
            if (v.x>maxX) maxX=v.x;
            if (v.y<minY) minY=v.y;
            if (v.y>maxY) maxY=v.y;
        }
        if (maxX>=minX && maxY>=minY) {
            horizW=sqrtf((maxX-minX)*(maxX-minX)+(maxY-minY)*(maxY-minY));
            if (horizW>=0.12f && horizW<=0.40f) {
                center.x=0.5f*(minX+maxX);
                center.y=0.5f*(minY+maxY);
            }
        }
    }
    /* On narrow portals (0.12..0.40u catwalks, molding corners, & 0.04u doorframes),
       first prefer an anchor whose standing body sphere (0.055u) clears opposing
       90-deg corner walls (so 0.14u never overshoots a 0.175u corridor into the
       far wall!) and protect narrow doorway centerlines from 0.11u off-center merge. */
    if (!(surface->pSector->flags&SITH_SECTOR_UNDERWATER) && Bot_SectorSafe(surface->pSector)) {
        static const flex_t clearOffsets[]={0.14f,0.085f,0.045f,0.015f};
        for (unsigned int attempt=0;attempt<sizeof(clearOffsets)/sizeof(clearOffsets[0]);attempt++) {
            rdVector3 p=center, floor;
            SithSector *floorSector=NULL;
            p.x+=normal.x*clearOffsets[attempt];
            p.y+=normal.y*clearOffsets[attempt];
            p.z+=normal.z*clearOffsets[attempt]+0.04f;
            if (!Bot_Floor(p,surface->pSector,5.0f,&floor,&floorSector)) continue;
            if (Bot_InLiftPit(floor)) continue;
            rdVector3 head={floor.x,floor.y,floor.z+0.072f};
            if (!Bot_Clear(NULL,floorSector,floor,head,0.055f,1)) continue;
            int narrow=(horizW<=0.36f);
            int node=Bot_AddRawNodeEx(floor,floorSector,-1,narrow ? 0.028f : 0.11f,narrow ? 0.005f : 0.02f);
            if (node>=0) return node;
        }
    }
    /* Retain the ordinary offset fallback for underwater or tight thresholds. */
    const flex_t offsets[]={0.14f,0.04f};
    for (unsigned int attempt=0;attempt<sizeof(offsets)/sizeof(offsets[0]);attempt++) {
        rdVector3 p=center;
        p.x+=normal.x*offsets[attempt];
        p.y+=normal.y*offsets[attempt];
        p.z+=normal.z*offsets[attempt];
        int node=(surface->pSector->flags&SITH_SECTOR_UNDERWATER)
            ? Bot_AddRawNode(p,surface->pSector,-1) : Bot_AddNode(p,surface->pSector,-1,5.0f);
        if (node>=0) return node;
    }
    return -1;
}

static int Bot_CtfPortalPoints(SithSurface *surface, rdVector3 standing, rdVector3 *inside)
{
    rdVector3 center, normal=surface->surfaceInfo.face.normal;
    flex_t horizontal=Bot_Horizontal(normal);
    if (horizontal<0.3f || !Bot_FaceCenter(surface,&center)) return 0;
    /* The stock mark sector is a deep teleport shaft, not a destination on
       its bottom floor. Cross its top entrance at the supported approach
       height. C2/C3 use an inclined portal; test both sides of its plane. */
    if (Bot_Dot(Bot_Sub(standing,center),normal)>-0.035f) return 0;
    *inside=center;
    inside->x+=normal.x/horizontal*0.12f;
    inside->y+=normal.y/horizontal*0.12f;
    inside->z=standing.z;
    return Bot_Dot(Bot_Sub(*inside,center),normal)>0.035f &&
        Bot_Horizontal(Bot_Sub(*inside,standing))<=0.8f &&
        sithIntersect_IsSphereInSector(inside,0.04f,surface->pSector);
}

static void Bot_AddTeamEntries(void)
{
    if (!nav.ctf) return;
    for (int team=1;team<=2;team++) {
        SithSector *mark=&bot.world->aSectors[nav.mark[team-1]];
        int addedForTeam=0;
        for (int i=0;i<bot.world->numSurfaces && nav.entryCount<16;i++) {
            SithSurface *surface=&bot.world->surfaces[i];
            rdVector3 center, floor, inside; SithSector *floorSector;
            if (surface->pSector!=mark || !surface->pAdjoin ||
                !(surface->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) ||
                (surface->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) ||
                !Bot_SectorSafe(surface->pAdjoin->sector) || !Bot_FaceCenter(surface,&center)) continue;
            rdVector3 normal=surface->surfaceInfo.face.normal;
            flex_t horizontal=Bot_Horizontal(normal);
            if (horizontal<0.3f) continue; /* Never choose the shaft's bottom. */
            /* A fixed offset can land on another sector's clearance boundary:
               C1's .42 approach does this at the lobby/corridor boundary.
               Try a bounded set, retaining the complete support/clearance
               checks. Objective selection still requires a graph route. */
            const flex_t offsets[]={0.42f,0.24f,0.60f};
            for (unsigned int attempt=0;attempt<sizeof(offsets)/sizeof(offsets[0]);attempt++) {
                rdVector3 outside=center;
                outside.x-=normal.x/horizontal*offsets[attempt];
                outside.y-=normal.y/horizontal*offsets[attempt];
                outside.z+=0.04f;
                if (!Bot_Floor(outside,surface->pAdjoin->sector,1.0f,&floor,&floorSector) ||
                    floorSector==mark || !Bot_CtfPortalPoints(surface,floor,&inside) ||
                    !Bot_Clear(NULL,floorSector,floor,inside,0.058f,1)) continue;
                int node=Bot_AddRawNode(floor,floorSector,-1);
                if (node<0) continue;
                BotTeamEntry *entry=&nav.entries[nav.entryCount++];
                entry->team=team; entry->node=node; entry->chute=0;
                entry->inside=inside; entry->sector=mark; entry->insideSector=mark;
                addedForTeam++;
                fprintf(stderr,"BOT_CTF_ENTRY map=%s team=%d approach_sector=%u mark_sector=%u node=%d offset=%.2f\n",
                    bot.world->map_jkl_fname,team,floorSector->id,mark->id,node,(double)offsets[attempt]);
                break;
            }
        }
        /* Vertical floor-chute fallback (e.g. DralCTF.jkl mark_red=290, mark_gold=292):
           when mark has zero horizontal wall portals because it is a drop shaft
           directly below the start-room floor, inspect mark's top ceiling adjoin
           (normal.z < -0.7f into upper shaft-mouth sector) and anchor approach
           nodes on the supported lobby floor rim adjoining that shaft mouth. */
        for (int i=0;!addedForTeam && i<bot.world->numSurfaces && nav.entryCount<16;i++) {
            SithSurface *surface=&bot.world->surfaces[i];
            rdVector3 chuteCenter;
            if (surface->pSector!=mark || !surface->pAdjoin ||
                !(surface->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) ||
                (surface->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) ||
                !Bot_SectorSafe(surface->pAdjoin->sector) || !Bot_FaceCenter(surface,&chuteCenter)) continue;
            rdVector3 normal=surface->surfaceInfo.face.normal;
            if (!jkBotMots_IsFloorChuteCeiling(normal.x,normal.y,normal.z)) continue;
            SithSector *upper=surface->pAdjoin->sector;
            if (upper==mark) continue;
            for (int j=0;j<bot.world->numSurfaces && nav.entryCount<16;j++) {
                SithSurface *s2=&bot.world->surfaces[j];
                rdVector3 rimCenter, floor, inside; SithSector *floorSector;
                if (s2->pSector!=upper || !s2->pAdjoin ||
                    !(s2->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) ||
                    (s2->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) ||
                    !Bot_SectorSafe(s2->pAdjoin->sector) || !Bot_FaceCenter(s2,&rimCenter)) continue;
                rdVector3 n2=s2->surfaceInfo.face.normal;
                flex_t nh2=Bot_Horizontal(n2);
                if (nh2<0.3f) continue;
                const flex_t offsets[]={0.36f,0.24f,0.52f};
                for (unsigned int attempt=0;attempt<sizeof(offsets)/sizeof(offsets[0]);attempt++) {
                    rdVector3 outside={
                        rimCenter.x-n2.x/nh2*offsets[attempt],
                        rimCenter.y-n2.y/nh2*offsets[attempt],
                        chuteCenter.z+0.30f
                    };
                    if (!Bot_Floor(outside,s2->pAdjoin->sector,1.2f,&floor,&floorSector) ||
                        floorSector==mark || floorSector==upper ||
                        floor.z<chuteCenter.z-0.15f || floor.z>chuteCenter.z+0.85f) continue;
                    if (!jkBotMots_ChuteDropPoint(rimCenter.x,rimCenter.y,chuteCenter.x,chuteCenter.y,
                                                  floor.z,0.28f,&inside.x,&inside.y,&inside.z)) continue;
                    rdVector3 probeMark={inside.x,inside.y,chuteCenter.z-0.15f};
                    if (Bot_Horizontal(Bot_Sub(inside,floor))>1.20f ||
                        Bot_SectorAt(&inside,upper)!=upper ||
                        !sithIntersect_IsSphereInSector(&inside,0.04f,upper) ||
                        Bot_SectorAt(&probeMark,mark)!=mark ||
                        !Bot_Clear(NULL,floorSector,floor,inside,0.058f,1)) continue;
                    int node=Bot_AddRawNode(floor,floorSector,-1);
                    if (node<0) continue;
                    BotTeamEntry *entry=&nav.entries[nav.entryCount++];
                    entry->team=team; entry->node=node; entry->chute=1;
                    entry->inside=inside; entry->sector=mark; entry->insideSector=upper;
                    addedForTeam++;
                    fprintf(stderr,"BOT_CTF_ENTRY map=%s team=%d approach_sector=%u mark_sector=%u node=%d offset=%.2f chute=1\n",
                        bot.world->map_jkl_fname,team,floorSector->id,mark->id,node,(double)offsets[attempt]);
                    break;
                }
            }
        }
    }
}

static int Bot_CogElevatorThing(int index)
{
    for (int c=0;c<bot.world->numCogs;c++) {
        if (Bot_CogReference(&bot.world->aCogs[c],"elevator")==index) return 1;
        if (Main_bMotsCompat && Bot_CogReference(&bot.world->aCogs[c],"platform")==index) return 1;
    }
    return 0;
}

static flex_t Bot_CogElevatorSpeed(int index)
{
#ifndef COG_CRC32_SYMBOL_NAMES
    for (int c=0;c<bot.world->numCogs;c++) {
        sithCog *cog=&bot.world->aCogs[c];
        int match=(Bot_CogReference(cog,"elevator")==index) ||
                  (Main_bMotsCompat && Bot_CogReference(cog,"platform")==index);
        if (!match || !cog->pSymbolTable || !cog->pSymbolTable->aSymbols) continue;
        SithCogSymbolTable *table=cog->pSymbolTable;
        for (uint32_t i=0;i<table->numUsedSymbols && i<table->tableSize;i++) {
            SithCogSymbol *sym=&table->aSymbols[i];
            if (!sym->pName || !Bot_NameIs(sym->pName,"speed")) continue;
            if (sym->val.type==SITHCOG_VALUE_FLOAT) return sym->val.dataAsFloat[0];
            if (sym->val.type==SITHCOG_VALUE_INT) return (flex_t)(int)sym->val.data[0];
        }
    }
#else
    (void)index;
#endif
    return 0.0f;
}

static int Bot_IsLiftThing(const SithThing *thing)
{
    if (!thing || !bot.world || !bot.world->aThings) return 0;
    int idx=(int)(thing-bot.world->aThings);
    for (int i=0;i<nav.liftCount;i++) if (nav.lifts[i].thing==idx) return 1;
    return 0;
}

#ifdef JKBOT_MOTS_ACTIVE
static int Bot_IsFallDeathLiftSector(const SithSector *sec, flex_t z)
{
    if (!sec || !(sec->flags&SITH_SECTOR_FALLDEATH) || (sec->flags&SITH_SECTOR_NOACTORENTER)) return 0;
    for (int i=0;i<nav.liftCount;i++) {
        const BotLift *lift=&nav.lifts[i];
        const BotNode *n0=&bot.nodes[lift->node[0]], *n1=&bot.nodes[lift->node[1]];
        SithThing *t=Bot_NavThing(lift->thing);
        if (n0->sector==sec || n1->sector==sec || (t && t->sector==sec)) {
            flex_t minZ=Bot_Min(n0->pos.z,n1->pos.z);
            if (z>=minZ-0.35f) return 1;
        }
    }
    return 0;
}
#endif

/* Strict structural detector for thin (<=0.06u) 2-portal vertical door-track sectors
   with recessed floors (>=0.04u below their portal bottom, e.g. m5 Sec 352..373 -0.05u).
   Returns 0 on all flush-floor doors (m_boss15, jhs) and doorless maps (m10). */
static int Bot_SectorIsRecessedDoorTrack(const SithSector *sec)
{
    if (!sec || !sec->surfaces || !bot.world || !bot.world->aThings || !bot.world->aVertices) return 0;
    if (!Bot_SectorSafe((SithSector *)sec) || (sec->flags&SITH_SECTOR_UNDERWATER)) return 0;
    int hasVertDoor=0, nThings=Bot_ThingCount();
    for (int i=0;i<nThings;i++) {
        SithThing *t=&bot.world->aThings[i];
        if (t->sector!=sec || t->type!=SITH_THING_COG || t->moveType!=SITH_MT_PATH ||
            (t->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED)) ||
            t->trackParams.loadedFrames!=2 || !t->trackParams.aFrames || Bot_IsLiftThing(t))
            continue;
        if (fabsf(t->trackParams.aFrames[1].pos.z-t->trackParams.aFrames[0].pos.z)>0.15f) {
            hasVertDoor=1; break;
        }
    }
    if (!hasVertDoor) return 0;
    int moveAdjoins=0;
    rdVector3 refN={0,0,0};
    flex_t secMinZ=1e20f, portalMinZ=1e20f;
    for (unsigned int i=0;i<sec->numSurfaces;i++) {
        const SithSurface *s=&sec->surfaces[i];
        const rdFace *f=&s->surfaceInfo.face;
        if (!f->numVertices || !f->vertexPosIdx) continue;
        flex_t fMinZ=1e20f;
        for (unsigned int v=0;v<f->numVertices;v++) {
            int vi=f->vertexPosIdx[v];
            if (vi<0 || vi>=bot.world->numVertices) continue;
            flex_t vz=bot.world->aVertices[vi].z;
            if (vz<secMinZ) secMinZ=vz;
            if (vz<fMinZ) fMinZ=vz;
        }
        if (s->pAdjoin && (s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) &&
            !(s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY)) {
            flex_t nh=Bot_Horizontal(f->normal);
            if (nh>=0.75f) {
                if (moveAdjoins==0) refN=(rdVector3){f->normal.x/nh,f->normal.y/nh,0.0f};
                moveAdjoins++;
                if (fMinZ<portalMinZ) portalMinZ=fMinZ;
            }
        }
    }
    if (moveAdjoins!=2 || portalMinZ>=1e19f || secMinZ>=1e19f) return 0;
    if (portalMinZ-secMinZ<0.04f) return 0;
    flex_t minProj=1e20f, maxProj=-1e20f;
    for (unsigned int i=0;i<sec->numSurfaces;i++) {
        const rdFace *f=&sec->surfaces[i].surfaceInfo.face;
        if (!f->numVertices || !f->vertexPosIdx) continue;
        for (unsigned int v=0;v<f->numVertices;v++) {
            int vi=f->vertexPosIdx[v];
            if (vi<0 || vi>=bot.world->numVertices) continue;
            rdVector3 vt=bot.world->aVertices[vi];
            flex_t proj=vt.x*refN.x+vt.y*refN.y;
            if (proj<minProj) minProj=proj;
            if (proj>maxProj) maxProj=proj;
        }
    }
    flex_t thickness=maxProj-minProj;
    return (thickness>0.0f && thickness<=0.06f) ? 1 : 0;
}

/* Shared JK1/MotS/SBX recessed door-track floor bridge:
   - MotS: clamshell doors (10x10door, 09_octdoor) with -0.36..-1.10u pockets.
   - JK1/SBX: strictly thin (<=0.06u) 2-portal door-track sectors with >=0.04u
     recessed floors (e.g. m5 Sec 352..373 -0.05u), zero effect on flush doors. */
static int Bot_DoorPocketBridge(rdVector3 probe, SithSector *hint,
                                rdVector3 *standingOut, SithSector **sectorOut)
{
    if (!bot.world || !bot.world->aThings || !bot.world->surfaces) return 0;
    SithSector *sec=Bot_SectorAt(&probe,hint);
    if (!sec || !Bot_SectorSafe(sec) || (sec->flags&SITH_SECTOR_UNDERWATER)) return 0;
    if (!Main_bMotsCompat) {
        if (!Bot_SectorIsRecessedDoorTrack(sec)) return 0;
    } else {
        int hasVertDoor=0, nThings=Bot_ThingCount();
        for (int i=0;i<nThings;i++) {
            SithThing *t=&bot.world->aThings[i];
            if (t->sector!=sec || t->type!=SITH_THING_COG || t->moveType!=SITH_MT_PATH ||
                (t->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED)) ||
                t->trackParams.loadedFrames!=2 || !t->trackParams.aFrames || Bot_IsLiftThing(t))
                continue;
            if (fabsf(t->trackParams.aFrames[1].pos.z-t->trackParams.aFrames[0].pos.z)>0.15f) {
                hasVertDoor=1; break;
            }
        }
        if (!hasVertDoor) return 0;
    }
    int moveAdjoins=0;
    flex_t bestZ=0.0f, bestDz=1e9f;
    for (unsigned int si=0;si<sec->numSurfaces;si++) {
        SithSurface *s=&sec->surfaces[si];
        if (!s->pAdjoin ||
            !(s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) ||
            (s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY)) continue;
        rdVector3 n=s->surfaceInfo.face.normal, c;
        flex_t nh=Bot_Horizontal(n);
        if (nh<0.75f || !Bot_FaceCenter(s,&c)) continue;
        moveAdjoins++;
        if (moveAdjoins>4) return 0;
        rdVector3 probes[4]={
            {probe.x-n.x/nh*0.09f,probe.y-n.y/nh*0.09f,probe.z+0.08f},
            {probe.x-n.x/nh*0.24f,probe.y-n.y/nh*0.24f,probe.z+0.08f},
            {c.x-n.x/nh*0.10f,c.y-n.y/nh*0.10f,probe.z+0.08f},
            {c.x-n.x/nh*0.24f,c.y-n.y/nh*0.24f,probe.z+0.08f}
        };
        for (int pi=0;pi<4;pi++) {
            SithSector *pSec=Bot_SectorAt(&probes[pi],s->pAdjoin->sector);
            if (!pSec) pSec=s->pAdjoin->sector;
            rdVector3 nbFloor; SithSector *nbSec=NULL;
            if (Bot_Floor(probes[pi],pSec,0.55f,&nbFloor,&nbSec) &&
                nbSec!=sec && !(nbSec->flags&SITH_SECTOR_UNDERWATER)) {
                flex_t dz=fabsf(nbFloor.z-probe.z);
                if (dz<bestDz && dz<=0.32f) { bestDz=dz; bestZ=nbFloor.z; }
                break;
            }
        }
    }
    if (moveAdjoins<2 || bestDz>0.32f) return 0;
    if (standingOut) *standingOut=(rdVector3){probe.x,probe.y,bestZ};
    if (sectorOut) *sectorOut=sec;
    return 1;
}

static int Bot_InLiftPit(rdVector3 pos)
{
    for (int i=0;i<nav.liftCount;i++) {
        const BotLift *lift=&nav.lifts[i];
        SithThing *thing=Bot_NavThing(lift->thing);
        if (!thing || !thing->trackParams.aFrames || thing->trackParams.loadedFrames<2 ||
            lift->maxX<=lift->minX || lift->maxY<=lift->minY) continue;
        const SithPathFrame *frames=thing->trackParams.aFrames;
        if (Bot_Horizontal(Bot_Sub(frames[0].pos,frames[1].pos))>=0.025f) continue;
        /* If the lift's lowest frame bottom stays at least 0.21u above the floor
           (clearing a 0.185u standing player, e.g. Bespin sec 45/52 underpasses),
           the space underneath is a walkable tunnel rather than a crush pit. */
        flex_t foot=pos.z-BOT_FOOT_HEIGHT;
        flex_t lowBottom=Bot_Min(frames[0].pos.z,frames[1].pos.z)+lift->bottom;
        if (lowBottom>=foot+0.21f) continue;
        flex_t lowDeck=Bot_Min(frames[0].pos.z,frames[1].pos.z)+lift->top+BOT_FOOT_HEIGHT;
        flex_t pitCeil=lowDeck-0.03f;
        /* When frame 0 rests at the bottom stop (e.g. mdm02_freezer Sec 232 rounddoor4
           under 53:npconcrifle), static floor raycasts sit ~0.06u below lowDeck on top
           of the resting platform rather than in an empty crush pit underneath an upper car! */
        if (Main_bMotsCompat && frames[0].pos.z<=frames[1].pos.z+0.02f)
            pitCeil=lowDeck-0.058f;
        flex_t rx=pos.x-frames[0].pos.x, ry=pos.y-frames[0].pos.y;
        if (rx>=lift->minX-0.02f && rx<=lift->maxX+0.02f &&
            ry>=lift->minY-0.02f && ry<=lift->maxY+0.02f &&
            pos.z<pitCeil && pos.z>lowDeck-0.65f) return 1;
        /* Exclude the <0.072u horizontal guillotine shear lip around compact
           vertical elevator shafts (e.g. mdm17_bespin Sec 27/28/29 around 2x2elev_2)
           where standing flush on the lower landing overhangs the descending car! */
        if (Main_bMotsCompat && (lift->maxX-lift->minX)<0.45f && (lift->maxY-lift->minY)<0.45f &&
            fabsf(frames[1].pos.z-frames[0].pos.z)>0.40f) {
            flex_t highDeck=Bot_Max(frames[0].pos.z,frames[1].pos.z)+lift->top+BOT_FOOT_HEIGHT;
            if (pos.z<highDeck-0.20f && pos.z>lowDeck-0.65f &&
                rx>=lift->minX-0.072f && rx<=lift->maxX+0.072f &&
                ry>=lift->minY-0.072f && ry<=lift->maxY+0.072f)
                return 1;
        }
    }
    return 0;
}

static void Bot_AddLiftNodes(void)
{
    for (int i=0;i<Bot_ThingCount() && nav.liftCount<64;i++) {
        SithThing *thing=&bot.world->aThings[i];
        const char *name=Bot_ItemName(thing);
        if (thing->moveType!=SITH_MT_PATH || thing->trackParams.loadedFrames<2 ||
            !thing->trackParams.aFrames || !thing->renderData.model3) continue;
        int named=strstr(name,"lift") || strstr(name,"elev") || strstr(name,"platform");
        if (!named && !((thing->flags&SITH_TF_STANDABLE) && Bot_CogElevatorThing(i))) continue;
        SithPathFrame *frames=thing->trackParams.aFrames;
        if (Main_bMotsCompat
            ? (fabsf(frames[0].rot.x-frames[1].rot.x)>2.0f || fabsf(frames[0].rot.z-frames[1].rot.z)>2.0f)
            : (Bot_Distance(frames[0].rot,frames[1].rot)>0.1f)) continue;
        rdModel3 *model=thing->renderData.model3;
        if (!model->numGeos || !model->aGeos[0].aMeshes) continue;
        flex_t top=-1e20f, bottom=1e20f, minX=1e20f, maxX=-1e20f, minY=1e20f, maxY=-1e20f;
        for (uint32_t m=0;m<model->aGeos[0].numMeshes;m++) {
            rdMesh *mesh=&model->aGeos[0].aMeshes[m];
            for (int v=0;v<mesh->numVertices;v++) {
                rdVector3 p=mesh->aVertices[v];
                flex_t z=p.x*thing->orient.rvec.z+p.y*thing->orient.lvec.z+p.z*thing->orient.uvec.z;
                flex_t x=p.x*thing->orient.rvec.x+p.y*thing->orient.lvec.x+p.z*thing->orient.uvec.x;
                flex_t y=p.x*thing->orient.rvec.y+p.y*thing->orient.lvec.y+p.z*thing->orient.uvec.y;
                top=Bot_Max(top,z); bottom=Bot_Min(bottom,z);
                minX=Bot_Min(minX,x); maxX=Bot_Max(maxX,x);
                minY=Bot_Min(minY,y); maxY=Bot_Max(maxY,y);
            }
        }
        if (!isfinite(top) || top < -1.0f || top>2.0f) continue;
        rdVector3 deck[2]; SithSector *sector[2]; int valid=1;
        for (int k=0;k<2;k++) {
            static const flex_t zWiggle[]={0.0f, 0.04f, -0.04f, 0.10f};
            int ok=0;
            for (unsigned w=0;w<sizeof(zWiggle)/sizeof(zWiggle[0]) && !ok;w++) {
                rdVector3 cand=frames[k].pos; cand.z+=top+BOT_FOOT_HEIGHT+zWiggle[w];
                SithSector *sec=Bot_SectorAt(&cand,thing->sector);
                int secOk=Bot_SectorSafe(sec) ||
                    (Main_bMotsCompat && sec && (thing->flags&SITH_TF_STANDABLE) &&
                     (sec->flags&SITH_SECTOR_FALLDEATH) && !(sec->flags&SITH_SECTOR_NOACTORENTER));
                if (secOk && sithIntersect_IsSphereInSector(&cand,0.03f,sec)) {
                    deck[k]=cand; sector[k]=sec; ok=1;
                }
            }
            if (!ok) valid=0;
        }
        if (!valid || bot.nNodes+2>BOT_NODES) continue;
        int liftIndex=nav.liftCount++;
        BotLift *lift=&nav.lifts[liftIndex]; lift->thing=i; lift->top=top; lift->bottom=bottom;
        lift->minX=minX; lift->maxX=maxX; lift->minY=minY; lift->maxY=maxY;
        lift->speed=Bot_CogElevatorSpeed(i);
        for (int k=0;k<2;k++) {
            int node=bot.nNodes++; lift->node[k]=node;
            memset(&bot.nodes[node],0,sizeof(bot.nodes[node]));
            bot.nodes[node].pos=deck[k]; bot.nodes[node].sector=sector[k];
            bot.nodes[node].item=-1; bot.nodes[node].visited=-120;
            nav.liftForNode[node]=liftIndex+1;
        }
    }
}


static int Bot_DiagLog(void)
{
    static int enabled=-1;
    if (enabled<0) enabled=getenv("JK_BOT_DIAG") ? 1 : 0;
    return enabled;
}

static void Bot_AddEdge(int from, int to, int mode);
static int botShaftDecks[8];
static int botShaftDeckCount;
static int Bot_NodeSubmerged(BotNode *n);
static void Bot_InjectShaftEdges(void)
{
    for (int d=0;d<botShaftDeckCount;d++) {
        int deckNode=botShaftDecks[d];
        BotNode *deck=&bot.nodes[deckNode];
        rdVector3 below=deck->pos; SithSector *belowSector=NULL;
        for (int step=0;step<48;step++) {
            below.z-=0.25f;
            SithSector *s=Bot_SectorAt(&below,deck->sector);
            if (s && s!=deck->sector && Bot_SectorSafe(s)) { belowSector=s; break; }
        }
        if (!belowSector) continue;
        int best=-1; flex_t bestDist=1e20f;
        for (int i=0;i<bot.nNodes;i++) {
            if (bot.nodes[i].sector!=belowSector) continue;
            flex_t dist=Bot_Distance(deck->pos,bot.nodes[i].pos);
            if (dist<bestDist) { bestDist=dist; best=i; }
        }
        if (best<0 || (!Bot_NodeSubmerged(&bot.nodes[best]) && deck->pos.z-bot.nodes[best].pos.z>Bot_MaxDropLimit())) continue;
        Bot_AddEdge(deckNode,best,BOT_ROUTE_DROP);
        Bot_AddEdge(best,deckNode,Bot_NodeSubmerged(&bot.nodes[best]) ? BOT_ROUTE_FORCEJUMP : BOT_ROUTE_JUMP);
        SithSector *aboveSector=NULL;
        for (int pass=0;pass<2 && !aboveSector;pass++)
        for (int si=0;si<bot.world->numSurfaces && !aboveSector;si++) {
            SithSurface *surface=&bot.world->surfaces[si];
            if (surface->pSector!=deck->sector || !surface->pAdjoin) continue;
            flex_t nz=surface->surfaceInfo.face.normal.z;
            if (pass==0 ? nz>-0.9f : (nz<0.9f || surface->pAdjoin->sector==belowSector)) continue;
            if (surface->pAdjoin->sector && surface->pAdjoin->sector!=deck->sector)
                aboveSector=surface->pAdjoin->sector;
        }
        int bestIn=-1; flex_t bestInDist=1e20f;
        for (int i=0;i<bot.nNodes;i++) {
            if (i==deckNode || !aboveSector || bot.nodes[i].sector!=aboveSector || bot.nodes[i].nEdges>=BOT_PLAIN_EDGES) continue;
            flex_t dist=Bot_Distance(deck->pos,bot.nodes[i].pos);
            if (dist<bestInDist) { bestInDist=dist; bestIn=i; }
        }
        if (bestIn>=0 && bestInDist<1.2f) {
            int beforeDeck=bot.nodes[deckNode].nEdges, beforeIn=bot.nodes[bestIn].nEdges;
            Bot_AddEdge(bestIn,deckNode,BOT_ROUTE_WALK);
            Bot_AddEdge(deckNode,bestIn,BOT_ROUTE_WALK);
            if (Bot_DiagLog()) fprintf(stderr,"BOT_LIFT name=%s event=board-inject deck=%d in=%d insector=%d dist=%.2f edges %d->%d %d->%d\n",
                bot.name,deckNode,bestIn,bot.nodes[bestIn].sector ? (int)bot.nodes[bestIn].sector->id : -1,
                (double)bestInDist,beforeDeck,bot.nodes[deckNode].nEdges,beforeIn,bot.nodes[bestIn].nEdges);
            fflush(stderr);
        }
        if (Bot_DiagLog()) fprintf(stderr,"BOT_LIFT name=%s event=shaft-inject deck=%d below=%d belowsector=%d dist=%.2f\n",
            bot.name,deckNode,best,(int)belowSector->id,(double)bestDist);
        fflush(stderr);
    }
}

/* Connect shared JK1/MotS/SBX upward SITH_SECTOR_USETHRUST airlifts
   (m5.jkl M5_ANTIGRAV Sec 235/243/248/256; MotS mdm02_freezer/mdm17_bespin/etc.)
   strictly from lower intake floors to walkable upper rim floors — NEVER into sealed thrust caps. */
static void Bot_InjectThrustEdges(void)
{
    if (!bot.world) return;
    for (int si=0;si<bot.world->numSectors;si++) {
        SithSector *baseTs=&bot.world->aSectors[si];
        if (!Bot_SectorSafe(baseTs) || !(baseTs->flags&SITH_SECTOR_USETHRUST) || baseTs->thrust.z<=0.5f)
            continue;
        /* Only process each stacked vertical shaft once from its bottom-most sector. */
        int hasLowerThrust=0;
        for (unsigned int k=0;k<baseTs->numSurfaces;k++) {
            const SithSurface *s=&baseTs->surfaces[k];
            if (s->pAdjoin && (s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) &&
                !(s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) && s->pAdjoin->sector &&
                s->surfaceInfo.face.normal.z>0.65f &&
                (s->pAdjoin->sector->flags&SITH_SECTOR_USETHRUST) && s->pAdjoin->sector->thrust.z>0.5f) {
                hasLowerThrust=1; break;
            }
        }
        if (hasLowerThrust) continue;

        SithSector *colSecs[8]={baseTs};
        int nCol=1;
        SithSector *cur=baseTs;
        while (nCol<8 && cur && cur->surfaces) {
            SithSector *nextUp=NULL;
            for (unsigned int k=0;k<cur->numSurfaces;k++) {
                const SithSurface *s=&cur->surfaces[k];
                if (s->pAdjoin && (s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) &&
                    !(s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) && s->pAdjoin->sector &&
                    s->surfaceInfo.face.normal.z<-0.65f &&
                    (s->pAdjoin->sector->flags&SITH_SECTOR_USETHRUST) && s->pAdjoin->sector->thrust.z>0.5f) {
                    int seen=0;
                    for (int m=0;m<nCol;m++) if (colSecs[m]==s->pAdjoin->sector) seen=1;
                    if (!seen) { nextUp=s->pAdjoin->sector; break; }
                }
            }
            if (!nextUp) break;
            colSecs[nCol++]=nextUp;
            cur=nextUp;
        }

        int entries[32], nEntries=0;
        flex_t lowestEntryZ=1e20f;
        for (int i=0;i<bot.nNodes && nEntries<32;i++) {
            BotNode *a=&bot.nodes[i];
            if (nav.liftForNode[i] || !a->sector || (a->sector->flags&SITH_SECTOR_UNDERWATER) ||
                Bot_SectorIsSealedThrustCap(a->sector,NULL))
                continue;
            int canEnter=0;
            for (int ci=0;ci<nCol;ci++) {
                SithSector *cs=colSecs[ci];
                flex_t hd=Bot_Horizontal(Bot_Sub(a->pos,cs->center));
                if (a->sector==cs || hd<=1.35f) {
                    rdVector3 inCol={cs->center.x,cs->center.y,a->pos.z+0.06f};
                    SithSector *inSec=Bot_SectorAt(&inCol,cs);
                    if (a->sector==cs ||
                        (inSec && (inSec->flags&SITH_SECTOR_USETHRUST) && inSec->thrust.z>0.5f &&
                         Bot_Clear(NULL,a->sector,a->pos,inCol,0.04f,1))) {
                        canEnter=1; break;
                    }
                }
            }
            if (canEnter) {
                entries[nEntries++]=i;
                if (a->pos.z<lowestEntryZ) lowestEntryZ=a->pos.z;
            }
        }
        if (!nEntries) continue;

        int exits[32], nExits=0;
        for (int j=0;j<bot.nNodes && nExits<32;j++) {
            BotNode *b=&bot.nodes[j];
            if (nav.liftForNode[j] || !b->sector ||
                (b->sector->flags&SITH_SECTOR_UNDERWATER) || Bot_SectorHasActiveThrust(b->sector) ||
                Bot_SectorIsSealedThrustCap(b->sector,NULL))
                continue;
            if (b->pos.z<=lowestEntryZ+0.35f) continue;
            int reachableFromCol=0;
            for (int ci=0;ci<nCol;ci++) {
                SithSector *cs=colSecs[ci];
                if (Bot_Horizontal(Bot_Sub(b->pos,cs->center))>1.95f) continue;
                rdVector3 colHi={cs->center.x,cs->center.y,b->pos.z+0.05f};
                SithSector *colSec=Bot_SectorAt(&colHi,cs);
                if (colSec && Bot_Clear(NULL,colSec,colHi,b->pos,0.04f,1)) {
                    reachableFromCol=1; break;
                }
            }
            if (reachableFromCol) exits[nExits++]=j;
        }
        for (int ei=0;ei<nEntries;ei++) {
            int from=entries[ei];
            for (int xj=0;xj<nExits;xj++) {
                int to=exits[xj];
                if (from!=to && bot.nodes[to].pos.z>bot.nodes[from].pos.z+0.35f)
                    Bot_AddEdge(from,to,BOT_ROUTE_JUMP);
            }
        }
    }
}

static void Bot_AddDeckNodes(void)
{
    botShaftDeckCount=0;
    for (int i=0;i<Bot_ThingCount();i++) {
        SithThing *thing=&bot.world->aThings[i];
        const char *name=Bot_ItemName(thing);
        if (!name || thing->moveType!=SITH_MT_PATH || !thing->renderData.model3 ||
            (!strstr(name,"lift") && !strstr(name,"elev") && !strstr(name,"platform"))) continue;
        if (thing->trackParams.aFrames && thing->trackParams.loadedFrames>=2) continue;
        rdModel3 *model=thing->renderData.model3;
        if (!model->numGeos || !model->aGeos[0].aMeshes) continue;
        flex_t top=-1e20f;
        for (uint32_t m=0;m<model->aGeos[0].numMeshes;m++) {
            rdMesh *mesh=&model->aGeos[0].aMeshes[m];
            for (int v=0;v<mesh->numVertices;v++) {
                rdVector3 p=mesh->aVertices[v];
                flex_t z=p.x*thing->orient.rvec.z+p.y*thing->orient.lvec.z+p.z*thing->orient.uvec.z;
                top=Bot_Max(top,z);
            }
        }
        if (!isfinite(top) || top < -1.0f || top>1.0f) continue;
        rdVector3 deck=thing->position; deck.z+=top+BOT_FOOT_HEIGHT;
        SithSector *sector=thing->sector;
        rdVector3 feet=thing->position; feet.z+=top;
        int topNode=-1;
        for (int step=0;step<12 && topNode<0;step++) {
            topNode=Bot_AddRawNode(feet,thing->sector,-1);
            feet.z-=0.05f;
        }
        if (topNode>=0 && botShaftDeckCount<8) botShaftDecks[botShaftDeckCount++]=topNode;
        rdVector3 below=deck; SithSector *belowSector=NULL;
        for (int step=0;step<48;step++) {
            below.z-=0.25f;
            SithSector *s=Bot_SectorAt(&below,sector);
            if (s && s!=sector && Bot_SectorSafe(s)) { belowSector=s; break; }
        }
        int lowNode=-1;
        if (belowSector) lowNode=Bot_AddNode(below,belowSector,-1,3.0f);
        if (topNode>=0 && belowSector) {
            rdVector3 down={0,0,-1}, from={deck.x,deck.y,below.z};
            flex_t waterline=0; int haveLine=0; SithSector *wetSec=NULL;
            sithCollision_SearchForCollisions(belowSector,NULL,&from,&down,3.0f,0,RAYCAST_1);
            SithCollision *hit;
            while ((hit=sithCollision_PopStack())) {
                if (hit->type&SITHCOLLISION_WORLD) { if (hit->surface && hit->surface->pAdjoin && (hit->surface->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) && !(hit->surface->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) && (hit->surface->pAdjoin->sector->flags&SITH_SECTOR_UNDERWATER)) { waterline=from.z-hit->distance; haveLine=1; wetSec=hit->surface->pAdjoin->sector; } break; }
                if (!(hit->type&SITHCOLLISION_ADJOINCROSS) || !hit->surface || !hit->surface->pAdjoin) continue;
                SithSurfaceAdjoin *adj=hit->surface->pAdjoin;
                if ((adj->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) && !(adj->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) &&
                    (adj->sector->flags&SITH_SECTOR_UNDERWATER)) { waterline=from.z-hit->distance; haveLine=1; wetSec=adj->sector; }
                break;
            }
            sithCollision_DecreaseStackLevel();
            if (haveLine && wetSec && deck.z-waterline>0.3f && deck.z-waterline<1.4f) {
                static const flex_t offs[4][2]={{0.22f,0},{-0.22f,0},{0,0.22f},{0,-0.22f}};
                for (int oi=0;oi<4;oi++) {
                    rdVector3 sp={belowSector->center.x+offs[oi][0],belowSector->center.y+offs[oi][1],waterline+BOT_FOOT_HEIGHT};
                    SithSector *ss=Bot_SectorAt(&sp,belowSector);
                    if (!Bot_SectorSafe(ss)) continue;
                    int sn=Bot_AddRawNode(sp,ss,-1);
                    if (sn<0) continue;
                    Bot_AddEdge(sn,topNode,BOT_ROUTE_FORCEJUMP);
                    if (Bot_DiagLog()) fprintf(stderr,"BOT_LIFT name=%s event=surf-node thing=%d node=%d decknode=%d pos=%.2f,%.2f,%.2f sector=%d\n",
                        bot.name,i,sn,topNode,(double)sp.x,(double)sp.y,(double)sp.z,ss ? (int)ss->id : -1);
                    fflush(stderr);
                }
            }
        }
        if (topNode>=0 && belowSector) {
            rdVector3 down={0,0,-1}, from={deck.x,deck.y,below.z};
            flex_t waterline=0; int haveLine=0; SithSector *wetSec=NULL;
            sithCollision_SearchForCollisions(belowSector,NULL,&from,&down,3.0f,0,RAYCAST_1);
            SithCollision *hit;
            while ((hit=sithCollision_PopStack())) {
                if (hit->type&SITHCOLLISION_WORLD) { if (hit->surface && hit->surface->pAdjoin && (hit->surface->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) && !(hit->surface->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) && (hit->surface->pAdjoin->sector->flags&SITH_SECTOR_UNDERWATER)) { waterline=from.z-hit->distance; haveLine=1; wetSec=hit->surface->pAdjoin->sector; } break; }
                if (!(hit->type&SITHCOLLISION_ADJOINCROSS) || !hit->surface || !hit->surface->pAdjoin) continue;
                SithSurfaceAdjoin *adj=hit->surface->pAdjoin;
                if ((adj->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) && !(adj->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) &&
                    (adj->sector->flags&SITH_SECTOR_UNDERWATER)) { waterline=from.z-hit->distance; haveLine=1; wetSec=adj->sector; }
                break;
            }
            sithCollision_DecreaseStackLevel();
            if (haveLine && wetSec && deck.z-waterline>0.3f && deck.z-waterline<1.4f) {
                static const flex_t offs[4][2]={{0.22f,0},{-0.22f,0},{0,0.22f},{0,-0.22f}};
                for (int oi=0;oi<4;oi++) {
                    rdVector3 sp={belowSector->center.x+offs[oi][0],belowSector->center.y+offs[oi][1],waterline-0.05f};
                    int sn=Bot_AddRawNode(sp,wetSec,-1);
                    if (sn<0) continue;
                    Bot_AddEdge(sn,topNode,BOT_ROUTE_FORCEJUMP);
                    Bot_AddEdge(topNode,sn,BOT_ROUTE_DROP);
                    if (Bot_DiagLog()) fprintf(stderr,"BOT_LIFT name=%s event=surf-node thing=%d node=%d decknode=%d pos=%.2f,%.2f,%.2f sector=%d\n",
                        bot.name,i,sn,topNode,(double)sp.x,(double)sp.y,(double)sp.z,(int)wetSec->id);
                    fflush(stderr);
                }
            }
        }
        if (Bot_DiagLog()) fprintf(stderr,"BOT_LIFT name=%s event=deck-nodes thing=%d top=%.3f topnode=%d lownode=%d deck=%.2f,%.2f,%.2f below=%.2f,%.2f,%.2f belowsector=%d\n",
            bot.name,i,(double)top,topNode,lowNode,(double)deck.x,(double)deck.y,(double)deck.z,
            (double)below.x,(double)below.y,(double)below.z,belowSector ? (int)belowSector->id : -1);
        fflush(stderr);
    }
}

static void Bot_TryAddFixtureProbe(SithThing *thing, int thingIdx, flex_t px, flex_t py, flex_t surfZ)
{
    if (bot.nNodes>=BOT_NODES || !isfinite(px) || !isfinite(py) || !isfinite(surfZ)) return;
    rdVector3 probe={px,py,surfZ+BOT_FOOT_HEIGHT+0.04f};
    SithSector *psec=Bot_SectorAt(&probe,thing->sector);
    if (!Bot_SectorSafe(psec) || Bot_SectorNonDryGround(psec)) return;
    rdVector3 standing; SithSector *fsec=NULL; int fixIdx=-1;
    if (!Bot_StandingFloor(probe,psec,0.30f,&standing,&fsec,0,&fixIdx,0)) return;
    if (fixIdx!=thingIdx || !Bot_SectorSafe(fsec) ||
        standing.z<surfZ+BOT_FOOT_HEIGHT-0.12f ||
        Bot_SectorNonDryGround(fsec)) return;
    /* Reject fixture tops whose overhead clearance is below standing
       clearance (<0.220u, e.g. 0.200u crate-under-bunker-ceiling pinch). */
    flex_t groundZ=standing.z-BOT_FOOT_HEIGHT;
    SithThing *self=sithPlayer_g_pLocalPlayerThing;
    flex_t r=(self && isfinite(self->moveSize) && self->moveSize>=0.02f && self->moveSize<=0.25f)
        ? self->moveSize*0.65f : 0.04f;
    rdVector3 oStart={standing.x,standing.y,groundZ+0.05f}, up={0,0,1};
    SithSector *oSec=Bot_SectorAt(&oStart,fsec);
    if (!oSec) return;
    sithCollision_SearchForCollisions(oSec,NULL,&oStart,&up,0.20f,r,RAYCAST_200|RAYCAST_2000);
    int cramped=0;
    SithCollision *ohit;
    while ((ohit=sithCollision_PopStack())!=NULL) {
        if ((ohit->type&SITHCOLLISION_WORLD) ||
            ((ohit->type&SITHCOLLISION_THING) && Bot_StaticFixture(ohit->pThingCollided))) {
            if (ohit->distance+r+0.05f<0.220f) cramped=1;
            break;
        }
    }
    sithCollision_DecreaseStackLevel();
    if (cramped) return;
    Bot_AddNode(standing,fsec,-1,0.35f);
}

/* Seed walkable navigation nodes on horizontal top faces/AABBs of static
   standable SITH_COLLIDE_FACE 3DO fixtures (e.g. stacked crates, ledges,
   bridges, L-shaped catwalks) so bots can step, walk, and Force-Jump off solid
   3DO structures just like human players. Excludes physics-debris throwcrates
   via Bot_StaticFixture. */
static void Bot_AddFixtureNodes(void)
{
    for (int i=0;i<Bot_ThingCount() && bot.nNodes<BOT_NODES;i++) {
        SithThing *thing=&bot.world->aThings[i];
        if (!Bot_StaticFixture(thing) || !(thing->flags&SITH_TF_STANDABLE) ||
            !thing->sector || !Bot_SectorSafe(thing->sector) ||
            !thing->renderData.model3) continue;
        rdModel3 *model=thing->renderData.model3;
        if (!model->numGeos || !model->aGeos[0].aMeshes) continue;
        flex_t minX=1e20f, maxX=-1e20f, minY=1e20f, maxY=-1e20f, maxZ=-1e20f;
        int nVerts=0;
        for (uint32_t m=0;m<model->aGeos[0].numMeshes;m++) {
            rdMesh *mesh=&model->aGeos[0].aMeshes[m];
            for (int v=0;v<mesh->numVertices;v++) {
                rdVector3 p=mesh->aVertices[v];
                flex_t wx=thing->position.x+p.x*thing->orient.rvec.x+p.y*thing->orient.lvec.x+p.z*thing->orient.uvec.x;
                flex_t wy=thing->position.y+p.x*thing->orient.rvec.y+p.y*thing->orient.lvec.y+p.z*thing->orient.uvec.y;
                flex_t wz=thing->position.z+p.x*thing->orient.rvec.z+p.y*thing->orient.lvec.z+p.z*thing->orient.uvec.z;
                if (!isfinite(wx) || !isfinite(wy) || !isfinite(wz)) continue;
                minX=Bot_Min(minX,wx); maxX=Bot_Max(maxX,wx);
                minY=Bot_Min(minY,wy); maxY=Bot_Max(maxY,wy);
                maxZ=Bot_Max(maxZ,wz);
                nVerts++;
            }
        }
        flex_t spanX=maxX-minX, spanY=maxY-minY;
        if (nVerts<3 || spanX<0.18f || spanY<0.18f || !isfinite(maxZ)) continue;
        flex_t cx=0.5f*(minX+maxX), cy=0.5f*(minY+maxY);
        flex_t samples[5][2]={{cx,cy},{0,0},{0,0},{0,0},{0,0}};
        int nSamples=1;
        if (spanX>=0.65f || spanY>=0.65f) {
            flex_t ox=0.32f*spanX, oy=0.32f*spanY;
            samples[1][0]=cx+ox; samples[1][1]=cy+oy;
            samples[2][0]=cx-ox; samples[2][1]=cy+oy;
            samples[3][0]=cx+ox; samples[3][1]=cy-oy;
            samples[4][0]=cx-ox; samples[4][1]=cy-oy;
            nSamples=5;
        }
        for (int si=0;si<nSamples && bot.nNodes<BOT_NODES;si++)
            Bot_TryAddFixtureProbe(thing,i,samples[si][0],samples[si][1],maxZ);
        /* Also sample actual upward-facing polygons (normal.z >= 0.70) at each
           face's true world Z so non-rectangular catwalks/bridges (e.g. L-shaped
           mdm10wlk.3do whose AABB corners fall in empty air, or multi-deck 3DOs
           whose global maxZ sits on an upper arch) receive continuous nodes. */
        for (uint32_t m=0;m<model->aGeos[0].numMeshes && bot.nNodes<BOT_NODES;m++) {
            rdMesh *mesh=&model->aGeos[0].aMeshes[m];
            if (!mesh->faces || !mesh->aVertices || mesh->numFaces<=0 || mesh->numVertices<3) continue;
            for (int fi=0;fi<mesh->numFaces && bot.nNodes<BOT_NODES;fi++) {
                rdFace *f=&mesh->faces[fi];
                if (!f->vertexPosIdx || f->numVertices<3 || f->numVertices>16) continue;
                rdVector3 wv[16];
                rdVector3 sum={0,0,0};
                int valid=1;
                for (uint32_t k=0;k<f->numVertices;k++) {
                    int vi=f->vertexPosIdx[k];
                    if (vi<0 || vi>=mesh->numVertices) { valid=0; break; }
                    rdVector3 p=mesh->aVertices[vi];
                    wv[k].x=thing->position.x+p.x*thing->orient.rvec.x+p.y*thing->orient.lvec.x+p.z*thing->orient.uvec.x;
                    wv[k].y=thing->position.y+p.x*thing->orient.rvec.y+p.y*thing->orient.lvec.y+p.z*thing->orient.uvec.y;
                    wv[k].z=thing->position.z+p.x*thing->orient.rvec.z+p.y*thing->orient.lvec.z+p.z*thing->orient.uvec.z;
                    if (!isfinite(wv[k].x) || !isfinite(wv[k].y) || !isfinite(wv[k].z)) { valid=0; break; }
                    sum.x+=wv[k].x; sum.y+=wv[k].y; sum.z+=wv[k].z;
                }
                if (!valid) continue;
                flex_t wnz=f->normal.x*thing->orient.rvec.z+f->normal.y*thing->orient.lvec.z+f->normal.z*thing->orient.uvec.z;
                if (fabsf(f->normal.x)+fabsf(f->normal.y)+fabsf(f->normal.z)<0.01f) {
                    rdVector3 e1=Bot_Sub(wv[1],wv[0]), e2=Bot_Sub(wv[2],wv[0]);
                    rdVector3 cr={e1.y*e2.z-e1.z*e2.y,e1.z*e2.x-e1.x*e2.z,e1.x*e2.y-e1.y*e2.x};
                    flex_t cl=Bot_Len(cr);
                    wnz=(cl>1e-5f) ? (cr.z/cl) : 0.0f;
                }
                if (wnz<0.70f) continue;
                flex_t invN=1.0f/(flex_t)f->numVertices;
                rdVector3 fc={sum.x*invN,sum.y*invN,sum.z*invN};
                Bot_TryAddFixtureProbe(thing,i,fc.x,fc.y,fc.z);
                for (uint32_t k=0;k<f->numVertices && bot.nNodes<BOT_NODES;k++) {
                    rdVector3 a=wv[k], b=wv[(k+1)%f->numVertices];
                    rdVector3 mid={0.5f*(a.x+b.x),0.5f*(a.y+b.y),0.5f*(a.z+b.z)};
                    flex_t span=Bot_Horizontal(Bot_Sub(mid,fc));
                    if (span<0.20f) continue;
                    rdVector3 inset=Bot_Mix(fc,mid,0.80f);
                    Bot_TryAddFixtureProbe(thing,i,inset.x,inset.y,inset.z);
                    if (span>=0.55f) {
                        rdVector3 half=Bot_Mix(fc,mid,0.45f);
                        Bot_TryAddFixtureProbe(thing,i,half.x,half.y,half.z);
                    }
                }
            }
        }
    }
}

/* Collect .jkl walkplayer / CTF team spawn points generically from sithPlayer's
 * loaded jkPlayer_playerInfos[0..jkPlayer_maxPlayers-1] (zero map-name checks). */
static void Bot_InitSpawnPoints(void)
{
    nav.spawnCount=0;
    nav.overwatchNode=-1;
    nav.overwatchUntil=0;
    SithThing *base1=(nav.ctf && nav.base[0]>=0) ? Bot_NavThing(nav.base[0]) : NULL;
    SithThing *base2=(nav.ctf && nav.base[1]>=0) ? Bot_NavThing(nav.base[1]) : NULL;
    for (unsigned i=0;i<JKPLAYER_NUM_INFOS && nav.spawnCount<32;i++) {
        SithSector *sec=jkPlayer_playerInfos[i].pInSector;
        if (!sec || !Bot_SectorSafe(sec)) continue;
        rdVector3 sp=jkPlayer_playerInfos[i].orient.scale;
        if (!isfinite(sp.x) || !isfinite(sp.y) || !isfinite(sp.z)) continue;
        int dup=0;
        for (int k=0;k<nav.spawnCount;k++)
            if (Bot_Distance(nav.spawns[k].pos,sp)<0.12f) { dup=1; break; }
        if (dup) continue;
        int team=0;
        if (base1 && base2) {
            flex_t d1=Bot_Distance(sp,base1->position);
            flex_t d2=Bot_Distance(sp,base2->position);
            if (d1+0.40f<d2) team=1;
            else if (d2+0.40f<d1) team=2;
        }
        nav.spawns[nav.spawnCount++]=(BotSpawnPoint){sp,sec,(int)i,team};
    }
}

static void Bot_BuildNodes(SithThing *self)
{
    memset(&nav,0,sizeof(nav)); nav.lastGoal=-1; nav.objectiveRouteNode=-1; nav.selectedEntry=-1;
    const char *team=getenv("JK_BOT_TEAM");
    nav.requestedTeam=(team && !strcmp(team,"2")) ? 2 : 1;
    bot.nNodes=bot.buildNode=bot.graphDone=bot.graphEdges=0;
    bot.goal=-1; bot.routeCount=bot.routePos=0;
    nav.jumpVelocity=self->actorParams.jumpSpeed;
    nav.maxRunSpeed=self->physicsParams.maxVelocity;
    nav.forceJumpKnown=(int)Bot_Clamp(sithInventory_GetInventory(self,SITHBIN_F_JUMP),0,4);
    Bot_ReadCtfBindings();
    Bot_C3ReadDoors();
    Bot_AddNode(self->position,self->sector,-1,0.65f);
    /* Preserve authored spawn and pickup locations before generic geometry. */
    for (int i=0;i<Bot_ThingCount();i++) {
        SithThing *t=&bot.world->aThings[i];
        if (Main_bMotsCompat && t->type==SITH_THING_ITEM &&
            (t->flags&0x10u) && Bot_NameIs(Bot_ItemName(t),"mdm02switch0"))
            continue;
        if (t->type==SITH_THING_PLAYER || (t->type==SITH_THING_ITEM && !(t->itemParams.flags&SITH_ITEM_BACKPACK))) {
            int node=Bot_AddNode(t->position,t->sector,t->type==SITH_THING_ITEM ? i : -1,1.1f);
            if (t->type==SITH_THING_ITEM) {
                node=Bot_AddPickupContacts(self,t,i,node);
                if (node<0) nav.missingItemNodes++; else nav.itemNodes++;
                if (i<BOT_NODES) nav.itemGuid[i]=t->guid;
            }
        }
    }
    if (nav.ctf) for (int i=0;i<2;i++) {
        SithThing *base=Bot_NavThing(nav.base[i]);
        if (base) Bot_AddNode(base->position,base->sector,-1,1.2f);
        SithSector *mark=&bot.world->aSectors[nav.mark[i]];
        Bot_AddNode(mark->center,mark,-1,5.0f);
    }
    Bot_AddTeamEntries();
    Bot_AddLiftNodes();
    Bot_AddDeckNodes();
    /* Put a representative floor node in every safe sector before spending
       capacity on detail. This avoids starving later sectors in c3/m5. */
    for (int i=0;i<bot.world->numSectors;i++) {
        SithSector *sector=&bot.world->aSectors[i];
        if (!Bot_SectorSafe(sector)) continue;
        Bot_AddNode(sector->center,sector,-1,8.0f);
    }
    /* Candidate experiment v7: guarantee a node in every safe sector. */
    for (int i=0;i<bot.world->numSectors;i++) {
        SithSector *sector=&bot.world->aSectors[i];
        if (!Bot_SectorSafe(sector)) continue;
        int have=0;
        for (int j=0;j<bot.nNodes;j++) if (bot.nodes[j].sector==sector) { have=1; break; }
        if (have) continue;
        rdVector3 p=sector->center;
        for (int step=0;step<80;step++) {
            int added=(Main_bMotsCompat && !(sector->flags&SITH_SECTOR_UNDERWATER))
                ? Bot_AddNode(p,sector,-1,8.0f)
                : Bot_AddRawNode(p,sector,-1);
            if (added>=0) break;
            p.z-=0.5f;
        }
    }
    /* Door things are absent from static graph construction. Live movement
       still collides with them and presses ordinary ACTIVATE. */
    for (int i=0;i<bot.world->numSurfaces && bot.nNodes<BOT_NODES;i++) {
        SithSurface *s=&bot.world->surfaces[i];
        Bot_AddPortalNode(s);
    }
    for (int i=0;i<bot.world->numSurfaces && bot.nNodes<BOT_NODES;i++) {
        SithSurface *s=&bot.world->surfaces[i];
        rdVector3 p;
        if (s->pAdjoin || !(s->flags&SITH_SURFACE_HAS_COLLISION) ||
            s->surfaceInfo.face.normal.z<0.55f || !Bot_FaceCenter(s,&p)) continue;
        p.z+=BOT_FOOT_HEIGHT;
        Bot_AddNode(p,s->pSector,-1,0.5f);
        rdFace *f=&s->surfaceInfo.face;
        if (f->numVertices>=3) {
            for (unsigned int j=0;j<f->numVertices && j<12;j++) {
                rdVector3 near=Bot_Mix(p,bot.world->aVertices[f->vertexPosIdx[j]],0.68f);
                near.z+=BOT_FOOT_HEIGHT*0.68f;
                Bot_AddNode(near,s->pSector,-1,0.5f);
                flex_t span=Bot_Horizontal(Bot_Sub(near,p));
                for (int part=1;part<=(int)(span/1.25f) && part<=6;part++)
                    Bot_AddNode(Bot_Mix(p,near,part*1.25f/span),s->pSector,-1,0.5f);
            }
            /* Seed centered waypoints along long inclined ramps (e.g. 5.2u mouse-hole
               ramp Sec 85 rising z: 0.13->4.00) so consecutive ramp nodes stay well
               within Bot_WalkableSpan's 3.5u limit and away from side walls. */
            if (f->normal.z>=0.35f && f->normal.z<0.98f) {
                flex_t zLo=1e20f, zHi=-1e20f;
                for (unsigned int j=0;j<f->numVertices;j++) {
                    int vi=f->vertexPosIdx[j];
                    if (vi<0 || vi>=bot.world->numVertices) continue;
                    flex_t vz=bot.world->aVertices[vi].z;
                    if (vz<zLo) zLo=vz;
                    if (vz>zHi) zHi=vz;
                }
                if (zHi-zLo>0.60f) {
                    rdVector3 loSum={0,0,0}, hiSum={0,0,0};
                    int loN=0, hiN=0;
                    for (unsigned int j=0;j<f->numVertices;j++) {
                        int vi=f->vertexPosIdx[j];
                        if (vi<0 || vi>=bot.world->numVertices) continue;
                        rdVector3 v=bot.world->aVertices[vi];
                        if (v.z<=zLo+0.12f) { loSum.x+=v.x; loSum.y+=v.y; loSum.z+=v.z; loN++; }
                        if (v.z>=zHi-0.12f) { hiSum.x+=v.x; hiSum.y+=v.y; hiSum.z+=v.z; hiN++; }
                    }
                    if (loN>0 && hiN>0) {
                        rdVector3 lo={loSum.x/(flex_t)loN,loSum.y/(flex_t)loN,loSum.z/(flex_t)loN+BOT_FOOT_HEIGHT};
                        rdVector3 hi={hiSum.x/(flex_t)hiN,hiSum.y/(flex_t)hiN,hiSum.z/(flex_t)hiN+BOT_FOOT_HEIGHT};
                        flex_t rampSpan=Bot_Horizontal(Bot_Sub(hi,lo));
                        int rparts=(int)ceilf(rampSpan/1.05f);
                        if (rampSpan>1.6f && rparts>=2 && rparts<=10 && bot.nNodes+rparts<BOT_NODES) {
                            for (int rp=1;rp<rparts;rp++)
                                Bot_AddNode(Bot_Mix(lo,hi,(flex_t)rp/(flex_t)rparts),s->pSector,-1,0.6f);
                        }
                    }
                }
            }
        }
    }
    Bot_AddFixtureNodes();
#ifdef JKBOT_SBX_ACTIVE
    Bot_SbxSeedTerrainNodes();
#endif
    Bot_InjectShaftEdges();
    Bot_InitSpawnPoints();
    Bot_InjectThrustEdges();
#ifdef JKBOT_MOTS_ACTIVE
    Bot_MotsBindKtfy();
#endif
    fprintf(stderr,"BOT_NAV nodes=%d map=%s name=%s item_nodes=%d missing_item_nodes=%d truncated=%d ctf=%d lifts=%d spawns=%d\n",
        bot.nNodes,bot.world->map_jkl_fname,bot.name,nav.itemNodes,nav.missingItemNodes,nav.truncated,nav.ctf,nav.liftCount,nav.spawnCount);
    fflush(stderr);
}

static int Bot_PortalGroundClear(SithSector *sector,rdVector3 from,rdVector3 to)
{
    /* A short raised threshold can fall between the ordinary floor samples.
       Split the accepted clearance chord at actual portal crossings, then
       check the supported standing body within every intervening sector. */
    rdVector3 direction=Bot_Sub(to,from);
    flex_t length=Bot_Len(direction), crossing[66]={0};
    if (length<0.001f) return 1;
    direction.x/=length; direction.y/=length; direction.z/=length;
    int count=1, valid=1, hasRecessedDoorTrack=(!Main_bMotsCompat && Bot_SectorIsRecessedDoorTrack(sector));
    sithCollision_SearchForCollisions(sector,NULL,&from,&direction,length,0,
        RAYCAST_200|RAYCAST_2000);
    SithCollision *hit;
    while ((hit=sithCollision_PopStack())!=NULL) {
        if (!(hit->type&SITHCOLLISION_ADJOINCROSS) || !hit->surface || !hit->surface->pAdjoin) continue;
        SithSurfaceAdjoin *adjoin=hit->surface->pAdjoin;
        if (!Bot_SectorSafe(adjoin->sector) || !(adjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) ||
            (adjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY)) { valid=0; break; }
        if (!Main_bMotsCompat && !hasRecessedDoorTrack && Bot_SectorIsRecessedDoorTrack(adjoin->sector))
            hasRecessedDoorTrack=1;
        flex_t at=hit->distance;
        if (at<=0.0001f || at>=length-0.0001f) continue;
        int position=count;
        while (position>1 && crossing[position-1]>at) position--;
        if (fabsf(crossing[position-1]-at)<0.0001f ||
            (position<count && fabsf(crossing[position]-at)<0.0001f)) continue;
        if (count>=65) { valid=0; break; }
        for (int i=count;i>position;i--) crossing[i]=crossing[i-1];
        crossing[position]=at; count++;
    }
    sithCollision_DecreaseStackLevel();
    if (!valid) return 0;
    if (count==1) return 1;
    crossing[count++]=length;
    flex_t radius=0.058f;
    SithThing *self=sithPlayer_g_pLocalPlayerThing;
    if (self && isfinite(self->moveSize) && self->moveSize>=0.02f && self->moveSize<=0.25f)
        radius=Bot_Min(self->moveSize,0.058f);
    if (hasRecessedDoorTrack && radius>0.048f) radius=0.048f;
    SithSector *hint=sector;
    for (int i=1;i<count;i++) {
        rdVector3 sample=Bot_Mix(from,to,(crossing[i-1]+crossing[i])/(2.0f*length)),floor;
        SithSector *support=NULL;
        sample.z+=0.02f;
        int okFloor=Bot_Floor(sample,hint,BOT_MAX_DROP+0.3f,&floor,&support);
        if (!okFloor || sample.z-floor.z>(Main_bMotsCompat ? 0.36f : 0.035f)) {
            rdVector3 brFloor; SithSector *brSec=NULL;
            if (Bot_DoorPocketBridge(sample,hint,&brFloor,&brSec)) {
                floor=brFloor; support=brSec; okFloor=1;
            }
        }
        if (!okFloor) return 0;
        rdVector3 above=floor; above.z+=0.010f;
        /* Use the collision engine, not a sector-plane containment test:
           a valid body can span an open portal into the adjoining sector. */
        if (!Bot_Clear(NULL,support,floor,above,radius,1)) return 0;
        hint=support;
    }
    return 1;
}

/* Sample supporting floors: no water/void crossing, bounded rises and
   explicitly directed drops. Floors and clearance are checked separately. */
static int Bot_OnFloorDoor(rdVector3 pos, SithSector *sector);

static int Bot_WalkableSpan(BotNode *a, BotNode *b, int *isDrop, flex_t minLength)
{
    rdVector3 delta=Bot_Sub(b->pos,a->pos);
    flex_t length=Bot_Horizontal(delta), previousZ=a->pos.z;
    SithSector *hint=a->sector;
    flex_t maxDrop=Bot_MaxDropLimit();
    int dropping=(delta.z < -BOT_STEP_UP);
    int climbing=delta.z>BOT_STEP_UP;
    if (length>3.5f || length<minLength || delta.z < -maxDrop) return 0;
    /* A continuous inclined floor can rise several steps between sampled
       graph nodes. Probe a body-width apart and require the standing floor
       to follow the incline. A vertical ledge cannot pass these checks. */
    if (climbing && delta.z>1.15f*length) return 0;
    rdVector3 sweepA=a->pos, sweepB=b->pos;
    if (dropping) sweepB.z=sweepA.z;
    if (!Bot_Clear(NULL,a->sector,sweepA,sweepB,0.058f,1)) {
        rdVector3 raisedA=sweepA, raisedB=sweepB;
        raisedA.z+=0.065f; raisedB.z+=0.065f;
        if (!Bot_Clear(NULL,a->sector,a->pos,raisedA,0.058f,1) ||
            !Bot_Clear(NULL,b->sector,b->pos,raisedB,0.058f,1) ||
            !Bot_Clear(NULL,a->sector,raisedA,raisedB,0.058f,1)) return 0;
        sweepA=raisedA; sweepB=raisedB;
    }
    int steps=(int)ceilf(length/(climbing ? 0.075f : 0.22f));
    for (int i=1;i<=steps;i++) {
        rdVector3 p=Bot_Mix(a->pos,b->pos,(flex_t)i/(flex_t)steps), floor;
        p.z=Bot_Max(previousZ,p.z)+0.02f;
        SithSector *floorSector;
        /* Match the engine's grounded-player ray on uphill inclines so
           non-floor collision chutes (e.g. JHS 124->58) are rejected. */
        int okSpanFloor=Bot_FloorWithFlags(p,hint,dropping ? maxDrop+0.3f : 0.52f,
                                           &floor,&floorSector,(climbing || delta.z>0.015f) ? RAYCAST_10 : 0);
        if ((!okSpanFloor || p.z-floor.z>(Main_bMotsCompat ? 0.36f : 0.035f)) && !climbing) {
            rdVector3 brFloor; SithSector *brSec=NULL;
            if (Bot_DoorPocketBridge(p,hint,&brFloor,&brSec)) {
                floor=brFloor; floorSector=brSec; okSpanFloor=1;
            }
        }
        if (!okSpanFloor) return 0;
        if (climbing) {
            flex_t expected=a->pos.z+delta.z*(flex_t)i/(flex_t)steps;
            if (fabsf(floor.z-expected)>0.035f ||
                fabsf(floor.z-previousZ)>1.15f*length/(flex_t)steps+0.006f) return 0;
        }
        if (floor.z-previousZ>BOT_STEP_UP || previousZ-floor.z>maxDrop) return 0;
        previousZ=floor.z; hint=floorSector;
    }
    if (fabsf(previousZ-b->pos.z)>0.2f) return 0;
    if (!Bot_PortalGroundClear(a->sector,sweepA,sweepB)) return 0;
    /* A drop edge must pass vertically from sweepB down to b->pos without
       passing through a solid closed floor door or thin deck seam. */
    if (dropping) {
        SithSector *topSec=Bot_SectorAt(&sweepB,a->sector);
        if (!topSec || !Bot_Clear(NULL,topSec,sweepB,b->pos,0.050f,1)) return 0;
    }
    *isDrop=dropping;
    return 1;
}


static int Bot_WalkableStepped(BotNode *a, BotNode *b, int *isDrop)
{
    rdVector3 delta=Bot_Sub(b->pos,a->pos);
    flex_t length=Bot_Horizontal(delta);
    flex_t maxDrop=Bot_MaxDropLimit();
    int dropping=(delta.z < -BOT_STEP_UP);
    int rayFlags=delta.z>0.015f ? RAYCAST_10 : 0;
    if (length>3.5f || length<0.025f || delta.z>BOT_STEP_UP || delta.z < -maxDrop) return 0;
    int steps=(int)ceilf(length/0.11f);
    if (steps<2) steps=2;
    if (steps>32) return 0;
    rdVector3 pts[34]; SithSector *secs[34];
    pts[0]=a->pos; secs[0]=a->sector;
    flex_t previousZ=a->pos.z; SithSector *hint=a->sector;
    for (int i=1;i<steps;i++) {
        rdVector3 p=Bot_Mix(a->pos,b->pos,(flex_t)i/(flex_t)steps), floor;
        p.z=Bot_Max(previousZ,p.z)+0.02f;
        SithSector *floorSector;
        int okStepFloor=Bot_FloorWithFlags(p,hint,dropping ? maxDrop+0.3f : 0.52f,&floor,&floorSector,rayFlags);
        if ((!okStepFloor || p.z-floor.z>(Main_bMotsCompat ? 0.36f : 0.035f)) && delta.z<=BOT_STEP_UP) {
            rdVector3 brFloor; SithSector *brSec=NULL;
            if (Bot_DoorPocketBridge(p,hint,&brFloor,&brSec)) {
                floor=brFloor; floorSector=brSec; okStepFloor=1;
            }
        }
        if (!okStepFloor) return 0;
        if (floor.z-previousZ>BOT_STEP_UP || previousZ-floor.z>maxDrop) return 0;
        { rdVector3 head={floor.x,floor.y,floor.z+0.055f};
          if (!Bot_Clear(NULL,floorSector,floor,head,0.02f,1)) return 0; }
        pts[i]=floor; secs[i]=floorSector;
        { flex_t lerpZ=a->pos.z+(b->pos.z-a->pos.z)*(flex_t)i/(flex_t)steps;
          flex_t z=lerpZ<floor.z-0.05f ? floor.z-0.05f : lerpZ;
          pts[i].z=z>floor.z ? floor.z : z; }
        previousZ=floor.z; hint=floorSector;
    }
    pts[steps]=b->pos; secs[steps]=b->sector;
    {
        rdVector3 p=b->pos, floor; SithSector *floorSector;
        p.z=Bot_Max(previousZ,p.z)+0.02f;
        int okEndFloor=Bot_FloorWithFlags(p,hint,dropping ? maxDrop+0.3f : 0.52f,&floor,&floorSector,rayFlags);
        if ((!okEndFloor || p.z-floor.z>(Main_bMotsCompat ? 0.36f : 0.035f)) && delta.z<=BOT_STEP_UP) {
            rdVector3 brFloor; SithSector *brSec=NULL;
            if (Bot_DoorPocketBridge(p,hint,&brFloor,&brSec)) {
                floor=brFloor; floorSector=brSec; okEndFloor=1;
            }
        }
        if (!okEndFloor) return 0;
        if (floor.z-previousZ>BOT_STEP_UP || previousZ-floor.z>maxDrop) return 0;
        if (fabsf(floor.z-b->pos.z)>0.2f) return 0;
    }
    for (int i=0;i<steps;i++) {
        if (!Bot_Clear(NULL,secs[i],pts[i],pts[i+1],0.045f,1)) {
            if (pts[i+1].z>pts[i].z+0.01f && pts[i+1].z-pts[i].z<=BOT_STEP_UP) {
                rdVector3 hiA={pts[i].x,pts[i].y,pts[i+1].z};
                if (Bot_Clear(NULL,secs[i],pts[i],hiA,0.045f,1) &&
                    Bot_Clear(NULL,secs[i],hiA,pts[i+1],0.045f,1))
                    continue;
            }
            return 0;
        }
    }
    *isDrop=dropping;
    return 1;
}

static int Bot_Walkable(BotNode *a, BotNode *b, int *isDrop)
{
    int ok=Bot_WalkableSpan(a,b,isDrop,0.025f) || Bot_WalkableStepped(a,b,isDrop);
    if (ok && *isDrop && Bot_OnFloorDoor(a->pos,a->sector)) return 0;
    if (ok && *isDrop && a->pos.z-b->pos.z>0.16f &&
        Bot_CeilingHeightAt(NULL,b->pos,b->sector,0.36f)<0.32f)
        return 0;
#ifdef JKBOT_SBX_ACTIVE
    if (ok && *isDrop && Bot_SbxActive() && a->pos.z-b->pos.z>BOT_MAX_DROP &&
        Bot_SbxDropIsTrueHazard(NULL,b->pos,b->sector,NULL,NULL))
        return 0;
#endif
#ifdef JKBOT_MOTS_ACTIVE
    if (ok && *isDrop && Main_bMotsCompat && !Bot_MotsDropLandingSafe(a->pos,b->pos,b->sector))
        return 0;
#endif
    return ok;
}

static int Bot_WaterClearNorm(SithSector *sector,rdVector3 from,rdVector3 to,flex_t radius,rdVector3 *hitNormOut);
static int Bot_WaterClear(SithSector *sector,rdVector3 from,rdVector3 to,flex_t radius);
static int Bot_InLiftShaftXY(rdVector3 pos);

static int Bot_ArcClear(BotNode *a, BotNode *b, flex_t velocity, flex_t maxDistance,
                        flex_t maxRise, int force, flex_t *duration)
{
    rdVector3 delta=Bot_Sub(b->pos,a->pos);
    flex_t horizontal=Bot_Horizontal(delta), gravity=bot.world->gravity;
    flex_t minDz=force ? -0.18f : -0.75f;
    if ((horizontal<0.16f && !(force && delta.z>0.3f && horizontal>=0.02f)) || horizontal>maxDistance || delta.z>maxRise || delta.z < minDz ||
        gravity<0.1f || velocity<0.1f || nav.maxRunSpeed<0.1f ||
        ((a->sector->flags|b->sector->flags)&SITH_SECTOR_UNDERWATER)) return 0;
    if (!force && delta.z < -0.18f) {
        /* Downward gap jump (e.g. across a recessed floor shaft onto a lower
           landing): require verified static solid floor outside a lift shaft. */
        if (Bot_InLiftShaftXY(b->pos)) return 0;
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat && !Bot_MotsDropLandingSafe(a->pos,b->pos,b->sector)) return 0;
#endif
        rdVector3 check=b->pos, floor; SithSector *fsec=NULL;
        check.z+=0.03f;
        if (!Bot_Floor(check,b->sector,BOT_FOOT_HEIGHT+0.08f,&floor,&fsec) || fabsf(floor.z-b->pos.z)>0.06f) return 0;
    }
    /* Stock JK standing center sits BOT_FOOT_HEIGHT (0.120) above the floor while
       the airborne collision sphere bottom is only moveSize (0.065) below center,
       providing ~0.045u of real foot-tuck clearance onto crates/ledges (e.g.
       0.30u crate4_5 tops and Bespin sec 15 -> sec 3 ledges). */
    flex_t targetZ=(!force && delta.z>0.21f) ? (delta.z-0.045f) : delta.z;
    flex_t effVel=(!force && delta.z>0.21f) ? (velocity*0.96f) : velocity;
    flex_t discriminant=effVel*effVel-2.0f*gravity*targetZ;
    if (discriminant<=0) return 0;
    flex_t flight=(effVel+sqrtf(discriminant))/gravity;
    if (horizontal>nav.maxRunSpeed*flight*0.78f) return 0;
    rdVector3 previous=a->pos; SithSector *sector=a->sector;
    for (int i=1;i<=10;i++) {
        flex_t t=flight*i/10.0f;
        rdVector3 next=Bot_Mix(a->pos,b->pos,(flex_t)i/10.0f);
        next.z=a->pos.z+effVel*t-0.5f*gravity*t*t;
        if (!force) {
            if (!Bot_Clear(NULL,sector,previous,next,0.055f,1)) return 0;
        } else {
            SithThing *self=sithPlayer_g_pLocalPlayerThing;
            flex_t radius=self && self->moveSize>=0.02f && self->moveSize<=0.25f ? self->moveSize : 0.065f;
            if (!Bot_WaterClear(sector,previous,next,radius)) return 0;
        }
        sector=Bot_SectorAt(&next,sector);
        if (!Bot_SectorSafe(sector)) return 0;
        if (!force && i<10) {
            /* Reject jump arcs threading through <0.20u low-ceiling window slits
               (e.g. C3 sec 225/616) where standing players hit the ceiling on
               sill contact and crouched physics cannot step up >0.04u sills. */
            rdVector3 flrProbe=next, flr; SithSector *fsec=NULL;
            flrProbe.z+=0.02f;
            if (Bot_Floor(flrProbe,sector,0.35f,&flr,&fsec)) {
                rdVector3 head={flr.x,flr.y,flr.z+0.060f};
                if (!Bot_Clear(NULL,fsec,flr,head,0.02f,1)) return 0;
            }
        }
        previous=next;
    }
    if (!force && delta.z>0.21f && !Bot_Clear(NULL,sector,previous,b->pos,0.055f,1)) return 0;
    *duration=flight; return 1;
}

/* True if pos lies horizontally inside a vertical moving lift shaft between
   its lower floor and upper deck (used to prevent drop-jumping into lift shafts). */
static int Bot_InLiftShaftXY(rdVector3 pos)
{
    for (int i=0;i<nav.liftCount;i++) {
        const BotLift *lift=&nav.lifts[i];
        SithThing *thing=Bot_NavThing(lift->thing);
        if (!thing || !thing->trackParams.aFrames || thing->trackParams.loadedFrames<2 ||
            lift->maxX<=lift->minX || lift->maxY<=lift->minY) continue;
        const SithPathFrame *frames=thing->trackParams.aFrames;
        if (Bot_Horizontal(Bot_Sub(frames[0].pos,frames[1].pos))>=0.025f) continue;
        flex_t zLo=Bot_Min(frames[0].pos.z,frames[1].pos.z)+lift->bottom-0.40f;
        flex_t zHi=Bot_Max(frames[0].pos.z,frames[1].pos.z)+lift->top+BOT_FOOT_HEIGHT+0.25f;
        flex_t rx=pos.x-frames[0].pos.x, ry=pos.y-frames[0].pos.y;
        if (rx>=lift->minX-0.01f && rx<=lift->maxX+0.01f &&
            ry>=lift->minY-0.01f && ry<=lift->maxY+0.01f &&
            pos.z>=zLo && pos.z<=zHi) return 1;
    }
    return 0;
}

/* True if standing at pos rests on a closed horizontal floor door (e.g. Bespin
   sec 60 3x3door_1 under concrifle), which must be opened via ACTIVATE rather
   than walked/dropped straight through. */
static int Bot_OnFloorDoor(rdVector3 pos, SithSector *sector)
{
    rdVector3 check=pos, floor; SithSector *fsec=NULL; int fixture=-1;
    check.z+=0.03f;
    if (!Bot_StandingFloor(check,sector,BOT_FOOT_HEIGHT+0.08f,&floor,&fsec,0,&fixture,0)) return 0;
    return fixture>=0 && Bot_StandableFloorDoor(&bot.world->aThings[fixture]);
}

/* Controlled walk-off or gentle-hop drop across a horizontal gap or shaft onto
   a lower platform (e.g. Bespin sec 155 -> sec 102 2x6catwalk, or sec 15 -> sec 19
   concrifle). Never drops into a vertical moving lift shaft or through a closed
   horizontal floor door. */
static int Bot_DropArcClear(BotNode *a, BotNode *b, flex_t *duration)
{
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) return Bot_SbxDropArcClear(a,b,duration);
#endif
    rdVector3 delta=Bot_Sub(b->pos,a->pos);
    flex_t horizontal=Bot_Horizontal(delta), gravity=bot.world->gravity;
    flex_t maxArcDrop=Bot_MaxDropLimit()+(Main_bMotsCompat ? 0.0f : 0.35f);
    if (delta.z>=-0.18f || delta.z < -maxArcDrop || horizontal<0.02f || horizontal>1.25f ||
        gravity<0.1f || nav.jumpVelocity<0.1f || nav.maxRunSpeed<0.1f ||
        Bot_SectorNonDryGround(a->sector) || Bot_SectorNonDryGround(b->sector)) return 0;
    if (Bot_OnFloorDoor(a->pos,a->sector)) return 0;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat && !Bot_MotsDropLandingSafe(a->pos,b->pos,b->sector)) return 0;
#endif
    rdVector3 mid=Bot_Mix(a->pos,b->pos,0.5f);
    if (Bot_InLiftShaftXY(b->pos) || (delta.z < -0.45f && Bot_InLiftShaftXY(mid))) return 0;
    rdVector3 check=b->pos, floor; SithSector *fsec=NULL;
    check.z+=0.03f;
    if (!Bot_Floor(check,b->sector,BOT_FOOT_HEIGHT+0.08f,&floor,&fsec) || fabsf(floor.z-b->pos.z)>0.06f) return 0;
    /* Try pure walk-off drop (v0=0) first so low ceilings (e.g. under-bridge
       beams) are cleared cleanly; fall back to gentle/running hops across
       sloped cliff lips and ship hulls (e.g. BGJ Sec 1/6/20/58 -> valley). */
    flex_t vels[3]={0.0f, nav.jumpVelocity*0.35f, nav.jumpVelocity*0.85f};
    for (int vi=0;vi<3;vi++) {
        flex_t v0=vels[vi];
        flex_t disc=v0*v0-2.0f*gravity*delta.z;
        if (disc<=0) continue;
        flex_t flight=(v0+sqrtf(disc))/gravity;
        if (horizontal>nav.maxRunSpeed*flight*(vi==2 ? 0.90f : 0.78f)) continue;
        rdVector3 previous=a->pos; SithSector *sector=a->sector;
        int ok=1;
        for (int i=1;i<=10;i++) {
            flex_t t=flight*i/10.0f;
            rdVector3 next=Bot_Mix(a->pos,b->pos,(flex_t)i/10.0f);
            next.z=a->pos.z+v0*t-0.5f*gravity*t*t;
            if (!Bot_Clear(NULL,sector,previous,next,0.055f,1)) { ok=0; break; }
            sector=Bot_SectorAt(&next,sector);
            if (!Bot_SectorSafe(sector) || (sector->flags&SITH_SECTOR_UNDERWATER)) { ok=0; break; }
            previous=next;
        }
        if (ok) { *duration=flight; return 1; }
    }
    return 0;
}

static int Bot_Jumpable(BotNode *a, BotNode *b, flex_t *duration)
{
    flex_t dz=b->pos.z-a->pos.z;
    if (dz < -0.18f) return Bot_DropArcClear(a,b,duration);
    if (!Bot_ArcClear(a,b,nav.jumpVelocity,0.68f,0.32f,0,duration)) return 0;
    /* Verify launch & mid-span jump clearance with actual player sphere radius
       so ceilings lower than the required landing clearance (accounting for
       stock 0.045u foot-tuck on dz>0.21u steps) are rejected at graph build
       without severing legitimate low-ceiling doorways or crate climbs. */
    SithThing *self=sithPlayer_g_pLocalPlayerThing;
    flex_t r=(self && isfinite(self->moveSize) && self->moveSize>=0.02f && self->moveSize<=0.25f)
        ? self->moveSize : 0.065f;
    if (dz>0.05f) {
        flex_t needZ=b->pos.z-(dz>0.21f ? 0.045f : 0.0f)+0.015f;
        rdVector3 topA={a->pos.x,a->pos.y,needZ};
        if (!Bot_WaterClear(a->sector,a->pos,topA,r)) return 0;
        rdVector3 mid=Bot_Mix(a->pos,b->pos,0.45f);
        mid.z=a->pos.z+0.5f*dz;
        SithSector *midSec=Bot_SectorAt(&mid,a->sector);
        if (Bot_SectorSafe(midSec)) {
            rdVector3 topM={mid.x,mid.y,needZ};
            if (!Bot_WaterClear(midSec,mid,topM,r)) return 0;
        }
    } else {
        rdVector3 topA={a->pos.x,a->pos.y,a->pos.z+0.06f};
        if (!Bot_WaterClear(a->sector,a->pos,topA,r)) return 0;
    }
    return 1;
}

/* Dry Force jumps release from a standstill. At full charge, integrate the
   stock free-air drag, gravity and repeatedly scaled forward thrust at the
   observed control cadence. An early foothold may lead to the node on foot. */
static int Bot_FullForceJump(BotNode *a,BotNode *b,flex_t charge,flex_t *seconds)
{
    SithThing *self=sithPlayer_g_pLocalPlayerThing;
    if (!self || !(self->moveSize>=0.02f && self->moveSize<=0.25f) ||
        !(self->physicsParams.airDrag>=0 && self->physicsParams.airDrag<10) ||
        !(self->actorParams.maxThrust>0 && bot.world->gravity>0)) return 0;
    rdVector3 delta=Bot_Sub(b->pos,a->pos);
    flex_t length=Bot_Horizontal(delta);
    /* fjump_standstill also checks level and slightly lower landings this way. */
    flex_t lowest=BT_ON(FJUMP_STANDSTILL) ? -0.18f : 0.0f;
    if (!((length>=0.16f || (length>=0.02f && delta.z>0.3f)) && length<=1.2f && delta.z>lowest && delta.z<=1.6f) ||
        !Bot_SectorSafe(a->sector) || !Bot_SectorSafe(b->sector) ||
        Bot_SectorNonDryGround(a->sector) || Bot_SectorNonDryGround(b->sector)) return 0;
    flex_t dt=bot.physicsStep,control=Bot_Max(dt,bot.frameDt);
    if (BT_ON(FJUMP_MARGIN)) {
        /* fjump_margin: fly the check at the averaged frame time, not one
           frame's, and a leg built into the graph must still fly at 25
           frames a second: air thrust comes once a frame, so a slow frame
           rate flies a shorter jump. A leg built on fast early frames was
           then refused at the launch spot. */
        flex_t steady=bot.frameSmooth>0 ? bot.frameSmooth : control;
        steady=Bot_Max(steady,nav.fjBuild ? 0.04f : 0.0f);
        if (bot.physicsStep==bot.frameDt) dt=steady;
        control=Bot_Max(dt,steady);
    }
    if (!(dt>0 && dt<=0.067f && control<=0.10f)) return 0;
    rdVector3 pos=a->pos, swept=pos;
    SithSector *sector=a->sector;
    flex_t directionX=delta.x/length,directionY=delta.y/length;
    flex_t speed=0,along=0,vz=2.5f+charge,thrust=0,nextControl=control;
    flex_t decay=1.0f-dt*self->physicsParams.airDrag;
    flex_t contact=b->pos.z-BOT_FOOT_HEIGHT+self->moveSize+0.002f;
    for (int i=0;i*dt<2.5f;i++) {
        flex_t t=i*dt;
        if (t+0.5f*dt>=nextControl) {
            flex_t remaining=length-along;
            thrust=remaining>0.13f ? self->actorParams.maxThrust :
                   remaining>0.035f ? 0.4f*self->actorParams.maxThrust : 0;
            nextControl+=control;
        }
        thrust*=0.3f; speed=speed*decay+thrust*dt;
        vz=vz*decay-bot.world->gravity*dt;
        int lands=vz<0 && pos.z+dt*vz<=contact;
        if (lands && pos.z<=contact) return 0;
        flex_t step=lands ? (contact-pos.z)/vz : dt;
        along+=speed*step;
        pos.x=a->pos.x+along*directionX; pos.y=a->pos.y+along*directionY; pos.z+=vz*step;
        if (!lands && i%3!=2) continue;
        rdVector3 hitNorm={0,0,0};
        if (!Bot_WaterClearNorm(sector,swept,pos,self->moveSize,&hitNorm)) {
            if (!lands && vz>0 && pos.z>swept.z) {
                if (hitNorm.z < -0.5f) {
                    /* Downward-facing ceiling hit: reject CollideHurt slam
                       (> 2.64 u/s), else slide horizontally with vz=0. */
                    if (vz>2.64f) return 0;
                    rdVector3 flat={pos.x,pos.y,swept.z};
                    if (Bot_WaterClear(sector,swept,flat,self->moveSize)) {
                        pos=flat; vz=0;
                    } else return 0;
                } else {
                    /* Vertical wall touch while rising: stock JK wall slide
                       preserves vz while arresting horizontal drift! */
                    rdVector3 rise={swept.x,swept.y,pos.z};
                    if (Bot_WaterClear(sector,swept,rise,self->moveSize)) {
                        pos=rise; speed=0;
                        along=Bot_Dot(Bot_Sub(pos,a->pos),(rdVector3){directionX,directionY,0});
                    } else return 0;
                }
            } else if (!lands && vz<0 && hitNorm.z>=0.55f) {
                /* Touched a sloped walkable upper surface above contact: land! */
                pos=swept;
                lands=1;
            } else return 0;
        }
        swept=pos; sector=Bot_SectorAt(&pos,sector);
        if (!Bot_SectorSafe(sector) || Bot_SectorNonDryGround(sector)) return 0;
        if (lands) {
            rdVector3 standing; SithSector *floor=NULL;
            rdVector3 probe={pos.x,pos.y,pos.z+0.06f};
            if (sector!=b->sector || !Bot_Floor(probe,sector,BOT_FOOT_HEIGHT+0.24f,&standing,&floor) ||
                floor!=b->sector || fabsf(standing.z-b->pos.z)>0.24f) return 0;
            BotNode foothold={.pos=standing,.sector=floor}; int drop=0;
            if (fabsf(length-along)>0.45f ||
                ((fabsf(length-along)>0.001f || fabsf(standing.z-b->pos.z)>0.035f) &&
                 (!Bot_WalkableSpan(&foothold,b,&drop,0.001f) || drop))) return 0;
            *seconds=t+step; return 1;
        }
    }
    return 0;
}

static int Bot_ForceJumpProfile(BotNode *a, BotNode *b, int rank, flex_t *duration, flex_t *hold)
{
    /* Stock release adds 2.5+hold vertical velocity, with a rank*.35 cap.
       Prefer the small jump; taller verified routes need a stronger rank
       and a longer ordinary key hold. Avoid the <.15 tap-to-maximum rule. */
    if (rank<1 || rank>4) return 0;
    if (BT_ON(FJUMP_STANDSTILL)) {
        /* The bot stops before the charge and the release adds only height,
           so the leg is flown from a standstill on air thrust. The arcs
           below assume running speed through the air: they passed legs the
           bot then fell short of, into the wall under the ledge. */
        flex_t charges[4]={0.25f,0.45f,Bot_Min(0.75f,rank*0.35f-0.15f),rank*0.35f};
        for (int i=0;i<4;i++) {
            if ((i==2 && rank<2) || (i<3 && charges[i]>rank*0.35f)) continue;
            if (Bot_FullForceJump(a,b,charges[i],duration)) { *hold=charges[i]; return 1; }
        }
    } else {
        flex_t highDuration;
        if (Bot_ArcClear(a,b,2.75f,0.95f,0.65f,1,duration) &&
            Bot_ArcClear(a,b,2.85f,0.95f,0.65f,1,&highDuration)) {
            *hold=0.25f; return 1;
        }
        if (rank<2) return 0;
        flex_t charge=Bot_Min(0.75f,rank*0.35f-0.15f), velocity=2.5f+charge;
        if (Bot_ArcClear(a,b,velocity,1.2f,1.2f,1,duration) &&
            Bot_ArcClear(a,b,velocity+0.10f,1.2f,1.2f,1,&highDuration)) {
            *hold=charge; return 1;
        }
        /* A full hold saturates at the learned rank, including a late release. */
        charge=rank*0.35f;
        if (Bot_FullForceJump(a,b,charge,duration)) { *hold=charge; return 1; }
    }
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive() && b->pos.z-a->pos.z>1.38f &&
        Bot_SbxMflipForceJump(a,b,rank,duration,hold))
        return 1;
#endif
    return 0;
}

static int Bot_ForceJumpable(BotNode *a, BotNode *b, flex_t *duration)
{ flex_t hold; return Bot_ForceJumpProfile(a,b,nav.forceJumpKnown,duration,&hold); }


/* A dry ledge can overhang a water shaft. Approach its opening level, then
   descend vertically. A diagonal sweep would cut through the solid rim. */
static int Bot_WaterEntry(const BotNode *a, const BotNode *b)
{
    if ((a->sector->flags&SITH_SECTOR_UNDERWATER) || !(b->sector->flags&SITH_SECTOR_UNDERWATER)) return 0;
    rdVector3 above=b->pos; above.z=a->pos.z;
    flex_t depth=above.z-b->pos.z, approach=Bot_Horizontal(Bot_Sub(above,a->pos));
    if (depth<0.10f || depth>0.65f || approach>0.55f ||
        !Bot_SectorSafe(a->sector) || !Bot_SectorSafe(b->sector) ||
        Bot_SectorAt(&above,a->sector)!=a->sector) return 0;
    const SithThing *self=sithPlayer_g_pLocalPlayerThing;
    flex_t radius=self && self->moveSize>=0.02f && self->moveSize<=0.25f ? self->moveSize : 0.065f;
    if (!sithIntersect_IsSphereInSector(&b->pos,radius,b->sector) ||
        !Bot_Clear(NULL,a->sector,a->pos,above,radius,1) ||
        !Bot_Clear(NULL,a->sector,above,b->pos,radius,1)) return 0;
    /* Gravity starts as soon as support ends. The approach must stay over
       solid ground or the same open water, including the lip of the shaft. */
    int steps=(int)ceilf(approach/0.08f);
    for (int i=1;i<steps;i++) {
        rdVector3 sample=Bot_Mix(a->pos,above,(flex_t)i/steps),floor;
        SithSector *support;
        if (Bot_Floor(sample,a->sector,BOT_FOOT_HEIGHT+0.05f,&floor,&support)) continue;
        rdVector3 below=sample; below.z=b->pos.z;
        if (Bot_SectorAt(&below,b->sector)!=b->sector ||
            !Bot_Clear(NULL,a->sector,sample,below,0,1)) return 0;
    }
    return 1;
}

#include "AI/jkBotWaterExit.inc"


static int Bot_NodeSubmerged(BotNode *n)
{
    if (n->sector->flags&SITH_SECTOR_UNDERWATER) return 1;
    SithThing *self=sithPlayer_g_pLocalPlayerThing;
    flex_t radius=self && self->moveSize>0 ? self->moveSize : 0.065f;
    rdVector3 surface;
    if (Bot_WaterSurface(n,radius,&surface) && surface.z>n->pos.z+0.02f) return 1;
    /* Waterline node in a dry-flag shaft: the surface is just below. */
    rdVector3 down={0,0,-1};
    sithCollision_SearchForCollisions(n->sector,NULL,&n->pos,&down,0.20f,0,RAYCAST_1);
    SithCollision *hit; int found=0;
    while ((hit=sithCollision_PopStack())) {
        if (hit->type&SITHCOLLISION_WORLD) break;
        if ((hit->type&SITHCOLLISION_ADJOINCROSS) && hit->surface && hit->surface->pAdjoin &&
            (hit->surface->pAdjoin->sector->flags&SITH_SECTOR_UNDERWATER)) { found=1; break; }
    }
    sithCollision_DecreaseStackLevel();
    return found;
}

static int Bot_EdgeMode(int from, int to)
{
    BotNode *a=&bot.nodes[from], *b=&bot.nodes[to];
    rdVector3 delta=Bot_Sub(b->pos,a->pos);
    flex_t length=Bot_Len(delta);
    if ((a->sector->flags|b->sector->flags)&SITH_SECTOR_UNDERWATER) {
        /* A submerged node in an unflagged shaft sector is a swim waypoint,
           not a bank: classify by submersion so shaft exits can form. */
        if (Bot_NodeSubmerged(a) && Bot_NodeSubmerged(b)) {
            if (length>=2.5f || fabsf(delta.z)>=1.2f) return -1;
            SithThing *self=sithPlayer_g_pLocalPlayerThing;
            flex_t radius=self && self->moveSize>0 ? self->moveSize : 0.065f;
            return Bot_WaterClear(a->sector,a->pos,b->pos,radius) ? BOT_ROUTE_SWIM : -1;
        }
        /* Evaluate the checked descent or bank jump before considering a
           direct movement edge across a nearly level shoreline. */
        if ((a->sector->flags & b->sector->flags & SITH_SECTOR_UNDERWATER)!=0) {
            if (length>=2.5f || fabsf(delta.z)>=1.2f) return -1;
            SithThing *self=sithPlayer_g_pLocalPlayerThing;
            flex_t radius=self && self->moveSize>0 ? self->moveSize : 0.065f;
            return Bot_WaterClear(a->sector,a->pos,b->pos,radius) ? BOT_ROUTE_SWIM : -1;
        }
        if (!(a->sector->flags&SITH_SECTOR_UNDERWATER))
            return Bot_WaterEntry(a,b) ? BOT_ROUTE_WATER_ENTRY : -1;
        rdVector3 launch; flex_t flight;
        if (Bot_WaterExitArc(a,b,&launch,&flight)) return BOT_ROUTE_WATER_EXIT;
        SithThing *self=sithPlayer_g_pLocalPlayerThing;
        flex_t radius=self && self->moveSize>0 ? self->moveSize : 0.065f;
        /* Longer nearly-level shores need another submerged waypoint. The
           unsupported surface-stroke approach is bounded to 1.2 map units. */
        if (Bot_Horizontal(delta)>1.2f || fabsf(delta.z)>=1.2f ||
            !Bot_WaterClear(a->sector,a->pos,b->pos,radius)) return -1;
        rdVector3 surface,floor; SithSector *support;
        if (!Bot_WaterSurface(a,radius,&surface) ||
            !Bot_Floor(b->pos,b->sector,BOT_FOOT_HEIGHT+0.04f,&floor,&support) ||
            support!=b->sector || fabsf(floor.z-b->pos.z)>0.025f ||
            fabsf(floor.z-BOT_FOOT_HEIGHT-surface.z)>0.035f) return -1;
        surface.z+=radius;
        if (Bot_SectorAt(&surface,a->sector)!=b->sector ||
            !Bot_WaterClear(b->sector,surface,b->pos,radius)) return -1;
        return BOT_ROUTE_SWIM;
    }
    if (nav.liftForNode[from] || nav.liftForNode[to]) {
        if (nav.liftForNode[from] && nav.liftForNode[from]==nav.liftForNode[to]) return BOT_ROUTE_LIFT;
        flex_t maxLiftSpan=Main_bMotsCompat ? 1.05f : 0.6f;
        flex_t maxLiftDz=Main_bMotsCompat ? 0.22f : 0.16f;
        if (length<maxLiftSpan && fabsf(delta.z)<maxLiftDz && Bot_Clear(NULL,a->sector,a->pos,b->pos,0.045f,1))
            return BOT_ROUTE_LIFT;
        /* A diagonal moving transporter (e.g. trooptran) can span over 0.5 units
           from origin to edge and clear a small rooftop lip with a hop. */
        if (!nav.liftForNode[from] || !nav.liftForNode[to]) {
            int endpoint=nav.liftForNode[from] ? from : to;
            const BotLift *lift=&nav.lifts[nav.liftForNode[endpoint]-1];
            const rdVector3 p=bot.nodes[lift->node[0]].pos, q=bot.nodes[lift->node[1]].pos;
            if (Bot_Horizontal(Bot_Sub(p,q))>0.25f && Bot_Horizontal(delta)<1.45f && fabsf(delta.z)<0.35f) {
                rdVector3 ra=a->pos, rb=b->pos;
                ra.z+=0.15f; rb.z+=0.15f;
                if (Bot_Clear(NULL,a->sector,a->pos,b->pos,0.045f,1) ||
                    (Bot_Clear(NULL,a->sector,a->pos,ra,0.045f,1) &&
                     Bot_Clear(NULL,a->sector,ra,rb,0.045f,1) &&
                     Bot_Clear(NULL,b->sector,rb,b->pos,0.045f,1)))
                    return BOT_ROUTE_LIFT;
            }
        }
        /* A fixed shelf can connect to the middle of a vertical lift's
           travel. Probe the actual doorway at shelf height in both directions. */
        if (BT_ON(LIFT_HOP) && (!nav.liftForNode[from] || !nav.liftForNode[to]) && Bot_Horizontal(delta)<0.6f) {
            int endpoint=nav.liftForNode[from] ? from : to;
            const BotLift *lift=&nav.lifts[nav.liftForNode[endpoint]-1];
            const BotNode *shelf=nav.liftForNode[from] ? b : a;
            const rdVector3 p=bot.nodes[lift->node[0]].pos, q=bot.nodes[lift->node[1]].pos;
            rdVector3 over={p.x,p.y,shelf->pos.z};
            flex_t radius=sithPlayer_g_pLocalPlayerThing ? sithPlayer_g_pLocalPlayerThing->moveSize : 0.065f;
            flex_t margin=nav.liftForNode[from] ? Bot_Max(radius,0.045f) : 0.045f;
            flex_t minHopDz=Main_bMotsCompat ? 0.15f : 0.3f;
            if (nav.liftForNode[from] && lift->speed>8.5f &&
                Bot_CeilingHeightAt(NULL,shelf->pos,shelf->sector,0.65f)<0.55f)
                return -1;
            if (Bot_Horizontal(Bot_Sub(p,q))<0.025f && shelf->pos.z>Bot_Min(p.z,q.z)+minHopDz &&
                shelf->pos.z<Bot_Max(p.z,q.z)-minHopDz && Bot_Clear(NULL,shelf->sector,shelf->pos,over,margin,1))
                return BOT_ROUTE_LIFT;
        }
        return -1;
    }
    if (!nav.liftForNode[to] && Bot_InLiftPit(b->pos)) return -1;
    if (!(b->sector->flags&SITH_SECTOR_UNDERWATER) &&
        Bot_CeilingHeightAt(NULL,b->pos,b->sector,0.32f)<0.215f &&
        Bot_CeilingHeightAt(NULL,a->pos,a->sector,0.32f)>=0.215f)
        return -1;
    int drop=0;
    if (Bot_Walkable(a,b,&drop)) return drop ? BOT_ROUTE_DROP : BOT_ROUTE_WALK;
    flex_t duration;
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive() && delta.z<-0.18f && Bot_SbxDropArcClear(a,b,&duration))
        return BOT_ROUTE_DROP;
#endif
    if (Bot_Jumpable(a,b,&duration)) return BOT_ROUTE_JUMP;
    { static const flex_t hopFrac[]={0.3f,0.4f,0.5f,0.6f,0.7f,0.8f,0.85f,0.9f,0.95f};
      for (unsigned hi=0;hi<sizeof(hopFrac)/sizeof(hopFrac[0]);hi++)
          if (Bot_ArcClear(a,b,nav.jumpVelocity*hopFrac[hi],0.9f,0.32f,0,&duration)) return BOT_ROUTE_JUMP; }
    if (Bot_ForceJumpable(a,b,&duration)) return BOT_ROUTE_FORCEJUMP;
    return -1;
}

static int Bot_RunJumpUsable(SithThing *self,int from,int to);

static void Bot_AddEdge(int from, int to, int mode)
{
    BotNode *node=&bot.nodes[from];
    /* Running jumps and force-field gates may take the reserved slots. */
    if (node->nEdges>=(mode==BOT_ROUTE_RUNJUMP || mode==BOT_ROUTE_GATE ? BOT_EDGES : BOT_PLAIN_EDGES)) return;
    for (int i=0;i<node->nEdges;i++) if (node->edges[i].to==to) return;
    /* Only a gate leg goes through a force field. */
    if (mode!=BOT_ROUTE_GATE && Bot_FieldBlocks(from,to)) return;
    BotEdge *edge=&node->edges[node->nEdges++];
    edge->to=to; edge->drop=mode;
    /* Ballistic arcs and moving lifts can clear a door above its aperture.
       Classify straight walking legs from their actual geometry. */
    edge->c3Doors=mode==BOT_ROUTE_WALK ? Bot_C3CrossingMask(node->pos,bot.nodes[to].pos) : 0;
    flex_t liftPenalty=(nav.liftForNode[from] && nav.liftForNode[from]==nav.liftForNode[to]) ? 1.35f : 0.15f;
    flex_t dropPenalty=0.9f;
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) dropPenalty=0.6f;
#endif
    edge->cost=Bot_Distance(node->pos,bot.nodes[to].pos)+
        (mode==BOT_ROUTE_DROP ? dropPenalty : mode==BOT_ROUTE_JUMP ? 1.1f : mode==BOT_ROUTE_SWIM ? 0.0f : (mode==BOT_ROUTE_WATER_ENTRY || mode==BOT_ROUTE_WATER_EXIT) ? 2.0f :
         mode==BOT_ROUTE_LIFT ? liftPenalty : mode==BOT_ROUTE_FORCEJUMP ? 3.0f : mode==BOT_ROUTE_RUNJUMP ? 1.0f : 0.0f);
    bot.graphEdges++;
}

static void Bot_NavCoverage(SithThing *self);



static int Bot_WalkDbg(BotNode *a, BotNode *b)
{
    rdVector3 delta=Bot_Sub(b->pos,a->pos);
    flex_t length=Bot_Horizontal(delta), previousZ=a->pos.z;
    SithSector *hint=a->sector;
    int dropping=(delta.z < -BOT_STEP_UP);
    if (length>3.5f) return 1;
    if (length<0.025f) return 2;
    if (delta.z>BOT_STEP_UP) return 3;
    if (delta.z < -BOT_MAX_DROP) return 4;
    rdVector3 sweepA=a->pos, sweepB=b->pos;
    if (dropping) sweepB.z=sweepA.z;
    if (!Bot_Clear(NULL,a->sector,sweepA,sweepB,0.058f,1)) {
        rdVector3 raisedA=sweepA, raisedB=sweepB;
        raisedA.z+=0.065f; raisedB.z+=0.065f;
        if (!Bot_Clear(NULL,a->sector,a->pos,raisedA,0.058f,1)) return 6;
        if (!Bot_Clear(NULL,b->sector,b->pos,raisedB,0.058f,1)) return 7;
        if (!Bot_Clear(NULL,a->sector,raisedA,raisedB,0.058f,1)) return 8;
        sweepA=raisedA; sweepB=raisedB;
    }
    int steps=(int)ceilf(length/0.22f);
    for (int i=1;i<=steps;i++) {
        rdVector3 p=Bot_Mix(a->pos,b->pos,(flex_t)i/(flex_t)steps), floor;
        p.z=Bot_Max(previousZ,p.z)+0.02f;
        SithSector *floorSector;
        if (!Bot_Floor(p,hint,dropping ? BOT_MAX_DROP+0.3f : 0.52f,&floor,&floorSector)) return 100+i;
        if (floor.z-previousZ>BOT_STEP_UP) return 200+i;
        if (previousZ-floor.z>BOT_MAX_DROP) return 300+i;
        previousZ=floor.z; hint=floorSector;
    }
    if (fabsf(previousZ-b->pos.z)>0.2f) return 12;
    if (!Bot_PortalGroundClear(a->sector,sweepA,sweepB)) return 13;
    return 0;
}

static void Bot_DumpCanalGraph(void)
{
    if (!Bot_DiagLog()) return;
    static const int sectors[]={0,1,3,7,11,15,84,88,91,471,504,530,531,616,617,527,528,529,791,703};
    for (unsigned s=0;s<sizeof(sectors)/sizeof(sectors[0]);s++) {
        int count=0;
        for (int i=0;i<bot.nNodes;i++) if (bot.nodes[i].sector && (int)bot.nodes[i].sector->id==sectors[s]) count++;
        fprintf(stderr,"BOT_GRAPH_DUMP sector=%d nodes=%d\n",sectors[s],count);
        for (int i=0;i<bot.nNodes;i++) {
            BotNode *n=&bot.nodes[i];
            if (!n->sector || (int)n->sector->id!=sectors[s]) continue;
            fprintf(stderr,"BOT_GRAPH_DUMP node=%d sector=%d pos=%.2f,%.2f,%.2f item=%d edges=%d\n",i,sectors[s],(double)n->pos.x,(double)n->pos.y,(double)n->pos.z,n->item,n->nEdges);
            for (int k=0;k<n->nEdges;k++) {
                BotEdge *e=&n->edges[k];
                int toSector=bot.nodes[e->to].sector ? (int)bot.nodes[e->to].sector->id : -1;
                fprintf(stderr,"BOT_GRAPH_DUMP edge from=%d to=%d to_sector=%d mode=%d cost=%.2f doors=%u\n",i,e->to,toSector,(int)e->drop,(double)e->cost,(unsigned)e->c3Doors);
            }
        }
    }
    static const int path[]={84,1,7,11,15,616,617,531,530,528,529,527,791,703,700};
    static const int pairs[][2]={{15,616},{616,15},{616,617},{617,616},{15,617},{617,15},{11,15},{15,11},{7,11},{11,7},{9,15},{15,9},{0,471},{471,504},{84,1},{1,7},{529,527},{527,791},{791,703},{703,700},{617,618},{617,619},{64,15},{62,64},{156,157},{408,158},{0,155},{0,157},{0,158},{155,413}};
    for (unsigned p=0;p<sizeof(pairs)/sizeof(pairs[0]);p++) {
        int bf=-1,bt=-1,bm=-2,br=-2; flex_t bd=1e20f;
        for (int i=0;i<bot.nNodes;i++) { if (!bot.nodes[i].sector || (int)bot.nodes[i].sector->id!=pairs[p][0]) continue;
            for (int j=0;j<bot.nNodes;j++) { if (!bot.nodes[j].sector || (int)bot.nodes[j].sector->id!=pairs[p][1]) continue;
                flex_t d=Bot_Distance(bot.nodes[i].pos,bot.nodes[j].pos); if (d<bd) { bd=d; bf=i; bt=j; } } }
        if (bf>=0) { bm=Bot_EdgeMode(bf,bt); br=Bot_EdgeMode(bt,bf); }
        fprintf(stderr,"BOT_GRAPH_DUMP pair %d->%d nearest=%.2f from=%d to=%d mode=%d rev=%d walkdbg=%d walkdbgr=%d liftfrom=%d liftto=%d frompos=%.2f,%.2f,%.2f topos=%.2f,%.2f,%.2f\n",pairs[p][0],pairs[p][1],(double)bd,bf,bt,bm,br,bf>=0?Bot_WalkDbg(&bot.nodes[bf],&bot.nodes[bt]):-9,bf>=0?Bot_WalkDbg(&bot.nodes[bt],&bot.nodes[bf]):-9,bf>=0?nav.liftForNode[bf]:-9,bt>=0?nav.liftForNode[bt]:-9,bf>=0?(double)bot.nodes[bf].pos.x:0,bf>=0?(double)bot.nodes[bf].pos.y:0,bf>=0?(double)bot.nodes[bf].pos.z:0,bt>=0?(double)bot.nodes[bt].pos.x:0,bt>=0?(double)bot.nodes[bt].pos.y:0,bt>=0?(double)bot.nodes[bt].pos.z:0);
    }
    for (int li=0;li<nav.liftCount;li++) { BotLift *L=&nav.lifts[li];
        fprintf(stderr,"BOT_GRAPH_DUMP lift idx=%d thing=%d top=%.3f n0=%d sec0=%d pos0=%.2f,%.2f,%.2f n1=%d sec1=%d pos1=%.2f,%.2f,%.2f buttons=%d\n",li,L->thing,(double)L->top,L->node[0],bot.nodes[L->node[0]].sector?(int)bot.nodes[L->node[0]].sector->id:-1,(double)bot.nodes[L->node[0]].pos.x,(double)bot.nodes[L->node[0]].pos.y,(double)bot.nodes[L->node[0]].pos.z,L->node[1],bot.nodes[L->node[1]].sector?(int)bot.nodes[L->node[1]].sector->id:-1,(double)bot.nodes[L->node[1]].pos.x,(double)bot.nodes[L->node[1]].pos.y,(double)bot.nodes[L->node[1]].pos.z,L->buttons); }
    for (unsigned p=0;p+1<sizeof(path)/sizeof(path[0]);p++) {
        int bestFrom=-1,bestTo=-1,bestMode=-2; flex_t bestDist=1e20f;
        for (int i=0;i<bot.nNodes;i++) {
            if (!bot.nodes[i].sector || (int)bot.nodes[i].sector->id!=path[p]) continue;
            for (int j=0;j<bot.nNodes;j++) {
                if (!bot.nodes[j].sector || (int)bot.nodes[j].sector->id!=path[p+1]) continue;
                flex_t d=Bot_Distance(bot.nodes[i].pos,bot.nodes[j].pos);
                if (d<bestDist) { bestDist=d; bestFrom=i; bestTo=j; }
            }
        }
        if (bestFrom>=0) bestMode=Bot_EdgeMode(bestFrom,bestTo);
        fprintf(stderr,"BOT_GRAPH_DUMP link %d->%d nearest=%.2f from=%d to=%d edgemode=%d\n",path[p],path[p+1],(double)bestDist,bestFrom,bestTo,bestMode);
    }
    fflush(stderr);
}

static void Bot_AddPriorityEdge(int from, int to, int mode)
{
    if (from<0 || from>=bot.nNodes || to<0 || to>=bot.nNodes || from==to) return;
    BotNode *node=&bot.nodes[from];
    for (int i=0;i<node->nEdges;i++) if (node->edges[i].to==to) return;
    if (mode!=BOT_ROUTE_GATE && Bot_FieldBlocks(from,to)) return;
    int slot=node->nEdges;
    if (slot>=BOT_EDGES) {
        int worst=-1; flex_t worstCost=-1.0f;
        for (int i=0;i<node->nEdges;i++) {
            if (node->edges[i].drop==BOT_ROUTE_WALK && node->edges[i].cost>worstCost) {
                worstCost=node->edges[i].cost; worst=i;
            }
        }
        if (worst<0) return;
        slot=worst;
    } else {
        node->nEdges++;
        bot.graphEdges++;
    }
    BotEdge *edge=&node->edges[slot];
    edge->to=to; edge->drop=mode;
    edge->c3Doors=mode==BOT_ROUTE_WALK ? Bot_C3CrossingMask(node->pos,bot.nodes[to].pos) : 0;
    edge->cost=Bot_Distance(node->pos,bot.nodes[to].pos)+(mode==BOT_ROUTE_DROP ? 1.2f : 0.0f);
}

static int Bot_IsChuteMouthNode(int nodeIdx)
{
    if (nodeIdx<0) return 0;
    for (int i=0;i<nav.chuteCount;i++)
        if (nav.chuteMouth[i]==nodeIdx) return 1;
    return 0;
}

static void Bot_InjectSlideChuteEdges(void)
{
    nav.chuteCount=0;
    if (!bot.world || !bot.world->surfaces) return;
    for (int si=0;si<bot.world->numSurfaces && bot.nNodes+2<BOT_NODES;si++) {
        SithSurface *open=&bot.world->surfaces[si];
        if (!open->pSector || !open->pAdjoin ||
            !(open->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) ||
            (open->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) ||
            !Bot_SectorSafe(open->pSector) || (open->pSector->flags&SITH_SECTOR_UNDERWATER) ||
            !Bot_SectorSafe(open->pAdjoin->sector) || (open->pAdjoin->sector->flags&SITH_SECTOR_UNDERWATER))
            continue;
        if (open->surfaceInfo.face.normal.z<=0.7f) continue;
        rdVector3 openCenter;
        if (!Bot_FaceCenter(open,&openCenter)) continue;
        int upperNode=-1; flex_t bestUpper=1e20f;
        for (int u=0;u<bot.nNodes;u++) {
            BotNode *un=&bot.nodes[u];
            if (nav.liftForNode[u] || !un->sector || (un->sector->flags&SITH_SECTOR_UNDERWATER)) continue;
            if (fabsf(un->pos.z-(openCenter.z+BOT_FOOT_HEIGHT))>0.16f) continue;
            flex_t hd=Bot_Horizontal(Bot_Sub(un->pos,openCenter));
            if (hd>0.85f || hd<0.05f) continue;
            if (un->sector!=open->pSector) {
                SithSurfaceAdjoin *adj=un->sector->adjoins;
                while (adj && (adj->sector!=open->pSector || !(adj->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) ||
                               (adj->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY))) adj=adj->next;
                if (!adj) continue;
            }
            if (hd<bestUpper) { bestUpper=hd; upperNode=u; }
        }
        if (upperNode<0) continue;
        static const flex_t fracs[4]={1.00f,0.90f,0.75f,0.60f};
        int injected=0;
        for (int fi=0;fi<4 && !injected;fi++) {
            rdVector3 targetMouth={openCenter.x,openCenter.y,bot.nodes[upperNode].pos.z};
            rdVector3 mouthPos=Bot_Mix(bot.nodes[upperNode].pos,targetMouth,fracs[fi]);
            if (Bot_Horizontal(Bot_Sub(bot.nodes[upperNode].pos,mouthPos))<0.04f) continue;
            if (!Bot_Clear(NULL,bot.nodes[upperNode].sector,bot.nodes[upperNode].pos,mouthPos,0.045f,1))
                continue;
            rdVector3 belowOpen={mouthPos.x,mouthPos.y,openCenter.z-0.03f};
            if (Bot_SectorAt(&belowOpen,open->pAdjoin->sector)!=open->pAdjoin->sector) continue;
            rdVector3 down={0,0,-1};
            SithSurface *slide=NULL; flex_t hitDist=0.0f; int lethalCross=0;
            sithCollision_SearchForCollisions(open->pAdjoin->sector,NULL,&belowOpen,&down,2.6f,0.0f,
                RAYCAST_200|RAYCAST_800|RAYCAST_2000);
            SithCollision *hit;
            while ((hit=sithCollision_PopStack())!=NULL) {
                if ((hit->type&SITHCOLLISION_ADJOINCROSS) && hit->surface && hit->surface->pAdjoin) {
                    SithSector *to=hit->surface->pAdjoin->sector;
                    if (to && (to->flags&(SITH_SECTOR_FALLDEATH|SITH_SECTOR_UNDERWATER))) { lethalCross=1; break; }
                    continue;
                }
                if (hit->type&SITHCOLLISION_WORLD) {
                    slide=hit->surface; hitDist=hit->distance;
                    break;
                }
            }
            sithCollision_DecreaseStackLevel();
            if (lethalCross || !slide || hitDist>BOT_MAX_DROP ||
                (slide->flags&(SITH_SURFACE_WATER|SITH_SURFACE_VERYDEEPWATER))) continue;
            rdVector3 sn=slide->surfaceInfo.face.normal;
            flex_t nh=Bot_Horizontal(sn);
            if (sn.z<0.20f || sn.z>=0.65f || nh<=0.65f) continue;
            rdFace *sf=&slide->surfaceInfo.face;
            if (!sf->numVertices || !sf->vertexPosIdx) continue;
            flex_t slideMinZ=1e20f, slideMaxZ=-1e20f;
            for (unsigned int vi=0;vi<sf->numVertices;vi++) {
                int vIdx=sf->vertexPosIdx[vi];
                if (vIdx<0 || vIdx>=bot.world->numVertices) continue;
                flex_t vz=bot.world->aVertices[vIdx].z;
                if (vz<slideMinZ) slideMinZ=vz;
                if (vz>slideMaxZ) slideMaxZ=vz;
            }
            if (!isfinite(slideMinZ) || openCenter.z-slideMinZ<0.80f || slideMaxZ-slideMinZ<0.50f) continue;
            flex_t bx=0.0f, by=0.0f; int bn=0;
            for (unsigned int vi=0;vi<sf->numVertices;vi++) {
                int vIdx=sf->vertexPosIdx[vi];
                if (vIdx<0 || vIdx>=bot.world->numVertices) continue;
                rdVector3 v=bot.world->aVertices[vIdx];
                if (fabsf(v.z-slideMinZ)<=0.06f) { bx+=v.x; by+=v.y; bn++; }
            }
            if (!bn) continue;
            bx/=(flex_t)bn; by/=(flex_t)bn;
            flex_t dx=sn.x/nh, dy=sn.y/nh;
            static const flex_t steps[2]={0.14f,0.24f};
            for (int sti=0;sti<2 && !injected;sti++) {
                rdVector3 exitProbe={bx+dx*steps[sti],by+dy*steps[sti],slideMinZ+0.05f};
                SithSector *exitHint=Bot_SectorAt(&exitProbe,slide->pSector);
                if (!exitHint) continue;
                rdVector3 landFloor; SithSector *landSec=NULL;
                if (!Bot_Floor(exitProbe,exitHint,BOT_MAX_DROP+0.20f,&landFloor,&landSec)) continue;
                if (!Bot_SectorSafe(landSec) || (landSec->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_FALLDEATH)))
                    continue;
                if ((slideMinZ+BOT_FOOT_HEIGHT)-landFloor.z>BOT_MAX_DROP+0.03f) continue;
                int prevNodes=bot.nNodes;
                SithSector *mouthSec=Bot_SectorAt(&mouthPos,open->pSector);
                if (!mouthSec || !Bot_SectorSafe(mouthSec)) mouthSec=open->pSector;
                int mouthNode=Bot_AddRawNode(mouthPos,mouthSec,-1);
                if ((mouthNode<0 || mouthNode==upperNode ||
                     Bot_Distance(bot.nodes[mouthNode].pos,mouthPos)>0.03f) &&
                    bot.nNodes+2<BOT_NODES) {
                    mouthNode=bot.nNodes++;
                    BotNode *mn=&bot.nodes[mouthNode];
                    memset(mn,0,sizeof(*mn));
                    mn->pos=mouthPos; mn->sector=mouthSec; mn->item=-1; mn->visited=-120.0f;
                }
                int lowerNode=Bot_AddNode(landFloor,landSec,-1,3.0f);
                if (mouthNode<0 || lowerNode<0 || mouthNode==lowerNode || mouthNode==upperNode) continue;
                if (nav.chuteCount<8) nav.chuteMouth[nav.chuteCount++]=mouthNode;
                Bot_AddPriorityEdge(upperNode,mouthNode,BOT_ROUTE_DROP);
                for (int u2=0;u2<prevNodes;u2++) {
                    if (u2==upperNode || nav.liftForNode[u2] || bot.nodes[u2].sector!=open->pSector ||
                        (bot.nodes[u2].sector->flags&SITH_SECTOR_UNDERWATER)) continue;
                    if (fabsf(bot.nodes[u2].pos.z-mouthPos.z)>0.16f ||
                        Bot_Horizontal(Bot_Sub(bot.nodes[u2].pos,mouthPos))>0.65f) continue;
                    if (Bot_Clear(NULL,bot.nodes[u2].sector,bot.nodes[u2].pos,mouthPos,0.045f,1))
                        Bot_AddPriorityEdge(u2,mouthNode,BOT_ROUTE_DROP);
                }
                Bot_AddPriorityEdge(mouthNode,lowerNode,BOT_ROUTE_DROP);
                for (int j=0;j<prevNodes;j++) {
                    if (j==lowerNode || j==mouthNode) continue;
                    if (Bot_Distance(bot.nodes[lowerNode].pos,bot.nodes[j].pos)>3.0f) continue;
                    int m=Bot_EdgeMode(lowerNode,j);
                    if (m>=0) Bot_AddEdge(lowerNode,j,m);
                    int mr=Bot_EdgeMode(j,lowerNode);
                    if (mr>=0) Bot_AddEdge(j,lowerNode,mr);
                }
                fprintf(stderr,"BOT_SLIDE_CHUTE map=%s upper_sec=%u lower_sec=%u upper=%d mouth=%d lower=%d drop=%.2f\n",
                    bot.world->map_jkl_fname,open->pSector->id,landSec->id,upperNode,mouthNode,lowerNode,
                    (double)(mouthPos.z-landFloor.z));
                fflush(stderr);
                injected=1;
            }
        }
    }
}

static void Bot_BuildGraphStep(void)
{
    nav.fjBuild=1;
    /* Work is split across ticks so a large stock map continues networking.
       Reserve candidate/edge space for other sectors: dense floor samples in
       one room must not crowd out its portal connections. */
    for (int work=0;work<8 && bot.buildNode<bot.nNodes;work++,bot.buildNode++) {
        int i=bot.buildNode, candidates[BOT_CANDIDATES];
        flex_t distances[BOT_CANDIDATES];
        BotNode *a=&bot.nodes[i];
        if (a->sector && (a->sector->flags&SITH_SECTOR_UNDERWATER)) {
            rdVector3 surf;
            nav.breathable[i]=Bot_WaterSurface(a,0.065f,&surf) ? 1 : 0;
        }
        for (int k=0;k<BOT_CANDIDATES;k++) { candidates[k]=-1; distances[k]=1e20f; }
        if (nav.liftForNode[i]) {
            BotLift *lift=&nav.lifts[nav.liftForNode[i]-1];
            Bot_AddEdge(i,lift->node[0]==i ? lift->node[1] : lift->node[0],BOT_ROUTE_LIFT);
            if (BT_ON(LIFT_HOP)) for (int j=0;j<bot.nNodes;j++) {
                flex_t minHopDz=Main_bMotsCompat ? 0.15f : 0.3f;
                if ((!Main_bMotsCompat && bot.nodes[j].item<0) ||
                    fabsf(bot.nodes[j].pos.z-a->pos.z)<minHopDz ||
                    nav.liftForNode[j] || Bot_Horizontal(Bot_Sub(bot.nodes[j].pos,a->pos))>=0.6f) continue;
                if (Bot_EdgeMode(i,j)==BOT_ROUTE_LIFT) Bot_AddEdge(i,j,BOT_ROUTE_LIFT);
            }
        }
        int vertUp[3]={-1,-1,-1}, vertDown[3]={-1,-1,-1};
        flex_t vertUpD[3]={1e20f,1e20f,1e20f}, vertDownD[3]={1e20f,1e20f,1e20f};
        BotNavPhysicsProfile navProf=Bot_ActiveNavPhysicsProfile();
        flex_t maxDrop=navProf.maxSafeFall, maxRise=navProf.maxJumpRise;
        flex_t maxVertDist=3.8f, vertDownH=0.85f, vertUpH=1.20f;
#ifdef JKBOT_SBX_ACTIVE
        if (Bot_SbxActive()) {
            maxVertDist=Bot_Max(5.4f,maxDrop+1.8f);
            vertDownH=1.65f;
            vertUpH=navProf.allowMflipJumpEdge ? 1.45f : 1.20f;
        }
#endif
        for (int j=0;j<bot.nNodes;j++) {
            if (i==j) continue;
            rdVector3 d=Bot_Sub(bot.nodes[j].pos,a->pos);
            flex_t distance=Bot_Len(d);
            if (distance>maxVertDist) continue;
            if (a->sector!=bot.nodes[j].sector && !nav.liftForNode[i] && !nav.liftForNode[j]) {
                flex_t h=Bot_Horizontal(d);
                if (d.z>0.28f && d.z<=maxRise && h<=vertUpH) {
                    flex_t key=h+0.25f*d.z;
                    for (int k=0;k<3;k++) if (key<vertUpD[k]) {
                        for (int m=2;m>k;m--) { vertUp[m]=vertUp[m-1]; vertUpD[m]=vertUpD[m-1]; }
                        vertUp[k]=j; vertUpD[k]=key; break;
                    }
                } else if (d.z < -0.28f && d.z >= -(maxDrop+(Main_bMotsCompat ? 0.0f : 0.35f)) && h<=vertDownH) {
                    flex_t key=h+0.15f*(-d.z)-(bot.nodes[j].item>=0 ? 0.15f : 0.0f);
                    for (int k=0;k<3;k++) if (key<vertDownD[k]) {
                        for (int m=2;m>k;m--) { vertDown[m]=vertDown[m-1]; vertDownD[m]=vertDownD[m-1]; }
                        vertDown[k]=j; vertDownD[k]=key; break;
                    }
                }
            }
            if (distance>3.8f) continue;
            int first=a->sector==bot.nodes[j].sector ? 0 : BOT_CANDIDATES/2;
            int last=first+BOT_CANDIDATES/2;
            for (int k=first;k<last;k++) if (distance<distances[k]) {
                for (int m=last-1;m>k;m--) { candidates[m]=candidates[m-1]; distances[m]=distances[m-1]; }
                candidates[k]=j; distances[k]=distance; break;
            }
        }
        /* Evaluate reserved vertical cross-sector links first so dense same-floor
           neighbors never crowd out shaft drops (sec 155->102, sec 15->19) or
           Force Jump escapes (sec 15->0, sec 102->155, sec 19->15). */
        for (int k=0;k<3 && a->nEdges<BOT_PLAIN_EDGES;k++) {
            if (vertUp[k]>=0) {
                int mode=Bot_EdgeMode(i,vertUp[k]);
                if (mode>=0) Bot_AddEdge(i,vertUp[k],mode);
            }
            if (vertDown[k]>=0 && a->nEdges<BOT_PLAIN_EDGES) {
                int mode=Bot_EdgeMode(i,vertDown[k]);
                if (mode>=0) Bot_AddEdge(i,vertDown[k],mode);
            }
        }
        for (int rank=0;rank<BOT_CANDIDATES/2 && a->nEdges<BOT_PLAIN_EDGES;rank++) {
            for (int group=1;group>=0 && a->nEdges<BOT_PLAIN_EDGES;group--) {
                int j=candidates[rank+group*BOT_CANDIDATES/2];
                if (j<0) continue;
                int mode=Bot_EdgeMode(i,j);
                if (mode>=0) Bot_AddEdge(i,j,mode);
            }
        }
    }
    nav.fjBuild=0;
    if (!bot.graphDone && bot.buildNode==bot.nNodes) {
        bot.graphDone=1;
        Bot_InjectShaftEdges();
        Bot_InjectSlideChuteEdges();
        Bot_InjectThrustEdges();
        fprintf(stderr,"BOT_NAV_READY nodes=%d directed_edges=%d name=%s map=%s item_nodes=%d missing_item_nodes=%d truncated=%d\n",
            bot.nNodes,bot.graphEdges,bot.name,bot.world->map_jkl_fname,nav.itemNodes,nav.missingItemNodes,nav.truncated);
        if (sithPlayer_g_pLocalPlayerThing) Bot_NavCoverage(sithPlayer_g_pLocalPlayerThing);
        fflush(stderr);
        Bot_DumpCanalGraph();
    }
}

/* Read the replicated stock contents, never the fallen player's current bins.
   The two engine layouts have different capacities. Refuse a partial snapshot. */
static flex_t Bot_PackUtility(SithThing *self,SithThing *pack,int *restocksOwned)
{
    if (restocksOwned) *restocksOwned=0;
    if (bot.sabersOnly || !self->actorParams.pPlayer || !Bot_LivePack(pack) || Bot_FailedDive(pack)) return 0;
    int count=pack->itemParams.numBins;
    if (count<1 || count>(int)(sizeof(pack->itemParams.contents)/sizeof(pack->itemParams.contents[0]))) return 0;
    flex_t stock[SITHBIN_NUMBINS]={0};
    for (int i=0;i<count;i++) {
        int bin=pack->itemParams.contents[i].binIdx;
        flex_t amount=pack->itemParams.contents[i].value;
        if (bin>=1 && bin<SITHBIN_NUMBINS && isfinite(amount) && amount>0)
            stock[bin]=Bot_Min(800.0f,stock[bin]+amount);
    }
    typedef struct { int gun,ammo,shot,cap; flex_t value; } PackGunRow;
    static const PackGunRow gunsJk[]={
        {SITHBIN_BRYARPISTOL,SITHBIN_ENERGY,1,500,5},
        {SITHBIN_STORMTROOPER_RIFLE,SITHBIN_ENERGY,1,500,8},
        {SITHBIN_TUSKEN_PROD,SITHBIN_POWER,2,500,9},
        {SITHBIN_REPEATER,SITHBIN_POWER,1,500,10},
        {SITHBIN_RAIL_DETONATOR,SITHBIN_RAILCHARGES,1,30,12},
        {SITHBIN_CONCUSSION_RIFLE,SITHBIN_POWER,8,500,18}
    };
#ifdef JKBOT_MOTS_ACTIVE
    static const PackGunRow gunsMots[]={
        {JKBM_BLASTECH,JKBM_ENERGY,1,500,6},
        {JKBM_STRIFLE,JKBM_ENERGY,2,500,8},
        {JKBM_SCOPE,JKBM_ENERGY,4,500,13},
        {JKBM_CROSSBOW,JKBM_POWER,2,500,9},
        {JKBM_REPEATER,JKBM_POWER,1,500,10},
        {JKBM_RAIL,JKBM_RAILCHARGES,1,30,12},
        {JKBM_SEEKER,JKBM_SEEKRAILS,1,30,15},
        {JKBM_CARBONITE,JKBM_CARBPELLETS,1,20,14},
        {JKBM_CONC,JKBM_POWER,8,500,18}
    };
    const PackGunRow *guns=Main_bMotsCompat ? gunsMots : gunsJk;
    unsigned nGuns=Main_bMotsCompat ? (unsigned)(sizeof(gunsMots)/sizeof(gunsMots[0]))
                                    : (unsigned)(sizeof(gunsJk)/sizeof(gunsJk[0]));
#else
    const PackGunRow *guns=gunsJk;
    unsigned nGuns=(unsigned)(sizeof(gunsJk)/sizeof(gunsJk[0]));
#endif
    flex_t best=0;
    for (unsigned i=0;i<nGuns;i++) {
        int gun=guns[i].gun,ammo=guns[i].ammo;
        flex_t owned=sithInventory_GetInventory(self,gun);
        if (!sithInventory_IsInventoryAvailable(self,gun) || (owned<=0 && stock[gun]<1)) continue;
        flex_t have=sithInventory_GetInventory(self,ammo), after=Bot_Min(guns[i].cap,have+stock[ammo]);
        if (after<guns[i].shot) continue;
        if (restocksOwned && owned>0 && after>have && have<guns[i].cap*0.15f) *restocksOwned=1;
        if (owned<=0 || have<guns[i].shot) best=Bot_Max(best,guns[i].value);
        else if (after>have) {
            flex_t usable=Bot_Min(1.0f,(after-have)/(4.0f*guns[i].shot));
            best=Bot_Max(best,usable*(have<guns[i].cap*0.15f ? 5.0f : 1.0f));
        }
    }
    /* pack_deny: a heavy gun in a pack with a shot for it is worth the walk
       even to a bot that holds one: the ammunition, and nobody else arms
       himself from it. */
    int heavyPack=(stock[SITHBIN_CONCUSSION_RIFLE]>=1 && stock[SITHBIN_POWER]>=8) ||
                  (stock[SITHBIN_RAIL_DETONATOR]>=1 && stock[SITHBIN_RAILCHARGES]>=1) ||
                  (stock[SITHBIN_REPEATER]>=1 && stock[SITHBIN_POWER]>=1);
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat)
        heavyPack=(stock[JKBM_CONC]>=1 && stock[JKBM_POWER]>=8) ||
                  (stock[JKBM_SEEKER]>=1 && stock[JKBM_SEEKRAILS]>=1) ||
                  (stock[JKBM_RAIL]>=1 && stock[JKBM_RAILCHARGES]>=1) ||
                  (stock[JKBM_CARBONITE]>=1 && stock[JKBM_CARBPELLETS]>=2) ||
                  (stock[JKBM_REPEATER]>=1 && stock[JKBM_POWER]>=1);
#endif
    if (BT(PACK_DENY)>0 && heavyPack)
        best=Bot_Max(best,BT(PACK_DENY));
    return best;
}

static flex_t Bot_PackValue(SithThing *self,SithThing *pack)
{ return Bot_PackUtility(self,pack,NULL); }

static int Bot_HasWeapon(SithThing *self,int weapon);
static int Bot_UsesAmmo(SithThing *self,int bin);

/* resupply: no gun in hand has more than a few shots left. The starting
   pistol alone does not count as armed. */
static int Bot_Starved(SithThing *self)
{
    if (!BT_ON(RESUPPLY) || bot.sabersOnly || !self->actorParams.pPlayer) return 0;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) {
        return !((Bot_HasWeapon(self,JKBM_CONC) && sithInventory_GetInventory(self,JKBM_POWER)>=16) ||
                 (Bot_HasWeapon(self,JKBM_SEEKER) && sithInventory_GetInventory(self,JKBM_SEEKRAILS)>=2) ||
                 (Bot_HasWeapon(self,JKBM_RAIL) && sithInventory_GetInventory(self,JKBM_RAILCHARGES)>=2) ||
                 (Bot_HasWeapon(self,JKBM_SCOPE) && sithInventory_GetInventory(self,JKBM_ENERGY)>=16) ||
                 (Bot_HasWeapon(self,JKBM_CARBONITE) && sithInventory_GetInventory(self,JKBM_CARBPELLETS)>=4) ||
                 (Bot_HasWeapon(self,JKBM_REPEATER) && sithInventory_GetInventory(self,JKBM_POWER)>=20) ||
                 (Bot_HasWeapon(self,JKBM_CROSSBOW) && sithInventory_GetInventory(self,JKBM_POWER)>=10) ||
                 (Bot_HasWeapon(self,JKBM_STRIFLE) && sithInventory_GetInventory(self,JKBM_ENERGY)>=20));
    }
#endif
    return !((Bot_HasWeapon(self,SITHBIN_CONCUSSION_RIFLE) && sithInventory_GetInventory(self,SITHBIN_POWER)>=16) ||
             (Bot_HasWeapon(self,SITHBIN_RAIL_DETONATOR) && sithInventory_GetInventory(self,SITHBIN_RAILCHARGES)>=2) ||
             (Bot_HasWeapon(self,SITHBIN_REPEATER) && sithInventory_GetInventory(self,SITHBIN_POWER)>=20) ||
             (Bot_HasWeapon(self,SITHBIN_TUSKEN_PROD) && sithInventory_GetInventory(self,SITHBIN_POWER)>=10) ||
             (Bot_HasWeapon(self,SITHBIN_STORMTROOPER_RIFLE) && sithInventory_GetInventory(self,SITHBIN_ENERGY)>=20));
}

/* What a gun pickup is worth: a missing gun, or a refill for one held. */
static flex_t Bot_GunPickupValue(SithThing *self,BotPickupKind pickup,flex_t availability)
{
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) return 0;
#endif
    int isSaber=pickup.bin==SITHBIN_LIGHTSABER;
    int isStarter=pickup.bin==SITHBIN_BRYARPISTOL;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) {
        isSaber=(pickup.bin==JKBM_SABER);
        isStarter=(pickup.bin==JKBM_BRYAR || pickup.bin==JKBM_BLASTECH);
        if (pickup.bin==JKBM_SCOPE && sithInventory_GetInventory(self,JKBM_STRIFLE)<=0) return 1.5f;
    }
#endif
    if (bot.sabersOnly && !isSaber) return 0;
    flex_t value=0, quantity=sithInventory_GetInventory(self,pickup.bin);
    if (!sithInventory_IsInventoryAvailable(self,pickup.bin) || quantity<=0) {
        value=BT(VALUE_WEAPON);
        /* Heuristic for active gun pickups while healthy. Critical health and
           predicted respawns retain the ordinary acquisition value. */
        if (bot.elite && availability==1.0f && self->actorParams.health>=40) {
            if (pickup.bin==SITHBIN_CONCUSSION_RIFLE) value=BT(VALUE_CONC);
            else if (pickup.bin==SITHBIN_RAIL_DETONATOR) value=BT(VALUE_RAIL);
            else if (pickup.bin==SITHBIN_REPEATER) value=BT(VALUE_REPEATER);
#ifdef JKBOT_MOTS_ACTIVE
            else if (Main_bMotsCompat) {
                int pers=Bot_MotsSelfPersonality(self);
                if (pickup.bin==JKBM_CONC) value=BT(VALUE_CONC);
                else if (pickup.bin==JKBM_SEEKER) value=BT(VALUE_CONC);
                else if (pickup.bin==JKBM_RAIL) value=BT(VALUE_RAIL);
                else if (pickup.bin==JKBM_SCOPE) value=(pers==JKBM_PERS_SCOUT) ? BT(VALUE_CONC)+2.0f : BT(VALUE_RAIL);
                else if (pickup.bin==JKBM_CARBONITE) value=(pers==JKBM_PERS_BOUNTY) ? BT(VALUE_CONC) : BT(VALUE_REPEATER)+2.0f;
                else if (pickup.bin==JKBM_REPEATER) value=BT(VALUE_REPEATER);
            }
#endif
        }
    } else if (pickup.ammo) {
        flex_t ammo=sithInventory_GetInventory(self,pickup.ammo);
        if (ammo<pickup.cap) value=ammo<pickup.cap*0.15f ? 4.0f : 0.8f;
    }
    if (value>0 && !isStarter && !isSaber && Bot_Starved(self))
        value+=4.0f;
    return value;
}

/* High-value pickups worth pre-routing toward 4s before deterministic respawn. */
static int Bot_IsHighValueRespawn(BotPickupKind pickup)
{
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive() && (pickup.kind==BOT_ITEM_WEAPON || pickup.kind==BOT_ITEM_SUPERSHIELD)) return 0;
#endif
    if (pickup.kind==BOT_ITEM_WEAPON &&
        (pickup.bin==SITHBIN_CONCUSSION_RIFLE || pickup.bin==SITHBIN_RAIL_DETONATOR)) return 1;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat && pickup.kind==BOT_ITEM_WEAPON &&
        (pickup.bin==JKBM_CONC || pickup.bin==JKBM_SEEKER || pickup.bin==JKBM_RAIL ||
         pickup.bin==JKBM_SCOPE || pickup.bin==JKBM_CARBONITE)) return 1;
#endif
    return pickup.kind==BOT_ITEM_SUPERSHIELD || pickup.kind==BOT_ITEM_DAMAGE ||
        (pickup.kind==BOT_ITEM_SHIELD && pickup.ammo) ||
        pickup.kind==BOT_ITEM_REVIVE || pickup.kind==BOT_ITEM_BACTA ||
        pickup.kind==BOT_ITEM_LIGHT || pickup.kind==BOT_ITEM_DARK;
}

/* Estimate seconds until a locally observed disabled static item respawns.
   Uses static JKL secRespawnInterval (scaled by stock respawnFactor for >2 players)
   or observed vanish->respawn cycle duration. Returns 1e9 if unknown/not timing. */
static flex_t Bot_ItemRespawnETA(int itemIndex)
{
    if (itemIndex<0 || itemIndex>=BOT_NODES || itemIndex>=Bot_ThingCount()) return 1e9f;
    SithThing *item=&bot.world->aThings[itemIndex];
    if (item->type!=SITH_THING_ITEM || !(item->flags&SITH_TF_DISABLED) ||
        (item->flags&SITH_TF_DESTROYED) || !nav.unavailable[itemIndex]) return 1e9f;
    flex_t interval=nav.itemObservedRespawn[itemIndex];
    if (!(interval>1.0f)) {
        interval=item->itemParams.secRespawnInterval;
        if (interval>0.0f && item->itemParams.respawnFactor>0.1f &&
            item->itemParams.respawnFactor<1.0f && sithNet_isMulti) {
            int nPlayers=0;
            for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++)
                if ((jkPlayer_playerInfos[i].flags&1) && jkPlayer_playerInfos[i].playerNetId) nPlayers++;
            for (int k=2;k<nPlayers;k++) interval*=item->itemParams.respawnFactor;
        }
    }
    if (!(interval>1.0f)) {
        BotPickupKind pk=Bot_PickupType(item);
        if (!Bot_IsHighValueRespawn(pk)) return 1e9f;
        interval=(pk.kind==BOT_ITEM_WEAPON) ? 25.0f : 30.0f;
    }
    return interval-(bot.now-nav.unavailableAt[itemIndex]);
}

/* Observe item vanish/respawn transitions every tick for accurate map timing. */
static void Bot_TrackItemRespawns(SithThing *self)
{
    if (!bot.world || !bot.world->aThings) return;
    int count=Bot_ThingCount();
    if (count>BOT_NODES) count=BOT_NODES;
    for (int i=0;i<count;i++) {
        SithThing *item=&bot.world->aThings[i];
        if (item->type!=SITH_THING_ITEM || (item->flags&SITH_TF_DESTROYED) ||
            (item->itemParams.flags&SITH_ITEM_BACKPACK) || Bot_LooseWeapon(item)) continue;
        if (nav.itemGuid[i] && item->guid!=nav.itemGuid[i]) continue;
        int dis=(item->flags&SITH_TF_DISABLED)!=0;
        if (dis && !nav.itemPrevDisabled[i]) {
            nav.unavailable[i]=1;
            nav.unavailableAt[i]=bot.now;
        } else if (!dis && nav.itemPrevDisabled[i]) {
            if (nav.unavailable[i]) {
                flex_t obs=bot.now-nav.unavailableAt[i];
                if (obs>=8.0f && obs<=65.0f) nav.itemObservedRespawn[i]=obs;
            }
            nav.unavailable[i]=0;
            /* High-value pickup just popped in nearby: allow immediate Force-Pull! */
            if (self && bot.forceEnabled && Bot_IsHighValueRespawn(Bot_PickupType(item)) &&
                Bot_Distance(self->position,item->position)<=3.0f) {
                bot.nextItemPull=0;
            }
        }
        nav.itemPrevDisabled[i]=(unsigned char)dis;
    }
}

/* A loose gun has no level identity to check; value it where it lies. */
static flex_t Bot_LooseValue(SithThing *self,SithThing *item)
{
    if (!Bot_LooseWeapon(item) || Bot_FailedDive(item)) return 0;
    flex_t v=Bot_GunPickupValue(self,Bot_PickupType(item),1.0f);
    if (v>0 && (bot.now<bot.disarmStealUntil || bot.now<bot.disarmedUntil)) v+=12.0f;
    return v;
}

static int Bot_EquipmentMode(void);

static flex_t Bot_ItemValue(SithThing *self, int itemIndex)
{
    if (itemIndex<0 || itemIndex>=Bot_ThingCount()) return 0;
    SithThing *item=&bot.world->aThings[itemIndex];
    if (item->type!=SITH_THING_ITEM || (item->flags&SITH_TF_DESTROYED) || Bot_FailedDive(item)) return 0;
    if (Bot_SectorIsSealedThrustCap(item->sector,NULL)) return 0;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat &&
        (Bot_InLiftPit(item->position) ||
         (item->sector && (item->sector->flags&SITH_SECTOR_USETHRUST) && item->sector->thrust.z>0.5f) ||
         (item->sector && !(item->sector->flags&SITH_SECTOR_UNDERWATER) &&
          (Bot_InRecessedRibPocket(item->position,item->sector,NULL) ||
           Bot_MotsSuspendedAbyssStrut(item->position,item->sector)))))
        return 0;
#endif
    if (itemIndex<BOT_NODES && nav.itemGuid[itemIndex] && item->guid!=nav.itemGuid[itemIndex]) return 0;
    BotPickupKind pickup=Bot_PickupType(item);
    flex_t availability=1.0f;
    if (item->flags&SITH_TF_DISABLED) {
        if (itemIndex>=BOT_NODES || item->itemParams.secRespawnInterval<=0) return 0;
        if (!nav.unavailable[itemIndex]) {
            nav.unavailable[itemIndex]=1; nav.unavailableAt[itemIndex]=bot.now;
            nav.itemPrevDisabled[itemIndex]=1;
        }
        /* Respawn is only an estimate from a locally observed disappearance.
           Never camp on an absent item; a near-respawn waypoint gets a small
           bonus, while active pickups always retain their full need score. */
        flex_t remaining=Bot_ItemRespawnETA(itemIndex);
        if (remaining>4.0f || remaining < -3.0f) return 0;
        availability=0.12f;
    } else if (itemIndex<BOT_NODES) nav.unavailable[itemIndex]=0;
    flex_t value=0;
    flex_t quantity=pickup.bin ? sithInventory_GetInventory(self,pickup.bin) : 0;
    switch (pickup.kind) {
        case BOT_ITEM_WEAPON:
            value=Bot_GunPickupValue(self,pickup,availability);
#ifdef JKBOT_MOTS_ACTIVE
            if (Main_bMotsCompat && !bot.sabersOnly && value>0 && !Bot_MotsHasHeavierGun(self) &&
                pickup.bin!=JKBM_SABER && pickup.bin!=JKBM_BRYAR && self->actorParams.health>=45.0f)
                value*=1.6f;
#endif
            break;
        case BOT_ITEM_AMMO:
            /* Hand-thrown charges and placed mines require trajectory/site
               planning not implemented by the combat driver. Do not spend
               routes collecting ammunition the bot will never select. */
            /* thermals: a few to throw where guns serve badly. */
            if (pickup.bin==SITHBIN_THERMAL_DETONATOR
#ifdef JKBOT_MOTS_ACTIVE
                || (Main_bMotsCompat && pickup.bin==JKBM_THERMAL)
#endif
            ) {
                if (BT_ON(THERMALS) && !bot.sabersOnly && quantity<4) value=quantity<1 ? 2.0f : 0.8f;
                break;
            }
#ifdef JKBOT_MOTS_ACTIVE
            if (Main_bMotsCompat && pickup.bin==JKBM_BATTERY) {
                if (!bot.sabersOnly && quantity<150.0f)
                    value=(sithInventory_GetInventory(self,JKBM_GOGGLES)>0 && quantity<50.0f) ? 2.5f : 0.6f;
                break;
            }
            if (Main_bMotsCompat && pickup.bin==JKBM_FLASH) {
                if (!bot.sabersOnly && quantity<6) value=quantity<1 ? 3.5f : 1.2f;
                break;
            }
#endif
            /* mines: a few charges to lay on item spots just taken. */
            if (pickup.bin==SITHBIN_SEQUENCER_CHARGE
#ifdef JKBOT_MOTS_ACTIVE
                || (Main_bMotsCompat && pickup.bin==JKBM_SEQCHARGE)
#endif
            ) {
                if ((BT_ON(MINES)
#ifdef JKBOT_MOTS_ACTIVE
                     || (Main_bMotsCompat && Bot_MotsSelfPersonality(self)==JKBM_PERS_SCOUT)
#endif
                    ) && !bot.sabersOnly && quantity<6) value=quantity<1 ? 2.8f : 1.1f;
                break;
            }
            if (!bot.sabersOnly && quantity<pickup.cap)
                value=quantity<pickup.cap*0.15f ? 5.0f : quantity<pickup.cap*0.5f ? 2.2f : 0.4f;
#ifdef JKBOT_MOTS_ACTIVE
            if (Main_bMotsCompat && !bot.sabersOnly && quantity<pickup.cap) {
                if (pickup.bin==JKBM_SEEKRAILS && sithInventory_GetInventory(self,JKBM_SEEKER)>0)
                    value=Bot_Max(value,quantity<3 ? 9.5f : 4.5f);
                else if (pickup.bin==JKBM_CARBPELLETS && sithInventory_GetInventory(self,JKBM_CARBONITE)>0)
                    value=Bot_Max(value,quantity<5 ? 8.5f : 3.5f);
            }
#endif
            /* Out of shots: ammunition for a real gun in hand comes first. */
            if (value>0 && Bot_Starved(self) &&
                ((pickup.bin==SITHBIN_POWER && Bot_UsesAmmo(self,SITHBIN_POWER)) ||
                 (pickup.bin==SITHBIN_RAILCHARGES && Bot_UsesAmmo(self,SITHBIN_RAILCHARGES)) ||
                 (pickup.bin==SITHBIN_ENERGY && sithInventory_GetInventory(self,SITHBIN_STORMTROOPER_RIFLE)>0)
#ifdef JKBOT_MOTS_ACTIVE
                 || (Main_bMotsCompat && Bot_UsesAmmo(self,pickup.bin))
#endif
                ))
                value=Bot_Max(value,12.0f);
            break;
        case BOT_ITEM_HEALTH:
            /* Stock pow_health.cog refuses pickup at health >= 100; never route
               to an uncollectible +healthpack at full HP (>= 99.5). */
            if (self->actorParams.health<99.5f) value=self->actorParams.health<40 ? 16.0f : 5.0f;
            break;
        case BOT_ITEM_BACTA:
            if (quantity<5) value=self->actorParams.health<65 ? 10.0f : quantity<1 ? 4.0f : 1.2f;
            break;
        case BOT_ITEM_SHIELD: {
            flex_t maxSh=200.0f;
#ifdef JKBOT_MOTS_ACTIVE
            if (Main_bMotsCompat)
                maxSh=Bot_MotsPersonalityProfile(Bot_MotsSelfPersonality(self)).maxShields;
#endif
            if (quantity<maxSh) {
                if (pickup.ammo)
                    value=quantity<60 ? 15.0f : quantity<120 ? 12.0f : quantity<180 ? 8.0f : 3.5f;
                else
                    value=quantity<40 ? 8.0f : quantity<100 ? 5.0f : 2.0f;
            }
            break;
        }
        case BOT_ITEM_MANA: {
            flex_t maxMana=sithInventory_GetInventory(self,SITHBIN_JEDI_RANK)*50.0f;
            if (bot.forceEnabled && maxMana>0 && quantity<maxMana)
                value=quantity<maxMana*0.3f ? 6.0f : 2.0f;
            break;
        }
        case BOT_ITEM_LIGHT:
        case BOT_ITEM_DARK:
#ifdef JKBOT_MOTS_ACTIVE
            if (Main_bMotsCompat) {
                /* In MotS, bin 64 (pow_darkside.cog) is alignment-neutral Force Surge
                   (refills mana + free casts for 30s); skip bin 65 (SITHBIN_S_LIGHT). */
                if (pickup.bin==SITHBIN_S_DARK && bot.forceEnabled && quantity<1 &&
                    sithInventory_GetInventory(self,SITHBIN_JEDI_RANK)>0 &&
                    Bot_MotsSelfPersonality(self)!=JKBM_PERS_SOLDIER &&
                    !Bot_MotsInForceBubble(self))
                    value=8.5f;
                break;
            }
#endif
            if (bot.forceEnabled && quantity<1 && sithInventory_GetInventory(self,SITHBIN_JEDI_RANK)>0 &&
                ((sithInventory_GetInventory(self,SITHBIN_ALIGNMENT)>=0)==(pickup.kind==BOT_ITEM_LIGHT))) value=7.0f;
            break;
        case BOT_ITEM_DAMAGE:
            if (quantity<2) value=6.5f;
            break;
        case BOT_ITEM_SUPERSHIELD: {
#ifdef JKBOT_SBX_ACTIVE
            if (Bot_SbxActive()) break; /* Bin 62 is Sith Talisman in SBX (drains all mana) */
#endif
            int hasSuper=sithInventory_IsInventoryActivated(self,SITHBIN_SUPERSHIELDS)!=0;
#if defined(TYPES_H) || defined(BOT_UNIT_HAS_SUPERSHIELD_FIELD)
            if (self->playerInfo && self->playerInfo->bHasSuperShields) hasSuper=1;
#endif
            if (!hasSuper) value=24.0f;
            break;
        }
        case BOT_ITEM_REVIVE:
            if (self->actorParams.health<99.5f || sithInventory_GetInventory(self,SITHBIN_SHIELDS)<200)
                value=self->actorParams.health<50 ? 18.0f : 9.0f;
            break;
        case BOT_ITEM_PACK:
            value=Bot_PackValue(self,item);
            break;
        case BOT_ITEM_KEY:
            if (nav.ctf && !sithInventory_IsInventoryAvailable(self,pickup.bin)) value=6.0f;
            break;
        default: break;
    }
    if (Bot_EquipmentMode() && availability==1.0f && self->actorParams.health>=50.0f) {
        int concBin=SITHBIN_CONCUSSION_RIFLE;
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat) concBin=JKBM_CONC;
#endif
        /* Keep Concussion Rifle topped up from active concrife pickups before
           running dry while already armed with it. */
        if (pickup.kind==BOT_ITEM_WEAPON && pickup.bin==concBin &&
            sithInventory_GetInventory(self,concBin)>0 &&
            sithInventory_GetInventory(self,SITHBIN_POWER)<250.0f)
            value=Bot_Max(value,6.5f);
        /* Elevated power-alcove / high-ground priority for active power weapons,
           armor shields (when < 120), and Super Shields. */
        int elevated=(item->position.z>self->position.z+0.35f || item->position.z>=0.50f);
        int powerAlcove=
            (pickup.kind==BOT_ITEM_WEAPON &&
             (pickup.bin==SITHBIN_CONCUSSION_RIFLE || pickup.bin==SITHBIN_RAIL_DETONATOR
#ifdef JKBOT_MOTS_ACTIVE
              || (Main_bMotsCompat && (pickup.bin==JKBM_CONC || pickup.bin==JKBM_SEEKER ||
                                       pickup.bin==JKBM_RAIL || pickup.bin==JKBM_SCOPE))
#endif
             )) ||
            (pickup.kind==BOT_ITEM_SHIELD && quantity<120.0f) ||
            pickup.kind==BOT_ITEM_SUPERSHIELD;
        if (elevated && powerAlcove && value>0) value*=1.25f;
    }
    if (companion.policy.mode && value>0) {
        if (pickup.kind==BOT_ITEM_WEAPON && pickup.bin==companion.policy.weapon &&
            availability==1.0f && self->actorParams.health>=40) value*=2.5f;
        if (companion.policy.mode==CP_RESOURCE) value*=1.7f;
        if (companion.policy.mode==CP_RECOVER &&
            (pickup.kind==BOT_ITEM_HEALTH || pickup.kind==BOT_ITEM_BACTA ||
             pickup.kind==BOT_ITEM_SHIELD || pickup.kind==BOT_ITEM_REVIVE)) value*=2.5f;
        if (companion.policy.resource && pickup.bin==companion.policy.resource) value*=2.0f;
    }
    return value*availability;
}

/* Strong pre-route score for high-value static items within 4.0s of stock
   respawn, computed from exact tick-tracked vanish times in Bot_TrackItemRespawns. */
static flex_t Bot_RespawnPreRouteValue(SithThing *self, int itemIndex)
{
    if (!bot.elite || itemIndex<0 || itemIndex>=BOT_NODES || itemIndex>=Bot_ThingCount()) return 0;
    SithThing *item=&bot.world->aThings[itemIndex];
    if (item->type!=SITH_THING_ITEM || !(item->flags&SITH_TF_DISABLED) ||
        (item->flags&SITH_TF_DESTROYED) || Bot_FailedDive(item) ||
        !nav.unavailable[itemIndex]) return 0;
    if (nav.itemGuid[itemIndex] && item->guid!=nav.itemGuid[itemIndex]) return 0;
    if (Bot_SectorIsSealedThrustCap(item->sector,NULL)) return 0;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat &&
        (Bot_InLiftPit(item->position) ||
         (item->sector && (item->sector->flags&SITH_SECTOR_USETHRUST) && item->sector->thrust.z>0.5f) ||
         (item->sector && !(item->sector->flags&SITH_SECTOR_UNDERWATER) &&
          (Bot_InRecessedRibPocket(item->position,item->sector,NULL) ||
           Bot_MotsSuspendedAbyssStrut(item->position,item->sector)))))
        return 0;
#endif
    BotPickupKind pk=Bot_PickupType(item);
    if (!Bot_IsHighValueRespawn(pk)) return 0;
    flex_t eta=Bot_ItemRespawnETA(itemIndex);
    if (eta>4.0f || eta < -1.5f) return 0;
    /* Evaluate full need as if active right now, then weight by proximity to pop-in. */
    flex_t base=0;
    flex_t quantity=pk.bin ? sithInventory_GetInventory(self,pk.bin) : 0;
    if (pk.kind==BOT_ITEM_WEAPON) base=Bot_GunPickupValue(self,pk,1.0f);
    else if (pk.kind==BOT_ITEM_SUPERSHIELD) {
        int hasSuper=sithInventory_IsInventoryActivated(self,SITHBIN_SUPERSHIELDS)!=0;
#if defined(TYPES_H) || defined(BOT_UNIT_HAS_SUPERSHIELD_FIELD)
        if (self->playerInfo && self->playerInfo->bHasSuperShields) hasSuper=1;
#endif
        if (!hasSuper) base=24.0f;
    }
    else if (pk.kind==BOT_ITEM_SHIELD && pk.ammo && quantity<140.0f) base=quantity<60.0f ? 15.0f : 12.0f;
    else if (pk.kind==BOT_ITEM_DAMAGE && quantity<2) base=6.5f;
    else if (pk.kind==BOT_ITEM_REVIVE && (self->actorParams.health<99.5f || sithInventory_GetInventory(self,SITHBIN_SHIELDS)<200))
        base=self->actorParams.health<50 ? 18.0f : 9.0f;
    else if (pk.kind==BOT_ITEM_BACTA && quantity<5) base=self->actorParams.health<65 ? 10.0f : quantity<1 ? 4.0f : 0;
    else if ((pk.kind==BOT_ITEM_LIGHT || pk.kind==BOT_ITEM_DARK) && bot.forceEnabled && quantity<1 &&
             sithInventory_GetInventory(self,SITHBIN_JEDI_RANK)>0) {
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat) {
            if (pk.bin==SITHBIN_S_DARK && Bot_MotsSelfPersonality(self)!=JKBM_PERS_SOLDIER &&
                !Bot_MotsInForceBubble(self)) base=8.5f;
        } else
#endif
        if ((sithInventory_GetInventory(self,SITHBIN_ALIGNMENT)>=0)==(pk.kind==BOT_ITEM_LIGHT))
            base=7.0f;
    }
    if (base<=0) return 0;
    flex_t closeness=1.0f-Bot_Clamp(eta/4.0f,0.0f,1.0f);
    return base*(0.55f+0.35f*closeness);
}

static int Bot_EquipmentMode(void)
{ return bot.elite && !bot.sabersOnly && !nav.ctf && !companion.policy.mode; }

static int Bot_HasWeapon(SithThing *self,int weapon);

static int Bot_DeferSupplyApproaches(SithThing *self)
{
    if (bot.now>=nav.supplyApproach.latestRetry || !Bot_EquipmentMode() ||
        self->actorParams.health<40 || nav.diveEscape || Bot_NeedsAir(self)) return 0;
    return (Bot_HasWeapon(self,SITHBIN_CONCUSSION_RIFLE) && sithInventory_GetInventory(self,SITHBIN_POWER)>=32) ||
        (Bot_HasWeapon(self,SITHBIN_RAIL_DETONATOR) && sithInventory_GetInventory(self,SITHBIN_RAILCHARGES)>=4);
}

static SithSector *Bot_ApproachBank(SithThing *self)
{
    return nav.supplyApproach.bank && !(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) ?
        nav.supplyApproach.bank : self->sector;
}

static int Bot_ApproachDeferred(SithSector *bank,SithSector *water)
{
    for (int i=0;i<BOT_FAILED_APPROACHES;i++) {
        const BotFailedApproach *entry=&nav.supplyApproach.failed[i];
        if (entry->bank==bank && entry->water==water && bot.now<entry->until) return 1;
    }
    return 0;
}

static int Bot_OnDeferredCrossing(void)
{
    return nav.supplyApproach.water && Bot_ApproachDeferred(nav.supplyApproach.bank,nav.supplyApproach.water);
}

static int Bot_WetDestination(const BotNode *node)
{
    const SithThing *item=Bot_NavThing(node->item);
    const SithSector *sector=item && item->type==SITH_THING_ITEM && item->sector ? item->sector : node->sector;
    return (sector->flags&SITH_SECTOR_UNDERWATER)!=0;
}

/* What a node's pickup is worth as a destination. A submerged pickup below
   the dive threshold is not worth entering or staying in the water for. */
static flex_t Bot_GoalPickup(SithThing *self,const BotNode *node)
{
    flex_t value=Bot_ItemValue(self,node->item);
    flex_t pre=Bot_RespawnPreRouteValue(self,node->item);
    if (pre>value) value=pre;
    return value<BT(DIVE_MIN_VALUE) && Bot_WetDestination(node) ? 0 : value;
}

static int Bot_UsesAmmo(SithThing *self,int bin)
{
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) {
        if (bin==JKBM_ENERGY)
            return sithInventory_GetInventory(self,JKBM_BRYAR)>0 ||
                   sithInventory_GetInventory(self,JKBM_BLASTECH)>0 ||
                   sithInventory_GetInventory(self,JKBM_STRIFLE)>0 ||
                   sithInventory_GetInventory(self,JKBM_SCOPE)>0;
        if (bin==JKBM_POWER)
            return sithInventory_GetInventory(self,JKBM_CONC)>0 ||
                   sithInventory_GetInventory(self,JKBM_REPEATER)>0 ||
                   sithInventory_GetInventory(self,JKBM_CROSSBOW)>0;
        if (bin==JKBM_RAILCHARGES)
            return sithInventory_GetInventory(self,JKBM_RAIL)>0;
        if (bin==JKBM_SEEKRAILS)
            return sithInventory_GetInventory(self,JKBM_SEEKER)>0;
        if (bin==JKBM_CARBPELLETS)
            return sithInventory_GetInventory(self,JKBM_CARBONITE)>0;
        if (bin==JKBM_EWEBROUNDS)
            return sithInventory_GetInventory(self,JKBM_EWEB)>0;
        return 0;
    }
#endif
    if (bin==SITHBIN_ENERGY) return sithInventory_GetInventory(self,SITHBIN_BRYARPISTOL)>0 ||
        sithInventory_GetInventory(self,SITHBIN_STORMTROOPER_RIFLE)>0;
    if (bin==SITHBIN_POWER) return sithInventory_GetInventory(self,SITHBIN_CONCUSSION_RIFLE)>0 ||
        sithInventory_GetInventory(self,SITHBIN_REPEATER)>0 || sithInventory_GetInventory(self,SITHBIN_TUSKEN_PROD)>0;
    return bin==SITHBIN_RAILCHARGES && sithInventory_GetInventory(self,SITHBIN_RAIL_DETONATOR)>0;
}

/* Called only while the bot already has a stocked heavy and an active
   failed approach. Keep useful ammunition for an owned gun eligible. */
static int Bot_OptionalSupply(SithThing *self,SithThing *item)
{
    if (!item || item->type!=SITH_THING_ITEM || !item->sector) return 0;
    BotPickupKind kind=Bot_PickupType(item);
    if (kind.kind==BOT_ITEM_SUPERSHIELD) return 0;
    if (item->sector->flags&SITH_SECTOR_UNDERWATER) return 1;
    if (Bot_LivePack(item)) {
        int restocksOwned;
        Bot_PackUtility(self,item,&restocksOwned);
        return !restocksOwned;
    }
    if (kind.kind==BOT_ITEM_AMMO)
        return !Bot_UsesAmmo(self,kind.bin) || sithInventory_GetInventory(self,kind.bin)>=kind.cap*0.15f;
    if (kind.kind!=BOT_ITEM_WEAPON) return 0;
    /* A duplicate rack can refill the gun actually in use. */
    return kind.bin!=sithInventory_GetCurrentWeapon(self) || !kind.ammo ||
        sithInventory_GetInventory(self,kind.ammo)>=kind.cap*0.15f;
}

static int Bot_OptionalPatrolNode(SithThing *self,BotNode *node,flex_t pickupValue)
{
    if (pickupValue>=20.0f) return 0;
    return pickupValue<=0.05f || Bot_WetDestination(node) || Bot_OptionalSupply(self,Bot_NavThing(node->item));
}

static int Bot_NearestApproach(SithThing *self,int defer)
{
    if (self && (self->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE)) && self->attachedThing) {
        for (int li=0;li<nav.liftCount;li++) {
            const BotLift *lift=&nav.lifts[li];
            SithThing *lt=Bot_NavThing(lift->thing);
            if (lt!=self->attachedThing || !lt->trackParams.aFrames || lt->trackParams.loadedFrames<2) continue;
            if (bot.routePos>=0 && bot.routePos<bot.routeCount) {
                int cur=bot.route[bot.routePos];
                if (cur>=0 && cur<bot.nNodes && nav.liftForNode[cur]==li+1) {
                    int destFrame=(lift->node[1]==cur) ? 1 : 0;
                    if (Bot_Distance(lt->position,lt->trackParams.aFrames[destFrame].pos)<0.14f)
                        return cur;
                    return lift->node[1-destFrame];
                }
            }
            flex_t d0=fabsf(bot.nodes[lift->node[0]].pos.z-self->position.z);
            flex_t d1=fabsf(bot.nodes[lift->node[1]].pos.z-self->position.z);
            return (d1<d0) ? lift->node[1] : lift->node[0];
        }
    }
    unsigned denied=Bot_C3DeniedMask(self);
    int best=-1;
    flex_t distance=1e20f;
    /* lip_escape: the centre can hang over a drop into another sector while
       the feet stand on this floor; its nodes are as near as the centre's. */
    SithSector *underfoot=BT_ON(LIP_ESCAPE) && (self->attach_flags&SITH_ATTACH_SURFACE) && self->attachedSurface ?
        self->attachedSurface->pSector : NULL;
    int maxPass=Main_bMotsCompat ? 4 : 2;
    for (int pass=0;pass<maxPass && best<0;pass++) for (int i=0;i<bot.nNodes;i++) {
        BotNode *n=&bot.nodes[i];
        int localPass=Main_bMotsCompat ? (pass&1) : pass;
        int allowAvoid=!Main_bMotsCompat || (pass>=2);
        if (!allowAvoid && n->avoidUntil>bot.now) continue;
        if (!localPass && n->sector!=self->sector && n->sector!=underfoot) continue;
        if (localPass && defer && (n->sector->flags&SITH_SECTOR_UNDERWATER) &&
            Bot_ApproachDeferred(Bot_ApproachBank(self),n->sector)) continue;
        flex_t d=Bot_Distance(n->pos,self->position);
        int water=((n->sector->flags|self->sector->flags)&SITH_SECTOR_UNDERWATER)!=0;
        if (d>=distance || d>2.0f || (!water && fabsf(n->pos.z-self->position.z)>0.3f)) continue;
        if (denied && (denied&Bot_C3CrossingMask(self->position,n->pos))) continue;
        flex_t nearRad=(n->sector!=self->sector && n->sector!=underfoot) ? 0.058f : 0.04f;
        if (!Bot_Clear(self,self->sector,self->position,n->pos,nearRad,1)) continue;
        best=i; distance=d;
    }
    SithSector *ts=NULL;
    if (best<0 && Bot_InUpwardThrustColumn(self,&ts)) {
        for (int i=0;i<bot.nNodes;i++) {
            BotNode *n=&bot.nodes[i];
            if (!n->sector || (n->sector->flags&SITH_SECTOR_UNDERWATER) || Bot_SectorHasActiveThrust(n->sector)) continue;
            flex_t hd=Bot_Horizontal(Bot_Sub(n->pos,self->position));
            flex_t dz=fabsf(n->pos.z-self->position.z);
            if (hd>2.35f || dz>2.20f) continue;
            flex_t d=hd+0.5f*dz;
            if (d<distance) { best=i; distance=d; }
        }
    }
    return best;
}

static int Bot_Nearest(SithThing *self)
{ return Bot_NearestApproach(self,0); }

static void Bot_ObjectiveSet(int mode, SithThing *thing, rdVector3 position, SithSector *sector)
{
    nav.objective=mode; nav.objectiveThing=thing ? (int)thing->idx : -1;
    nav.objectivePos=position; nav.objectiveSector=sector;
    nav.objectiveValid=Bot_SectorSafe(sector);
}

static void Bot_UpdateObjective(SithThing *self)
{
    nav.objective=BOT_OBJECTIVE_NONE; nav.objectiveValid=0; nav.objectiveThing=-1;
    if (nav.diveEscape || Bot_NeedsAir(self)) {
        nav.objective=BOT_OBJECTIVE_AIR;
        return;
    }
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat && nav.ktfy) {
        Bot_MotsKtfyUpdateObjective(self,NULL);
        return;
    }
    /* MotS FFA Active Engagement Convergence: on sprawling multi-level MotS arenas
       (mdm02_freezer 237 sectors, mdm17_bespin 200+ sectors):
       - Bots with only stock Bryar keep Bot_EquipmentMode()==1 to grab Concussion,
         Rail, Crossbow, Repeater, or ST Rifle (~5s), EXCEPT when pressing a freshly
         seen/wounded enemy (<9s)!
       - Once armed with a real weapon and >=45 HP, converge onto live enemies! */
    if (Main_bMotsCompat && !nav.ctf && self && self->actorParams.health>=42.0f &&
        bot.targetSlot<0 && Bot_MotsHasAnyRangedGun(self)) {
        int battleArmed=bot.sabersOnly || Bot_MotsHasHeavierGun(self) ||
            Bot_MotsHasWeapon(self,JKBM_CROSSBOW) || Bot_MotsHasWeapon(self,JKBM_SCOPE) ||
            Bot_MotsHasWeapon(self,JKBM_BLASTECH) ||
            (Bot_MotsHasWeapon(self,JKBM_STRIFLE) && sithInventory_GetInventory(self,JKBM_ENERGY)>=8.0f);
        if (!battleArmed) {
            /* Only defer convergence for a weapon pickup if a real non-Bryar/non-Saber
               weapon is ACTUALLY spawned right now (not on 30s respawn cooldown)! */
            int liveGunUp=0;
            for (int n=0;n<bot.nNodes && !liveGunUp;n++) {
                int idx=bot.nodes[n].item;
                if (idx<0 || bot.nodes[n].avoidUntil>bot.now) continue;
                SithThing *it=Bot_NavThing(idx);
                if (!it || (it->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED))) continue;
                jkBotMotsPickup pk=Bot_MotsClassifyPickup(Bot_ItemName(it));
                if (!pk.kind && it->renderData.model3)
                    pk=Bot_MotsClassifyPickup(it->renderData.model3->filename);
                if (pk.kind==JKBM_PK_WEAPON && pk.bin!=JKBM_SABER && pk.bin!=JKBM_BRYAR)
                    liveGunUp=1;
            }
            if (!liveGunUp) battleArmed=1;
        }
        SithThing *bestEnemy=NULL;
        rdVector3 bestPos={0,0,0};
        SithSector *bestSec=NULL;
        flex_t bestScore=1e20f;
        for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
            if (!Bot_EnemyBase(self,(int)i) || Bot_IsPeaceful(self,(int)i)) continue;
            SithThing *et=jkPlayer_playerInfos[i].pLocalPlayer;
            if (!et || et==self || (et->flags&SITH_TF_DEAD) || et->actorParams.health<=0.0f ||
                !et->sector || !Bot_SectorSafe(et->sector) ||
                (et->sector->flags&SITH_SECTOR_UNDERWATER) || Bot_SectorHasActiveThrust(et->sector) ||
                Bot_SectorIsSealedThrustCap(et->sector,NULL))
                continue;
            int freshSeen=(bot.seenSlotAt[i]>0.0f && bot.now-bot.seenSlotAt[i]<10.0f);
            if (!battleArmed && !(freshSeen && et->actorParams.health<70.0f)) continue;
            if (!freshSeen && (bot.fairPerception ||
                (bot.lastSawAnyEnemyAt>0.0f && bot.now-bot.lastSawAnyEnemyAt<0.8f)))
                continue;
            rdVector3 ePos=freshSeen ? bot.seenSlotPos[i] : et->position;
            SithSector *eSec=freshSeen ? Bot_SectorAt(&ePos,et->sector) : et->sector;
            if (!eSec || !Bot_SectorSafe(eSec)) continue;
            flex_t d=Bot_Distance(self->position,ePos);
            if (et->actorParams.health<55.0f) d*=0.65f; /* press wounded opponents! */
            if (freshSeen) d*=0.75f;
            if (d<bestScore) {
                bestScore=d; bestEnemy=et; bestPos=ePos; bestSec=eSec;
            }
        }
        if (bestEnemy && bestSec) {
            Bot_ObjectiveSet(BOT_OBJECTIVE_INTERCEPT,bestEnemy,bestPos,bestSec);
            return;
        }
    }
#endif
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive() && Bot_SbxSelectObjective(self)) return;
#endif
    if (!nav.ctf || !self->actorParams.pPlayer) return;
    int team=self->actorParams.pPlayer->teamNum;
    nav.objectiveTeam=team;
    if (team<1 || team>2) {
        if (nav.objective==BOT_OBJECTIVE_JOIN && nav.selectedEntry>=0 && nav.objectiveValid) return;
        SithSector *sector=&bot.world->aSectors[nav.mark[nav.requestedTeam-1]];
        Bot_ObjectiveSet(BOT_OBJECTIVE_JOIN,NULL,sector->center,sector);
        return;
    }
    SithThing *own=Bot_NavThing(nav.flag[team-1]), *enemy=Bot_NavThing(nav.flag[2-team]);
    SithThing *base=Bot_NavThing(nav.base[team-1]), *enemyBase=Bot_NavThing(nav.base[2-team]);
    if (!own || !enemy || !base || !own->sector || !enemy->sector) return;
    SithThing *ownCarrier=Bot_FlagCarrier(team), *enemyCarrier=Bot_FlagCarrier(3-team);
    int ownHome=!ownCarrier && Bot_Distance(own->position,base->position)<0.16f;
    if (enemyCarrier==self) {
        /* Taking our dropped flag returns it before we can score. If an
           opponent carries it, hold near home rather than chasing with both
           flags. Stock touching/scoring rules remain authoritative.
           candidate: a lone carrier cannot wait for a teammate to
           intercept, so after a bounded hold it hunts the opposing
           carrier itself; killing it drops our flag for a touch return. */
        if (!ownCarrier && !ownHome) { nav.standoffSince=0; nav.standoffBreakUntil=0; Bot_ObjectiveSet(BOT_OBJECTIVE_RECOVER,own,own->position,own->sector); }
        else if (ownCarrier) {
            unsigned int teammates=0;
            for (unsigned int i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
                SithPlayer *p=&jkPlayer_playerInfos[i];
                if ((p->flags&1) && p->playerNetId && p->teamNum==(uint32_t)team && p->pLocalPlayer) teammates++;
            }
            /* Latch standoff-break INTERCEPT so stepping >2.5u from base does
               not immediately revert to RETURN and ping-pong every 20s. */
            if (teammates<=1 && bot.now<nav.standoffBreakUntil) {
                Bot_ObjectiveSet(BOT_OBJECTIVE_INTERCEPT,ownCarrier,ownCarrier->position,ownCarrier->sector);
            } else {
                int nearBase=Bot_Distance(self->position,base->position)<2.5f;
                if (!nearBase) nav.standoffSince=0;
                else if (!nav.standoffSince) nav.standoffSince=bot.now;
                if (teammates<=1 && nav.standoffSince && bot.now-nav.standoffSince>20.0f) {
                    nav.standoffBreakUntil=bot.now+25.0f; nav.standoffSince=0;
                    Bot_ObjectiveSet(BOT_OBJECTIVE_INTERCEPT,ownCarrier,ownCarrier->position,ownCarrier->sector);
                } else Bot_ObjectiveSet(BOT_OBJECTIVE_RETURN,base,base->position,base->sector);
            }
        }
        else { nav.standoffSince=0; nav.standoffBreakUntil=0; Bot_ObjectiveSet(BOT_OBJECTIVE_RETURN,own,own->position,own->sector); }
        return;
    }
    nav.standoffSince=0; nav.standoffBreakUntil=0;
    if (ownCarrier) {
        /* Cut off a fleeing carrier ahead toward their scoring base whenever we
           can beat them there; otherwise pursue the carrier directly. */
        flex_t dToCarrier=Bot_Distance(self->position,ownCarrier->position);
        if (enemyBase && enemyBase->sector && dToCarrier>6.5f &&
            !sithCollision_HasLOS(self,ownCarrier,0)) {
            flex_t dCarrierToGoal=Bot_Distance(ownCarrier->position,enemyBase->position);
            flex_t dSelfToGoal=Bot_Distance(self->position,enemyBase->position);
            if (dSelfToGoal<dCarrierToGoal+2.5f) {
                if (dCarrierToGoal<9.5f) {
                    Bot_ObjectiveSet(BOT_OBJECTIVE_INTERCEPT,ownCarrier,enemyBase->position,enemyBase->sector);
                    return;
                }
                rdVector3 cutoff=Bot_Mix(ownCarrier->position,enemyBase->position,0.45f);
                SithSector *cutSec=Bot_SectorAt(&cutoff,ownCarrier->sector);
                if (Bot_SectorSafe(cutSec)) {
                    Bot_ObjectiveSet(BOT_OBJECTIVE_INTERCEPT,ownCarrier,cutoff,cutSec);
                    return;
                }
                Bot_ObjectiveSet(BOT_OBJECTIVE_INTERCEPT,ownCarrier,enemyBase->position,enemyBase->sector);
                return;
            }
        }
        Bot_ObjectiveSet(BOT_OBJECTIVE_INTERCEPT,ownCarrier,ownCarrier->position,ownCarrier->sector);
        return;
    }
    if (!ownHome) {
        Bot_ObjectiveSet(BOT_OBJECTIVE_RECOVER,own,own->position,own->sector);
        return;
    }
    /* Compute deterministic teammate rank in playerNetId order (rank 1 = dedicated
       base defender when teammates >= 2, resilient even when a human joins as
       highest netId and pushes offense). */
    unsigned int teammates=0, myRank=0;
    uint32_t selfNet=(uint32_t)self->actorParams.pPlayer->playerNetId;
    uint32_t secondNet=UINT32_MAX, firstNet=UINT32_MAX;
    int defenderAlive=0;
    for (unsigned int i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        SithPlayer *p=&jkPlayer_playerInfos[i];
        if (!(p->flags&1) || !p->playerNetId || p->teamNum!=(uint32_t)team || !p->pLocalPlayer) continue;
        teammates++;
        uint32_t net=(uint32_t)p->playerNetId;
        if (net<selfNet) myRank++;
        if (net<firstNet) { secondNet=firstNet; firstNet=net; }
        else if (net<secondNet) secondNet=net;
    }
    if (secondNet!=UINT32_MAX) {
        for (unsigned int i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
            SithPlayer *p=&jkPlayer_playerInfos[i];
            if ((p->flags&1) && (uint32_t)p->playerNetId==secondNet && p->pLocalPlayer &&
                !(p->pLocalPlayer->flags&SITH_TF_DEAD) && p->pLocalPlayer->actorParams.health>0)
                defenderAlive=1;
        }
    }
    int enemyNearBase=Bot_CtfEnemyNearBase(self,base,11.0f);
    if (enemyCarrier) {
        /* Keep our home flag secure while our carrier brings the enemy flag home
           instead of abandoning base to chase behind them from across the map. */
        if (teammates>=2 && (myRank==1 || enemyNearBase) &&
            Bot_Distance(self->position,base->position)<Bot_Distance(self->position,enemyCarrier->position)+3.0f &&
            Bot_Distance(self->position,enemyCarrier->position)>7.0f) {
            Bot_ObjectiveSet(BOT_OBJECTIVE_DEFEND,own,base->position,base->sector);
            return;
        }
        Bot_ObjectiveSet(BOT_OBJECTIVE_ESCORT,enemyCarrier,enemyCarrier->position,enemyCarrier->sector);
        return;
    }
    if (teammates>=2 && (myRank==1 ||
        (enemyNearBase && (!defenderAlive || Bot_Horizontal(Bot_Sub(self->position,base->position))<9.5f)))) {
        Bot_ObjectiveSet(BOT_OBJECTIVE_DEFEND,own,base->position,base->sector);
    } else Bot_ObjectiveSet(BOT_OBJECTIVE_CAPTURE,enemy,enemy->position,enemy->sector);
}

#include "red_transfer.inc"

static void Bot_HeapUp(int *heap, int *positions, flex_t *distance, int at)
{
    int node=heap[at];
    while (at>0) {
        int parent=(at-1)/2;
        if (distance[heap[parent]]<=distance[node]) break;
        heap[at]=heap[parent]; positions[heap[at]]=at; at=parent;
    }
    heap[at]=node; positions[node]=at;
}

static void Bot_SearchPaths(SithThing *self,int start,flex_t *distance,int *parent,int defer)
{
    unsigned denied=Bot_C3DeniedMask(self);
    int heap[BOT_NODES], positions[BOT_NODES], count=1;
    static flex_t wetTime[BOT_NODES];
    int forceJump=bot.forceEnabled && sithInventory_GetInventory(self,SITHBIN_F_JUMP)>0 &&
        sithInventory_GetInventory(self,SITHBIN_FORCEMANA)>=20;
    for (int i=0;i<bot.nNodes;i++) { distance[i]=1e20f; parent[i]=-1; positions[i]=-1; wetTime[i]=0; }
    if (start<0) return;
    int startWet=(bot.nodes[start].sector->flags&SITH_SECTOR_UNDERWATER)!=0;
    flex_t maxBreath=Bot_Max(BT(CROSSING_SECONDS),BT(DIVE_SECONDS));
    flex_t swimScale=(bot.forceEnabled && sithInventory_GetInventory(self,SITHBIN_F_SPEED)>0) ? 1.45f : 1.0f;
    SithSector *wrongMark=(nav.ctf && nav.objective==BOT_OBJECTIVE_JOIN &&
        nav.requestedTeam>=1 && nav.requestedTeam<=2) ?
        &bot.world->aSectors[nav.mark[2-nav.requestedTeam]] : NULL;
    /* CTF flag-carrier escape bias: when carrying the enemy flag home during
       a fresh enemy respawn window, penalize routes passing through freshly
       spawning enemy defender clusters! */
    int ctfAvoidEnemySpawns=0, enemyTeam=0;
    uint32_t enemyRespawnMask=0;
    if (nav.ctf && nav.objective==BOT_OBJECTIVE_RETURN && nav.spawnCount>0 &&
        self->actorParams.pPlayer && self->actorParams.pPlayer->teamNum>=1 &&
        self->actorParams.pPlayer->teamNum<=2) {
        enemyTeam=3-(int)self->actorParams.pPlayer->teamNum;
        for (unsigned ei=0;ei<jkPlayer_maxPlayers && ei<JKPLAYER_NUM_INFOS;ei++) {
            if (jkPlayer_playerInfos[ei].teamNum!=(uint32_t)enemyTeam) continue;
            if ((bot.enemyDeadAt[ei]>0.0f && bot.now-bot.enemyDeadAt[ei]<=8.0f) ||
                (bot.enemySpawnedAt[ei]>0.0f && bot.now-bot.enemySpawnedAt[ei]<=3.0f)) {
                ctfAvoidEnemySpawns=1;
                enemyRespawnMask|=jkPlayer_playerInfos[ei].respawnMask;
            }
        }
    }
    wetTime[start]=startWet ? (self->actorParams.endurance/1000.0f) : 0.0f;
    heap[0]=start; positions[start]=0; distance[start]=0;
    while (count) {
        int v=heap[0], last=heap[--count]; positions[v]=-2;
        if (count) {
            int at=0;
            while (at*2+1<count) {
                int child=at*2+1;
                if (child+1<count && distance[heap[child+1]]<distance[heap[child]]) child++;
                if (distance[last]<=distance[heap[child]]) break;
                heap[at]=heap[child]; positions[heap[at]]=at; at=child;
            }
            heap[at]=last; positions[last]=at;
        }
        BotNode *n=&bot.nodes[v];
        int vLethalFan=Bot_TrapLethalBlocked(v);
        for (int k=0;k<n->nEdges;k++) {
            BotEdge *e=&n->edges[k];
            if (e->to<0 || e->to>=bot.nNodes || positions[e->to]==-2) continue;
            if (e->c3Doors&denied) continue;
            if (Bot_CustomCtfDoorEdgeDenied(self,n,&bot.nodes[e->to])) continue;
            if (wrongMark && bot.nodes[e->to].sector==wrongMark) continue;
            /* Hard-block entering or crossing over a live lethal fan sector from outside. */
            if (!vLethalFan && (Bot_TrapLethalBlocked(e->to) || Bot_TrapLethalEdgeBlocked(v,k))) continue;
            if (e->drop!=BOT_ROUTE_GATE && Bot_ClosedFallbackField(v,e->to)) continue;
            if (defer && e->drop==BOT_ROUTE_WATER_ENTRY && Bot_ApproachDeferred(n->sector,bot.nodes[e->to].sector)) continue;
            if (e->drop==BOT_ROUTE_DROP && bot.nodes[e->to].nEdges==0) continue;
            if (e->drop==BOT_ROUTE_DROP && !Bot_IsChuteMouthNode(v) &&
                !Bot_DropSafeForHealth(self,n->pos.z-bot.nodes[e->to].pos.z)) continue;
            if (e->drop==BOT_ROUTE_FORCEJUMP && (!forceJump
#ifdef JKBOT_SBX_ACTIVE
                || (Bot_SbxActive() && bot.nodes[e->to].pos.z-n->pos.z>1.45f &&
                    sithInventory_GetInventory(self,SITHBIN_FORCEMANA)<40.0f)
#endif
                )) continue;
            if (e->drop==BOT_ROUTE_RUNJUMP && !Bot_RunJumpUsable(self,v,e->to)) continue;
            if ((e->drop==BOT_ROUTE_FORCEJUMP || e->drop==BOT_ROUTE_JUMP) && Bot_JumpFailed(v,e->to)) continue;
            if (e->drop==BOT_ROUTE_LIFT) {
                if (nav.liftForNode[v] && nav.liftForNode[v]==nav.liftForNode[e->to]) {
                    const BotLift *lift=&nav.lifts[nav.liftForNode[v]-1];
                    int fromFrame=(lift->node[1]==v) ? 1 : 0;
                    int toFrame=(lift->node[1]==e->to) ? 1 : 0;
                    if (lift->noCall[fromFrame] || bot.now<lift->failUntil[fromFrame] ||
                        bot.now<lift->failUntil[toFrame]) continue;
                } else if (!nav.liftForNode[v] && nav.liftForNode[e->to]) {
                    const BotLift *lift=&nav.lifts[nav.liftForNode[e->to]-1];
                    int toFrame=(lift->node[1]==e->to) ? 1 : 0;
                    if (bot.now<lift->failUntil[toFrame]) continue;
                }
            }
            flex_t nextWet=0.0f;
            if (bot.nodes[e->to].sector->flags&SITH_SECTOR_UNDERWATER) {
                rdVector3 leg=Bot_Sub(bot.nodes[e->to].pos,n->pos);
                flex_t legSec=(Bot_Horizontal(leg)/BOT_SWIM_LEVEL+
                    fabsf(leg.z)/(BT_ON(SWIM_PITCH) ? BOT_SWIM_PITCHED : (leg.z<0 ? BOT_SWIM_DOWN : BOT_SWIM_UP)))/swimScale;
                nextWet=wetTime[v]+legSec;
                if (!startWet && BT(DIVE_RETRY)>0 && nextWet>maxBreath) continue;
                if (nav.breathable[e->to]) nextWet=0.0f;
            }
            flex_t d=distance[v]+e->cost+Bot_BrainEdgePrior(v,e->to,e->drop,e->cost)+Transfer_Cost(v,e->to,e->drop,e->cost);
            if (e->drop==BOT_ROUTE_GATE) {
                flex_t gate=Bot_GateCost(v,e->to);
                if (gate<0) continue;
                d+=gate;
            }
            if (bot.nodes[e->to].avoidUntil>bot.now) d+=50.0f;
            else if (nav.nHazards && Bot_EdgeHazard(n->pos,bot.nodes[e->to].pos)) d+=50.0f;
            if (ctfAvoidEnemySpawns) {
                for (int si=0;si<nav.spawnCount;si++) {
                    const BotSpawnPoint *sp=&nav.spawns[si];
                    int isEnemySp=(sp->team==enemyTeam) ||
                        (!sp->team && enemyRespawnMask && !((1u<<sp->index)&enemyRespawnMask));
                    if (isEnemySp && Bot_Distance(bot.nodes[e->to].pos,sp->pos)<2.2f) {
                        d+=3.5f;
                        break;
                    }
                }
            }
            /* Any step from dry ground into water, whether a jump in or a wade. */
            if (!(n->sector->flags&SITH_SECTOR_UNDERWATER) &&
                (bot.nodes[e->to].sector->flags&SITH_SECTOR_UNDERWATER)) {
                d+=BT(WATER_ENTRY_COST);
                if (Bot_CrossingFailed(n->sector,bot.nodes[e->to].sector)) {
                    if (!startWet) continue;
                    d+=200.0f;
                }
            }
            if ((e->drop==BOT_ROUTE_SWIM || e->drop==BOT_ROUTE_WATER_ENTRY) && self->actorParams.health<40) d+=12.0f;
            /* swim_cost: price a swim by the time it takes, not its length.
               The way in from a bank is already priced above. */
            if (e->drop==BOT_ROUTE_SWIM && BT(SWIM_COST)>1.0f && (n->sector->flags&SITH_SECTOR_UNDERWATER))
                d+=(BT(SWIM_COST)-1.0f)*Bot_Distance(n->pos,bot.nodes[e->to].pos);
            if (d<distance[e->to]) {
                distance[e->to]=d; parent[e->to]=v; wetTime[e->to]=nextWet;
                if (positions[e->to]<0) { positions[e->to]=count; heap[count++]=e->to; }
                Bot_HeapUp(heap,positions,distance,positions[e->to]);
            }
        }
    }
}

static void Bot_PathDistances(SithThing *self,int start,flex_t *distance,int *parent)
{ Bot_SearchPaths(self,start,distance,parent,0); }

typedef struct BotGoalPaths {
    int start, parent[BOT_NODES];
    flex_t distance[BOT_NODES];
} BotGoalPaths;

/* Opponents, air and needed supplies use the complete graph. A second
   path view prices optional supply and patrol goals during a costly retry. */
static const BotGoalPaths *Bot_SearchGoalPaths(SithThing *self,BotGoalPaths *all,BotGoalPaths *wet)
{
    all->start=Bot_Nearest(self);
    Bot_PathDistances(self,all->start,all->distance,all->parent);
    if (!Bot_DeferSupplyApproaches(self)) return all;
    wet->start=Bot_OnDeferredCrossing() ? -1 : Bot_NearestApproach(self,1);
    Bot_SearchPaths(self,wet->start,wet->distance,wet->parent,1);
    return wet;
}

static void Bot_NavCoverage(SithThing *self)
{
    int start=Bot_Nearest(self);
    if (start<0) {
        fprintf(stderr,"BOT_NAV_COVERAGE map=%s name=%s status=no_current_anchor\n",bot.world->map_jkl_fname,bot.name);
        return;
    }
    flex_t distance[BOT_NODES]; int parent[BOT_NODES];
    unsigned char anchored[BOT_NODES]={0}, reachable[BOT_NODES]={0};
    int total=0, classified=0, anchoredCount=0, reachableCount=0, reachableNodes=0, logged=0;
    Bot_PathDistances(self,start,distance,parent);
    for (int i=0;i<bot.nNodes;i++) {
        int item=bot.nodes[i].item;
        if (distance[i]<1e19f) reachableNodes++;
        if (item<0 || item>=BOT_NODES) continue;
        anchored[item]=1;
        if (distance[i]<1e19f) reachable[item]=1;
    }
    for (int i=0;i<Bot_ThingCount();i++) {
        SithThing *thing=&bot.world->aThings[i];
        if (thing->type!=SITH_THING_ITEM || (thing->itemParams.flags&SITH_ITEM_BACKPACK) ||
            (thing->flags&SITH_TF_DESTROYED)) continue;
        if (Main_bMotsCompat && (thing->flags&0x10u) &&
            Bot_NameIs(Bot_ItemName(thing),"mdm02switch0")) continue;
        /* Exclude transient Force-pulled (+fp*) loose weapons from static map coverage. */
        if (Bot_LooseWeapon(thing)) continue;
#ifdef SITH_DEBUG_STRUCT_NAMES
        { const char *nm=Bot_ItemName(thing);
          if (nm[0]=='+' && (nm[1]=='f' || nm[1]=='F') && (nm[2]=='p' || nm[2]=='P')) continue; }
#endif
        total++;
        BotPickupKind kind=Bot_PickupType(thing);
        if (kind.kind) classified++;
        if (i<BOT_NODES && anchored[i]) anchoredCount++;
        if (i<BOT_NODES && reachable[i]) reachableCount++;
        else if (logged++<24) fprintf(stderr,"BOT_NAV_UNREACHABLE map=%s item=%d template=%s sector=%u anchored=%d\n",
            bot.world->map_jkl_fname,i,Bot_ItemName(thing),thing->sector ? thing->sector->id : UINT32_MAX,
            i<BOT_NODES && anchored[i]);
    }
    nav.coverageTeam=self->actorParams.pPlayer ? (int)self->actorParams.pPlayer->teamNum : 0;
    fprintf(stderr,"BOT_NAV_COVERAGE map=%s name=%s team=%d origin_sector=%u nodes=%d reachable_nodes=%d items_total=%d classified_items=%d anchored_items=%d reachable_items=%d missing_nodes=%d truncated=%d\n",
        bot.world->map_jkl_fname,bot.name,nav.coverageTeam,self->sector->id,bot.nNodes,reachableNodes,total,classified,
        anchoredCount,reachableCount,total-anchoredCount,nav.truncated);
}

static int Bot_ObjectiveNode(SithThing *self, const flex_t *distance)
{
    int best=-1; flex_t bestDistance=1e20f;
    nav.selectedEntry=-1;
    if (nav.objective==BOT_OBJECTIVE_JOIN) {
        for (int i=0;i<nav.entryCount;i++) {
            BotTeamEntry *entry=&nav.entries[i];
            if (entry->team!=nav.requestedTeam || entry->node<0 || entry->node>=bot.nNodes ||
                bot.nodes[entry->node].avoidUntil>bot.now || distance[entry->node]>=1e19f ||
                distance[entry->node]>=bestDistance) continue;
            bestDistance=distance[entry->node]; best=entry->node; nav.selectedEntry=i;
            nav.objectivePos=entry->inside; nav.objectiveSector=entry->sector;
        }
        return best;
    }
    for (int i=0;i<bot.nNodes;i++) {
        BotNode *n=&bot.nodes[i];
        if (distance[i]>=1e19f || n->avoidUntil>bot.now) continue;
        if (nav.objective==BOT_OBJECTIVE_AIR) {
            if (n->sector->flags&SITH_SECTOR_UNDERWATER) continue;
            if (distance[i]<bestDistance) { bestDistance=distance[i]; best=i; }
            continue;
        }
        flex_t remaining=Bot_Distance(n->pos,nav.objectivePos);
        if (remaining>bestDistance) continue;
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat && nav.ktfy &&
            (nav.objective==BOT_OBJECTIVE_CAPTURE || nav.objective==BOT_OBJECTIVE_RECOVER)) {
            rdVector3 levelGoal={nav.objectivePos.x,nav.objectivePos.y,n->pos.z+0.04f};
            if (fabsf(n->pos.z-nav.objectivePos.z)>0.50f ||
                (n->sector!=nav.objectiveSector &&
                 !Bot_Clear(self,n->sector,n->pos,levelGoal,0.025f,0))) continue;
            bestDistance=remaining; best=i;
            continue;
        }
#endif
        if (fabsf(n->pos.z-nav.objectivePos.z)>0.35f ||
            !Bot_Clear(self,n->sector,n->pos,nav.objectivePos,0.025f,1)) continue;
        bestDistance=remaining; best=i;
    }
    /* Airborne carrier / bounce-pad / elevated cutoff fallback: project onto
       floor beneath objectivePos and pick nearest reachable node so CTF
       interception and escort never collapse to goal=-1 random wandering. */
    if (best<0 && nav.ctf && nav.objectiveValid &&
        nav.objective!=BOT_OBJECTIVE_JOIN && nav.objective!=BOT_OBJECTIVE_AIR) {
        rdVector3 refPos=nav.objectivePos, flr;
        SithSector *fsec=NULL;
        if (nav.objectiveSector && Bot_Floor(nav.objectivePos,nav.objectiveSector,6.0f,&flr,&fsec))
            refPos=flr;
        flex_t bestFallback=1e20f;
        for (int i=0;i<bot.nNodes;i++) {
            BotNode *n=&bot.nodes[i];
            if (distance[i]>=1e19f || n->avoidUntil>bot.now || nav.liftForNode[i]) continue;
            rdVector3 delta=Bot_Sub(n->pos,refPos);
            flex_t metric=Bot_Horizontal(delta)+0.65f*fabsf(delta.z);
            if (metric<bestFallback) { bestFallback=metric; best=i; }
        }
    }
#ifdef JKBOT_SBX_ACTIVE
    if (best<0 && Bot_SbxActive()) best=Bot_SbxObjectiveFallbackNode(self,distance);
#endif
    return best;
}

/* True when a wounded opponent was recently seen near a medkit, making an
 * ambush of that healthpack valid even while we are at full HP. */
static int Bot_WoundedEnemyNearItem(SithThing *self, rdVector3 itemPos)
{
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        if (!Bot_EnemyBase(self,(int)i) || Bot_IsPeaceful(self,(int)i)) continue;
        SithThing *t=jkPlayer_playerInfos[i].pLocalPlayer;
        if (!t || t->actorParams.health>=85.0f) continue;
        if (bot.seenSlotAt[i]>0.0f && bot.now-bot.seenSlotAt[i]<=6.0f &&
            Bot_Distance(bot.seenSlotPos[i],itemPos)<=3.5f) return 1;
    }
    return 0;
}

/* True if node holds an uncollectible +healthpack while we are at full HP
 * (>= 99.5) and no wounded enemy makes it a valid ambush spot. */
static int Bot_SkipFullHpHealthNode(SithThing *self, const BotNode *n)
{
    if (!self || !n || n->item<0 || self->actorParams.health<99.5f) return 0;
    SithThing *it=Bot_NavThing(n->item);
    if (!it || it->type!=SITH_THING_ITEM) return 0;
    if (Bot_PickupType(it).kind!=BOT_ITEM_HEALTH) return 0;
    return !Bot_WoundedEnemyNearItem(self,it->position);
}

/* Post-frag Spawn-Point Prediction & High-Ground Overwatch:
 * Immediately after scoring a frag (during the stock 3s respawn window + exit),
 * score open likely enemy spawn points by nearby major weapons/shields, then
 * choose a reachable nearby HIGH-GROUND overwatch node overlooking the spawn
 * exit lane WITHOUT standing on the spawn point (dist >= 0.85u so we never
 * block sithMulti_GetSpawnIdx!). */
static int Bot_SpawnOverwatchNode(SithThing *self, int start, const flex_t *distance, rdVector3 *watchPosOut)
{
    if (!bot.elite || nav.ctf || nav.objective!=BOT_OBJECTIVE_NONE ||
        nav.spawnCount<2 || bot.now>=bot.fragOverwatchUntil ||
        self->actorParams.health<55.0f || Bot_Starved(self) ||
        companion.policy.mode==CP_RESOURCE || companion.policy.mode==CP_RECOVER) return -1;
    /* Identify open (unoccupied) spawns and score each by nearby major gear. */
    flex_t spWeight[32];
    int openSpawns=0;
    int thingCount=Bot_ThingCount();
    for (int s=0;s<nav.spawnCount && s<32;s++) {
        spWeight[s]=0.0f;
        rdVector3 sp=nav.spawns[s].pos;
        /* Skip spawns currently occupied by any living player (stock skips them). */
        int occupied=0;
        for (unsigned pi=0;pi<jkPlayer_maxPlayers && pi<JKPLAYER_NUM_INFOS;pi++) {
            if (!(jkPlayer_playerInfos[pi].flags&1) || !jkPlayer_playerInfos[pi].playerNetId) continue;
            SithThing *p=jkPlayer_playerInfos[pi].pLocalPlayer;
            if (!p || (p->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED))) continue;
            if (Bot_Distance(p->position,sp)<0.45f) { occupied=1; break; }
        }
        if (occupied) continue;
        flex_t dSelf=Bot_Distance(self->position,sp);
        if (dSelf<0.85f || dSelf>9.0f) continue;
        flex_t w=1.0f;
        /* Spawns near Conc/Rail/Repeater/Shield/SuperShield are prime exit lanes! */
        for (int ti=0;ti<thingCount;ti++) {
            SithThing *it=&bot.world->aThings[ti];
            if (it->type!=SITH_THING_ITEM || (it->flags&SITH_TF_DESTROYED)) continue;
            BotPickupKind pk=Bot_PickupType(it);
            flex_t gBonus=0.0f;
            if (pk.kind==BOT_ITEM_WEAPON && (pk.bin==SITHBIN_CONCUSSION_RIFLE || pk.bin==SITHBIN_RAIL_DETONATOR
#ifdef JKBOT_MOTS_ACTIVE
                || (Main_bMotsCompat && (pk.bin==JKBM_CONC || pk.bin==JKBM_SEEKER ||
                                         pk.bin==JKBM_RAIL || pk.bin==JKBM_SCOPE || pk.bin==JKBM_CARBONITE))
#endif
            )) gBonus=2.5f;
            else if (pk.kind==BOT_ITEM_SUPERSHIELD || pk.kind==BOT_ITEM_SHIELD) gBonus=1.5f;
            else if (pk.kind==BOT_ITEM_WEAPON && (pk.bin==SITHBIN_REPEATER
#ifdef JKBOT_MOTS_ACTIVE
                || (Main_bMotsCompat && pk.bin==JKBM_REPEATER)
#endif
            )) gBonus=1.2f;
            if (gBonus>0.0f && Bot_Distance(sp,it->position)<=4.2f) { w+=gBonus; break; }
        }
        spWeight[s]=w;
        openSpawns++;
    }
    if (!openSpawns) return -1;

    /* Find best nearby high-ground / choke overwatch graph node (never standing on a spawn!). */
    int bestNode=-1;
    flex_t bestScore=0.0f;
    rdVector3 bestWatch={0,0,0};
    for (int i=0;i<bot.nNodes;i++) {
        BotNode *n=&bot.nodes[i];
        if (i==start || distance[i]>=5.5f || n->avoidUntil>bot.now || nav.liftForNode[i] ||
            (n->sector->flags&SITH_SECTOR_UNDERWATER) || Bot_SkipFullHpHealthNode(self,n)) continue;
        /* Never stand directly on any spawn point (keeps it open for enemy spawn!). */
        int blocksSpawn=0;
        for (int s=0;s<nav.spawnCount;s++) {
            if (Bot_Distance(n->pos,nav.spawns[s].pos)<0.85f) { blocksSpawn=1; break; }
        }
        if (blocksSpawn) continue;

        flex_t coverScore=0.0f;
        int seenSpawns=0;
        rdVector3 primaryWatch={0,0,0};
        flex_t primaryBest=0.0f;
        for (int s=0;s<nav.spawnCount && s<32;s++) {
            if (spWeight[s]<=0.0f) continue;
            rdVector3 sp=nav.spawns[s].pos;
            flex_t d=Bot_Distance(n->pos,sp);
            if (d<1.1f || d>5.2f) continue;
            rdVector3 spEye={sp.x,sp.y,sp.z+0.08f};
            rdVector3 nEye={n->pos.x,n->pos.y,n->pos.z+0.06f};
            if (!Bot_Clear(NULL,n->sector,nEye,spEye,0.02f,1)) continue;
            flex_t dz=n->pos.z-sp.z;
            flex_t sc=spWeight[s]*(dz>0.15f ? (2.6f+Bot_Clamp(dz,0.0f,1.4f)*1.5f) : (dz>=-0.10f ? 1.1f : 0.45f));
            coverScore+=sc;
            seenSpawns++;
            if (sc>primaryBest) { primaryBest=sc; primaryWatch=sp; }
        }
        if (!seenSpawns) continue;
        if (seenSpawns>=2) coverScore+=(flex_t)(seenSpawns-1)*2.0f;
        flex_t total=coverScore/(0.9f+0.35f*distance[i]);
        if (total>bestScore) {
            bestScore=total; bestNode=i; bestWatch=primaryWatch;
        }
    }
    if (bestNode>=0 && watchPosOut) *watchPosOut=bestWatch;
    return bestNode;
}

/* A route destination never becomes a combat target or companion sighting.
   Select a reachable anchor inside a living opponent's sector. */
static int Bot_ElitePursuit(SithThing *self,int start,const flex_t *distance,int *slot)
{
    if (!bot.elite || nav.objective!=BOT_OBJECTIVE_NONE || self->actorParams.health<40 ||
        companion.policy.mode==CP_RESOURCE || companion.policy.mode==CP_RECOVER || Bot_Starved(self)) return -1;
    int sightOn=sithInventory_IsInventoryActivated(self,SITHBIN_F_SEEING);
    int best=-1;
    flex_t lowest=1e20f;
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        if (!Bot_EnemyBase(self,(int)i) || Bot_IsPeaceful(self,(int)i)) continue;
        SithThing *t=jkPlayer_playerInfos[i].pLocalPlayer;
        if (!t || t->actorParams.health<=0) continue;
        rdVector3 targetPos=t->position;
        SithSector *targetSector=t->sector;
        if (bot.fairPerception && !sightOn) {
            if (bot.seenSlotAt[i]<=0 || bot.now-bot.seenSlotAt[i]>6.0f) continue;
            targetPos=bot.seenSlotPos[i];
            targetSector=Bot_SectorAt(&targetPos,NULL);
        }
        for (int j=0;j<bot.nNodes;j++) {
            BotNode *n=&bot.nodes[j];
            if (j==start || n->avoidUntil>bot.now ||
                nav.liftForNode[j] || distance[j]>=1e19f) continue;
            if (targetSector && n->sector!=targetSector) continue;
            flex_t remaining=Bot_Distance(n->pos,targetPos);
            if (!targetSector && remaining>2.0f) continue;
            flex_t cost=distance[j]+remaining*2.0f;
            if (Bot_Disarmed(t)) cost*=0.60f; /* resupply: bare hands first */
            if (companion.policy.net && companion.policy.net==jkPlayer_playerInfos[i].playerNetId &&
                companion.policy.guid==t->guid && companion.policy.signature==t->signature) cost*=0.60f;
            if (cost<lowest) { lowest=cost; best=j; *slot=(int)i; }
        }
    }
#ifdef JKBOT_SBX_ACTIVE
    if (best<0 && Bot_SbxActive()) best=Bot_SbxPursuitFallbackNode(self,start,distance,slot);
#endif
    return best;
}

static void Bot_CheckPursuit(SithThing *self)
{
    if (!nav.pursuitNet) return;
    if (Bot_EnemyBase(self,nav.pursuitSlot) && !Bot_IsPeaceful(self,nav.pursuitSlot)) {
        SithPlayer *player=&jkPlayer_playerInfos[nav.pursuitSlot];
        SithThing *t=player->pLocalPlayer;
        int perceived=!bot.fairPerception || sithInventory_IsInventoryActivated(self,SITHBIN_F_SEEING) ||
            (bot.seenSlotAt[nav.pursuitSlot]>0 && bot.now-bot.seenSlotAt[nav.pursuitSlot]<=6.0f);
        if (perceived && player->playerNetId==nav.pursuitNet && t->guid==nav.pursuitGuid &&
            t->signature==nav.pursuitSignature && t->actorParams.health>0 &&
            self->actorParams.health>=40 && companion.policy.mode!=CP_RESOURCE &&
            companion.policy.mode!=CP_RECOVER) return;
    }
    nav.pursuitNet=0; bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
}

static int Bot_SetRoute(int start,int goal,const int *parent)
{
    transfer.routeStart=start;
    if (goal!=bot.goal) bot.goalSetAt=bot.now;
    bot.goal=goal; bot.routeCount=bot.routePos=0;
    if (goal<0) return 0;
    int reverse[BOT_PATH], n=0, v=goal;
    while (v>=0 && v!=start && n<BOT_PATH) { reverse[n++]=v; v=parent[v]; }
    if (v!=start) { bot.goal=-1; return 0; }
    if (!n) bot.route[bot.routeCount++]=goal;
    while (n>0) bot.route[bot.routeCount++]=reverse[--n];
    return 1;
}

static void Bot_Plan(SithThing *self)
{
    BotGoalPaths all,restricted;
    const BotGoalPaths *safe=Bot_SearchGoalPaths(self,&all,&restricted), *chosen=&all;
    const flex_t *distance=all.distance;
    int start=all.start,goal=-1;
    nav.supplyApproach.lastResortGoal=0;
    if (start<0) { bot.nextPlan=bot.now+0.4f; return; }
    bot.nextPlan=bot.now+1.0f;
    if (Bot_Distance(bot.nodes[start].pos,self->position)<0.22f) bot.nodes[start].visited=bot.now;
    Bot_UpdateObjective(self);
    if (nav.ctf && (nav.objective==BOT_OBJECTIVE_INTERCEPT || nav.objective==BOT_OBJECTIVE_ESCORT))
        bot.nextPlan=bot.now+0.45f;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat && nav.ktfy && nav.objective!=BOT_OBJECTIVE_AIR)
        Bot_MotsKtfyUpdateObjective(self,distance);
#endif
    if (nav.ctf && bot.graphDone && self->actorParams.pPlayer &&
        nav.coverageTeam!=(int)self->actorParams.pPlayer->teamNum)
        Bot_NavCoverage(self);
    if (nav.objectiveValid || nav.objective==BOT_OBJECTIVE_AIR) goal=Bot_ObjectiveNode(self,distance);
    nav.objectiveRouteNode=goal;
    if (goal>=0 && self->actorParams.health<30 && !Bot_ObjectiveUrgent(self)) {
        flex_t best=0;
        for (int i=0;i<bot.nNodes;i++) if (distance[i]<2.0f && bot.nodes[i].avoidUntil<=bot.now) {
            flex_t value=Bot_ItemValue(self,bot.nodes[i].item);
            if (value>=10 && value/(0.6f+distance[i])>best) { best=value/(0.6f+distance[i]); goal=i; }
        }
    }
    int oldPursuit=nav.pursuitNet!=0, pursuitSlot=-1;
    nav.pursuitNet=0;
    int pursuit=goal<0 ? Bot_ElitePursuit(self,start,distance,&pursuitSlot) : -1;
    /* Keep an unreached goal even after it becomes the nearest start node. */
    if (goal<0 && pursuit<0 && !oldPursuit && bot.goal>=0 && bot.goal<bot.nNodes) {
        BotNode *prior=&bot.nodes[bot.goal];
        flex_t value=Bot_GoalPickup(self,prior);
        const BotGoalPaths *paths=safe!=&all && Bot_OptionalPatrolNode(self,prior,value) ? safe : &all;
        /* A place kept only for exploring must still be worth exploring. */
        int worth=!Bot_SkipFullHpHealthNode(self,prior) && (prior->item>=0 ? value>0.05f :
            !(prior->sector->flags&SITH_SECTOR_UNDERWATER) || BT(EXPLORE_WET)>0);
        if (paths->distance[bot.goal]<1e19f && prior->avoidUntil<=bot.now && bot.now-bot.goalSetAt<BT(GOAL_HOLD) &&
            (Bot_Distance(self->position,prior->pos)>0.11f || Bot_PickupNeedsContact(self,prior)) && worth) {
            goal=bot.goal; chosen=paths;
        }
    }
    if (goal<0 && pursuit<0) {
        rdVector3 watchPos={0,0,0};
        int owNode=Bot_SpawnOverwatchNode(self,start,distance,&watchPos);
        if (owNode>=0) {
            goal=owNode; chosen=&all;
            nav.overwatchNode=owNode; nav.overwatchPos=watchPos;
            nav.overwatchUntil=bot.now+4.0f;
            bot.tele.spawnOverwatch++;
        }
    }
    if (goal<0) {
        /* Nearby high-value pickups can still outrank an opponent across
           the map. A pursuit goal gets no bonus for an unreachable shortcut. */
        flex_t best=-1e20f,backupScore=-1e20f;
        int backup=-1;
        if (pursuit>=0) {
            goal=pursuit; best=BT(PURSUIT)/(0.8f+0.22f*distance[pursuit]);
        }
        for (int i=0;i<bot.nNodes;i++) {
            BotNode *n=&bot.nodes[i];
            if (distance[i]>=1e19f || n->avoidUntil>bot.now || nav.liftForNode[i] ||
                Bot_SkipFullHpHealthNode(self,n) ||
                (Bot_Distance(self->position,n->pos)<0.20f &&
                 (!Bot_PickupNeedsContact(self,n) || Bot_ItemValue(self,n->item)<=0.05f))) continue;
            flex_t unseen=Bot_Clamp((bot.now-n->visited)/30.0f,0.0f,1.0f);
            flex_t pickup=Bot_GoalPickup(self,n), exploration=BT(EXPLORE)*unseen+Bot_Unit()*0.4f;
            if (n->sector->flags&SITH_SECTOR_UNDERWATER) exploration*=BT(EXPLORE_WET);
            const BotGoalPaths *paths=safe!=&all && Bot_OptionalPatrolNode(self,n,pickup) ? safe : &all;
            if (paths->distance[i]>=1e19f) {
                /* If this crossing is the only way to move, keep a dry
                   exploration destination without rewarding the extra gun. */
                if (!(n->sector->flags&SITH_SECTOR_UNDERWATER) && !Bot_WetDestination(n)) {
                    flex_t score=exploration/(0.8f+0.42f*distance[i]);
                    if (score>backupScore) { backupScore=score; backup=i; }
                }
                continue;
            }
            flex_t value=pickup+exploration;
            if (companion.policy.mode==CP_PRESSURE && companion.hasPursuit &&
                bot.now-companion.pursuitTime<=3.0f) {
                flex_t separation=Bot_Distance(n->pos,companion.pursuitAt);
                value+=(4.0f+3.0f*companion.policy.risk)/(0.5f+separation);
            }
            flex_t travelCost=companion.policy.mode ? 0.56f-0.28f*companion.policy.risk : BT(TRAVEL_COST);
            flex_t score=value/(0.8f+paths->distance[i]*travelCost);
            if (score>best) { best=score; goal=i; chosen=paths; }
        }
        if (goal<0 && backup>=0) {
            goal=backup; chosen=&all; nav.supplyApproach.lastResortGoal=backup+1;
        }
    }
    if (goal>=0 && goal==pursuit) {
        SithPlayer *player=&jkPlayer_playerInfos[pursuitSlot];
        nav.pursuitSlot=pursuitSlot; nav.pursuitNet=player->playerNetId;
        nav.pursuitGuid=player->pLocalPlayer->guid; nav.pursuitSignature=player->pLocalPlayer->signature;
        bot.nextPlan=bot.now+0.4f; chosen=&all;
    }
    /* Strictly eliminate residual full-HP healthpack goals (e.g. pursuit or CTF
       objective anchored onto a +healthpack node): substitute closest valid
       non-healthpack neighbor so fullhp_hp stays strictly 0! */
    if (goal>=0 && goal<bot.nNodes && Bot_SkipFullHpHealthNode(self,&bot.nodes[goal])) {
        int alt=-1; flex_t altD=1e20f;
        BotNode *gn=&bot.nodes[goal];
        for (int e=0;e<gn->nEdges;e++) {
            int nb=gn->edges[e].to;
            if (nb>=0 && nb<bot.nNodes && chosen->distance[nb]<1e19f &&
                !Bot_SkipFullHpHealthNode(self,&bot.nodes[nb])) {
                flex_t nd=Bot_Distance(gn->pos,bot.nodes[nb].pos);
                if (nd<altD) { altD=nd; alt=nb; }
            }
        }
        if (alt>=0) goal=alt;
        else return;
    }
    if (goal<0 || goal>=bot.nNodes) return;
    if (!Bot_SetRoute(chosen->start,goal,chosen->parent)) return;
    /* Preserve the start anchor as waypoint 0 whenever corner/baffle geometry
       blocks the direct chord from self->position to route[0] (e.g. exiting an
       offset doorway like rats.jkl Sec 148/149 -> 151 -> 153). */
    if (chosen->start>=0 && chosen->start<bot.nNodes && chosen->start!=goal &&
        bot.routeCount>0 && bot.routeCount<BOT_PATH) {
        int first=bot.route[0];
        if (first>=0 && first<bot.nNodes &&
            Bot_Horizontal(Bot_Sub(bot.nodes[chosen->start].pos,self->position))>=0.08f &&
            Bot_Clear(NULL,self->sector,self->position,bot.nodes[chosen->start].pos,0.055f,1) &&
            !Bot_Clear(NULL,self->sector,self->position,bot.nodes[first].pos,0.062f,1)) {
            memmove(&bot.route[1],&bot.route[0],(size_t)bot.routeCount*sizeof(bot.route[0]));
            bot.route[0]=chosen->start;
            bot.routeCount++;
        }
    }
    if (nav.ctf && nav.objective==BOT_OBJECTIVE_RETURN && nav.spawnCount>0) {
        for (unsigned ei=0;ei<jkPlayer_maxPlayers && ei<JKPLAYER_NUM_INFOS;ei++) {
            if (bot.enemyDeadAt[ei]>0.0f && bot.now-bot.enemyDeadAt[ei]<=8.0f) {
                bot.tele.ctfSpawnAvoids++; break;
            }
        }
    }
    if (goal>=0 && goal<bot.nNodes && Bot_SkipFullHpHealthNode(self,&bot.nodes[goal]))
        bot.tele.fullHpHealthRoutes++;
    Bot_BrainGoal(self,goal,chosen->distance[goal],nav.objective);
    if (nav.objective!=nav.loggedObjective || (nav.ctf && bot.now>=nav.nextObjectiveLog)) {
        nav.loggedObjective=nav.objective; nav.nextObjectiveLog=bot.now+10;
        fprintf(stderr,"BOT_OBJECTIVE name=%s mode=%d team=%d goal=%d distance=%.2f\n",
            bot.name,nav.objective,nav.objectiveTeam,goal,(double)distance[goal]);
        fflush(stderr);
    }
}
