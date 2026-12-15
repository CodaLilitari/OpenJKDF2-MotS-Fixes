/* Level traps: the switch-sprung hazards of the stock multiplayer levels.
 *
 *   Canyon Oasis     00_lightning.cog: the switch arms the grated ramp. The
 *                    next player to step onto it sets three emitters firing
 *                    Force Lightning (13 a bolt, 1.5 units) every half
 *                    second until someone steps off. Pressed again, it
 *                    disarms.
 *   Nar Shaddaa      m2_dettrap.cog: each of four switches throws eight
 *                    thermal detonators (3 s fuse, 75 within 0.45) from four
 *                    spots, then resets. m2_turrettrap.cog: four ceiling
 *                    turrets fire five auto-aimed volleys.
 *                    m2_ffieldswitch.cog: a force field across the passage
 *                    by the turret room, on at the start. While it is on
 *                    nothing passes it and touching it takes 5 to 10 a
 *                    quarter second. A switch on either side turns it off
 *                    or on again.
 *   Bespin           m4_reactorthrust.cog: the reactor switch thrusts anyone
 *                    in the reactor shaft straight up for a door cycle.
 *   Blades of Death  m5_fandamage.cog: the fan takes 125 a half second from
 *                    anyone in its pit unless a switch has stopped it, for
 *                    11.5 s. Only kept clear of; it has nothing to spring.
 *
 * A trap is recognised by the symbol names of its COG, whose values the
 * level gives every machine. On a client a level COG's messages run on the
 * server, so the COG's own variables never change here. The switch frames
 * the server sets do reach every machine (SetWallCel synchronises the
 * surface), and they say whether a trap is ready (frame 0) or live (frame 1;
 * the fan runs at frame 0). A force field's state arrives the same way: the
 * surface update carries its adjoin's flags, and the field is open while
 * they allow movement. trap_avoid keeps a bot out of a live trap's zone,
 * walks it out of one it is caught in and stops it pressing a trap's switch
 * by accident. trap_use lets it spring one now and then: an opponent in the
 * zone, no teammate there, the bot clear of it and the switch a short walk
 * away. trap_disarm has a bot switch an armed ramp back off once it has
 * stood armed a while with no opponent near it. field_switch prices a way
 * through a field that is on as the walk by the switch on that side, sends
 * the bot to press it first, and keeps it from walking into the field.
 * Pressing a switch is the stock use key, from where a player stands.
 */

#define BOT_TRAPS 28
#define BOT_TRAP_POINTS 4
#define BOT_TRAP_REST 25.0f
/* An ambush gets this long before anyone takes it back down. */
#define BOT_TRAP_SETTLE 25.0f
#define BOT_FIELDS 32
#define BOT_GATES 384
#define BOT_GATE_PAIRS 2048
/* field_switch: the longest walk to a field's switch worth making; past it
   the field is a wall from that side. */
#define BOT_FIELD_REACH 45.0f

enum { BOT_TRAP_LIGHTNING=1, BOT_TRAP_DETONATORS, BOT_TRAP_TURRETS, BOT_TRAP_REACTOR, BOT_TRAP_FAN, BOT_TRAP_FIELD, BOT_TRAP_MANUAL_TURRET, BOT_TRAP_CONSOLE };
static const char *const botTrapKinds[]={"none","lightning","detonators","turrets","reactor","fan","field","manual_turret","console"};
/* What a run to a switch is for, and what it is called once done. */
enum { BOT_TRAP_SPRING, BOT_TRAP_DISARM, BOT_TRAP_OPEN };
static const char *const botTrapPurposes[]={"spring","disarm","open"};
static const char *const botTrapDone[]={"sprung","disarmed","opened"};

typedef struct BotTrap {
    int kind, cog, button, button2, thing, sector[16], points;
    rdVector3 point[BOT_TRAP_POINTS], facing[BOT_TRAP_POINTS];
    SithSector *pointSector[BOT_TRAP_POINTS];
    flex_t reach, cone, offTime;
    rdVector3 aim;          /* the switch's centre, for the activation ray */
    BotNode stand;          /* where a player stands to press it */
    int standNode, usable, zoneNodes;
    rdVector3 zoneCenter;   /* centroid of zone nodes (or emitter points) */
    int cel, changed, live; /* switch frame last read, whether a change was seen */
    int field, side;        /* a field's switch: which field, and which side of it */
    flex_t celSince, nextTry, nextOpenLog, nextBaitLog;
} BotTrap;

/* A force field: its two faces (one each way through the same opening),
   the plane of the first, whose normal points to its own sector's side. */
typedef struct BotField {
    int surface[2], doorThing, gates, hugging, through, against, breakable, fallback; /* breakable: 0=field, 1=slashgrate, 2=glass */
    rdVector3 center, normal;
    flex_t failedUntil[2]; /* per side: no switch/break run from there until then */
    int fails[2];          /* per side: runs failed in a row */
} BotField;
/* A gate leg through a field, the side of its start (1 along the normal)
   and the walk by that side's switch while the field is on. */
typedef struct BotGate { int from, to, field, side; flex_t detour; } BotGate;

static struct {
    BotTrap list[BOT_TRAPS];
    uint32_t zone[BOT_NODES];
    uint32_t fanEdge[BOT_NODES];
    BotField fields[BOT_FIELDS];
    BotGate gates[BOT_GATES];
    unsigned char gateNode[BOT_NODES];
    int count, bound, use, phase, presses, exitNode, purpose, startCel, fanLive;
    int nFields, nGates, blockGates; /* 1: closed gates are walls, 2: every gate is */
    int resumeGoal;                  /* where a run to open a field was headed */
    flex_t nextScan, nextConsider, nextEscape, until, pressedAt, routeAt, health, nextGateCheck, resumeSetAt;
    flex_t dist, nextDetours;        /* the run's walk when it began; when gate prices are next brought up to date */
} traps;

static SithCogSymbol *Bot_CogSymbol(sithCog *cog,const char *name)
{
#ifndef COG_CRC32_SYMBOL_NAMES
    if (!cog || !cog->pSymbolTable || !cog->pSymbolTable->aSymbols) return NULL;
    SithCogSymbolTable *table=cog->pSymbolTable;
    for (uint32_t i=0;i<table->numUsedSymbols && i<table->tableSize;i++) {
        SithCogSymbol *symbol=&table->aSymbols[i];
        if (symbol->pName && Bot_NameIs(symbol->pName,name)) return symbol;
    }
#else
    (void)cog; (void)name;
#endif
    return NULL;
}
static flex_t Bot_CogFlex(sithCog *cog,const char *name,flex_t otherwise)
{
    SithCogSymbol *symbol=Bot_CogSymbol(cog,name);
    if (symbol && symbol->val.type==SITHCOG_VALUE_FLOAT) return (flex_t)symbol->val.dataAsFloat[0];
    if (symbol && symbol->val.type==SITHCOG_VALUE_INT) return (flex_t)symbol->val.data[0];
    return otherwise;
}
static int Bot_CogSurface(sithCog *cog,const char *name)
{
    int i=Bot_CogReference(cog,name);
    return i>=0 && i<bot.world->numSurfaces ? i : -1;
}
static int Bot_CogSector(sithCog *cog,const char *name)
{
    int i=Bot_CogReference(cog,name);
    return i>=0 && i<bot.world->numSectors ? i : -1;
}

/* Open while both faces let a body through (or switch-door is at frame 1). */
static int Bot_FieldOpen(const BotField *f)
{
    if (f->doorThing>=0) {
        const SithThing *d=Bot_NavThing(f->doorThing);
        if (!d || (d->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED)) ||
            !d->trackParams.aFrames || d->trackParams.loadedFrames<2) return 1;
        return Bot_Distance(d->position,d->trackParams.aFrames[1].pos)<0.08f;
    }
    for (int k=0;k<2;k++) {
        const SithSurface *s=&bot.world->surfaces[f->surface[k]];
        if (!s->pAdjoin || !(s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT)) return 0;
    }
    return 1;
}

/* A trap's switch frame; a field's "frame" is 1 while it is open. */
static int Bot_TrapCel(const BotTrap *t)
{
    if (t->kind==BOT_TRAP_FIELD) return Bot_FieldOpen(&traps.fields[t->field]);
    if (t->button<0) return 0;
    return bot.world->surfaces[t->button].surfaceInfo.face.wallCel==1 ? 1 : 0;
}

static int Bot_CtfSwitchSurface(const SithSurface *surface)
{
    if (!nav.ctf || !surface || !bot.world || !bot.world->surfaces) return 0;
    int sidx=(int)(surface-bot.world->surfaces);
    if (sidx<0 || sidx>=bot.world->numSurfaces) return 0;
    for (int i=0;i<bot.world->numCogs;i++) {
        sithCog *cog=&bot.world->aCogs[i];
#ifdef SITH_DEBUG_STRUCT_NAMES
        if (!cog->pScript ||
            (!Bot_NameIs(cog->pScript->aName,"ctf_main.cog") &&
             !(Main_bMotsCompat && Bot_NameIs(cog->pScript->aName,"br_ctf_main.cog")))) continue;
        static const char *syms[]={"switch","limit1","limit2","limit3"};
        for (int k=0;k<4;k++) if (Bot_CogSurface(cog,syms[k])==sidx) return 1;
#else
        (void)cog;
#endif
    }
    return 0;
}

static int Bot_CameraConsoleThing(int thingIdx)
{
    if (thingIdx<0 || !bot.world) return 0;
    for (int i=0;i<bot.world->numCogs;i++) {
        sithCog *cog=&bot.world->aCogs[i];
        if (!Bot_CogSymbol(cog,"camera")) continue;
        if (Bot_CogReference(cog,"console")==thingIdx ||
            Bot_CogReference(cog,"switch")==thingIdx) return 1;
    }
    return 0;
}

static int Bot_TrapButton(const SithSurface *surface)
{
    if (!surface || !bot.world) return 0;
    if (Bot_CtfSwitchSurface(surface)) return 1;
    for (int i=0;i<traps.count;i++) {
        const BotTrap *t=&traps.list[i];
        if ((t->button>=0 && surface==&bot.world->surfaces[t->button]) ||
            (t->button2>=0 && surface==&bot.world->surfaces[t->button2])) return 1;
    }
    return 0;
}

static int Bot_TrapThing(const SithThing *thing)
{
    if (!thing || !bot.world || !bot.world->aThings) return 0;
    int tidx=(int)(thing-bot.world->aThings);
    if (Bot_CameraConsoleThing(tidx)) return 1;
    if (Bot_CustomCtfDoorLockedThing(sithPlayer_g_pLocalPlayerThing,thing)) return 1;
    for (int i=0;i<traps.count;i++) {
        const BotTrap *t=&traps.list[i];
        if (t->thing>=0 && thing==Bot_NavThing(t->thing)) return 1;
    }
    return 0;
}

/* How far a point on a face's plane lies inside all of its edges
   (negative outside). Stock faces are convex. */
static flex_t Bot_FaceInside(SithSurface *s,rdVector3 p)
{
    rdFace *face=&s->surfaceInfo.face;
    rdVector3 n=face->normal, c;
    if (face->numVertices<3 || !Bot_FaceCenter(s,&c)) return -1e20f;
    flex_t least=1e20f;
    for (unsigned int j=0;j<face->numVertices;j++) {
        rdVector3 v0=bot.world->aVertices[face->vertexPosIdx[j]];
        rdVector3 v1=bot.world->aVertices[face->vertexPosIdx[(j+1)%face->numVertices]];
        rdVector3 e=Bot_Sub(v1,v0), m={n.y*e.z-n.z*e.y,n.z*e.x-n.x*e.z,n.x*e.y-n.y*e.x};
        flex_t len=Bot_Len(m);
        if (len<1e-6f) continue;
        m.x/=len; m.y/=len; m.z/=len;
        if (Bot_Dot(Bot_Sub(c,v0),m)<0) { m.x=-m.x; m.y=-m.y; m.z=-m.z; }
        flex_t d=Bot_Dot(Bot_Sub(p,v0),m);
        if (d<least) least=d;
    }
    return least;
}

static flex_t Bot_FieldSide(const BotField *f,rdVector3 p)
{ return Bot_Dot(Bot_Sub(p,f->center),f->normal); }

/* Where a straight leg meets a field's plane, and how far inside its face. */
static int Bot_FieldCross(const BotField *f,rdVector3 a,rdVector3 b,rdVector3 *at,flex_t *inside)
{
    flex_t sa=Bot_FieldSide(f,a), sb=Bot_FieldSide(f,b);
    if ((sa>0)==(sb>0) || fabsf(sa-sb)<1e-6f) return 0;
    *at=Bot_Mix(a,b,sa/(sa-sb));
    *inside=Bot_FaceInside(&bot.world->surfaces[f->surface[0]],*at);
    return 1;
}

/* A leg goes through a field where it meets the face, or passes its edge
   closer than a body's breadth. */
static flex_t Bot_FieldReach(void)
{
    const SithThing *self=sithPlayer_g_pLocalPlayerThing;
    return self && self->moveSize>=0.02f && self->moveSize<=0.25f ? self->moveSize : 0.065f;
}
static int Bot_FieldBlocks(int from,int to)
{
    for (int i=0;i<traps.nFields;i++) {
        if (traps.fields[i].fallback) continue;
        rdVector3 at; flex_t inside;
        if (Bot_FieldCross(&traps.fields[i],bot.nodes[from].pos,bot.nodes[to].pos,&at,&inside) && inside>-Bot_FieldReach()) return 1;
    }
    return 0;
}

/* When a field kept its existing open edges as fallback (gates==0), block them
   dynamically only while the field's adjoin is actually closed at runtime. */
static int Bot_ClosedFallbackField(int from,int to)
{
    if (!traps.nFields) return 0;
    for (int i=0;i<traps.nFields;i++) {
        const BotField *f=&traps.fields[i];
        if (!f->fallback || f->breakable || Bot_FieldOpen(f)) continue;
        rdVector3 at; flex_t inside;
        if (Bot_FieldCross(f,bot.nodes[from].pos,bot.nodes[to].pos,&at,&inside) && inside>-Bot_FieldReach()) return 1;
    }
    return 0;
}

static flex_t Bot_GateCost(int from,int to)
{
    for (int g=0;g<traps.nGates;g++) {
        const BotGate *gate=&traps.gates[g];
        if (gate->from!=from || gate->to!=to) continue;
        const BotField *f=&traps.fields[gate->field];
        if (traps.blockGates>1) return -1;
        if (Bot_FieldOpen(f)) return 0;
        if (f->breakable) {
            if (traps.blockGates || bot.now<f->failedUntil[gate->side>0 ? 0 : 1]) return -1;
            return gate->detour;
        }
        /* On: a walk by this side's switch first, unless a run is already
           under way or the switch could not be worked lately. */
        if (traps.blockGates || traps.use || !BT_ON(FIELD_SWITCH) || gate->detour>=1e19f ||
            bot.now<f->failedUntil[gate->side>0 ? 0 : 1]) return -1;
        return gate->detour;
    }
    return -1;
}

static int Bot_GateBreakInfo(int from,int to,int *kindOut,rdVector3 *centerOut,rdVector3 *normalOut,int *sideOut,int *fieldOut)
{
    for (int g=0;g<traps.nGates;g++) {
        const BotGate *gate=&traps.gates[g];
        if (gate->from!=from || gate->to!=to) continue;
        const BotField *f=&traps.fields[gate->field];
        if (!f->breakable) return 0;
        if (kindOut) *kindOut=f->breakable;
        if (centerOut) *centerOut=f->center;
        if (normalOut) *normalOut=f->normal;
        if (sideOut) *sideOut=gate->side;
        if (fieldOut) *fieldOut=gate->field;
        return 1;
    }
    return 0;
}

static int Bot_GateBreakOpen(int field)
{
    if (field<0 || field>=traps.nFields) return 1;
    return Bot_FieldOpen(&traps.fields[field]);
}

static void Bot_FieldFailed(BotField *f,int side);
static void Bot_GateBreakFail(int field,int side)
{
    if (field>=0 && field<traps.nFields) Bot_FieldFailed(&traps.fields[field],side);
}

/* Where a stock +grenade2 thrown from a spot first meets the level: its
   template velocity turned by the spot's orientation, gravity and air drag,
   in 20 ms steps. */
static int Bot_TrapThrow(SithThing *self,SithThing *spot,const SithThing *grenade,rdVector3 *landing,SithSector **where)
{
    rdVector3 v0=grenade ? grenade->physicsParams.vel : (rdVector3){0,2.0f,1.5f};
    flex_t drag=grenade && grenade->physicsParams.airDrag>0 ? grenade->physicsParams.airDrag : 0.8f;
    rdVector3 v={spot->orient.rvec.x*v0.x+spot->orient.lvec.x*v0.y+spot->orient.uvec.x*v0.z,
                 spot->orient.rvec.y*v0.x+spot->orient.lvec.y*v0.y+spot->orient.uvec.y*v0.z,
                 spot->orient.rvec.z*v0.x+spot->orient.lvec.z*v0.y+spot->orient.uvec.z*v0.z};
    rdVector3 p=spot->position;
    SithSector *sector=spot->sector;
    flex_t g=bot.world->gravity>0 ? bot.world->gravity : 4.0f, dt=0.02f;
    for (int i=0;i<250 && sector;i++) {
        rdVector3 next={p.x+v.x*dt,p.y+v.y*dt,p.z+v.z*dt};
        if (!Bot_Clear(self,sector,p,next,0.015f,1)) { *landing=p; *where=sector; return 1; }
        p=next; sector=Bot_SectorAt(&p,sector);
        v.x-=v.x*drag*dt; v.y-=v.y*drag*dt; v.z-=v.z*drag*dt+g*dt;
    }
    return 0;
}

/* Inside a trap's zone: its sectors, and within reach of a point (a
   detonator's landing, or an emitter's cone) with a clear line to it. */
static int Bot_TrapHolds(SithThing *self,const BotTrap *t,rdVector3 pos,SithSector *sector)
{
    for (int k=0;k<16 && t->sector[k]>=0;k++)
        if (sector && sector==&bot.world->aSectors[t->sector[k]]) return 1;
    for (int k=0;k<t->points;k++) {
        rdVector3 d=Bot_Sub(pos,t->point[k]);
        flex_t h=Bot_Horizontal(d), len=Bot_Len(d);
        if (len>t->reach) continue;
        if (t->kind==BOT_TRAP_DETONATORS || t->kind==BOT_TRAP_CONSOLE) {
            if (t->kind==BOT_TRAP_DETONATORS && fabsf(d.z)>0.6f) continue;
        } else {
            /* An auto-aimed emitter or manual turret takes what lies inside its view cone. */
            rdVector3 f=t->facing[k];
            flex_t fh=Bot_Horizontal(f);
            if (len<0.02f || fh<0.01f || h<0.001f) continue;
            flex_t vcone=t->kind==BOT_TRAP_MANUAL_TURRET ? (45.0f/BOT_DEG) : t->cone;
            if ((d.x*f.x+d.y*f.y)/(h*fh)<cosf(t->cone) || fabsf(atan2f(d.z,h))>vcone) continue;
        }
        if (t->pointSector[k] && Bot_Clear(self,t->pointSector[k],t->point[k],pos,0,1)) return 1;
    }
    return 0;
}

static int Bot_TrapNear(const BotTrap *t,int bit,rdVector3 pos,flex_t range)
{
    (void)t;
    for (int n=0;n<bot.nNodes;n++)
        if ((traps.zone[n]&bit) && Bot_Distance(bot.nodes[n].pos,pos)<range) return 1;
    return 0;
}

/* A spot in front of a wall switch with floor under it, from which the
   stock activation ray (eye along the view, moveSize+0.1 long) meets the
   switch, and the nearest graph node that walks onto it. */
static int Bot_TrapUseRayHitsThing(SithThing *self,SithSector *sector,rdVector3 floorPos,rdVector3 aimPos,const SithThing *target)
{
    rdVector3 eye=floorPos;
    eye.x+=self->actorParams.eyeOffset.x; eye.y+=self->actorParams.eyeOffset.y; eye.z+=self->actorParams.eyeOffset.z;
    rdVector3 look=Bot_Sub(aimPos,eye);
    flex_t len=Bot_Len(look);
    if (len<0.001f || len>self->moveSize+0.1f+target->collideSize+0.08f) return 0;
    look.x/=len; look.y/=len; look.z/=len;
    SithSector *eyeSec=Bot_SectorAt(&eye,sector);
    if (!eyeSec) return 0;
    int hitTarget=0;
    sithCollision_SearchForCollisions(eyeSec,self,&eye,&look,self->moveSize+0.1f,0.025f,RAYCAST_2);
    SithCollision *hit;
    while ((hit=sithCollision_PopStack())) {
        if ((hit->type&SITHCOLLISION_WORLD) && hit->surface && (hit->surface->flags&SITH_SURFACE_COG_LINKED)) break;
        if ((hit->type&SITHCOLLISION_THING) && hit->pThingCollided && hit->pThingCollided->type!=SITH_THING_ITEM &&
            hit->pThingCollided->type!=SITH_THING_WEAPON && (hit->pThingCollided->flags&SITH_TF_CAPTURED)) {
            if (hit->pThingCollided==target) hitTarget=1;
            break;
        }
    }
    sithCollision_DecreaseStackLevel();
    return hitTarget;
}

static int Bot_TrapStandThing(SithThing *self,BotTrap *t)
{
    SithThing *target=Bot_NavThing(t->thing);
    if (!target || !target->sector) return 0;
    t->aim=target->position;
    /* Order angles around the target, preferring behind the muzzle for manual
       turrets so the bot stays under cover behind a one-way wall. */
    rdVector3 back={-target->orient.lvec.x,-target->orient.lvec.y,0};
    flex_t bh=Bot_Horizontal(back);
    if (bh<0.01f) { back=(rdVector3){1,0,0}; } else { back.x/=bh; back.y/=bh; }
    static const flex_t relDeg[]={0,30,-30,60,-60,90,-90,120,-120,150,-150,180};
    flex_t rMin=Bot_Max(0.10f,self->collideSize+0.04f);
    flex_t rMax=Bot_Min(0.32f,self->moveSize+0.1f+target->collideSize+0.04f);
    for (unsigned a=0;a<sizeof(relDeg)/sizeof(relDeg[0]) && !t->usable;a++) {
        flex_t rad=relDeg[a]/BOT_DEG;
        rdVector3 dir={back.x*cosf(rad)-back.y*sinf(rad),back.x*sinf(rad)+back.y*cosf(rad),0};
        for (flex_t dist=rMin;dist<=rMax && !t->usable;dist+=0.025f) {
            rdVector3 p={target->position.x+dir.x*dist,target->position.y+dir.y*dist,target->position.z+0.12f}, floor;
            SithSector *sector=NULL;
            int fix=-1;
            SithSector *hint=Bot_SectorAt(&p,target->sector);
            if (!hint || !Bot_StandingFloor(p,hint,0.5f,&floor,&sector,0,&fix,0) || fix>=0) continue;
            if (!sithIntersect_IsSphereInSector(&floor,self->collideSize*0.65f,sector)) continue;
            if (!Bot_TrapUseRayHitsThing(self,sector,floor,t->aim,target)) continue;
            t->stand=(BotNode){.pos=floor,.sector=sector,.item=-1};
            t->usable=1;
        }
    }
    if (!t->usable) return 0;
    /* Ensure the stand sector itself has a connected graph anchor (e.g. a
       tight alcove like JHS sec 133 whose center is occupied by the turret). */
    int best=-1;
    flex_t nearest=1.4f;
    for (int i=0;i<bot.nNodes;i++) {
        BotNode *node=&bot.nodes[i];
        flex_t d=Bot_Distance(node->pos,t->stand.pos);
        int drop=0;
        if (d>=nearest || nav.liftForNode[i] || (node->sector->flags&SITH_SECTOR_UNDERWATER)) continue;
        if (d>0.03f && (!Bot_Walkable(node,&t->stand,&drop) || drop)) continue;
        best=i; nearest=d;
    }
    if (best<0 || nearest>0.25f) {
        int beforeNodes=bot.nNodes;
        int added=Bot_AddRawNode(t->stand.pos,t->stand.sector,-1);
        if (added>=beforeNodes) {
            int linked=0;
            for (int i=0;i<beforeNodes;i++) {
                if (nav.liftForNode[i] || (bot.nodes[i].sector->flags&SITH_SECTOR_UNDERWATER)) continue;
                if (Bot_Distance(bot.nodes[i].pos,bot.nodes[added].pos)>2.2f) continue;
                int drop=0;
                if (Bot_Walkable(&bot.nodes[i],&bot.nodes[added],&drop)) {
                    Bot_AddEdge(i,added,drop ? BOT_ROUTE_DROP : BOT_ROUTE_WALK); linked=1;
                }
                drop=0;
                if (Bot_Walkable(&bot.nodes[added],&bot.nodes[i],&drop)) {
                    Bot_AddEdge(added,i,drop ? BOT_ROUTE_DROP : BOT_ROUTE_WALK); linked=1;
                }
            }
            if (linked) best=added;
        } else if (added>=0) best=added;
    }
    t->standNode=best;
    t->usable=best>=0;
    return t->usable;
}

static int Bot_TrapStand(SithThing *self,BotTrap *t)
{
    if (t->thing>=0) return Bot_TrapStandThing(self,t);
    SithSurface *s=&bot.world->surfaces[t->button];
    rdVector3 n=s->surfaceInfo.face.normal, c;
    flex_t nh=Bot_Horizontal(n);
    if (!Bot_FaceCenter(s,&c) || nh<0.85f) return 0;
    n.x/=nh; n.y/=nh; n.z=0;
    t->aim=c;
    flex_t reach=self->moveSize+0.1f-0.015f;
    for (flex_t back=self->collideSize+0.02f;back<=reach && !t->usable;back+=0.02f) {
        rdVector3 p={c.x+n.x*back,c.y+n.y*back,c.z+0.02f}, floor, out;
        SithSector *sector;
        if (!Bot_Floor(p,s->pSector,0.6f,&floor,&sector)) continue;
        rdVector3 eye=floor; eye.z+=self->actorParams.eyeOffset.z;
        if (Bot_Distance(eye,c)>reach) continue;
        out=floor; out.x+=n.x*0.12f; out.y+=n.y*0.12f;
        if (!Bot_Clear(self,sector,out,floor,self->collideSize*0.85f,1)) continue;
        t->stand=(BotNode){.pos=floor,.sector=sector,.item=-1};
        t->usable=1;
    }
    if (!t->usable) return 0;
    int best=-1;
    flex_t nearest=1.2f;
    for (int i=0;i<bot.nNodes;i++) {
        BotNode *node=&bot.nodes[i];
        flex_t d=Bot_Distance(node->pos,t->stand.pos);
        int drop=0;
        if (d>=nearest || nav.liftForNode[i] || (node->sector->flags&SITH_SECTOR_UNDERWATER)) continue;
        if (d>0.03f && (!Bot_Walkable(node,&t->stand,&drop) || drop)) continue;
        best=i; nearest=d;
    }
    t->standNode=best;
    t->usable=best>=0;
    return t->usable;
}

/* Recognise one level COG as a trap by its symbol names. */
static int Bot_BindTrap(SithThing *self,int index,BotTrap *t)
{
    sithCog *cog=&bot.world->aCogs[index];
    memset(t,0,sizeof(*t));
    t->cog=index; t->button=t->button2=t->thing=-1; t->standNode=-1; t->cel=-1;
    for (int sk=0;sk<16;sk++) t->sector[sk]=-1;
    if (Main_bMotsCompat && Bot_CogSector(cog,"coreSector")>=0 &&
        (Bot_CogSymbol(cog,"switch0") || Bot_CogSymbol(cog,"switch"))) {
        t->kind=BOT_TRAP_REACTOR;
        t->sector[0]=Bot_CogSector(cog,"coreSector");
        t->button=Bot_CogSurface(cog,"switch0");
        if (t->button<0) t->button=Bot_CogSurface(cog,"switch");
        return t->sector[0]>=0 && t->button>=0;
    }
    if (Main_bMotsCompat && Bot_CogFlex(cog,"damage",0.0f)>=5.0f &&
        !Bot_CogSymbol(cog,"switch") && !Bot_CogSymbol(cog,"switch0") && !Bot_CogSymbol(cog,"switch1")) {
        int dsec=Bot_CogSector(cog,"damageSector");
        if (dsec<0) dsec=Bot_CogSector(cog,"damagesector");
        if (dsec<0) dsec=Bot_CogSector(cog,"sector");
        if (dsec>=0) {
            for (int ti=0;ti<traps.count;ti++) {
                BotTrap *ex=&traps.list[ti];
                if (ex->kind==BOT_TRAP_FAN && ex->button<0) {
                    for (int sk=0;sk<16;sk++) {
                        if (ex->sector[sk]==dsec) return 0;
                        if (ex->sector[sk]<0) {
                            ex->sector[sk]=dsec;
                            for (int n=0;n<bot.nNodes;n++) {
                                if (bot.nodes[n].sector==&bot.world->aSectors[dsec]) {
                                    traps.zone[n]|=(uint32_t)(1<<ti);
                                    ex->zoneNodes++;
                                }
                            }
                            return 0;
                        }
                    }
                }
            }
            t->kind=BOT_TRAP_FAN; t->sector[0]=dsec; t->button=-1;
            return 1;
        }
    }
    if (Bot_CogSymbol(cog,"fan_sc") && Bot_CogSymbol(cog,"ghost_fan")) {
        t->kind=BOT_TRAP_FAN; t->sector[0]=Bot_CogSector(cog,"fan_sc");
        t->button=Bot_CogSurface(cog,"switch1"); t->button2=Bot_CogSurface(cog,"switch2");
        t->offTime=Bot_CogFlex(cog,"fan_offtime",11.5f);
        return t->sector[0]>=0 && t->button>=0;
    }
    if (Bot_CogSymbol(cog,"sector0") && Bot_CogSymbol(cog,"door0") && Bot_CogSymbol(cog,"thrustspeed")) {
        t->kind=BOT_TRAP_REACTOR; t->sector[0]=Bot_CogSector(cog,"sector0"); t->sector[1]=Bot_CogSector(cog,"sector1");
        t->button=Bot_CogSurface(cog,"switch");
        return t->sector[0]>=0 && t->button>=0;
    }
    if (Bot_CogSymbol(cog,"turret1") && Bot_CogSymbol(cog,"ghost1")) {
        static const char *ghosts[]={"ghost1","ghost2","ghost3","ghost4"};
        t->kind=BOT_TRAP_TURRETS; t->button=Bot_CogSurface(cog,"switch");
        /* Bolts fly far; the auto-aim takes only what its view cone holds. */
        t->reach=6.0f; t->cone=Bot_CogFlex(cog,"autoaimxfov",90.0f)*0.5f/BOT_DEG;
        for (int k=0;k<4;k++) {
            SithThing *ghost=Bot_NavThing(Bot_CogReference(cog,ghosts[k]));
            if (!ghost || !ghost->sector) continue;
            t->pointSector[t->points]=ghost->sector;
            t->point[t->points]=ghost->position; t->facing[t->points++]=ghost->orient.lvec;
        }
        return t->button>=0 && t->points>0;
    }
    if (Bot_CogSymbol(cog,"tdg1") && Bot_CogSymbol(cog,"switch")) {
        static const char *spots[]={"tdg1","tdg2","tdg3","tdg4"};
        t->kind=BOT_TRAP_DETONATORS; t->button=Bot_CogSurface(cog,"switch");
        /* The blast reaches 0.45; a detonator thrown from a vent bounces
           off its edges and rolls on after landing. */
        t->reach=1.2f;
        int tpl=Bot_CogReference(cog,"proj_tpl");
        SithThing *grenade=tpl>=0 && tpl<bot.world->numThingTemplates ? &bot.world->aThingTemplates[tpl] : NULL;
        if (grenade && grenade->type!=SITH_THING_WEAPON) grenade=NULL;
        for (int k=0;k<4;k++) {
            SithThing *spot=Bot_NavThing(Bot_CogReference(cog,spots[k]));
            rdVector3 landing; SithSector *where;
            if (!spot || !spot->sector || !Bot_TrapThrow(self,spot,grenade,&landing,&where)) continue;
            t->pointSector[t->points]=where; t->point[t->points++]=landing;
        }
        return t->button>=0 && t->points>0;
    }
    if (Bot_CogSymbol(cog,"zapsector") && Bot_CogSymbol(cog,"switch0")) {
        static const char *ghosts[]={"ghost0","ghost1","ghost2"};
        t->kind=BOT_TRAP_LIGHTNING; t->sector[0]=Bot_CogSector(cog,"zapsector");
        t->button=Bot_CogSurface(cog,"switch0");
        /* +force_lightning reaches 1.5; the emitters auto-aim within 60. */
        t->reach=1.5f; t->cone=Bot_CogFlex(cog,"autoaimxfov",60.0f)*0.5f/BOT_DEG;
        for (int k=0;k<3;k++) {
            SithThing *ghost=Bot_NavThing(Bot_CogReference(cog,ghosts[k]));
            if (!ghost || !ghost->sector) continue;
            t->pointSector[t->points]=ghost->sector;
            t->point[t->points]=ghost->position; t->facing[t->points++]=ghost->orient.lvec;
        }
        return t->sector[0]>=0 && t->button>=0;
    }
    if (Bot_CogSymbol(cog,"turret") && (Bot_CogSymbol(cog,"autoAimXFOV") || Bot_CogSymbol(cog,"projectile"))) {
        /* Manual thing-activated turret (e.g. JHS TURRET.COG concussion cannon). */
        t->kind=BOT_TRAP_MANUAL_TURRET;
        t->thing=Bot_CogReference(cog,"turret");
        SithThing *tur=Bot_NavThing(t->thing);
        if (!tur || !tur->sector) return 0;
        t->reach=10.0f;
        t->cone=Bot_Min(160.0f,Bot_CogFlex(cog,"autoAimXFOV",90.0f))*0.5f/BOT_DEG;
        t->offTime=Bot_Max(0.35f,Bot_CogFlex(cog,"delay",0.5f));
        rdVector3 muzzle={tur->position.x+tur->orient.lvec.x*0.14f,
                          tur->position.y+tur->orient.lvec.y*0.14f,
                          tur->position.z+0.05f};
        SithSector *mSec=Bot_SectorAt(&muzzle,tur->sector);
        t->pointSector[0]=mSec ? mSec : tur->sector;
        t->point[0]=mSec ? muzzle : tur->position;
        t->facing[0]=tur->orient.lvec;
        t->points=1;
        return 1;
    }
    if (Bot_CogSymbol(cog,"console") && Bot_CogSymbol(cog,"td1")) {
        /* Remote trap console (e.g. JHS DETROLL-GRENADE / DESTRUCTION / RAILGUN / SEQCHRG2).
           Never bind if a camera-view script (00_camera.cog) shares the same console thing. */
        static const char *spots[]={"td1","td2","td3","td4"};
        t->kind=BOT_TRAP_CONSOLE;
        t->thing=Bot_CogReference(cog,"console");
        if (Bot_CameraConsoleThing(t->thing)) return 0;
        SithThing *con=Bot_NavThing(t->thing);
        if (!con || !con->sector) return 0;
        t->reach=3.2f;
        t->offTime=Bot_CogFlex(cog,"delay",8.0f)+4.0f;
        for (int k=0;k<4;k++) {
            SithThing *spot=Bot_NavThing(Bot_CogReference(cog,spots[k]));
            if (!spot || !spot->sector) continue;
            t->pointSector[t->points]=spot->sector;
            t->point[t->points++]=spot->position;
            if (t->sector[0]<0 && spot->sector!=con->sector) t->sector[0]=(int)spot->sector->id;
        }
        return t->points>0;
    }
    return 0;
}

static void Bot_TrapBindLog(const BotTrap *t,int index)
{
    const BotNode *beside=t->standNode>=0 ? &bot.nodes[t->standNode] : NULL;
    fprintf(stderr,"BOT_TRAP name=%s event=bind map=%s trap=%d kind=%s cog=%d switch=%d thing=%d cel=%d stand=%.3f,%.3f,%.3f stand_sector=%d node=%d node_pos=%.3f,%.3f,%.3f node_sector=%d usable=%d zone_nodes=%d points=%d",
        bot.name,bot.world->map_jkl_fname,index,botTrapKinds[t->kind],t->cog,t->button,t->thing,t->cel,
        (double)t->stand.pos.x,(double)t->stand.pos.y,(double)t->stand.pos.z,t->stand.sector ? (int)t->stand.sector->id : -1,
        t->standNode,beside ? (double)beside->pos.x : 0.0,beside ? (double)beside->pos.y : 0.0,beside ? (double)beside->pos.z : 0.0,
        beside ? (int)beside->sector->id : -1,t->usable,t->zoneNodes,t->points);
    for (int k=0;k<t->points;k++) fprintf(stderr," p%d=%.2f,%.2f,%.2f",k,(double)t->point[k].x,(double)t->point[k].y,(double)t->point[k].z);
    if (t->kind==BOT_TRAP_FIELD) fprintf(stderr," field=%d side=%d",t->field,t->side);
    fprintf(stderr,"\n");
}

/* One side of a gate leg, walked on its own side of the face. */
static int Bot_GateHalf(BotNode *a,BotNode *b)
{
    int drop=0;
    if (Bot_Horizontal(Bot_Sub(b->pos,a->pos))<0.03f) return fabsf(b->pos.z-a->pos.z)<0.1f;
    return Bot_WalkableSpan(a,b,&drop,0.001f) && !drop;
}

/* Whether a straight leg from node i to node j could be walked through a
   field's face if it were off: the body clears the face's edges where the
   leg meets it, there is floor just short of the face on either side, and
   each half is an ordinary walk that stops short of the face. */
static int Bot_GateWalk(BotField *f,int i,int j,flex_t r,int *forward,int *backward)
{
    BotNode *a=&bot.nodes[i], *b=&bot.nodes[j], near[2];
    rdVector3 at; flex_t inside;
    *forward=*backward=0;
    if (!Bot_FieldCross(f,a->pos,b->pos,&at,&inside)) return 0;
    if (f->breakable) {
        /* Raised window sills (e.g. JHS glass 250/301, 252/295) sit just below
           standing foot+0.12 height; check frame clearance at torso height too. */
        rdVector3 torso=at; torso.z+=0.08f;
        flex_t torsoInside=Bot_FaceInside(&bot.world->surfaces[f->surface[0]],torso);
        if (inside<-0.02f || torsoInside<r-0.01f) return 0;
    } else if (inside<r+0.01f) return 0;
    int liftA=nav.liftForNode[i]!=0, liftB=nav.liftForNode[j]!=0;
    for (int k=0;k<2;k++) {
        flex_t off=k ? -(r+0.02f) : r+0.02f;
        rdVector3 p={at.x+f->normal.x*off,at.y+f->normal.y*off,at.z+0.04f};
        SithSector *sector=NULL;
        memset(&near[k],0,sizeof(near[k]));
        int isLift=k ? liftB : liftA;
        if (f->breakable && isLift) {
            BotNode *end=k ? b : a;
            near[k].pos=(rdVector3){p.x,p.y,end->pos.z};
            near[k].sector=Bot_SectorAt(&near[k].pos,end->sector);
            if (!Bot_SectorSafe(near[k].sector)) near[k].sector=end->sector;
            near[k].item=-1;
        } else {
            int okGateFloor=Bot_Floor(p,(k ? b : a)->sector,0.6f,&near[k].pos,&sector);
            if (!okGateFloor || p.z-near[k].pos.z>(Main_bMotsCompat ? 0.36f : 0.035f)) {
                rdVector3 brFloor; SithSector *brSec=NULL;
                if (Bot_DoorPocketBridge(p,(k ? b : a)->sector,&brFloor,&brSec)) {
                    near[k].pos=brFloor; sector=brSec; okGateFloor=1;
                }
            }
            if (!okGateFloor) return 0;
            near[k].sector=sector; near[k].item=-1;
        }
    }
    if (fabsf(near[0].pos.z-near[1].pos.z)>(f->breakable ? 0.25f : BOT_STEP_UP)) return 0;
    int aTo0=(f->breakable && liftA) ? Bot_Clear(NULL,a->sector,a->pos,near[0].pos,0.045f,1) : Bot_GateHalf(a,&near[0]);
    int bTo1=(f->breakable && liftB) ? Bot_Clear(NULL,b->sector,b->pos,near[1].pos,0.045f,1) : Bot_GateHalf(b,&near[1]);
    int z0ToA=(f->breakable && liftA) ? Bot_Clear(NULL,near[0].sector,near[0].pos,a->pos,0.045f,1) : Bot_GateHalf(&near[0],a);
    int z1ToB=(f->breakable && liftB) ? Bot_Clear(NULL,near[1].sector,near[1].pos,b->pos,0.045f,1) : Bot_GateHalf(&near[1],b);
    *forward=aTo0 && z1ToB;
    *backward=bTo1 && z0ToA;
    return *forward || *backward;
}

static void Bot_GateAdd(int field,int from,int to,int side)
{
    BotNode *node=&bot.nodes[from];
    int before=node->nEdges;
    if (traps.nGates>=BOT_GATES) return;
    Bot_AddEdge(from,to,BOT_ROUTE_GATE);
    if (node->nEdges==before) return;
    traps.gates[traps.nGates++]=(BotGate){.from=from,.to=to,.field=field,.side=side,.detour=1e20f};
    traps.gateNode[from]=1; traps.fields[field].gates++;
}

typedef struct { int i, j; flex_t length; } BotGatePair;
static int Bot_GatePairOrder(const void *a,const void *b)
{
    flex_t x=((const BotGatePair*)a)->length, y=((const BotGatePair*)b)->length;
    return x<y ? -1 : x>y;
}

/* The graph learns the field once. No ordinary leg goes through its face,
   none ends against it (a body there touches the field while it is on),
   and a few gate legs cross it, spread along it, shortest first.
   NEVER delete existing open crossing edges if Bot_GateWalk builds 0 gates
   (or drops an existing crossing direction): keep them intact and enforce live
   adjoin passability via Bot_ClosedFallbackField instead. */
static void Bot_BuildGates(SithThing *self,int field)
{
    BotField *f=&traps.fields[field];
    SithSurface *face=&bot.world->surfaces[f->surface[0]];
    flex_t r=self->moveSize>=0.02f && self->moveSize<=0.25f ? self->moveSize : 0.065f;
    flex_t clear=f->breakable ? (r+0.005f) : (r+0.03f);
    static flex_t side[BOT_NODES];
    static unsigned char hugs[BOT_NODES];
    static BotGatePair pairs[BOT_GATE_PAIRS];
    for (int i=0;i<bot.nNodes;i++) {
        rdVector3 p=bot.nodes[i].pos;
        side[i]=Bot_FieldSide(f,p);
        rdVector3 onto={p.x-f->normal.x*side[i],p.y-f->normal.y*side[i],p.z-f->normal.z*side[i]};
        hugs[i]=fabsf(side[i])<clear && Bot_FaceInside(face,onto)>-r;
        f->hugging+=hugs[i];
    }
    int origFwd=0, origBwd=0;
    for (int i=0;i<bot.nNodes;i++) {
        BotNode *a=&bot.nodes[i];
        for (int k=0;k<a->nEdges;k++) {
            int j=a->edges[k].to; rdVector3 at; flex_t inside;
            if (j<0 || j>=bot.nNodes) continue;
            if (Bot_FieldCross(f,a->pos,bot.nodes[j].pos,&at,&inside) && inside>-r) {
                if (side[i]>0) origFwd++; else origBwd++;
            }
        }
    }
    int count=0;
    for (int i=0;i<bot.nNodes && count<BOT_GATE_PAIRS;i++) {
        if (side[i]<clear || side[i]>1.5f || (!f->breakable && nav.liftForNode[i]) || (bot.nodes[i].sector->flags&SITH_SECTOR_UNDERWATER)) continue;
        for (int j=0;j<bot.nNodes && count<BOT_GATE_PAIRS;j++) {
            if (side[j]>-clear || side[j]<-1.5f || (!f->breakable && nav.liftForNode[j]) || (bot.nodes[j].sector->flags&SITH_SECTOR_UNDERWATER)) continue;
            rdVector3 d=Bot_Sub(bot.nodes[j].pos,bot.nodes[i].pos);
            if (Bot_Horizontal(d)>2.0f || fabsf(d.z)>(f->breakable ? 0.30f : BOT_STEP_UP)) continue;
            pairs[count++]=(BotGatePair){i,j,Bot_Len(d)};
        }
    }
    qsort(pairs,(size_t)count,sizeof(pairs[0]),Bot_GatePairOrder);
    rdVector3 crossed[16];
    struct { int i, j, fwd, bwd; } built[16];
    int used=0, builtFwd=0, builtBwd=0, needSlots=0;
    for (int p=0;p<count && used<16 && traps.nGates+needSlots+2<=BOT_GATES;p++) {
        int i=pairs[p].i, j=pairs[p].j, forward, backward, near=0;
        rdVector3 at; flex_t inside;
        if (!Bot_FieldCross(f,bot.nodes[i].pos,bot.nodes[j].pos,&at,&inside)) continue;
        for (int k=0;k<used && !near;k++) near=Bot_Distance(crossed[k],at)<0.4f;
        if (near || !Bot_GateWalk(f,i,j,r,&forward,&backward)) continue;
        crossed[used]=at;
        built[used].i=i; built[used].j=j; built[used].fwd=forward; built[used].bwd=backward;
        used++;
        if (forward) { builtFwd++; needSlots++; }
        if (backward) { builtBwd++; needSlots++; }
    }
    if (used==0 || (!f->breakable && ((origFwd>0 && builtFwd==0) || (origBwd>0 && builtBwd==0)))) {
        f->fallback=1;
        return;
    }
    for (int i=0;i<bot.nNodes;i++) {
        BotNode *a=&bot.nodes[i];
        for (int k=0;k<a->nEdges;k++) {
            int j=a->edges[k].to; rdVector3 at; flex_t inside;
            if (j<0 || j>=bot.nNodes) continue;
            int through=Bot_FieldCross(f,a->pos,bot.nodes[j].pos,&at,&inside) && inside>-r;
            if (!through && !hugs[j]) continue;
            memmove(&a->edges[k],&a->edges[k+1],(size_t)(a->nEdges-k-1)*sizeof(a->edges[0]));
            a->nEdges--; k--;
            if (through) f->through++; else f->against++;
        }
    }
    for (int p=0;p<used;p++) {
        if (built[p].fwd) Bot_GateAdd(field,built[p].i,built[p].j,1);
        if (built[p].bwd) Bot_GateAdd(field,built[p].j,built[p].i,-1);
    }
}

static int Bot_RegisterFieldPairEx(SithThing *self,int cogIndex,int s0,int s1,int doorThing,
                                   const char *const *switches,int nSwitches)
{
    if (traps.nFields>=BOT_FIELDS || s0<0 || s1<0 || s0==s1) return 0;
    SithSurface *s=&bot.world->surfaces[s0];
    if (!s->pAdjoin || !bot.world->surfaces[s1].pAdjoin) return 0;
    rdVector3 center;
    if (!Bot_FaceCenter(s,&center)) return 0;
    rdVector3 normal=s->surfaceInfo.face.normal;
    if (fabsf(normal.z)>0.5f) return 0; /* a wall of light, not a floor */
    BotField *f=&traps.fields[traps.nFields];
    memset(f,0,sizeof(*f));
    f->surface[0]=s0; f->surface[1]=s1; f->doorThing=doorThing;
    f->center=center; f->normal=normal;
    int field=traps.nFields++;
    Bot_BuildGates(self,field);
    sithCog *cog=&bot.world->aCogs[cogIndex];
    for (int k=0;k<nSwitches && traps.count<BOT_TRAPS;k++) {
        BotTrap *t=&traps.list[traps.count];
        memset(t,0,sizeof(*t));
        t->kind=BOT_TRAP_FIELD; t->cog=cogIndex; t->field=field; t->button2=t->thing=-1;
        for (int sk=0;sk<16;sk++) t->sector[sk]=-1;
        t->standNode=-1;
        if ((t->button=Bot_CogSurface(cog,switches[k]))<0) continue;
        if (Bot_TrapStand(self,t)) t->side=Bot_FieldSide(f,t->stand.pos)>0 ? 1 : -1;
        t->cel=Bot_TrapCel(t); t->celSince=bot.now;
        Bot_TrapBindLog(t,traps.count);
        traps.count++;
    }
    fprintf(stderr,"BOT_FIELD name=%s event=bind map=%s field=%d cog=%d faces=%d,%d open=%d center=%.3f,%.3f,%.3f normal=%.2f,%.2f,%.2f legs_through=%d legs_against=%d hugging_nodes=%d gates=%d\n",
        bot.name,bot.world->map_jkl_fname,field,cogIndex,f->surface[0],f->surface[1],Bot_FieldOpen(f),
        (double)f->center.x,(double)f->center.y,(double)f->center.z,
        (double)f->normal.x,(double)f->normal.y,(double)f->normal.z,f->through,f->against,f->hugging,f->gates);
    return 1;
}

static int Bot_RegisterFieldPair(SithThing *self,int cogIndex,int s0,int s1,
                                 const char *const *switches,int nSwitches)
{
    return Bot_RegisterFieldPairEx(self,cogIndex,s0,s1,-1,switches,nSwitches);
}

/* Recognise a force field's COG: stock switchable (m2_ffieldswitch,
   c2_simpleforcefield), timed (c1_ctfcallback, c2_dualforcefield,
   c3_forcefield, mdm05_coreclientff), and MotS switch-only doors
   (00_doorswitch, mdm07_doorswitch, mdm04_traprelease). */
static int Bot_BindField(SithThing *self,int index)
{
    sithCog *cog=&bot.world->aCogs[index];
    if (traps.nFields>=BOT_FIELDS) return 0;
    if (Bot_CogSymbol(cog,"damsurf") && Bot_CogSymbol(cog,"damsurf2") && Bot_CogSymbol(cog,"switch")) {
        static const char *switches[]={"switch","switch1"};
        return Bot_RegisterFieldPair(self,index,Bot_CogSurface(cog,"damsurf"),
            Bot_CogSurface(cog,"damsurf2"),switches,2);
    }
    int bound=0;
    if (Bot_CogSymbol(cog,"red_forcefield1") || Bot_CogSymbol(cog,"gold_forcefield1")) {
        static const char *pairs[][2]={
            {"red_forcefield1","red_forcefield2"},{"red_forcefield3","red_forcefield4"},
            {"gold_forcefield1","gold_forcefield2"},{"gold_forcefield3","gold_forcefield4"}
        };
        for (unsigned p=0;p<sizeof(pairs)/sizeof(pairs[0]);p++) {
            int s0=Bot_CogSurface(cog,pairs[p][0]), s1=Bot_CogSurface(cog,pairs[p][1]);
            if (Bot_RegisterFieldPair(self,index,s0,s1,NULL,0)) bound=1;
        }
        return bound;
    }
    if ((Bot_CogSymbol(cog,"forcefield1") || Bot_CogSymbol(cog,"forcefield")) &&
        Bot_CogSymbol(cog,"forcefield2")) {
        /* Timed fields (time_on present or server-driven forcefield+forcefield2)
           activate on trap/timer and turn off automatically; never bind
           their switch as an opener. Permanent toggle (c2_simpleforcefield)
           has no time_on and toggles on/off via surface switch. */
        int has1=Bot_CogSymbol(cog,"forcefield1")!=NULL;
        int timed=(!has1) || Bot_CogSymbol(cog,"time_on")!=NULL;
        static const char *sw[]={"switch"};
        int s0=Bot_CogSurface(cog,has1 ? "forcefield1" : "forcefield");
        int s1=Bot_CogSurface(cog,"forcefield2");
        if (Bot_RegisterFieldPair(self,index,s0,s1,timed ? NULL : sw,timed ? 0 : 1)) bound=1;
        if (Bot_CogSymbol(cog,"forcefield3") && Bot_CogSymbol(cog,"forcefield4")) {
            int s2=Bot_CogSurface(cog,"forcefield3"), s3=Bot_CogSurface(cog,"forcefield4");
            if (Bot_RegisterFieldPair(self,index,s2,s3,NULL,0)) bound=1;
        }
        return bound;
    }
    if (Main_bMotsCompat && !Bot_CogSymbol(cog,"thrustspeed") &&
        (Bot_CogSymbol(cog,"door0") || Bot_CogSymbol(cog,"smalldoor")) &&
        (Bot_CogSurface(cog,"switch0")>=0 || Bot_CogSurface(cog,"switch1")>=0)) {
        int dIdx=Bot_CogReference(cog,"door0");
        if (dIdx<0) dIdx=Bot_CogReference(cog,"smalldoor");
        SithThing *door=Bot_NavThing(dIdx);
        if (door && door->sector && door->moveType==SITH_MT_PATH &&
            door->trackParams.loadedFrames>=2 && !Bot_IsLiftThing(door)) {
            int s0=-1, s1=-1;
            for (int si=0;si<bot.world->numSurfaces;si++) {
                SithSurface *s=&bot.world->surfaces[si];
                if (s->pSector!=door->sector || !s->pAdjoin || !s->pAdjoin->mirror ||
                    !s->pAdjoin->mirror->surface ||
                    !(s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) ||
                    fabsf(s->surfaceInfo.face.normal.z)>0.5f) continue;
                s0=si;
                s1=(int)(s->pAdjoin->mirror->surface-bot.world->surfaces);
                break;
            }
            static const char *dsw[]={"switch0","switch1"};
            if (s0>=0 && s1>=0 && Bot_RegisterFieldPairEx(self,index,s0,s1,dIdx,dsw,2))
                return 1;
        }
    }
    return 0;
}

/* What crossing a field that is on costs from each gate's side: there and
   back to that side's nearest switch, and a moment to press it. Kept up to
   date every few seconds: a struck jump leg or the Force to make one can
   change the way to a switch a floor up. */
/* Recognise a slashable grate (00_slashgrate.cog: grate/grateback) or
   breakable glass adjoin (00_breakingglass.cog: glass/glass2). */
static int Bot_BindBreakable(SithThing *self,int index)
{
    sithCog *cog=&bot.world->aCogs[index];
    int kind=0, s0=-1, s1=-1;
    if (traps.nFields>=BOT_FIELDS) return 0;
    if (Bot_CogSymbol(cog,"grate") && Bot_CogSymbol(cog,"grateback")) {
        kind=1; s0=Bot_CogSurface(cog,"grate"); s1=Bot_CogSurface(cog,"grateback");
    } else if (Bot_CogSymbol(cog,"glass") && Bot_CogSymbol(cog,"glass2")) {
        /* Never break decompression windows into vacuum (e.g. mdm10_window.cog)! */
        if (Main_bMotsCompat && (Bot_CogSector(cog,"sector0")>=0 || Bot_CogSector(cog,"vacsector")>=0 ||
            Bot_CogSymbol(cog,"thrustspeed") || Bot_CogSymbol(cog,"suckspeed"))) return 0;
        kind=2; s0=Bot_CogSurface(cog,"glass"); s1=Bot_CogSurface(cog,"glass2");
    } else return 0;
    if (s0<0 || s1<0 || s0==s1) return 0;
    SithSurface *s=&bot.world->surfaces[s0];
    if (!s->pAdjoin || !bot.world->surfaces[s1].pAdjoin) return 0;
    rdVector3 center;
    if (!Bot_FaceCenter(s,&center)) return 0;
    int horiz=fabsf(s->surfaceInfo.face.normal.z)>0.5f;
    BotField *f=&traps.fields[traps.nFields];
    memset(f,0,sizeof(*f));
    f->surface[0]=s0; f->surface[1]=s1; f->doorThing=-1; f->breakable=kind;
    f->center=center; f->normal=s->surfaceInfo.face.normal;
    int field=traps.nFields++;
    int beforeGates=traps.nGates;
    if (horiz) {
        /* Horizontal floor/ceiling breakable (e.g. JHS roof skylight 501/505,
           attic floor grate 401/575, ceiling shaft grate 1360/1276). */
        int upIdx=f->normal.z>0 ? s0 : s1, dnIdx=f->normal.z>0 ? s1 : s0;
        SithSurface *upFace=&bot.world->surfaces[upIdx], *dnFace=&bot.world->surfaces[dnIdx];
        rdVector3 upProbe={center.x,center.y,center.z+0.15f}, upPos; SithSector *upSec=NULL;
        rdVector3 dnProbe={center.x,center.y,center.z-0.12f}, dnPos; SithSector *dnSec=NULL;
        int upNode=-1, dnNode=-1;
        if (Bot_Floor(upProbe,upFace->pSector,0.45f,&upPos,&upSec)) {
            int before=bot.nNodes;
            upNode=Bot_AddRawNode(upPos,upSec,-1);
            if (upNode>=before) {
                for (int i=0;i<before;i++) {
                    if (nav.liftForNode[i] || (bot.nodes[i].sector->flags&SITH_SECTOR_UNDERWATER)) continue;
                    if (bot.nodes[i].pos.z<center.z-0.05f || Bot_Distance(bot.nodes[i].pos,upPos)>2.2f) continue;
                    int drop=0;
                    if (Bot_Walkable(&bot.nodes[i],&bot.nodes[upNode],&drop))
                        Bot_AddEdge(i,upNode,drop ? BOT_ROUTE_DROP : BOT_ROUTE_WALK);
                    drop=0;
                    if (Bot_Walkable(&bot.nodes[upNode],&bot.nodes[i],&drop))
                        Bot_AddEdge(upNode,i,drop ? BOT_ROUTE_DROP : BOT_ROUTE_WALK);
                }
            }
        }
        if (Bot_Floor(dnProbe,dnFace->pSector,5.5f,&dnPos,&dnSec)) {
            int before=bot.nNodes;
            dnNode=Bot_AddRawNode(dnPos,dnSec,-1);
            if (dnNode>=before) {
                for (int i=0;i<before;i++) {
                    if (nav.liftForNode[i] || (bot.nodes[i].sector->flags&SITH_SECTOR_UNDERWATER)) continue;
                    if (bot.nodes[i].pos.z>center.z+0.05f || Bot_Distance(bot.nodes[i].pos,dnPos)>2.2f) continue;
                    int drop=0;
                    if (Bot_Walkable(&bot.nodes[i],&bot.nodes[dnNode],&drop))
                        Bot_AddEdge(i,dnNode,drop ? BOT_ROUTE_DROP : BOT_ROUTE_WALK);
                    drop=0;
                    if (Bot_Walkable(&bot.nodes[dnNode],&bot.nodes[i],&drop))
                        Bot_AddEdge(dnNode,i,drop ? BOT_ROUTE_DROP : BOT_ROUTE_WALK);
                }
            }
        }
        if (upNode>=0 && dnNode>=0 && upNode!=dnNode) {
            int upSide=f->normal.z>0 ? 1 : -1;
            Bot_GateAdd(field,upNode,dnNode,upSide);
            if (upPos.z-dnPos.z<=0.85f) Bot_GateAdd(field,dnNode,upNode,-upSide);
        }
    } else {
    /* Narrow ledges beside breakable windows (e.g. JHS balcony sec 19) may
       have their sector center behind a pillar. Ensure walkable anchor nodes
       exist just outside both faces before building gate legs. */
    flex_t r=self->moveSize>=0.02f && self->moveSize<=0.25f ? self->moveSize : 0.065f;
    flex_t probeOff=r+0.035f;
    for (int sideSign=1;sideSign>=-1;sideSign-=2) {
        SithSurface *sideFace=&bot.world->surfaces[sideSign>0 ? s0 : s1];
        rdVector3 probe={f->center.x+f->normal.x*(flex_t)sideSign*probeOff,
                         f->center.y+f->normal.y*(flex_t)sideSign*probeOff,f->center.z};
        SithSector *hintSec=Bot_SectorAt(&probe,sideFace->pSector);
        rdVector3 floorPos; SithSector *floorSec=NULL;
        if (!hintSec || !Bot_Floor(probe,hintSec,0.85f,&floorPos,&floorSec)) continue;
        if (Bot_InLiftPit(floorPos)) continue;
        int nearExisting=0;
        for (int i=0;i<bot.nNodes;i++) {
            if (bot.nodes[i].sector==floorSec && Bot_Distance(bot.nodes[i].pos,floorPos)<0.16f) {
                nearExisting=1; break;
            }
        }
        if (nearExisting) continue;
        int beforeNodes=bot.nNodes;
        int added=Bot_AddRawNode(floorPos,floorSec,-1);
        if (added>=beforeNodes) {
            for (int i=0;i<beforeNodes;i++) {
                if (nav.liftForNode[i] || (bot.nodes[i].sector->flags&SITH_SECTOR_UNDERWATER)) continue;
                if (Bot_FieldSide(f,bot.nodes[i].pos)*(flex_t)sideSign<r+0.005f) continue;
                if (Bot_Distance(bot.nodes[i].pos,bot.nodes[added].pos)>2.2f) continue;
                int drop=0;
                if (Bot_Walkable(&bot.nodes[i],&bot.nodes[added],&drop))
                    Bot_AddEdge(i,added,drop ? BOT_ROUTE_DROP : BOT_ROUTE_WALK);
                drop=0;
                if (Bot_Walkable(&bot.nodes[added],&bot.nodes[i],&drop))
                    Bot_AddEdge(added,i,drop ? BOT_ROUTE_DROP : BOT_ROUTE_WALK);
            }
        }
    }
    Bot_BuildGates(self,field);
    }
    for (int g=beforeGates;g<traps.nGates;g++) traps.gates[g].detour=1.5f;
    fprintf(stderr,"BOT_BREAK name=%s event=bind map=%s field=%d kind=%s cog=%d faces=%d,%d open=%d center=%.3f,%.3f,%.3f gates=%d\n",
        bot.name,bot.world->map_jkl_fname,field,kind==1 ? "grate" : "glass",index,s0,s1,Bot_FieldOpen(f),
        (double)f->center.x,(double)f->center.y,(double)f->center.z,f->gates);
    return 1;
}

static void Bot_GateDetours(SithThing *self,int log)
{
    static flex_t back[BOT_NODES], there[BOT_NODES];
    static int parent[BOT_NODES];
    for (int g=0;g<traps.nGates;g++)
        traps.gates[g].detour=traps.fields[traps.gates[g].field].breakable ? 1.5f : 1e20f;
    traps.blockGates=2;
    for (int i=0;i<traps.count;i++) {
        const BotTrap *t=&traps.list[i];
        if (t->kind!=BOT_TRAP_FIELD || !t->usable) continue;
        /* The way up to a switch a floor up is not the way back down:
           price both, each start once. */
        flex_t step=Bot_Distance(bot.nodes[t->standNode].pos,t->stand.pos);
        Bot_PathDistances(self,t->standNode,back,parent);
        for (int g=0;g<traps.nGates;g++) {
            const BotGate *gate=&traps.gates[g];
            int seen=0;
            if (gate->field!=t->field || gate->side!=t->side || back[gate->from]>=1e19f) continue;
            for (int h=0;h<g && !seen;h++) seen=traps.gates[h].from==gate->from && traps.gates[h].field==gate->field;
            if (seen) continue;
            Bot_PathDistances(self,gate->from,there,parent);
            /* A switch too far to be worth the walk leaves the field a wall. */
            if (there[t->standNode]>=1e19f || there[t->standNode]+step>BOT_FIELD_REACH) continue;
            flex_t detour=there[t->standNode]+back[gate->from]+2.0f*step+1.0f;
            for (int h=g;h<traps.nGates;h++) {
                BotGate *same=&traps.gates[h];
                if (same->from==gate->from && same->field==gate->field && detour<same->detour) same->detour=detour;
            }
        }
    }
    traps.blockGates=0;
    traps.nextDetours=bot.now+5.0f;
    for (int g=0;g<traps.nGates && log;g++) {
        const BotGate *gate=&traps.gates[g];
        const BotNode *a=&bot.nodes[gate->from], *b=&bot.nodes[gate->to];
        fprintf(stderr,"BOT_FIELD name=%s event=gate field=%d from=%d to=%d side=%d from_pos=%.3f,%.3f,%.3f to_pos=%.3f,%.3f,%.3f detour=%.2f\n",
            bot.name,gate->field,gate->from,gate->to,gate->side,(double)a->pos.x,(double)a->pos.y,(double)a->pos.z,
            (double)b->pos.x,(double)b->pos.y,(double)b->pos.z,(double)(gate->detour<1e19f ? gate->detour : -1.0f));
    }
}

/* lift_call: a lift's level COG, found by the thing it names as its
   elevator: the buttons that send the lift and the adjoins whose crossing
   does (00_elev_switch.cog, 00_elev_switch2.cog and their kin). */
static void Bot_BindLifts(void)
{
    static const char *buttons[]={
        "button","switch","switch0","switch1","switch2",
        "call0","call1","call2","call3",
        "callbutton","upbutton","dnbutton","callswitch0","callswitch1"
    };
    static const char *thresholds[]={"lower_adjoin0","lower_adjoin1","lower_adjoin2","cross0","cross1","cross2","cross3"};
    static const char *plates[]={"plate0","plate1","plate2","plate3"};
    int cogForLift[64];
    for (int k=0;k<nav.liftCount;k++) {
        BotLift *lift=&nav.lifts[k];
        lift->buttons=lift->thresholds=lift->plates=0;
        lift->noCall[0]=lift->noCall[1]=0;
        lift->autoCycle=0;
        lift->failUntil[0]=lift->failUntil[1]=0;
        cogForLift[k]=-1;
    }
    for (int c=0;c<bot.world->numCogs;c++) {
        sithCog *cog=&bot.world->aCogs[c];
        int thing=Bot_CogReference(cog,"elevator");
        if (thing<0 && Main_bMotsCompat) thing=Bot_CogReference(cog,"platform");
        if (thing<0) continue;
        for (int k=0;k<nav.liftCount;k++) {
            BotLift *lift=&nav.lifts[k];
            if (lift->thing!=thing) continue;
            cogForLift[k]=c;
            int beforeBtns=lift->buttons, beforeThr=lift->thresholds, beforePlt=lift->plates;
            for (unsigned b=0;b<sizeof(buttons)/sizeof(buttons[0]);b++) {
                int s=Bot_CogSurface(cog,buttons[b]);
                if (s>=0 && lift->buttons<8) {
                    int dup=0;
                    for (int bi=0;bi<lift->buttons && !dup;bi++) dup=(lift->button[bi]==s);
                    if (!dup) lift->button[lift->buttons++]=s;
                }
            }
            for (unsigned t=0;t<sizeof(thresholds)/sizeof(thresholds[0]);t++) {
                int s=Bot_CogSurface(cog,thresholds[t]);
                if (s>=0) {
                    if (bot.world->surfaces[s].pAdjoin) {
                        if (lift->thresholds<4) lift->threshold[lift->thresholds++]=s;
                    } else if (lift->buttons<8) {
                        /* Solid surface bound to a linkid=1 lower_adjoin* slot
                           (e.g. m_boss15 surf 615) is a clickable wall switch. */
                        int dup=0;
                        for (int bi=0;bi<lift->buttons && !dup;bi++) dup=(lift->button[bi]==s);
                        if (!dup) lift->button[lift->buttons++]=s;
                    }
                }
            }
            for (unsigned p=0;p<sizeof(plates)/sizeof(plates[0]);p++) {
                int s=Bot_CogSurface(cog,plates[p]);
                if (s>=0 && lift->plates<4) lift->plate[lift->plates++]=s;
            }
            if (lift->buttons==beforeBtns && lift->thresholds==beforeThr && lift->plates==beforePlt &&
                (Bot_CogSymbol(cog,"waittime") || Bot_CogSymbol(cog,"sleeptime")))
                lift->autoCycle=1;
        }
    }
    for (int k=0;k<nav.liftCount;k++) {
        BotLift *lift=&nav.lifts[k];
        if (cogForLift[k]<0) continue;
        /* On a purely button-activated lift (no threshold/plate auto-trigger),
           if one stop has no button anywhere near its elevation (e.g. C3
           movingplatform thing 244 whose sole switch is at the bottom),
           mark departing from that unswitched stop as unavailable.
           In MotS, also check threshold/plate-driven lifts (e.g. mdm02_freezer
           00_elev_switch.cog lifts 13 & 16 where button=-1 and lower_adjoin0/1
           sit only at the bottom): an unswitched lower stop cannot call the
           car down, whereas an unswitched upper stop with a safe <=1.35u shaft
           drop onto the resting lower car drops directly onto the car in
           Bot_LiftMove instead of waiting 12s! */
        if (lift->buttons>0 && !lift->thresholds && !lift->plates && !lift->autoCycle) {
            for (int f=0;f<2;f++) {
                const rdVector3 sp=bot.nodes[lift->node[f]].pos;
                int hasBtn=0;
                for (int b=0;b<lift->buttons && !hasBtn;b++) {
                    rdVector3 c;
                    if (Bot_FaceCenter(&bot.world->surfaces[lift->button[b]],&c) &&
                        fabsf(c.z-sp.z)<0.38f && Bot_Horizontal(Bot_Sub(c,sp))<1.8f)
                        hasBtn=1;
                }
                if (!hasBtn) {
                    flex_t dzDown=sp.z-bot.nodes[lift->node[1-f]].pos.z;
                    if (!(Main_bMotsCompat && dzDown>0.15f && dzDown<=1.35f))
                        lift->noCall[f]=1;
                }
            }
        } else if (Main_bMotsCompat && !lift->autoCycle &&
                   (lift->buttons+lift->thresholds+lift->plates)>0) {
            for (int f=0;f<2;f++) {
                const rdVector3 sp=bot.nodes[lift->node[f]].pos;
                int hasLocal=0;
                for (int b=0;b<lift->buttons && !hasLocal;b++) {
                    rdVector3 c;
                    if (Bot_FaceCenter(&bot.world->surfaces[lift->button[b]],&c) &&
                        fabsf(c.z-sp.z)<0.65f && Bot_Horizontal(Bot_Sub(c,sp))<2.4f)
                        hasLocal=1;
                }
                for (int t=0;t<lift->thresholds && !hasLocal;t++) {
                    rdVector3 c;
                    if (Bot_FaceCenter(&bot.world->surfaces[lift->threshold[t]],&c) &&
                        fabsf(c.z-sp.z)<0.65f && Bot_Horizontal(Bot_Sub(c,sp))<2.4f)
                        hasLocal=1;
                }
                for (int p=0;p<lift->plates && !hasLocal;p++) {
                    rdVector3 c;
                    if (Bot_FaceCenter(&bot.world->surfaces[lift->plate[p]],&c) &&
                        fabsf(c.z-sp.z)<0.65f && Bot_Horizontal(Bot_Sub(c,sp))<2.4f)
                        hasLocal=1;
                }
                if (!hasLocal) {
                    flex_t dzDown=sp.z-bot.nodes[lift->node[1-f]].pos.z;
                    /* Keep upper stop open when dropping <=1.35u onto resting lower car;
                       mark lower uncallable stop as noCall! */
                    if (!(dzDown>0.15f && dzDown<=1.35f)) lift->noCall[f]=1;
                }
            }
        }
        /* lift_hop: the legs off ledges partway up the shaft. */
        int hops=0;
        flex_t minHopDz=Main_bMotsCompat ? 0.15f : 0.25f;
        for (int i=0;i<bot.nNodes;i++) {
            if (nav.liftForNode[i]) continue;
            for (int e=0;e<bot.nodes[i].nEdges;e++) {
                int to=bot.nodes[i].edges[e].to;
                if ((to==lift->node[0] || to==lift->node[1]) && fabsf(bot.nodes[to].pos.z-bot.nodes[i].pos.z)>minHopDz) hops++;
            }
        }
        fprintf(stderr,"BOT_LIFT name=%s event=bind lift=%d thing=%d cog=%d buttons=%d thresholds=%d plates=%d hop_legs=%d\n",
            bot.name,k,lift->thing,cogForLift[k],lift->buttons,lift->thresholds,lift->plates,hops);
    }
    nav.liftsBound=1;
}

/* True when probe itself sits inside trap t OR drops straight down onto a
   sunken trap pit beneath a walkable rim (e.g. m5 sec 58 -> sec 61 fan pit). */
static int Bot_PosDropsIntoTrap(SithThing *self,const BotTrap *t,rdVector3 probe,SithSector *hint)
{
    if (!t || !hint) return 0;
    SithSector *psec=Bot_SectorAt(&probe,hint);
    if (psec && Bot_TrapHolds(self,t,probe,psec)) return 1;
    rdVector3 probeUp=probe; probeUp.z+=0.04f;
    SithSector *startSec=Bot_SectorAt(&probeUp,psec ? psec : hint);
    if (!startSec) return 0;
    if (Bot_TrapHolds(self,t,probeUp,startSec)) return 1;
    rdVector3 down={0,0,-1};
    int trapped=0;
    sithCollision_SearchForCollisions(startSec,NULL,&probeUp,&down,1.4f,0.0f,
        RAYCAST_200|RAYCAST_800|RAYCAST_2000);
    SithCollision *hit;
    while ((hit=sithCollision_PopStack())!=NULL) {
        if ((hit->type&SITHCOLLISION_ADJOINCROSS) && hit->surface && hit->surface->pAdjoin) {
            SithSector *to=hit->surface->pAdjoin->sector;
            if (to) {
                int hitTrapSec=0;
                for (int sk=0;sk<16 && t->sector[sk]>=0;sk++)
                    if ((int)to->id==t->sector[sk]) { hitTrapSec=1; break; }
                if (hitTrapSec) { trapped=1; break; }
            }
            continue;
        }
        if (hit->type&SITHCOLLISION_WORLD) {
            if (hit->surface && hit->surface->pSector &&
                Bot_TrapHolds(self,t,(rdVector3){probeUp.x,probeUp.y,probeUp.z-hit->distance+0.03f},
                              hit->surface->pSector))
                trapped=1;
            break;
        }
        if ((hit->type&SITHCOLLISION_THING) && hit->pThingCollided &&
            hit->hitNorm.z>=0.55f &&
            (Bot_StaticFixture(hit->pThingCollided) || Bot_StandableFloorDoor(hit->pThingCollided))) {
            rdVector3 land={probeUp.x,probeUp.y,probeUp.z-hit->distance+BOT_FOOT_HEIGHT};
            SithSector *lsec=Bot_SectorAt(&land,hit->pThingCollided->sector);
            if (lsec && Bot_TrapHolds(self,t,land,lsec)) trapped=1;
            break;
        }
    }
    sithCollision_DecreaseStackLevel();
    return trapped;
}

static void Bot_BindTraps(SithThing *self)
{
    traps.bound=1; traps.count=0; traps.exitNode=-1; traps.nFields=traps.nGates=0; traps.fanLive=0;
    memset(traps.zone,0,sizeof(traps.zone)); memset(traps.gateNode,0,sizeof(traps.gateNode));
    memset(traps.fanEdge,0,sizeof(traps.fanEdge));
    Bot_BindLifts();
    for (int i=0;i<bot.world->numCogs;i++) {
        if (Bot_BindField(self,i)) continue;
        if (Bot_BindBreakable(self,i)) continue;
        if (traps.count>=BOT_TRAPS) continue;
        BotTrap *t=&traps.list[traps.count];
        if (!Bot_BindTrap(self,i,t)) continue;
        int bit=1<<traps.count;
        rdVector3 zsum={0,0,0};
        for (int n=0;n<bot.nNodes;n++)
            if (Bot_TrapHolds(self,t,bot.nodes[n].pos,bot.nodes[n].sector)) {
                traps.zone[n]|=(uint32_t)bit; t->zoneNodes++;
                zsum.x+=bot.nodes[n].pos.x; zsum.y+=bot.nodes[n].pos.y; zsum.z+=bot.nodes[n].pos.z;
            }
        if (t->zoneNodes>0) {
            t->zoneCenter=(rdVector3){zsum.x/t->zoneNodes,zsum.y/t->zoneNodes,zsum.z/t->zoneNodes};
        } else if (t->points>0) {
            for (int k=0;k<t->points;k++) { zsum.x+=t->point[k].x; zsum.y+=t->point[k].y; zsum.z+=t->point[k].z; }
            t->zoneCenter=(rdVector3){zsum.x/t->points,zsum.y/t->points,zsum.z/t->points};
        }
        if (t->kind!=BOT_TRAP_FAN && Bot_TrapStand(self,t) && Bot_TrapHolds(self,t,t->stand.pos,t->stand.sector))
            t->usable=0;
        t->cel=Bot_TrapCel(t); t->celSince=bot.now;
        Bot_TrapBindLog(t,traps.count);
        traps.count++;
    }
    /* Precompute dry nav edges whose chord passes over a sunken lethal fan pit
       (e.g. m5 sec 58 rim edges cutting across sec 61) so Bot_SearchPaths skips
       them in O(1) while the fan is live. Done after all gate edge edits. */
    for (int i=0;i<traps.count;i++) {
        const BotTrap *t=&traps.list[i];
        if (t->kind!=BOT_TRAP_FAN) continue;
        traps.fanLive=1;
        int hasCenter=(t->zoneNodes>0 || t->points>0);
        for (int u=0;u<bot.nNodes;u++) {
            if (traps.zone[u]&(1<<i)) continue;
            const BotNode *a=&bot.nodes[u];
            if (hasCenter && Bot_Distance(a->pos,t->zoneCenter)>4.5f) continue;
            for (int k=0;k<a->nEdges && k<32;k++) {
                int to=a->edges[k].to;
                if (to<0 || to>=bot.nNodes || a->edges[k].drop==BOT_ROUTE_LIFT) continue;
                const BotNode *b=&bot.nodes[to];
                if (traps.zone[to]&(1<<i)) { traps.fanEdge[u]|=(1u<<k); continue; }
                static const flex_t fracs[4]={0.20f,0.40f,0.60f,0.80f};
                for (int f=0;f<4;f++) {
                    rdVector3 sample=Bot_Mix(a->pos,b->pos,fracs[f]);
                    if (Bot_PosDropsIntoTrap(self,t,sample,a->sector)) {
                        traps.fanEdge[u]|=(1u<<k);
                        break;
                    }
                }
            }
        }
    }
    if (traps.nGates) Bot_GateDetours(self,1);
    fflush(stderr);
}

static int Bot_TrapZoneLive(int node)
{
    for (int i=0;i<traps.count;i++) if (traps.list[i].live && (traps.zone[node]&(1<<i))) return 1;
    return 0;
}

/* Hard-block entering a spinning lethal fan sector (e.g. m5_fandamage.cog
   sec 61, 125 dmg/0.5s) in path search while the fan is live. */
static int Bot_TrapLethalBlocked(int node)
{
    if (!BT_ON(TRAP_AVOID) || node<0 || node>=bot.nNodes) return 0;
    for (int i=0;i<traps.count;i++)
        if (traps.list[i].kind==BOT_TRAP_FAN && traps.list[i].live && (traps.zone[node]&(1<<i))) return 1;
    return 0;
}

static int Bot_TrapLethalEdgeBlocked(int from, int edgeIndex)
{
    return BT_ON(TRAP_AVOID) && traps.fanLive && from>=0 && from<bot.nNodes &&
           edgeIndex>=0 && edgeIndex<32 && (traps.fanEdge[from]&(1u<<edgeIndex))!=0;
}

/* True while a reactor trap (m4_reactorthrust.cog) is genuinely live: either
   any reactor sector currently carries active thrust, OR switch cel==1 within
   one reactor cycle (12s; a full open+close cycle finishes in <8s, expiring
   stale joiner cel==1 if SetWallCel(0) arrived before bind or did not sync). */
static int Bot_ReactorTrapLive(const BotTrap *t)
{
    if (!t || t->kind!=BOT_TRAP_REACTOR) return 0;
    if (bot.world && bot.world->aSectors) {
        for (int k=0;k<16 && t->sector[k]>=0;k++) {
            if (t->sector[k]<(int)bot.world->numSectors &&
                Bot_SectorHasActiveThrust(&bot.world->aSectors[t->sector[k]]))
                return 1;
        }
    }
    if (Bot_TrapCel(t)!=1) return 0;
    return (bot.now - t->celSince) < 12.0f;
}

static int Bot_SectorLethalTrap(SithThing *self, rdVector3 pos, SithSector *sector)
{
    if (!BT_ON(TRAP_AVOID) || !traps.count || !sector) return 0;
    for (int i=0;i<traps.count;i++) {
        const BotTrap *t=&traps.list[i];
        if (t->kind!=BOT_TRAP_FAN && t->kind!=BOT_TRAP_REACTOR) continue;
        int live=(t->kind==BOT_TRAP_REACTOR) ? Bot_ReactorTrapLive(t) : t->live;
        if (!live) continue;
        if (self && self->sector && Bot_TrapHolds(self,t,self->position,self->sector)) continue;
        if (Bot_TrapHolds(self,t,pos,sector)) return 1;
    }
    return 0;
}

static int Bot_AnyLethalTrapDrop(SithThing *self, rdVector3 probe, SithSector *hint)
{
    if (!BT_ON(TRAP_AVOID) || !traps.count || !hint) return 0;
    for (int i=0;i<traps.count;i++) {
        const BotTrap *t=&traps.list[i];
        if (t->kind!=BOT_TRAP_FAN && t->kind!=BOT_TRAP_REACTOR) continue;
        int live=(t->kind==BOT_TRAP_REACTOR) ? Bot_ReactorTrapLive(t) : t->live;
        if (!live) continue;
        if (self && self->sector && Bot_TrapHolds(self,t,self->position,self->sector)) continue;
        if (Bot_PosDropsIntoTrap(self,t,probe,hint)) return 1;
    }
    return 0;
}

/* Read the switches, keep out of live zones. */
static void Bot_TrapScan(SithThing *self)
{
    if (!traps.bound) {
        if (!bot.graphDone) return;
        Bot_BindTraps(self);
    }
    if (bot.now<traps.nextScan) return;
    traps.nextScan=bot.now+0.2f;
    if (traps.nGates && bot.now>=traps.nextDetours && !traps.use) Bot_GateDetours(self,0);
    traps.fanLive=0;
    for (int i=0;i<traps.count;i++) {
        BotTrap *t=&traps.list[i];
        int cel=Bot_TrapCel(t);
        if (cel!=t->cel) {
            t->cel=cel; t->celSince=bot.now; t->changed=1;
            fprintf(stderr,"BOT_TRAP name=%s event=state trap=%d kind=%s cel=%d\n",bot.name,i,botTrapKinds[t->kind],cel);
            fflush(stderr);
        }
        /* The fan is safe only while it is seen stopped, with time to spare.
           A field is live (dangerous to touch) while it is on. */
        t->live=(t->kind==BOT_TRAP_MANUAL_TURRET || t->kind==BOT_TRAP_CONSOLE) ? 0 :
            t->kind==BOT_TRAP_FAN ? !(cel==1 && t->changed && bot.now-t->celSince<t->offTime-2.5f) :
            t->kind==BOT_TRAP_FIELD ? !cel :
            t->kind==BOT_TRAP_REACTOR ? Bot_ReactorTrapLive(t) : cel==1;
        if (t->kind==BOT_TRAP_FAN && t->live) traps.fanLive=1;
        if (!t->live || !BT_ON(TRAP_AVOID)) continue;
        for (int n=0;n<bot.nNodes;n++)
            if ((traps.zone[n]&(1<<i)) && bot.nodes[n].avoidUntil<bot.now+0.5f) Bot_AvoidNode(&bot.nodes[n],0.5f);
    }
}

/* Opponents a trap would catch: in its zone, or for the lightning within
   2.5 of the ramp and likely onto it soon. A teammate there rules it out. */
static int Bot_TrapCatches(SithThing *self,const BotTrap *t,int index,int *friendly)
{
    int caught=0;
    *friendly=0;
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        SithPlayer *p=&jkPlayer_playerInfos[i]; SithThing *other=p->pLocalPlayer;
        if (!(p->flags&1) || !p->playerNetId || !other || other==self || other->type!=SITH_THING_PLAYER || !other->sector ||
            (other->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED)) || other->actorParams.health<=0) continue;
        int inside=Bot_TrapHolds(self,t,other->position,other->sector) ||
            (t->kind==BOT_TRAP_LIGHTNING && Bot_TrapNear(t,1<<index,other->position,2.5f));
        if (!inside) continue;
        if (Bot_EnemyAllowed(self,(int)i)) caught++;
        else if (!Bot_EnemyBase(self,(int)i)) *friendly=1;
    }
    return caught;
}

/* After a field is opened, the bot goes on to where it was headed; the
   planner keeps that goal while it is still worth it. */
static void Bot_TrapResume(void)
{
    bot.goal=traps.resumeGoal; bot.goalSetAt=traps.resumeSetAt;
    bot.routeCount=bot.routePos=0; bot.nextPlan=bot.armNext=0;
}

/* A field whose switch could not be worked from a side is a wall from it
   for 15 seconds, twice as long each time in a row, up to two minutes. */
static void Bot_FieldFailed(BotField *f,int side)
{
    int k=side>0 ? 0 : 1;
    if (f->fails[k]<4) f->fails[k]++;
    f->failedUntil[k]=bot.now+Bot_Min(120.0f,15.0f*(flex_t)(1<<(f->fails[k]-1)));
}

/* End a run to a switch. A failed run rests that switch; a field whose
   switch failed is a wall from that side for a while. */
static void Bot_TrapEnd(const char *why,int failed)
{
    if (traps.use && why) {
        BotTrap *t=&traps.list[traps.use-1];
        SithThing *self=sithPlayer_g_pLocalPlayerThing;
        if (failed) {
            t->nextTry=bot.now+12.0f;
            if (t->kind==BOT_TRAP_FIELD) Bot_FieldFailed(&traps.fields[t->field],t->side);
        } else if (t->kind==BOT_TRAP_FIELD) traps.fields[t->field].fails[t->side>0 ? 0 : 1]=0;
        fprintf(stderr,"BOT_TRAP name=%s event=abandon trap=%d kind=%s purpose=%s why=%s presses=%d phase=%d left=%.2f\n",
            bot.name,traps.use-1,botTrapKinds[t->kind],botTrapPurposes[traps.purpose],why,traps.presses,traps.phase,
            self ? (double)Bot_Distance(self->position,t->stand.pos) : -1.0);
        fflush(stderr);
    }
    if (traps.use && traps.purpose==BOT_TRAP_OPEN && !failed) Bot_TrapResume();
    else if (traps.use) { bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0; }
    traps.use=traps.phase=traps.presses=0;
}

/* A committed traversal finishes first; a Force cast or a pull does not
   stop the bot choosing where to go next. */
static int Bot_TrapBusy(SithThing *self)
{
    return !(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) || (self->sector->flags&SITH_SECTOR_UNDERWATER) ||
        nav.runPhase || nav.forceJumpPending || nav.jumpUntil>bot.now || nav.waterExitUntil>0 ||
        nav.seekingSurface || nav.combatJumpUntil>bot.now || bot.nextRecovery>0 || bot.armDirect || nav.liftWaitAt;
}

/* Commit to a run: the route to the switch is set. */
static void Bot_TrapBegin(int chosen,int purpose,flex_t dist,int victims)
{
    BotTrap *t=&traps.list[chosen];
    traps.use=chosen+1; traps.phase=traps.presses=0; traps.purpose=purpose; traps.startCel=Bot_TrapCel(t); traps.dist=dist;
    /* Paths price a Force Jump leg at its flight, and fights slow the way. */
    traps.until=bot.now+4.0f+dist*2.0f; traps.routeAt=bot.now+1.0f;
    bot.nextPlan=bot.now+1.0f; bot.armNext=traps.until;
    if (bot.armItem) Bot_ClearEquipment("trap");
    fprintf(stderr,"BOT_TRAP name=%s event=go trap=%d kind=%s purpose=%s dist=%.2f victims=%d\n",
        bot.name,chosen,botTrapKinds[t->kind],botTrapPurposes[purpose],(double)dist,victims);
    fflush(stderr);
}

static void Bot_TrapConsider(SithThing *self)
{
    if (!(BT(TRAP_USE)>0) || traps.use || bot.now<traps.nextConsider || !traps.count) return;
    int nearReactor=0;
    for (int i=0;i<traps.count;i++)
        if (traps.list[i].kind==BOT_TRAP_REACTOR && traps.list[i].usable &&
            Bot_Distance(self->position,traps.list[i].stand.pos)<6.0f) { nearReactor=1; break; }
    traps.nextConsider=bot.now+(nearReactor ? 0.20f : 0.50f);
    if (Bot_TrapBusy(self)) { bot.tele.trapBusy++; return; }
    static flex_t distance[BOT_NODES];
    static int parent[BOT_NODES];
    int start=-1, chosen=-1, victims=0, purpose=BOT_TRAP_SPRING;
    flex_t best=1e20f;
    for (int i=0;i<traps.count;i++) {
        BotTrap *t=&traps.list[i];
        int friendly, caught, disarm=0;
        if (!t->usable || t->kind==BOT_TRAP_FIELD || bot.now<t->nextTry) continue;
        if (t->kind==BOT_TRAP_LIGHTNING && t->cel==1) {
            if (!BT_ON(TRAP_DISARM)) continue;
            disarm=1;
        } else if (t->live || t->cel!=0) continue;
        caught=Bot_TrapCatches(self,t,i,&friendly);
        flex_t reach;
        if (disarm) {
            /* Armed and waiting: an opponent near the ramp keeps it that way.
               Do not disarm while any opponent is within 6.5 units of the ramp. */
            flex_t armed=bot.now-t->celSince;
            int enemyNearRamp=0;
            for (unsigned p=0;p<jkPlayer_maxPlayers && p<JKPLAYER_NUM_INFOS && !enemyNearRamp;p++) {
                if (!Bot_EnemyBase(self,(int)p) || Bot_IsPeaceful(self,(int)p)) continue;
                SithThing *other=jkPlayer_playerInfos[p].pLocalPlayer;
                if (other && other->actorParams.health>0 &&
                    Bot_TrapNear(t,1<<i,other->position,6.5f)) enemyNearRamp=1;
            }
            if (caught || (!friendly && (enemyNearRamp || armed<BOT_TRAP_SETTLE))) continue;
            reach=friendly ? BT(TRAP_USE) : Bot_Min(2.0f*BT(TRAP_USE),1.5f+armed/10.0f);
        } else {
            /* The lightning is an ambush: armed in passing, it waits for the
               next opponent onto the ramp. */
            int passing=!caught && t->kind==BOT_TRAP_LIGHTNING &&
                Bot_Distance(self->position,t->stand.pos)<3.0f;
            if ((!caught && !passing) || friendly) continue;
            reach=passing ? Bot_Min(BT(TRAP_USE),3.0f) :
                (t->kind==BOT_TRAP_MANUAL_TURRET || t->kind==BOT_TRAP_CONSOLE || t->kind==BOT_TRAP_REACTOR)
                    ? Bot_Max(BT(TRAP_USE),8.0f) : BT(TRAP_USE);
        }
        int reactorDuck=(t->kind==BOT_TRAP_REACTOR && !t->live &&
            !Bot_TrapHolds(self,t,t->stand.pos,t->stand.sector) &&
            Bot_Distance(self->position,t->stand.pos)<4.5f);
        if (!reactorDuck && Bot_TrapHolds(self,t,self->position,self->sector)) continue;
        if (start<0) {
            if ((start=Bot_Nearest(self))<0) return;
            traps.blockGates=1; Bot_PathDistances(self,start,distance,parent); traps.blockGates=0;
            bot.tele.trapOpen++;
        }
        flex_t d=distance[t->standNode]+Bot_Distance(bot.nodes[t->standNode].pos,t->stand.pos);
        if (d<bot.tele.trapNearest) bot.tele.trapNearest=d;
        if (bot.now>=t->nextOpenLog) {
            t->nextOpenLog=bot.now+10.0f;
            fprintf(stderr,"BOT_TRAP name=%s event=open trap=%d kind=%s purpose=%s victims=%d dist=%.2f reach=%.2f start=%d stand_node=%d\n",
                bot.name,i,botTrapKinds[t->kind],botTrapPurposes[disarm ? BOT_TRAP_DISARM : BOT_TRAP_SPRING],caught,
                (double)(d<1e19f ? d : -1.0f),(double)reach,start,t->standNode);
            fflush(stderr);
        }
        if (d>reach || d>=best) continue;
        best=d; chosen=i; victims=caught; purpose=disarm ? BOT_TRAP_DISARM : BOT_TRAP_SPRING;
    }
    if (chosen<0) return;
    BotTrap *t=&traps.list[chosen];
    /* trap_chance: an opening is taken now and then; lightning passing arming
       and reactor upper-deck opportunities are boosted cleanly. */
    if (purpose==BOT_TRAP_SPRING && !(t->kind==BOT_TRAP_MANUAL_TURRET && best<2.5f)) {
        flex_t chance;
        if (t->kind==BOT_TRAP_LIGHTNING && !victims) {
            flex_t base=botTrapBaitBias ? 0.90f : 0.75f;
            chance=BT(TRAP_CHANCE)>0.0f ? Bot_Min(0.95f,base*(BT(TRAP_CHANCE)/0.6f)) : 0.0f;
        } else if (t->kind==BOT_TRAP_REACTOR && victims) {
            chance=BT(TRAP_CHANCE)>0.0f ? Bot_Min(0.95f,BT(TRAP_CHANCE)*1.75f) : 0.0f;
        } else {
            chance=BT(TRAP_CHANCE)*(victims ? 1.0f : 0.5f);
        }
        if (Bot_Unit()>chance) {
            t->nextTry=bot.now+(t->kind==BOT_TRAP_REACTOR ? 1.5f : (victims ? 4.0f : (t->kind==BOT_TRAP_LIGHTNING ? 8.0f : 20.0f)));
            return;
        }
    }
    if (!Bot_SetRoute(start,t->standNode,parent)) return;
    Bot_TrapBegin(chosen,purpose,best,victims);
}

/* The first force-field gate on the route ahead that is shut, if any. */
static int Bot_RouteGate(SithThing *self)
{
    if (bot.goal<0 || bot.routePos>=bot.routeCount) return -1;
    for (int k=bot.routePos-1;k+1<bot.routeCount;k++) {
        int from=k>=0 ? bot.route[k] : -1, to=bot.route[k+1];
        if (k<0) {
            /* The first leg starts at the node nearest the bot, as the
               route follower reads it. */
            int gated=0;
            for (int g=0;g<traps.nGates && !gated;g++) gated=traps.gates[g].to==to;
            if (gated) from=Bot_Nearest(self);
        }
        if (from<0 || !traps.gateNode[from]) continue;
        for (int g=0;g<traps.nGates;g++) {
            const BotGate *gate=&traps.gates[g];
            if (gate->from==from && gate->to==to &&
                !traps.fields[gate->field].breakable &&
                !Bot_FieldOpen(&traps.fields[gate->field])) return g;
        }
    }
    return -1;
}

/* field_switch: a route through a field that is on goes by the switch on
   this side of it first. */
static void Bot_FieldConsider(SithThing *self)
{
    if (!BT_ON(FIELD_SWITCH) || !traps.nGates || traps.use || bot.now<traps.nextGateCheck) return;
    traps.nextGateCheck=bot.now+0.25f;
    int g=Bot_RouteGate(self);
    if (g<0 || Bot_TrapBusy(self)) return;
    const BotGate *gate=&traps.gates[g];
    BotField *f=&traps.fields[gate->field];
    static flex_t distance[BOT_NODES];
    static int parent[BOT_NODES];
    int start=Bot_Nearest(self), chosen=-1, goal=bot.goal;
    flex_t best=1e20f, goalSetAt=bot.goalSetAt;
    if (start<0) return; /* no anchor this moment: look again shortly */
    traps.blockGates=1; Bot_PathDistances(self,start,distance,parent); traps.blockGates=0;
    for (int i=0;i<traps.count;i++) {
        const BotTrap *t=&traps.list[i];
        if (t->kind!=BOT_TRAP_FIELD || t->field!=gate->field || t->side!=gate->side ||
            !t->usable || bot.now<t->nextTry) continue;
        flex_t d=distance[t->standNode]+Bot_Distance(bot.nodes[t->standNode].pos,t->stand.pos);
        if (d<best) { best=d; chosen=i; }
    }
    if (chosen<0 || best>=1e19f || best>BOT_FIELD_REACH || !Bot_SetRoute(start,traps.list[chosen].standNode,parent)) {
        /* No switch within a fair walk from here: the field is a wall a while. */
        Bot_FieldFailed(f,gate->side);
        bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
        fprintf(stderr,"BOT_FIELD name=%s event=no-switch field=%d side=%d start=%d\n",bot.name,gate->field,gate->side,start);
        fflush(stderr);
        return;
    }
    traps.resumeGoal=goal; traps.resumeSetAt=goalSetAt;
    Bot_TrapBegin(chosen,BOT_TRAP_OPEN,best,0);
}

/* The legs of a run to a switch: follow the route to the node beside it. */
static void Bot_TrapLegs(SithThing *self)
{
    if (!traps.use || traps.phase) return;
    BotTrap *t=&traps.list[traps.use-1];
    /* A jump, a Force Jump's charge or flight, or a water exit on the way
       finishes before the way is looked at again: in the air the nearest
       node can be anywhere. */
    int committed=nav.forceJumpPending || nav.jumpUntil>bot.now || nav.runPhase || nav.waterExitUntil>0 ||
        !(self->attach_flags&SITH_ATTACH_SURFACE);
    if (!committed && (bot.goal!=t->standNode || bot.routePos>=bot.routeCount || bot.now>=traps.routeAt)) {
        static flex_t distance[BOT_NODES];
        static int parent[BOT_NODES];
        int start=Bot_Nearest(self);
        if (start>=0) { traps.blockGates=1; Bot_PathDistances(self,start,distance,parent); traps.blockGates=0; }
        if (start<0 || distance[t->standNode]>=1e19f || !Bot_SetRoute(start,t->standNode,parent)) {
            Bot_TrapEnd("no-route",1); return;
        }
        /* The way there grew well past the walk the run was taken on: a
           jump leg struck, no Force left for one, or a fight carried the
           bot off. Not worth the trek. */
        if (distance[t->standNode]>traps.dist+3.0f && distance[t->standNode]>1.5f*traps.dist) {
            Bot_TrapEnd("too-far",1); return;
        }
        traps.routeAt=bot.now+1.0f;
    }
    bot.nextPlan=bot.now+0.5f;
    Bot_Navigate(self);
}

/* 0: no trap run. 1: on the way to a switch; the run owns the legs and a
   fight keeps the view. 2: at the switch; the run owns legs and view. */
static int Bot_TrapTick(SithThing *self)
{
    Bot_TrapScan(self);
    if (!traps.use) Bot_FieldConsider(self);
    if (!traps.use) Bot_TrapConsider(self);
    if (!traps.use) return 0;
    BotTrap *t=&traps.list[traps.use-1];
    int cel=Bot_TrapCel(t);
    /* Someone else got there first. A field someone opened is good news. */
    if (traps.phase<2 && cel!=traps.startCel) { Bot_TrapEnd("taken",traps.purpose!=BOT_TRAP_OPEN); return 0; }
    if (bot.now>traps.until) { Bot_TrapEnd("timeout",1); return 0; }
    if (traps.phase==2) {
        if (t->thing>=0) {
            flex_t wait=(t->kind==BOT_TRAP_MANUAL_TURRET) ? (t->offTime+0.05f) : 0.45f;
            if (bot.now-traps.pressedAt>=wait) {
                int friendly=0;
                if (t->kind==BOT_TRAP_MANUAL_TURRET && traps.presses<4 &&
                    Bot_TrapCatches(self,t,traps.use-1,&friendly)>0 && !friendly) {
                    traps.phase=1;
                } else {
                    t->nextTry=bot.now+(t->kind==BOT_TRAP_MANUAL_TURRET ? 2.5f : t->offTime);
                    bot.tele.trapsSprung++;
                    fprintf(stderr,"BOT_TRAP name=%s event=%s trap=%d kind=%s presses=%d\n",
                        bot.name,botTrapDone[traps.purpose],traps.use-1,botTrapKinds[t->kind],traps.presses);
                    fflush(stderr);
                    bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
                    traps.use=traps.phase=traps.presses=0;
                    return 0;
                }
            }
        } else if (cel!=traps.startCel) {
            t->cel=cel; t->celSince=bot.now; t->changed=1;
            if (t->kind==BOT_TRAP_REACTOR) t->live=(cel==1);
            t->nextTry=bot.now+(traps.purpose==BOT_TRAP_OPEN ? 4.0f : BOT_TRAP_REST);
            if (traps.purpose==BOT_TRAP_DISARM) bot.tele.trapsDisarmed++;
            else if (traps.purpose==BOT_TRAP_OPEN) bot.tele.fieldsOpened++;
            else bot.tele.trapsSprung++;
            fprintf(stderr,"BOT_TRAP name=%s event=%s trap=%d kind=%s presses=%d\n",
                bot.name,botTrapDone[traps.purpose],traps.use-1,botTrapKinds[t->kind],traps.presses);
            fflush(stderr);
            if (traps.purpose==BOT_TRAP_OPEN) {
                traps.fields[t->field].fails[t->side>0 ? 0 : 1]=0;
                Bot_TrapResume();
            } else { bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0; }
            traps.use=traps.phase=traps.presses=0;
            return 0;
        } else if (bot.now-traps.pressedAt>1.2f) {
            if (traps.presses>=2) { Bot_TrapEnd("no-response",1); return 0; }
            traps.phase=1;
        }
    }
    rdVector3 delta=Bot_Sub(t->stand.pos,self->position);
    flex_t h=Bot_Horizontal(delta);
    if (!traps.phase) {
        int beside=h<0.5f || Bot_Distance(self->position,bot.nodes[t->standNode].pos)<0.2f;
        if (!beside || fabsf(delta.z)>0.3f || !(self->attach_flags&SITH_ATTACH_SURFACE) ||
            !Bot_Clear(self,self->sector,self->position,t->stand.pos,self->collideSize*0.8f,0)) return 1;
        traps.phase=1;
    }
    /* Look at the switch or captured thing from the eye and step onto the spot. */
    rdVector3 aim=Bot_Sub(t->aim,self->actorParams.eyeOffset);
    flex_t error=Bot_Aim(self,aim,0);
    int inReactorZone=(t->kind==BOT_TRAP_REACTOR && Bot_TrapHolds(self,t,self->position,self->sector));
    if ((h>0.03f || inReactorZone) && !Bot_NavDirectMove(self,t->stand.pos,0)) Bot_Move(self,delta,0);
    int hitMatch=0;
    if (traps.phase==1 && !inReactorZone && error<(t->thing>=0 ? 14.0f : 8.0f) &&
        !bot.previous[INPUT_FUNC_ACTIVATE] && Bot_UseTarget(self)) {
        hitMatch=t->thing>=0 ? (botUseThing==Bot_NavThing(t->thing)) : (botUseSurface==&bot.world->surfaces[t->button]);
        if (hitMatch && traps.purpose==BOT_TRAP_SPRING) {
            int friendly=0;
            int caughtNow=Bot_TrapCatches(self,t,traps.use-1,&friendly);
            int bit=1<<(traps.use-1);
            /* Re-check for any live teammate inside or right beside the trap
               zone immediately before pressing the switch (all trap kinds!). */
            for (unsigned p=0;p<jkPlayer_maxPlayers && p<JKPLAYER_NUM_INFOS && !friendly;p++) {
                SithPlayer *pl=&jkPlayer_playerInfos[p]; SithThing *other=pl->pLocalPlayer;
                if (!(pl->flags&1) || !pl->playerNetId || !other || other==self ||
                    other->type!=SITH_THING_PLAYER || !other->sector ||
                    (other->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED)) ||
                    other->actorParams.health<=0) continue;
                if (!Bot_EnemyBase(self,(int)p) && Bot_TrapNear(t,bit,other->position,0.65f))
                    friendly=1;
            }
            if (friendly) {
                Bot_TrapEnd("friendly",0);
                return 0;
            }
            if (t->kind!=BOT_TRAP_LIGHTNING) {
                int approaching=0;
                if (caughtNow<=0) {
                    for (unsigned p=0;p<jkPlayer_maxPlayers && p<JKPLAYER_NUM_INFOS && !approaching;p++) {
                        if (!Bot_EnemyBase(self,(int)p) || Bot_IsPeaceful(self,(int)p)) continue;
                        SithThing *other=jkPlayer_playerInfos[p].pLocalPlayer;
                        if (other && other->actorParams.health>0 &&
                            Bot_TrapNear(t,bit,other->position,0.55f)) approaching=1;
                    }
                }
                if (caughtNow<=0 && !approaching) {
                    Bot_TrapEnd("clear",0);
                    return 0;
                }
            }
        }
    }
    if (hitMatch) {
        bot.keys[INPUT_FUNC_ACTIVATE]=1; bot.tele.uses++;
        traps.phase=2; traps.pressedAt=bot.now; traps.presses++;
        fprintf(stderr,"BOT_TRAP name=%s event=press trap=%d kind=%s purpose=%s\n",
            bot.name,traps.use-1,botTrapKinds[t->kind],botTrapPurposes[traps.purpose]);
        fflush(stderr);
    }
    return 2;
}

/* Caught in a live zone (or inside a reactor chamber while an enemy stands right
   beside its trigger switch): sprint/air-steer immediately to the nearest safe
   exit outside the trap zone. Returns 1 when actively escaping a reactor hazard. */
static int Bot_TrapEscape(SithThing *self)
{
    if (!BT_ON(TRAP_AVOID) || traps.phase || !traps.count) return 0;
    const BotTrap *caught=NULL;
    int imminentReactor=0;
    for (int i=0;i<traps.count && !caught;i++) {
        BotTrap *t=&traps.list[i];
        int live=(t->kind==BOT_TRAP_REACTOR) ? Bot_ReactorTrapLive(t) : t->live;
        if (live && Bot_TrapHolds(self,t,self->position,self->sector)) { caught=t; break; }
        /* Proactive reactor dodge: if standing inside the reactor chamber while
           a living opponent is right beside the switch alcove (<0.85u), bolt out
           before they press it! */
        if (t->kind==BOT_TRAP_REACTOR && !live && t->usable &&
            Bot_TrapHolds(self,t,self->position,self->sector)) {
            for (unsigned p=0;p<jkPlayer_maxPlayers && p<JKPLAYER_NUM_INFOS;p++) {
                if (!Bot_EnemyBase(self,(int)p) || Bot_IsPeaceful(self,(int)p)) continue;
                SithThing *other=jkPlayer_playerInfos[p].pLocalPlayer;
                if (other && other->actorParams.health>0 &&
                    Bot_Distance(other->position,t->stand.pos)<0.85f) {
                    caught=t; imminentReactor=1; break;
                }
            }
        }
    }
    flex_t health=self->actorParams.health, lost=traps.health-health;
    traps.health=health;
    if (caught && !imminentReactor && lost>0.5f) {
        fprintf(stderr,"BOT_TRAP name=%s event=hurt trap=%d kind=%s lost=%.1f health=%.1f\n",bot.name,
            (int)(caught-traps.list),botTrapKinds[caught->kind],(double)lost,(double)health);
        fflush(stderr);
    }
    if (!caught) { traps.exitNode=-1; return 0; }
    /* m4_reactorthrust.cog immediately calls DetachThing() and adds upward thrust
       the instant cel==1! Never wait to be grounded on a reactor trap — use full
       horizontal sprint / air-thrust straight out the nearest doorway right away. */
    if (caught->kind==BOT_TRAP_REACTOR) {
        int ti=(int)(caught-traps.list);
        int best=-1; flex_t bestDist=1e20f;
        for (int n=0;n<bot.nNodes;n++) {
            const BotNode *nd=&bot.nodes[n];
            if ((traps.zone[n]&(1<<ti)) || Bot_TrapHolds(self,caught,nd->pos,nd->sector)) continue;
            if (!Bot_SectorSafe(nd->sector) || (nd->sector->flags&SITH_SECTOR_UNDERWATER)) continue;
            flex_t dz=fabsf(nd->pos.z-self->position.z);
            flex_t h=Bot_Horizontal(Bot_Sub(nd->pos,self->position));
            if (dz>1.1f || h<0.15f || h>3.0f) continue;
            rdVector3 probe={nd->pos.x,nd->pos.y,self->position.z};
            if (!Bot_Clear(self,self->sector,self->position,probe,self->moveSize*0.75f,1)) continue;
            if (h<bestDist) { bestDist=h; best=n; }
        }
        if (best>=0) {
            if (traps.exitNode<0) {
                bot.tele.trapEscapes++;
                fprintf(stderr,"BOT_TRAP name=%s event=escape trap=%d kind=%s cost=%.2f air=%d preempt=%d\n",
                    bot.name,ti,botTrapKinds[caught->kind],(double)bestDist,
                    !(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)),imminentReactor);
                fflush(stderr);
            }
            traps.exitNode=best;
            rdVector3 out=Bot_Sub(bot.nodes[best].pos,self->position); out.z=0;
            if (bot.targetSlot<0) { bot.routeAim=1; Bot_Aim(self,bot.nodes[best].pos,0); }
            Bot_ThrustAxes(self,out,1);
            bot.keys[INPUT_FUNC_FAST]=1;
            if (bot.forceEnabled && bot.competitiveForce && !sithInventory_IsInventoryActivated(self,SITHBIN_F_SPEED) &&
                bot.forceBin<0 && Bot_ForceReady(self,SITHBIN_F_SPEED,Bot_ForceCost(self,SITHBIN_F_SPEED)))
                Bot_RequestForce(self,SITHBIN_F_SPEED,0.10f,-1);
            bot.nextPlan=bot.now+0.3f;
            return 1;
        }
    }
    if (!(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) || nav.runPhase || nav.forceJumpPending ||
        nav.jumpUntil>bot.now || nav.waterExitUntil>0) return 0;
    if (traps.exitNode<0 || bot.goal!=traps.exitNode || bot.now>=traps.nextEscape) {
        static flex_t distance[BOT_NODES];
        static int parent[BOT_NODES];
        traps.nextEscape=bot.now+0.6f;
        int start=Bot_Nearest(self), best=-1;
        if (start<0) return 0;
        traps.blockGates=1; Bot_PathDistances(self,start,distance,parent); traps.blockGates=0;
        for (int n=0;n<bot.nNodes;n++)
            if (distance[n]<1e19f && !Bot_TrapZoneLive(n) && (best<0 || distance[n]<distance[best])) best=n;
        if (best<0 || !Bot_SetRoute(start,best,parent)) return 0;
        if (traps.exitNode<0) {
            bot.tele.trapEscapes++;
            fprintf(stderr,"BOT_TRAP name=%s event=escape trap=%d kind=%s cost=%.2f\n",bot.name,
                (int)(caught-traps.list),botTrapKinds[caught->kind],(double)distance[best]);
            fflush(stderr);
        }
        traps.exitNode=best;
    }
    bot.nextPlan=bot.now+0.5f;
    Bot_Navigate(self);
    return caught->kind==BOT_TRAP_REACTOR;
}

/* Keep the reactor-trap presser safe inside the switch alcove (Bespin sec 109)
   until m4_reactorthrust.cog finishes (cel==0), and prevent any bot outside
   a live reactor shaft/room or spinning lethal fan (e.g. m5_fandamage.cog)
   from stepping into instant-death trap sectors. */
static void Bot_ReactorHoldSafe(SithThing *self)
{
    if (!BT_ON(TRAP_AVOID) || !traps.count || !self || !self->sector) return;
    for (int i=0;i<traps.count;i++) {
        BotTrap *t=&traps.list[i];
        if (t->kind!=BOT_TRAP_REACTOR && t->kind!=BOT_TRAP_FAN) continue;
        int live=(t->kind==BOT_TRAP_REACTOR) ? Bot_ReactorTrapLive(t) : t->live;
        if (!live) continue;
        if (Bot_TrapHolds(self,t,self->position,self->sector)) continue;
        /* Never grab bots on the opposite side of a solid wall (e.g. Bespin
           sec 151/152 behind the 1cm wall from sec 109 switch stand)! */
        if (t->kind==BOT_TRAP_REACTOR &&
            (self->sector==t->stand.sector ||
             (Bot_Distance(self->position,t->stand.pos)<0.45f &&
              Bot_Clear(self,self->sector,self->position,t->stand.pos,0.02f,1)))) {
            rdVector3 back=Bot_Sub(t->stand.pos,self->position);
            if (Bot_Horizontal(back)>0.025f) {
                Bot_ThrustAxes(self,back,0);
                bot.axes[INPUT_FUNC_FORWARD]*=0.45f;
                bot.axes[INPUT_FUNC_SLIDE]*=0.45f;
            } else {
                bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
            }
            bot.keys[INPUT_FUNC_FAST]=bot.keys[INPUT_FUNC_JUMP]=0;
            nav.waitUntil=bot.now+0.4f;
            return;
        }
        flex_t f=bot.axes[INPUT_FUNC_FORWARD], s=bot.axes[INPUT_FUNC_SLIDE]*BOT_STRAFE_GAIN;
        if (f<0) f*=0.5f;
        rdVector3 vel={self->physicsParams.vel.x,self->physicsParams.vel.y,0};
        rdVector3 move={f*self->orient.lvec.x+s*self->orient.rvec.x+vel.x*0.20f,
                        f*self->orient.lvec.y+s*self->orient.rvec.y+vel.y*0.20f,0};
        rdVector3 checks[2]={move,vel};
        flex_t vh=Bot_Horizontal(vel);
        for (int ci=0;ci<2;ci++) {
            flex_t mh=Bot_Horizontal(checks[ci]);
            if (mh<=0.05f) continue;
            flex_t ux=checks[ci].x/mh, uy=checks[ci].y/mh;
            static const flex_t dists[3]={0.16f,0.28f,0.42f};
            int nDists=(vh>0.65f || self->actorParams.extraSpeed>0.01f) ? 3 : 2;
            rdVector3 prev=self->position;
            for (int di=0;di<nDists;di++) {
                rdVector3 probe={self->position.x+ux*dists[di],self->position.y+uy*dists[di],self->position.z};
                if (!Bot_Clear(self,self->sector,prev,probe,self->moveSize*0.65f,0)) break;
                if (Bot_PosDropsIntoTrap(self,t,probe,self->sector)) {
                    rdVector3 away=(vh>0.12f && (vel.x*ux+vel.y*uy)>0.05f) ?
                        (rdVector3){-vel.x,-vel.y,0} : (rdVector3){-ux,-uy,0};
                    Bot_ThrustAxes(self,away,0);
                    bot.keys[INPUT_FUNC_FAST]=(vh>0.22f);
                    bot.keys[INPUT_FUNC_JUMP]=0;
                    if (t->kind==BOT_TRAP_REACTOR) nav.waitUntil=bot.now+0.3f;
                    return;
                }
                prev=probe;
            }
        }
    }
}

static int Bot_TrapBusyForBait(void)
{
    return traps.use>0 || traps.exitNode>=0;
}

/* Report distances to Canyon Oasis lightning ramps for RED_TACTICS_V3 features
   x[19] (armed self dist) and x[20] (enemy trap dist). */
static void Bot_LightningTrapDists(SithThing *self, SithThing *target,
                                   flex_t *armedSelfDist, flex_t *targetTrapDist)
{
    flex_t bestArmedSelf=20.0f, bestArmedTarget=20.0f, bestAnyTarget=20.0f;
    int anyArmed=0;
    for (int i=0;i<traps.count;i++) {
        const BotTrap *t=&traps.list[i];
        if (t->kind!=BOT_TRAP_LIGHTNING || (!t->zoneNodes && !t->points)) continue;
        if (target) {
            flex_t dt=Bot_Distance(target->position,t->zoneCenter);
            if (dt<bestAnyTarget) bestAnyTarget=dt;
        }
        if (t->cel==1) {
            anyArmed=1;
            flex_t ds=Bot_Distance(self->position,t->zoneCenter);
            if (ds<bestArmedSelf) bestArmedSelf=ds;
            if (target) {
                flex_t dt=Bot_Distance(target->position,t->zoneCenter);
                if (dt<bestArmedTarget) bestArmedTarget=dt;
            }
        }
    }
    if (armedSelfDist) *armedSelfDist=bestArmedSelf;
    if (targetTrapDist) *targetTrapDist=anyArmed ? bestArmedTarget : bestAnyTarget;
}

/* When a lightning ramp is armed (cel==1) and target is within 5.0f, bias
   combat positioning toward the far side of the armed ramp (strictly outside
   the trap zone!) to draw a pursuing opponent onto the emitters. */
static int Bot_TrapBaitMove(SithThing *self, SithThing *target, rdVector3 *moveOut)
{
    if (!BT_ON(TRAP_AVOID) || !botTrapBaitBias || !target || !moveOut || !traps.count ||
        !self->attach_flags || (self->sector->flags&SITH_SECTOR_UNDERWATER)) return 0;
    for (int i=0;i<traps.count;i++) {
        BotTrap *t=&traps.list[i];
        if (t->kind!=BOT_TRAP_LIGHTNING || t->cel!=1 || !t->zoneNodes) continue;
        flex_t targetDist=Bot_Distance(target->position,t->zoneCenter);
        flex_t selfDist=Bot_Distance(self->position,t->zoneCenter);
        if (targetDist>5.0f || selfDist>6.5f || fabsf(self->position.z-t->zoneCenter.z)>1.2f) continue;
        if (Bot_TrapHolds(self,t,self->position,self->sector)) continue;
        rdVector3 axis=Bot_Sub(t->zoneCenter,target->position); axis.z=0;
        flex_t ah=Bot_Horizontal(axis);
        if (ah<0.15f) continue;
        axis.x/=ah; axis.y/=ah;
        /* Pick a safe walkable node strictly outside the trap zone on the far
           side of the armed ramp from target. */
        int bestNode=-1;
        flex_t bestScore=1e20f;
        int bit=1<<i;
        for (int n=0;n<bot.nNodes;n++) {
            const BotNode *node=&bot.nodes[n];
            if ((traps.zone[n]&bit) || nav.liftForNode[n] || node->avoidUntil>bot.now ||
                !node->sector || (node->sector->flags&SITH_SECTOR_UNDERWATER)) continue;
            if (fabsf(node->pos.z-self->position.z)>0.6f) continue;
            rdVector3 fromRamp=Bot_Sub(node->pos,t->zoneCenter);
            flex_t rdist=Bot_Horizontal(fromRamp);
            if (rdist<1.05f || rdist>3.4f) continue;
            flex_t farSide=fromRamp.x*axis.x+fromRamp.y*axis.y;
            if (farSide<0.45f) continue;
            if (Bot_TrapNear(t,bit,node->pos,0.45f) || Bot_TrapHolds(self,t,node->pos,node->sector)) continue;
            /* Ensure direct segment from self does not cut through the armed ramp. */
            rdVector3 mid=Bot_Mix(self->position,node->pos,0.5f);
            SithSector *midSec=Bot_SectorAt(&mid,self->sector);
            if (midSec && Bot_TrapHolds(self,t,mid,midSec)) continue;
            flex_t walk=Bot_Horizontal(Bot_Sub(node->pos,self->position));
            if (walk<bestScore) { bestScore=walk; bestNode=n; }
        }
        if (bestNode<0) continue;
        rdVector3 delta=Bot_Sub(bot.nodes[bestNode].pos,self->position); delta.z=0;
        flex_t dh=Bot_Horizontal(delta);
        rdVector3 move;
        if (dh>0.30f) {
            move=(rdVector3){delta.x/dh,delta.y/dh,0};
        } else {
            /* Already on the far side: strafe laterally to keep opponent pulling across ramp. */
            flex_t lat=bot.strafeSide ? (flex_t)bot.strafeSide : 1.0f;
            move=(rdVector3){-axis.y*lat*0.75f,axis.x*lat*0.75f,0};
        }
        rdVector3 stepProbe={self->position.x+move.x*0.35f,self->position.y+move.y*0.35f,self->position.z};
        SithSector *stepSec=Bot_SectorAt(&stepProbe,self->sector);
        rdVector3 blocked;
        if ((stepSec && Bot_TrapHolds(self,t,stepProbe,stepSec)) ||
            !Bot_SafeDirection(self,move,0,0.45f,&blocked)) continue;
        *moveOut=move;
        if (bot.now>=t->nextBaitLog) {
            t->nextBaitLog=bot.now+4.0f;
            bot.tele.trapBaits++;
            fprintf(stderr,"BOT_TRAP name=%s t=%.2f event=bait trap=%d dist_self=%.2f dist_target=%.2f node=%d\n",
                bot.name,(double)bot.now,i,(double)selfDist,(double)targetDist,bestNode);
            fflush(stderr);
        }
        return 1;
    }
    return 0;
}
