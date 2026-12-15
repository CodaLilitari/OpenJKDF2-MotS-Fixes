/* Copyright (c) 2026 Coda Lilitari. SPDX-License-Identifier: MIT */
/* Running jumps: a jump released at running speed keeps that speed through
   the air (the stock Force Jump script adds its upward velocity to the
   player's own). With Force Speed this crosses gaps no standing jump can.
   Ordinary inputs only: the run key, the movement axes, the jump key and the
   two stock Force keys. */

static flex_t Bot_ForceCost(SithThing *self,int bin);
static int Bot_NavDirectMove(SithThing *self, rdVector3 target, int swim);

/* Plan a ceiling-safe, geometrically verified Force Jump to replace a
   repeatedly failed regular jump edge (after 2 regular failures). Strictly
   enforces Bot_ForceJumpProfile arc clearance, Bot_SafeForceJumpMinHold()
   (>= 0.19s, well above force_jump.cog's <0.15s tap-to-max-rank cliff), and
   caps hold to zero-ceiling-damage clearance at both takeoff and midpoint. */
static int Bot_PlanUpgradedForceJumpFrom(SithThing *self, const BotNode *origin, const BotNode *target,
                                         flex_t *durationOut, flex_t *holdOut)
{
    if (!self || !origin || !target || !origin->sector || !bot.forceEnabled ||
        !Bot_ForceReady(self,SITHBIN_F_JUMP,20.0f)) return 0;
    int rank=(int)Bot_Clamp(sithInventory_GetInventory(self,SITHBIN_F_JUMP),0,4);
    if (rank<1) return 0;
    flex_t minHold=Bot_SafeForceJumpMinHold();
    flex_t maxDur=0.35f*(flex_t)rank;
    if (minHold>maxDur) minHold=maxDur;
    rdVector3 cn={0,0,-1};
    flex_t ceilH=Bot_ProbeCeilingUp(self,origin->pos,origin->sector,1.85f,&cn);
    rdVector3 mid=Bot_Mix(origin->pos,target->pos,0.5f);
    mid.z=Bot_Max(origin->pos.z,target->pos.z);
    SithSector *midSec=Bot_SectorAt(&mid,origin->sector);
    if (Bot_SectorSafe(midSec)) {
        rdVector3 mn={0,0,-1};
        flex_t mh=Bot_ProbeCeilingUp(self,mid,midSec,1.85f,&mn);
        flex_t relH=mh+(mid.z-origin->pos.z);
        if (relH<ceilH) { ceilH=relH; cn=mn; }
    }
    int allowLand=(target->pos.z>origin->pos.z+0.25f);
    flex_t safeMax=Bot_SafeMaxForceJumpHold(self,ceilH,cn,allowLand);
    if (safeMax<minHold) return 0;
    BotNode actual=*origin;
    BotNode dest=*target;
    flex_t dur=0.75f, hold=minHold;
    if (!Bot_ForceJumpProfile(&actual,&dest,rank,&dur,&hold)) return 0;
    if (hold<minHold) hold=minHold;
    if (hold>safeMax) return 0;
    if (durationOut) *durationOut=dur;
    if (holdOut) *holdOut=hold;
    return 1;
}

static int Bot_PlanUpgradedForceJump(SithThing *self, const BotNode *target,
                                     flex_t *durationOut, flex_t *holdOut)
{
    if (!self || !self->sector) return 0;
    BotNode actual={.pos=self->position,.sector=self->sector};
    return Bot_PlanUpgradedForceJumpFrom(self,&actual,target,durationOut,holdOut);
}

/* Why candidates were dropped, for the ready line: detour too short, no
   launch that lands, no runway, flight blocked. */
static int runJumpDropped[4];

static flex_t RunJump_Drag(SithThing *self)
{ return self->physicsParams.surfDrag>0.5f ? self->physicsParams.surfDrag : 3.0f; }

static flex_t RunJump_Boost(int rank) { return rank>0 ? 0.5f+0.5f*rank : 0.0f; }

/* Free flight from ground speed v and upward speed vz, forward held: where
   and how fast the body comes back down to height dz. */
static int RunJump_Flight(SithThing *self,flex_t v,flex_t vz,flex_t thrust,flex_t dz,
                          flex_t *reach,flex_t *sink,flex_t *seconds)
{
    const flex_t dt=bot.physicsStep>0 && bot.physicsStep<=0.067f ? bot.physicsStep : 1.0f/150.0f;
    const flex_t control=Bot_Max(dt,bot.frameDt>0 && bot.frameDt<=0.10f ? bot.frameDt : 1.0f/30.0f);
    const flex_t decay=1.0f-dt*self->physicsParams.airDrag, gravity=bot.world->gravity;
    flex_t x=0,z=0,push=0,next=0,peak=0;
    for (int i=0;i*dt<3.0f;i++) {
        if (i*dt+0.5f*dt>=next) { push=thrust; next+=control; }
        push*=0.3f; v=v*decay+push*dt; vz=vz*decay-gravity*dt;
        x+=v*dt; z+=vz*dt; if (z>peak) peak=z;
        if (vz<0 && z<=dz) {
            /* A higher landing must first have been cleared. */
            if (dz>0 && peak<dz+0.02f) return 0;
            *reach=x; *sink=-vz; *seconds=(i+1)*dt; return 1;
        }
    }
    return 0;
}

/* Verify a ceiling-safe running Force Jump upgrade for a regular (hold=0)
   RunJump edge after 2 regular failures, using stock RunJump_Flight physics
   and zero-ceiling-damage hold clamping (>= Bot_SafeForceJumpMinHold). */
static int Bot_PlanUpgradedRunForceJump(SithThing *self, const BotRunJump *plan,
                                        const BotNode *origin, const BotNode *target,
                                        flex_t *holdOut)
{
    if (!self || !plan || !origin || !target || !origin->sector || !bot.forceEnabled ||
        !Bot_ForceReady(self,SITHBIN_F_JUMP,20.0f)) return 0;
    int rank=(int)Bot_Clamp(sithInventory_GetInventory(self,SITHBIN_F_JUMP),0,4);
    if (rank<1) return 0;
    flex_t minHold=Bot_SafeForceJumpMinHold();
    flex_t maxDur=0.35f*(flex_t)rank;
    if (minHold>maxDur) minHold=maxDur;
    rdVector3 cn={0,0,-1};
    flex_t ceilH=Bot_ProbeCeilingUp(self,origin->pos,origin->sector,1.85f,&cn);
    rdVector3 mid=Bot_Mix(origin->pos,target->pos,0.5f);
    mid.z=Bot_Max(origin->pos.z,target->pos.z);
    SithSector *midSec=Bot_SectorAt(&mid,origin->sector);
    if (Bot_SectorSafe(midSec)) {
        rdVector3 mn={0,0,-1};
        flex_t mh=Bot_ProbeCeilingUp(self,mid,midSec,1.85f,&mn);
        flex_t relH=mh+(mid.z-origin->pos.z);
        if (relH<ceilH) { ceilH=relH; cn=mn; }
    }
    int allowLand=(target->pos.z>origin->pos.z+0.25f);
    flex_t safeMax=Bot_SafeMaxForceJumpHold(self,ceilH,cn,allowLand);
    if (safeMax<minHold) return 0;
    flex_t hold=Bot_Clamp(0.22f,minHold,Bot_Min(safeMax,maxDur));
    flex_t dist=Bot_Horizontal(Bot_Sub(target->pos,origin->pos));
    flex_t thrust=self->actorParams.maxThrust*(plan->boost ? 1.414f : 1.0f);
    flex_t reach=0, sink=0, secs=0;
    if (!RunJump_Flight(self,plan->speed,2.5f+hold,thrust,target->pos.z-origin->pos.z,&reach,&sink,&secs))
        return 0;
    if (reach<dist-0.06f || sink>3.6f) return 0;
    if (holdOut) *holdOut=hold;
    return 1;
}

/* The upward speed that lands a launch at speed v on the far node. A plain
   jump has one (plus any conservative uphill ramp vertical launch velocity);
   a Force Jump is held between .15 s and the rank's limit. */
static int RunJump_LiftEx(SithThing *self,flex_t v,flex_t plainVz,flex_t thrust,flex_t distance,flex_t dz,
                          int jumpRank,int allowPlain,int allowForce,int sped,int boost,
                          int *force,flex_t *hold,flex_t *seconds)
{
    /* A landing faster than 2.5 hurts; up to 2.95 costs under ten health (and
       up to 3.30 costs ~29 HP on survivable non-lethal cliff/ship jump-downs).
       For rising high-ledge jumps (dz > 0.35), refuse under-powered plans
       that land short of the lip (shortTol = 0.06 vs 0.22 flat/down).
       Plain/Strafe/Speed jumps allow wider overshoot (overTol = 1.15 sped,
       0.90 strafe/downhill, 0.45 plain) so RunJump_Sweep can verify broad
       cliff ledges and back-wall arrests. */
    const flex_t tolerance=0.22f, shortTol=(dz>0.35f ? 0.06f : tolerance);
    const flex_t hurts=(dz<-1.10f) ? 3.30f : 2.95f;
    const flex_t overTol=sped ? 1.15f : ((boost || dz<-0.25f) ? 0.90f : 0.45f);
    flex_t reach,sink;
    if (allowPlain && plainVz>0.5f && RunJump_Flight(self,v,plainVz,thrust,dz,&reach,&sink,seconds) &&
        reach>=distance-shortTol && reach<=distance+overTol && sink<=hurts) { *force=0; *hold=0; return 1; }
    if (!allowForce || jumpRank<1) return 0;
    /* A hold too short to clear a higher ledge counts as falling short. */
    flex_t low=0.15f,high=Bot_Min(0.35f*jumpRank,1.38f),best=low;
    if (!RunJump_Flight(self,v,2.5f+low,thrust,dz,&reach,&sink,seconds)) reach=-1;
    if (reach>distance+tolerance) return 0;
    if (reach<distance) {
        flex_t far;
        if (!RunJump_Flight(self,v,2.5f+high,thrust,dz,&far,&sink,seconds) || far<distance-shortTol) return 0;
        best=high;
        if (far>distance) {
            for (int i=0;i<14;i++) {
                flex_t mid=0.5f*(low+high);
                if (!RunJump_Flight(self,v,2.5f+mid,thrust,dz,&reach,&sink,seconds) || reach<distance) low=mid; else high=mid;
            }
            best=high;
        }
    }
    if (!RunJump_Flight(self,v,2.5f+best,thrust,dz,&reach,&sink,seconds) || sink>hurts ||
        reach<distance-shortTol || reach>distance+tolerance) return 0;
    *force=1; *hold=best; return 1;
}

static int RunJump_Lift(SithThing *self,flex_t v,flex_t thrust,flex_t distance,flex_t dz,int jumpRank,
                        int *force,flex_t *hold,flex_t *seconds)
{
    return RunJump_LiftEx(self,v,self->actorParams.jumpSpeed,thrust,distance,dz,jumpRank,1,1,0,0,force,hold,seconds);
}

/* One swept flight with level geometry: clear air, a foothold at the far
   node's height within walking reach of it, and room to stop that ends in
   floor or a wall, not in another edge. */
/* Set while a jump from a water surface is swept: the first samples are
   still in the launch water. */
static int runJumpSurf;

static int RunJump_Sweep(SithThing *self,const BotNode *a,BotNode *b,flex_t v,flex_t vz,flex_t thrust)
{
    rdVector3 delta=Bot_Sub(b->pos,a->pos);
    flex_t length=Bot_Horizontal(delta),radius=self->moveSize;
    rdVector3 direction={delta.x/length,delta.y/length,0};
    const int unsafe=SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY;
    const flex_t dt=0.02f;
    const flex_t control=Bot_Max(dt,bot.frameDt>0 && bot.frameDt<=0.10f ? bot.frameDt : 1.0f/30.0f);
    const flex_t decay=1.0f-dt*self->physicsParams.airDrag;
    flex_t contact=b->pos.z-BOT_FOOT_HEIGHT+radius+0.002f,along=0,push=0,next=0;
    rdVector3 pos=a->pos,swept=pos; SithSector *sector=a->sector;
    for (int i=0;i*dt<3.0f;i++) {
        if (i*dt+0.5f*dt>=next) { push=thrust; next+=control; }
        push*=0.3f; v=v*decay+push*dt; vz=vz*decay-bot.world->gravity*dt;
        int lands=vz<0 && pos.z+dt*vz<=contact;
        if (lands && pos.z<=contact && along<0.5f*length) return 0;
        flex_t step=lands && vz<0 ? Bot_Clamp((contact-pos.z)/vz,0.0f,dt) : dt;
        along+=v*step;
        pos.x=a->pos.x+along*direction.x; pos.y=a->pos.y+along*direction.y; pos.z+=vz*step;
        if (!lands && i%2!=1) continue;
        if (!Bot_WaterClear(sector,swept,pos,radius)) {
            /* Case A: Descending into a rising far bank is a landing on the slope,
               not a wall, when the floor there walks onto the far node. */
            if (vz<0 && along>=0.5f*length && along<=length+0.4f) {
                SithSector *here=Bot_SectorAt(&pos,sector);
                rdVector3 standing; SithSector *floor=NULL;
                if (Bot_SectorSafe(here) && !(here->flags&unsafe) &&
                    Bot_Floor(pos,here,BOT_FOOT_HEIGHT+0.35f,&standing,&floor) &&
                    standing.z<=pos.z+0.10f && standing.z>=b->pos.z-0.9f) {
                    BotNode foothold={.pos=standing,.sector=floor}; int drop=0;
#ifdef JKBOT_MOTS_ACTIVE
                    if (Main_bMotsCompat && Bot_NearLethalDrop(self,standing,floor,JKBM_ABYSS_RUNJUMP_MARGIN))
                        return 0;
#endif
                    if (Bot_WalkableSpan(&foothold,b,&drop,0.001f) && !drop) {
                        flex_t coast=v/RunJump_Drag(self)+0.15f;
                        rdVector3 at=standing; SithSector *under=floor;
                        int safeCoast=1;
                        for (flex_t done=0;done<coast;done+=0.08f) {
                            rdVector3 ahead=at; ahead.x+=0.08f*direction.x; ahead.y+=0.08f*direction.y;
                            if (!Bot_Clear(NULL,under,at,ahead,radius,1)) break;
                            rdVector3 rest; SithSector *support=NULL;
                            under=Bot_SectorAt(&ahead,under);
                            if (!Bot_SectorSafe(under) || (under->flags&unsafe) ||
                                !Bot_Floor(ahead,under,BOT_FOOT_HEIGHT+0.06f,&rest,&support)) { safeCoast=0; break; }
#ifdef JKBOT_MOTS_ACTIVE
                            if (Main_bMotsCompat && Bot_NearLethalDrop(self,rest,support,JKBM_ABYSS_RUNJUMP_MARGIN)) {
                                safeCoast=0; break;
                            }
#endif
                            at=rest;
                        }
                        if (safeCoast) return 1;
                    }
                }
            }
            /* Case B: Alcove back-wall arrest — hitting a vertical back wall inside
               an alcove zeroes forward momentum so the bot drops straight down from
               the last clear point (swept) onto safe walkable floor around b. */
            if (along>=0.80f*length && along<=length+0.95f &&
                pos.z>=b->pos.z-0.03f && pos.z<=b->pos.z+0.55f && vz<=1.2f) {
                SithSector *wallSec=Bot_SectorAt(&swept,sector);
                rdVector3 standing; SithSector *floor=NULL;
                if (Bot_SectorSafe(wallSec) && !(wallSec->flags&unsafe) &&
                    Bot_Floor(swept,wallSec,BOT_FOOT_HEIGHT+0.72f,&standing,&floor) &&
                    Bot_SectorSafe(floor) && !(floor->flags&unsafe) &&
                    fabsf(standing.z-b->pos.z)<=0.10f) {
#ifdef JKBOT_MOTS_ACTIVE
                    if (Main_bMotsCompat && Bot_NearLethalDrop(self,standing,floor,JKBM_ABYSS_RUNJUMP_MARGIN))
                        return 0;
#endif
                    rdVector3 dropEnd={swept.x,swept.y,standing.z+0.01f};
                    BotNode foothold={.pos=standing,.sector=floor}; int drop=0;
                    if ((swept.z<=standing.z+0.04f || Bot_WaterClear(wallSec,swept,dropEnd,radius)) &&
                        (Bot_Horizontal(Bot_Sub(b->pos,standing))<=0.02f ||
                         (Bot_WalkableSpan(&foothold,b,&drop,0.001f) && !drop)))
                        return 1;
                }
            }
            return 0;
        }
        swept=pos; sector=Bot_SectorAt(&pos,sector);
        int leaving=runJumpSurf && vz>0 && sector==a->sector && pos.z<=a->pos.z+radius+0.05f;
        if (!Bot_SectorSafe(sector) || ((sector->flags&unsafe) && !leaving)) return 0;
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat && !leaving && Bot_DropIsLethal(pos,sector)) return 0;
#endif
        if (!lands) continue;
        rdVector3 standing; SithSector *floor=NULL;
        if (!Bot_Floor(pos,sector,BOT_FOOT_HEIGHT+0.12f,&standing,&floor) ||
            fabsf(standing.z-b->pos.z)>0.35f || along<length-0.5f || along>length+1.15f) return 0;
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat && Bot_NearLethalDrop(self,standing,floor,JKBM_ABYSS_RUNJUMP_MARGIN))
            return 0;
#endif
        BotNode foothold={.pos=standing,.sector=floor}; int drop=0;
        if (Bot_Horizontal(Bot_Sub(b->pos,standing))>0.02f &&
            (!Bot_WalkableSpan(&foothold,b,&drop,0.001f) || (drop && standing.z-b->pos.z>0.30f))) return 0;
        /* Coasting to rest after the landing: strictly reject lethal pits or
           unsafe sectors over full coast, while tolerating sloped rocks and
           narrow non-lethal cliff shelves once >=0.24u of braking deck exists. */
        flex_t coast=v/RunJump_Drag(self)+0.15f;
        rdVector3 at=standing; SithSector *under=floor;
        for (flex_t done=0;done<coast;done+=0.08f) {
            rdVector3 ahead=at; ahead.x+=0.08f*direction.x; ahead.y+=0.08f*direction.y;
            if (!Bot_Clear(NULL,under,at,ahead,radius,1)) break;
            rdVector3 rest; SithSector *support=NULL;
            under=Bot_SectorAt(&ahead,under);
            if (!Bot_SectorSafe(under) || (under->flags&unsafe) || Bot_DropIsLethal(ahead,under)) return 0;
            flex_t stepTol=Main_bMotsCompat ? (BOT_FOOT_HEIGHT+0.06f) : (BOT_FOOT_HEIGHT+0.14f);
            if (!Bot_Floor(ahead,under,stepTol,&rest,&support)) {
                if (!Main_bMotsCompat && done>=0.24f &&
                    Bot_Floor(ahead,under,BOT_FOOT_HEIGHT+1.45f,&rest,&support) &&
                    Bot_SectorSafe(support) && !(support->flags&unsafe) &&
                    !Bot_SectorLethalTrap(self,rest,support))
                    break;
                return 0;
            }
#ifdef JKBOT_MOTS_ACTIVE
            if (Main_bMotsCompat && Bot_NearLethalDrop(self,rest,support,JKBM_ABYSS_RUNJUMP_MARGIN))
                return 0;
#endif
            at=rest;
        }
        return 1;
    }
    return 0;
}

/* The run-up: walkable (level or sloped ramp up to 0.62 grade), straight behind
   the launch node, with full moveSize wall standoff clearance at the start spot. */
static int RunJump_Runway(const BotNode *a,rdVector3 direction,flex_t length)
{
    rdVector3 start=a->pos,floor; SithSector *support=NULL;
    start.x-=length*direction.x; start.y-=length*direction.y; start.z+=0.30f+0.62f*length;
    SithSector *sector=Bot_SectorAt(&start,a->sector);
    if (!Bot_SectorSafe(sector)) {
        start.z=a->pos.z+0.12f;
        sector=Bot_SectorAt(&start,a->sector);
    }
    flex_t probe=BOT_FOOT_HEIGHT+(start.z-a->pos.z)+0.35f+0.62f*length;
    if (!Bot_SectorSafe(sector) || (sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST)) ||
        !Bot_Floor(start,sector,probe,&floor,&support) || fabsf(floor.z-a->pos.z)>0.05f+0.62f*length) return 0;
    SithThing *self=sithPlayer_g_pLocalPlayerThing;
    flex_t r=(self && isfinite(self->moveSize) && self->moveSize>=0.02f && self->moveSize<=0.25f) ? self->moveSize : 0.065f;
    rdVector3 aLift={a->pos.x,a->pos.y,a->pos.z+0.055f};
    rdVector3 fLift={floor.x,floor.y,floor.z+0.055f};
    rdVector3 back={floor.x-0.03f*direction.x,floor.y-0.03f*direction.y,floor.z+0.04f};
    if (!Bot_Clear(NULL,support,fLift,back,r,1)) return 0;
    BotNode from={.pos=floor,.sector=support}; int drop=0;
    if (!Bot_WalkableSpan(&from,(BotNode *)a,&drop,0.001f)) return 0;
    if (drop) {
        /* Allow smooth downhill cliff/ship deck runways (e.g. Moldy Crow deck
           or sloped cliff domes), while rejecting sheer ledge step-offs. */
        if (floor.z-a->pos.z>0.55f*length+0.05f) return 0;
        int nSteps=(int)ceilf(length/0.15f);
        if (nSteps<2) nSteps=2;
        flex_t prevZ=floor.z; SithSector *curSec=support;
        for (int si=1;si<=nSteps;si++) {
            rdVector3 pt=Bot_Mix(floor,a->pos,(flex_t)si/(flex_t)nSteps), fl;
            pt.z=prevZ+0.06f;
            SithSector *fsec=NULL;
            if (!Bot_Floor(pt,curSec,BOT_FOOT_HEIGHT+0.20f,&fl,&fsec) ||
                fabsf(fl.z-prevZ)>0.12f) return 0;
            prevZ=fl.z; curSec=fsec;
        }
    }
    return Bot_Clear(NULL,a->sector,aLift,fLift,r*0.80f,1) ||
           Bot_WalkableStepped(&from,(BotNode *)a,&drop);
}

/* Sprinting from rest with the run key: the speed reached after a given
   distance, and how long that takes. Ground speed follows thrust over drag. */
static void RunJump_Sprint(SithThing *self,flex_t thrust,flex_t length,flex_t *speed,flex_t *seconds)
{
    flex_t drag=RunJump_Drag(self),top=2.0f*thrust/drag,low=0,high=6.0f;
    for (int i=0;i<24;i++) {
        flex_t mid=0.5f*(low+high);
        if (top*(mid-(1.0f-expf(-drag*mid))/drag)<length) low=mid; else high=mid;
    }
    *seconds=high; *speed=top*(1.0f-expf(-drag*high));
}

static int Bot_RunJumpSolveEx(SithThing *self,const BotNode *a,BotNode *b,
                              int speedRank,int jumpRank,int spedMode,
                              int allowPlain,int allowForce,BotRunJump *plan)
{
    if (!self || !(self->moveSize>=0.02f && self->moveSize<=0.25f) || !(bot.world->gravity>0) ||
        !(self->physicsParams.airDrag>=0 && self->physicsParams.airDrag<10) || !(self->actorParams.maxThrust>0)) return 0;
    const int unsafe=SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY;
    if (!Bot_SectorSafe(a->sector) || !Bot_SectorSafe(b->sector)) return 0;
    flex_t maxDzUp=1.2f, maxDzDown=1.85f;
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) {
        if (((a->sector->flags|b->sector->flags)&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_NOGRAVITY)) ||
            Bot_SbxSectorHasActiveThrust(a->sector) || Bot_SbxSectorHasActiveThrust(b->sector))
            return 0;
        BotNavPhysicsProfile navProf=Bot_ActiveNavPhysicsProfile();
        maxDzUp=Bot_Min(navProf.maxJumpRise,1.60f);
        maxDzDown=Bot_Min(navProf.maxSafeFall,3.50f);
    } else
#endif
    if ((a->sector->flags|b->sector->flags)&unsafe) return 0;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat &&
        (Bot_NearLethalDrop(self,a->pos,a->sector,JKBM_ABYSS_RUNJUMP_MARGIN) ||
         Bot_NearLethalDrop(self,b->pos,b->sector,JKBM_ABYSS_RUNJUMP_MARGIN)))
        return 0;
#endif
    rdVector3 delta=Bot_Sub(b->pos,a->pos);
    flex_t distance=Bot_Horizontal(delta);
    flex_t minHoriz=(jumpRank==0 && speedRank==0) ? 0.45f : 0.75f;
    if (!(distance>=minHoriz && distance<=4.6f) || delta.z>maxDzUp || delta.z<-maxDzDown) return 0;
    rdVector3 direction={delta.x/distance,delta.y/distance,0};
    /* For NF dry jumps on cliffs/ships, advance the launch point forward along
       the deck up to the actual takeoff lip (stopping 0.05u before the edge),
       just as a human player strafe-runs to the very lip before jumping! */
    BotNode lipNode=*a;
    int shiftedLip=0;
    if (jumpRank==0 && speedRank==0 && !Main_bMotsCompat && distance>0.65f) {
        flex_t maxAdv=Bot_Min(0.45f,distance-0.45f), adv=0.0f;
        rdVector3 lastOk=a->pos; SithSector *lastSec=a->sector;
        for (flex_t step=0.06f;step<=maxAdv;step+=0.06f) {
            rdVector3 p={a->pos.x+step*direction.x,a->pos.y+step*direction.y,lastOk.z+0.05f};
            if (!Bot_Clear(NULL,lastSec,lastOk,p,self->moveSize*0.85f,1)) break;
            SithSector *pSec=Bot_SectorAt(&p,lastSec);
            rdVector3 fl; SithSector *fSec=NULL;
            if (!Bot_SectorSafe(pSec) || (pSec->flags&unsafe) ||
                !Bot_Floor(p,pSec,BOT_FOOT_HEIGHT+0.14f,&fl,&fSec) ||
                !Bot_SectorSafe(fSec) || (fSec->flags&unsafe) ||
                fabsf(fl.z-lastOk.z)>0.08f) break;
            lastOk=fl; lastSec=fSec; adv=step;
        }
        if (adv>=0.11f) {
            flex_t useAdv=adv-0.05f;
            rdVector3 p={a->pos.x+useAdv*direction.x,a->pos.y+useAdv*direction.y,a->pos.z+0.12f};
            SithSector *pSec=Bot_SectorAt(&p,a->sector);
            rdVector3 fl; SithSector *fSec=NULL;
            if (Bot_SectorSafe(pSec) && Bot_Floor(p,pSec,BOT_FOOT_HEIGHT+0.40f,&fl,&fSec) &&
                Bot_SectorSafe(fSec) && !(fSec->flags&unsafe)) {
                lipNode.pos=fl; lipNode.sector=fSec; shiftedLip=1;
                a=&lipNode;
                delta=Bot_Sub(b->pos,a->pos);
                distance=Bot_Horizontal(delta);
                if (distance<0.40f || delta.z>maxDzUp || delta.z<-maxDzDown) return 0;
                direction=(rdVector3){delta.x/distance,delta.y/distance,0};
            }
        }
    }
    /* The run-up is whatever walkable floor/ramp lies behind the launch node (down to
       0.15 for NF hops). When straight room is tight (<0.60, e.g. pillar or
       pool corners), probe angled ±18°/±30° run-ups with conservative cos(a)
       takeoff speed projection. */
    flex_t room=0, runCos=1.0f;
    rdVector3 bestRunDir=direction;
    for (flex_t length=0.15f;length<=3.3f;length+=(length<0.30f ? 0.15f : 0.30f)) {
        if (!RunJump_Runway(a,direction,length)) break;
        room=length;
    }
    if (room<0.60f) {
        static const flex_t probeDeg[]={18.0f,-18.0f,30.0f,-30.0f,42.0f,-42.0f};
        flex_t bestEff=room+(room<0.30f ? 0.0f : 0.10f);
        for (unsigned p=0;p<sizeof(probeDeg)/sizeof(probeDeg[0]);p++) {
            flex_t rad=probeDeg[p]/BOT_DEG, c=cosf(rad), sn=sinf(rad);
            rdVector3 cand={direction.x*c-direction.y*sn,direction.x*sn+direction.y*c,0};
            flex_t candRoom=0;
            for (flex_t length=0.15f;length<=1.8f;length+=(length<0.30f ? 0.15f : 0.30f)) {
                if (!RunJump_Runway(a,cand,length)) break;
                candRoom=length;
            }
            if (candRoom*c>bestEff) { bestEff=candRoom*c; room=candRoom; bestRunDir=cand; runCos=c; }
        }
    }
    /* Measure uphill ramp slope immediately behind launch node a along -bestRunDir:
       stock JK1 preserves ground ramp vel.z = v * slope when regular jump adds jumpSpeed. */
    flex_t upSlope=0.0f;
    if (room>=0.18f) {
        flex_t probeLen=Bot_Min(room,0.36f);
        rdVector3 b1={a->pos.x-0.18f*bestRunDir.x,a->pos.y-0.18f*bestRunDir.y,a->pos.z+0.12f};
        SithSector *s1=Bot_SectorAt(&b1,a->sector);
        rdVector3 f1; SithSector *sup1=NULL;
        if (Bot_SectorSafe(s1) && !(s1->flags&unsafe) &&
            Bot_Floor(b1,s1,BOT_FOOT_HEIGHT+0.40f,&f1,&sup1) &&
            a->pos.z>f1.z+0.015f) {
            flex_t slope1=(a->pos.z-f1.z)/0.18f, slope=slope1;
            if (probeLen>0.22f) {
                rdVector3 b2={a->pos.x-probeLen*bestRunDir.x,a->pos.y-probeLen*bestRunDir.y,a->pos.z+0.12f};
                SithSector *s2=Bot_SectorAt(&b2,a->sector);
                rdVector3 f2; SithSector *sup2=NULL;
                if (Bot_SectorSafe(s2) && !(s2->flags&unsafe) &&
                    Bot_Floor(b2,s2,BOT_FOOT_HEIGHT+0.55f,&f2,&sup2)) {
                    flex_t slope2=Bot_Max(0.0f,(a->pos.z-f2.z)/probeLen);
                    slope=Bot_Min(slope1,slope2);
                } else {
                    slope=0.0f;
                }
            }
            upSlope=Bot_Clamp(slope,0.0f,0.62f);
        }
    }
    int stage=room>0 ? 1 : 0;
    int spedMin=(spedMode==1) ? 1 : 0;
    int spedMax=(spedMode==0) ? 0 : (speedRank>0 ? 1 : 0);
    if (spedMin>spedMax) { if (spedMode<0) runJumpDropped[1+stage]++; return 0; }
    int preferBoostBase=(delta.z>=0.65f && distance>=1.75f && room<0.60f);
    /* Priority order: instant plain/Force-Speed regular jumps (pass=0, force=0)
       BEFORE charged Force Jumps (pass=1, force=1) so bots vault ledges and
       alcoves at full momentum instead of halting to hold Force Jump! */
    for (int pass=0;room>0 && pass<2;pass++) {
        int passPlain=(pass==0) && allowPlain;
        int passForce=(pass==1) && allowForce && jumpRank>0;
        if (!passPlain && !passForce) continue;
        for (int sped=spedMin;sped<=spedMax;sped++) for (int bi=0;bi<2;bi++) {
            int preferBoost=(sped==1 && passPlain) ? 0 : preferBoostBase;
            int boost=preferBoost ? (1-bi) : bi;
            flex_t thrust=(self->actorParams.maxThrust+(sped ? RunJump_Boost(speedRank) : 0))*(boost ? BOT_DIAGONAL_GAIN : 1.0f);
            flex_t maxRun=Bot_Min(room,0.85f*2.0f*thrust/RunJump_Drag(self));
            flex_t runs[4]={maxRun,Bot_Max(0.15f,0.5f*maxRun),Bot_Max(0.15f,0.25f*maxRun),0.15f};
            for (int ri=0;ri<4;ri++) {
                flex_t runway=runs[ri],speed,sprint,hold,seconds; int force;
                if (ri>0 && (runway>room || fabsf(runway-runs[ri-1])<0.05f)) continue;
                RunJump_Sprint(self,thrust,runway,&speed,&sprint);
                flex_t takeoff=speed*runCos;
                flex_t plainVz=self->actorParams.jumpSpeed+0.82f*takeoff*upSlope;
                int nTargets=(delta.z>0.50f) ? 2 : 1;
                for (int ti=0;ti<nTargets;ti++) {
                    flex_t targetDist=ti==0 ? distance : distance+0.12f;
                    if (!RunJump_LiftEx(self,takeoff,plainVz,thrust,targetDist,delta.z,jumpRank,
                                        passPlain,passForce,sped,boost,&force,&hold,&seconds)) continue;
                    if (stage<2) stage=2;
                    /* Live launches came out between 5 percent slow and 9 percent fast of
                       the sprint model, and one 9 percent slow fell short: a launch a
                       tenth slow or fast must still find the foothold. Scale uphill ramp
                       vertical lift proportionally with each perturbed takeoff speed. */
                    flex_t vz=force ? 2.5f+hold : plainVz;
                    flex_t vz90=force ? vz : self->actorParams.jumpSpeed+0.82f*(0.90f*takeoff)*upSlope;
                    flex_t vz109=force ? vz : self->actorParams.jumpSpeed+0.82f*(1.09f*takeoff)*upSlope;
                    flex_t vz85=force ? vz : self->actorParams.jumpSpeed+0.82f*(0.85f*takeoff)*upSlope;
                    if (!RunJump_Sweep(self,a,b,takeoff,vz,thrust) || !RunJump_Sweep(self,a,b,0.90f*takeoff,vz90,thrust) ||
                        !RunJump_Sweep(self,a,b,1.09f*takeoff,vz109,thrust)) continue;
                    /* jump_margin: on Canyon Oasis's ledge jumps the live launches that
                       fell came out 7 to 11 percent slow, where this sweep still landed
                       at 10 percent, and a Force Jump's lift is its key's hold, which
                       the engine times from one frame to another. A launch 15 percent
                       slow, or 7 percent slow with a tenth less lift, must still land. */
                    int nfNonLethal=!force && !sped && !Main_bMotsCompat &&
                        !Bot_DropIsLethal(b->pos,b->sector);
                    if (BT_ON(JUMP_MARGIN) && !nfNonLethal &&
                        (!RunJump_Sweep(self,a,b,0.85f*takeoff,vz85,thrust) ||
                         (force && !RunJump_Sweep(self,a,b,0.93f*takeoff,vz-0.1f,thrust)))) continue;
                    plan->speed=takeoff; plan->hold=hold; plan->runway=runway; plan->sprint=sprint; plan->seconds=seconds;
                    plan->runDir=bestRunDir;
                    plan->boost=boost; plan->sped=sped; plan->force=force;
                    plan->hasLaunch=(unsigned char)shiftedLip;
                    if (shiftedLip) plan->launch=a->pos;
                    return 1;
                }
            }
        }
    }
    if (spedMode<0) runJumpDropped[1+stage]++;
    return 0;
}

static int Bot_RunJumpSolve(SithThing *self,const BotNode *a,BotNode *b,int speedRank,int jumpRank,BotRunJump *plan)
{
    return Bot_RunJumpSolveEx(self,a,b,speedRank,jumpRank,-1,1,1,plan);
}

/* Running off a ledge into water below: the engine quarters the vertical
   speed at the surface, so the landing costs nothing. From the launch node
   the body keeps running to the lip, falls, and must be in water before it
   can touch any floor. */
static int RunJump_Dive(SithThing *self,const BotNode *a,const BotNode *b,flex_t speed,flex_t thrust,flex_t lip)
{
    rdVector3 delta=Bot_Sub(b->pos,a->pos);
    flex_t length=Bot_Horizontal(delta),radius=self->moveSize;
    rdVector3 direction={delta.x/length,delta.y/length,0};
    const int unsafe=SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY;
    const flex_t dt=0.02f;
    const flex_t control=Bot_Max(dt,bot.frameDt>0 && bot.frameDt<=0.10f ? bot.frameDt : 1.0f/30.0f);
    const flex_t decay=1.0f-dt*self->physicsParams.airDrag;
    /* The sphere is clear of the corner a little past the last foothold. */
    flex_t along=lip+radius+0.04f,push=0,next=0,vz=0;
    rdVector3 pos=a->pos; pos.x+=along*direction.x; pos.y+=along*direction.y;
    SithSector *sector=Bot_SectorAt(&pos,a->sector);
    rdVector3 swept=pos; flex_t top=pos.z;
    for (int i=0;i*dt<3.0f;i++) {
        if (i*dt+0.5f*dt>=next) { push=thrust; next+=control; }
        push*=0.3f; speed=speed*decay+push*dt; vz=vz*decay-bot.world->gravity*dt;
        along+=speed*dt;
        pos.x=a->pos.x+along*direction.x; pos.y=a->pos.y+along*direction.y; pos.z+=vz*dt;
        if (i%2!=1) continue;
        if (!Bot_WaterClear(sector,swept,pos,radius)) return 0;
        swept=pos; sector=Bot_SectorAt(&pos,sector);
        if (!Bot_SectorSafe(sector) || (sector->flags&unsafe)) return 0;
        if (!(sector->flags&SITH_SECTOR_UNDERWATER)) continue;
        rdVector3 deeper=pos; deeper.z-=0.2f;
        return top-pos.z>=0.8f && Bot_WaterClear(sector,pos,deeper,radius) &&
               Bot_Distance(pos,b->pos)<=2.5f && Bot_WaterClear(sector,pos,b->pos,radius);
    }
    return 0;
}

static int Bot_RunDiveSolve(SithThing *self,const BotNode *a,BotNode *b,int speedRank,int sped,BotRunJump *plan)
{
    if (!self || !(self->moveSize>=0.02f && self->moveSize<=0.25f) || !(bot.world->gravity>0) ||
        !(self->physicsParams.airDrag>=0 && self->physicsParams.airDrag<10) || !(self->actorParams.maxThrust>0) ||
        !Bot_SectorSafe(a->sector) || !Bot_SectorSafe(b->sector) ||
        (a->sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY))) return 0;
    rdVector3 delta=Bot_Sub(b->pos,a->pos);
    flex_t distance=Bot_Horizontal(delta);
    if (!(distance>=0.3f && distance<=3.6f) || delta.z>-0.9f || delta.z<-9.0f) return 0;
    rdVector3 direction={delta.x/distance,delta.y/distance,0};
    /* Level floor from the node to the lip, and the run-up behind the node. */
    rdVector3 pos=a->pos,floor; SithSector *sector=a->sector,*support=NULL; flex_t lip=0;
    for (;;) {
        rdVector3 ahead=pos; ahead.x+=0.04f*direction.x; ahead.y+=0.04f*direction.y;
        if (!Bot_Clear(NULL,sector,pos,ahead,self->moveSize,1)) { runJumpDropped[2]++; return 0; }
        pos=ahead; lip+=0.04f; sector=Bot_SectorAt(&pos,sector);
        if (!Bot_SectorSafe(sector) || (sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY))) return 0;
        if (!Bot_Floor(pos,sector,BOT_FOOT_HEIGHT+0.05f,&floor,&support)) break;
        if (fabsf(floor.z-a->pos.z)>0.05f || lip>0.9f || lip>=distance) { runJumpDropped[2]++; return 0; }
    }
    flex_t room=0;
    for (flex_t length=0.30f;length<=3.3f;length+=0.15f) { if (!RunJump_Runway(a,direction,length)) break; room=length; }
    if (room<=0) { runJumpDropped[2]++; return 0; }
    /* Slowest first: a walk, a run, a strafing run. Force Speed changes all
       three, so each state of it is solved on its own. */
    for (int pace=0;pace<3;pace++) {
        flex_t thrust=(self->actorParams.maxThrust+(sped ? RunJump_Boost(speedRank) : 0))*(pace==2 ? BOT_DIAGONAL_GAIN : 1.0f);
        flex_t ground=pace ? thrust : 0.5f*thrust;
        flex_t runway=Bot_Min(room,0.85f*2.0f*ground/RunJump_Drag(self)),speed,sprint;
        RunJump_Sprint(self,ground,runway+lip,&speed,&sprint);
        if (!RunJump_Dive(self,a,b,speed,thrust,lip) || !RunJump_Dive(self,a,b,0.92f*speed,thrust,lip) ||
            !RunJump_Dive(self,a,b,1.06f*speed,thrust,lip)) continue;
        plan->speed=speed; plan->hold=0; plan->runway=runway; plan->sprint=sprint; plan->seconds=0;
        plan->boost=pace==2; plan->sped=sped; plan->force=0; plan->dive=1; plan->walk=pace==0;
        return 1;
    }
    runJumpDropped[3]++;
    return 0;
}

static int Bot_RunJumpRank(SithThing *self,int bin)
{ return bot.forceEnabled ? (int)Bot_Clamp(sithInventory_GetInventory(self,bin),0,4) : 0; }

/* A plan is solved for one speed. With Force Speed already running only a
   plan solved with it fits; without it, an instant non-Force-Jump (force=0)
   plan is preferred over a charged Force-Jump (force=1) plan whenever Force
   Speed is ready (or free), and within the same force tier the zero-mana plan
   is preferred. */
static BotRunJump *Bot_RunJumpPlan(SithThing *self,int from,int to)
{
    int active=self->actorParams.extraSpeed>0.01f;
    int speedRank=Bot_RunJumpRank(self,SITHBIN_F_SPEED);
    int speedReady=!active && speedRank>0 &&
        sithInventory_GetInventory(self,SITHBIN_FORCEMANA)>=Bot_ForceCost(self,SITHBIN_F_SPEED)+5.0f;
    BotRunJump *found=NULL;
    for (int i=0;i<nav.runCount;i++) {
        BotRunJump *plan=&nav.runEdges[i];
        if (plan->from!=from || plan->to!=to || (active && !plan->sped && !plan->surf)) continue;
        if (!found) { found=plan; continue; }
        if (!active) {
            int planSpeedOk=!plan->sped || (speedReady && speedRank==plan->speedRank);
            int foundSpeedOk=!found->sped || (speedReady && speedRank==found->speedRank);
            if (found->force && !plan->force && planSpeedOk) { found=plan; continue; }
            if (!found->force && plan->force && foundSpeedOk) continue;
            if (found->sped && !plan->sped) { found=plan; continue; }
            if (!found->sped && plan->sped && !foundSpeedOk && planSpeedOk) { found=plan; continue; }
        }
    }
    return found;
}

/* Planner gate: the powers the plan was solved with, and the mana for them. */
static int Bot_RunJumpUsable(SithThing *self,int from,int to)
{
    BotRunJump *plan=Bot_RunJumpPlan(self,from,to);
    if (!plan || !BT_ON(RUN_JUMP) || plan->failedUntil>bot.now) return 0;
    flex_t dropDz=(from>=0 && from<bot.nNodes && to>=0 && to<bot.nNodes)
        ? (bot.nodes[from].pos.z-bot.nodes[to].pos.z) : 0.0f;
    flex_t minHp=(!plan->force && !plan->sped && dropDz<=1.25f) ? 20.0f : (dropDz>1.60f ? 55.0f : 40.0f);
    if (self->actorParams.health<minHp) return 0;
    if (plan->sped && Bot_RunJumpRank(self,SITHBIN_F_SPEED)!=plan->speedRank) return 0;
    if (plan->force && Bot_RunJumpRank(self,SITHBIN_F_JUMP)<plan->jumpRank) return 0;
    flex_t need=(plan->force ? Bot_ForceCost(self,SITHBIN_F_JUMP) : 0)+
                (plan->sped && self->actorParams.extraSpeed<=0.01f ? Bot_ForceCost(self,SITHBIN_F_SPEED) : 0);
    return need<=0 || sithInventory_GetInventory(self,SITHBIN_FORCEMANA)>=need+5.0f;
}

/* Out of the water with a Force Jump: the stock script also fires from the
   water surface, and its 2.5 + hold clears banks the surface hop (0.7 up,
   0.6 across) cannot. Launch from the surface above a wet node, drifting
   toward the bank; slow, nominal and fast drifts must all find the foothold. */
/* Where water exits were turned down: no wall met, no room to swim up to
   it, no hold that fits the rank, flight blocked or no foothold. */
static int runSurfDropped[6];

/* Swimming along the surface from rest, as measured in a live match: 0.30
   units and 0.43 units a second after 1.1 seconds. Force Speed adds thrust. */
static void RunJump_Swim(SithThing *self,flex_t length,flex_t *speed,flex_t *seconds)
{
    flex_t drag=Bot_Max(0.2f,4.4f*self->physicsParams.airDrag),top=0.52f*(self->actorParams.maxThrust+self->actorParams.extraSpeed)/drag,low=0,high=8.0f;
    for (int i=0;i<24;i++) {
        flex_t mid=0.5f*(low+high);
        if (top*(mid-(1.0f-expf(-drag*mid))/drag)<length) low=mid; else high=mid;
    }
    *seconds=high; *speed=top*(1.0f-expf(-drag*high));
}

/* A bank is a wall. The swimmer comes at it along the surface and jumps a
   little short of it, so that the body is above the lip by the time it gets
   there and its swimming speed carries it over. */
static int Bot_RunSurfSolve(SithThing *self,const BotNode *a,BotNode *b,rdVector3 surface,int jumpRank,BotRunJump *plan)
{
    if (!self || !(self->moveSize>=0.02f && self->moveSize<=0.25f) || !(bot.world->gravity>0) ||
        !(self->physicsParams.airDrag>=0 && self->physicsParams.airDrag<10) || !(self->actorParams.maxThrust>0) ||
        !Bot_SectorSafe(b->sector) || (b->sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY))) return 0;
    rdVector3 delta=Bot_Sub(b->pos,surface);
    flex_t distance=Bot_Horizontal(delta),radius=self->moveSize,thrust=self->actorParams.maxThrust;
    if (distance<0.10f) return 0;
    rdVector3 direction={delta.x/distance,delta.y/distance,0};
    rdVector3 wall=surface; flex_t pushed=0;
    for (;pushed<distance;pushed+=0.04f) {
        rdVector3 next=wall; next.x+=0.04f*direction.x; next.y+=0.04f*direction.y;
        SithSector *in=Bot_SectorAt(&next,a->sector);
        if (!in || !(in->flags&SITH_SECTOR_UNDERWATER) || !Bot_WaterClear(a->sector,wall,next,radius)) break;
        wall=next;
    }
    if (pushed>=distance) { runSurfDropped[0]++; return 0; }
    /* The key goes down as the swim starts and comes up at the launch
       point, so the jump is as strong as the swim is long: timed to 1.33 s at
       rank four, the rank's full jump below that. Slow and fast swims,
       weak and strong jumps must all find the foothold. */
    const flex_t runway=0.30f;
    flex_t full=2.5f+Bot_Min(0.35f*jumpRank,1.35f),weak=jumpRank>=4 ? 3.72f : full;
    int stage=1;
    for (int k=0;k<3;k++) {
        flex_t back=0.22f+0.08f*k;
        rdVector3 launch={wall.x-back*direction.x,wall.y-back*direction.y,wall.z};
        rdVector3 start={launch.x-runway*direction.x,launch.y-runway*direction.y,wall.z};
        SithSector *in=Bot_SectorAt(&start,a->sector);
        if (!in || !(in->flags&SITH_SECTOR_UNDERWATER) || !Bot_SectorSafe(in) || !Bot_WaterClear(in,start,wall,radius)) continue;
        if (stage<2) stage=2;
        SithSector *from=Bot_SectorAt(&launch,a->sector);
        if (!from || !(from->flags&SITH_SECTOR_UNDERWATER)) continue;
        BotNode leap={.pos=launch,.sector=from};
        runJumpSurf=1;
        int clear=RunJump_Sweep(self,&leap,b,0.36f,weak,thrust) && RunJump_Sweep(self,&leap,b,0.60f,weak,thrust) &&
                  RunJump_Sweep(self,&leap,b,0.36f,full,thrust) && RunJump_Sweep(self,&leap,b,0.60f,full,thrust);
        runJumpSurf=0;
        if (!clear) continue;
        plan->speed=0.45f; plan->hold=full-2.5f; plan->runway=runway; plan->seconds=0;
        plan->sprint=jumpRank>=4 ? 1.33f : 0.35f*jumpRank+0.10f; /* how long the key is to stay down */
        plan->force=1; plan->surf=1; plan->launch=launch;
        return 1;
    }
    runSurfDropped[stage]++;
    return 0;
}

static void Bot_RunSurfBuild(SithThing *self,int i,int jumpRank)
{
    static flex_t distance[BOT_NODES]; static int parent[BOT_NODES];
    BotNode *a=&bot.nodes[i]; rdVector3 surface;
    if (jumpRank<1 || nav.runCount>=BOT_RUNJUMPS || a->nEdges>=BOT_EDGES || nav.liftForNode[i] ||
        !Bot_SectorSafe(a->sector) || !Bot_WaterSurface(a,self->moveSize,&surface)) return;
    int best[3]={-1,-1,-1},ready=0; flex_t near[3]={1e20f,1e20f,1e20f},worth[3]={0,0,0};
    for (int j=0;j<bot.nNodes;j++) {
        BotNode *b=&bot.nodes[j];
        if ((b->sector->flags&SITH_SECTOR_UNDERWATER) || nav.liftForNode[j]) continue;
        rdVector3 d=Bot_Sub(b->pos,surface);
        flex_t horizontal=Bot_Horizontal(d);
        if (horizontal<0.10f || horizontal>1.2f || d.z<0.25f || d.z>1.3f) continue;
        int linked=0;
        for (int e=0;e<a->nEdges;e++) if (a->edges[e].to==j) linked=1;
        if (linked) continue;
        if (!ready) { Bot_PathDistances(self,i,distance,parent); ready=1; }
        /* A bank with no other way to it from here is the best reason of all. */
        if (distance[j]<1e19f && distance[j]<3.0f*horizontal+4.0f) { runJumpDropped[0]++; continue; }
        for (int k=0;k<3;k++) if (horizontal<near[k]) {
            for (int m=2;m>k;m--) { best[m]=best[m-1]; near[m]=near[m-1]; worth[m]=worth[m-1]; }
            best[k]=j; near[k]=horizontal; worth[k]=distance[j]<1e19f ? distance[j]-horizontal : -1.0f; break;
        }
    }
    for (int k=0;k<3 && best[k]>=0;k++) {
        BotRunJump plan={0};
        if (!Bot_RunSurfSolve(self,a,&bot.nodes[best[k]],surface,jumpRank,&plan)) { runJumpDropped[3]++; continue; }
        plan.from=i; plan.to=best[k]; plan.jumpRank=jumpRank;
        nav.runEdges[nav.runCount++]=plan;
        Bot_AddEdge(i,best[k],BOT_ROUTE_RUNJUMP);
        fprintf(stderr,"BOT_RUNJUMP name=%s event=edge from=%d to=%d at=%.2f,%.2f,%.2f land=%.2f,%.2f,%.2f distance=%.2f rise=%.2f "
            "hold=%.2f flight=%.2f saved=%.1f surface=1\n",bot.name,i,best[k],(double)surface.x,(double)surface.y,(double)surface.z,
            (double)bot.nodes[best[k]].pos.x,(double)bot.nodes[best[k]].pos.y,(double)bot.nodes[best[k]].pos.z,
            (double)near[k],(double)(bot.nodes[best[k]].pos.z-surface.z),(double)plan.hold,(double)plan.seconds,(double)worth[k]);
        return;
    }
}

/* After the ordinary graph: spread candidate collection and solving across
   ticks with a deterministic per-frame work budget so dense maps (e.g. m5)
   never stall a single frame and trigger host timeout ejections. */
static void Bot_RunJumpBuildStep(SithThing *self)
{
    static flex_t distance[BOT_NODES]; static int parent[BOT_NODES];
    static SithWorld *rjWorld;
    static int rjNode=-1, rjOrder, rjAdded, rjDives, rjBest[6], rjPool[8];
    static flex_t rjSaved[6], rjPoolSaved[8];
    static unsigned char rjHighVal[BOT_NODES];
    static SithWorld *rjHighWorld;
    static int rjHighNodes;
    if (!bot.graphDone || !self || nav.runCursor>=bot.nNodes || nav.runCount>=BOT_RUNJUMPS ||
        (self->flags&SITH_TF_DEAD) || self->actorParams.health<=0) return;
    if (rjWorld!=bot.world || (nav.runCursor==0 && rjNode!=0)) { rjWorld=bot.world; rjNode=-1; }
    if (rjHighWorld!=bot.world || rjHighNodes!=bot.nNodes || (nav.runCursor==0 && rjNode<0)) {
        rjHighWorld=bot.world; rjHighNodes=bot.nNodes;
        memset(rjHighVal,0,sizeof(rjHighVal));
        int hvIdx[64], hvCount=0, nThings=Bot_ThingCount();
        if (bot.world && bot.world->aThings) {
            for (int k=0;k<bot.nNodes && hvCount<64;k++) {
                int itIdx=bot.nodes[k].item;
                if (itIdx<0 || itIdx>=nThings) continue;
                SithThing *it=&bot.world->aThings[itIdx];
                if (it->type!=SITH_THING_ITEM || (it->flags&SITH_TF_DESTROYED)) continue;
                if (Bot_IsHighValueRespawn(Bot_PickupType(it))) {
                    rjHighVal[k]=1;
                    hvIdx[hvCount++]=k;
                }
            }
            for (int k=0;k<bot.nNodes;k++) {
                if (rjHighVal[k] || !bot.nodes[k].sector) continue;
                for (int h=0;h<hvCount;h++) {
                    BotNode *hn=&bot.nodes[hvIdx[h]];
                    rdVector3 hd=Bot_Sub(hn->pos,bot.nodes[k].pos);
                    if (fabsf(hd.z)>0.20f || Bot_Horizontal(hd)>0.85f) continue;
                    int drop=0;
                    if (Bot_WalkableSpan(&bot.nodes[k],hn,&drop,0.001f) && !drop) {
                        rjHighVal[k]=1;
                        break;
                    }
                }
            }
        }
    }
    int speedRank=Bot_RunJumpRank(self,SITHBIN_F_SPEED), jumpRank=Bot_RunJumpRank(self,SITHBIN_F_JUMP);
    int i=nav.runCursor;
    BotNode *a=&bot.nodes[i];
    if (rjNode!=i) {
        if (a->sector->flags&SITH_SECTOR_UNDERWATER) {
            Bot_RunSurfBuild(self,i,jumpRank);
            nav.runCursor++;
            goto done;
        }
        if (nav.liftForNode[i] || !Bot_SectorSafe(a->sector)) {
            nav.runCursor++;
            goto done;
        }
        flex_t near[8];
        int topCand[24]; flex_t topSaved[24];
        for (int k=0;k<6;k++) { rjBest[k]=-1; rjSaved[k]=-1; }
        for (int k=0;k<8;k++) { rjPool[k]=-1; near[k]=1e20f; rjPoolSaved[k]=0; }
        for (int k=0;k<24;k++) { topCand[k]=-1; topSaved[k]=-1.0f; }
        Bot_PathDistances(self,i,distance,parent);
        for (int j=0;j<bot.nNodes;j++) {
            BotNode *b=&bot.nodes[j];
            if (j==i || nav.liftForNode[j]) continue;
            int wet=(b->sector->flags&SITH_SECTOR_UNDERWATER)!=0;
            rdVector3 d=Bot_Sub(b->pos,a->pos);
            flex_t horizontal=Bot_Horizontal(d);
            flex_t minHoriz=(jumpRank==0 && speedRank==0) ? 0.45f : 0.75f;
            if (wet ? (horizontal<0.3f || horizontal>3.6f || d.z>-0.9f || d.z<-9.0f)
                    : (horizontal<minHoriz || horizontal>4.6f || d.z>1.2f || d.z<-1.85f)) continue;
            if (!wet && jumpRank==0 && speedRank==0 &&
                (d.z>0.52f || horizontal>2.6f+Bot_Max(0.0f,-d.z)*0.85f)) continue;
            if (distance[j]>=1e19f && b->item<0 && b->nEdges<=0) continue;
            int pathWets=0;
            if (!wet && distance[j]<1e19f) {
                for (int cur=j,steps=0;cur>=0 && cur!=i && steps<BOT_PATH;cur=parent[cur],steps++) {
                    if (bot.nodes[cur].sector && (bot.nodes[cur].sector->flags&SITH_SECTOR_UNDERWATER)) {
                        pathWets=1; break;
                    }
                }
            }
            int highVal=!wet && rjHighVal[j];
            int elevatedNF=!wet && jumpRank==0 && speedRank==0 && !Main_bMotsCompat &&
                a->pos.z>0.30f && b->pos.z>0.30f;
            flex_t minDetour=wet ? (3.0f*horizontal+4.0f) :
                pathWets ? (1.5f*horizontal+1.2f) :
                elevatedNF ? (1.4f*horizontal+1.0f) :
                highVal ? (1.65f*horizontal+1.4f) : (2.2f*horizontal+2.5f);
            if (distance[j]<minDetour) { runJumpDropped[0]++; continue; }
            flex_t saving=(distance[j]<1e19f ? distance[j]-horizontal : (24.0f-horizontal))+(pathWets ? 4.0f : 0.0f);
            if (!wet) {
                if (highVal) saving+=4.5f;
                if (d.z>=0.25f || (b->pos.z>=a->pos.z-0.08f && distance[j]>=3.0f*horizontal))
                    saving+=1.5f;
            }
            if (wet) {
                for (int k=0;k<8;k++) if (horizontal<near[k]) {
                    for (int m=7;m>k;m--) { rjPool[m]=rjPool[m-1]; near[m]=near[m-1]; rjPoolSaved[m]=rjPoolSaved[m-1]; }
                    rjPool[k]=j; near[k]=horizontal; rjPoolSaved[k]=saving; break;
                }
                continue;
            }
            if (saving<=topSaved[23]) continue;
            for (int k=0;k<24;k++) if (saving>topSaved[k]) {
                for (int m=23;m>k;m--) { topCand[m]=topCand[m-1]; topSaved[m]=topSaved[m-1]; }
                topCand[k]=j; topSaved[k]=saving; break;
            }
        }
        /* Stage B: run midpoint gap checks strictly in descending saving order
           so high-value alcoves and high-ground vaults are never starved by
           raw node-array order. */
        int bestCount=0;
        for (int c=0;c<24 && topCand[c]>=0 && bestCount<6;c++) {
            int j=topCand[c];
            BotNode *b=&bot.nodes[j];
            rdVector3 middle=Bot_Mix(a->pos,b->pos,0.5f),floor; SithSector *support=NULL;
            middle.z=Bot_Max(a->pos.z,b->pos.z);
            SithSector *over=Bot_SectorAt(&middle,a->sector);
            if (!over) continue;
            if (distance[j]<1e19f && b->pos.z-a->pos.z<=BOT_STEP_UP &&
                Bot_Floor(middle,over,BOT_FOOT_HEIGHT+0.45f,&floor,&support) &&
                !(support->flags&SITH_SECTOR_UNDERWATER) &&
                fabsf(floor.z-a->pos.z)<=0.22f && fabsf(floor.z-b->pos.z)<=0.22f) continue;
            rjBest[bestCount]=j;
            rjSaved[bestCount]=topSaved[c];
            bestCount++;
        }
        int anyCand=0;
        for (int k=0;k<6;k++) if (rjBest[k]>=0) anyCand=1;
        for (int k=0;k<8;k++) if (rjPool[k]>=0) anyCand=1;
        if (!anyCand) { nav.runCursor++; goto done; }
        rjNode=i; rjOrder=0; rjAdded=0; rjDives=0;
        return; /* Solve candidates on subsequent ticks within per-frame budget. */
    }
    /* Solve at most 2 candidates per tick so frame time stays well under 25ms. */
    int solved=0;
    while (rjOrder<14 && rjAdded<2 && nav.runCount<BOT_RUNJUMPS && solved<2) {
        int order=rjOrder++;
        int j=order<6 ? rjBest[order] : rjPool[order-6];
        flex_t worth=order<6 ? rjSaved[order] : rjPoolSaved[order-6];
        if (j<0 || (order>=6 && rjDives)) continue;
        solved++;
        BotRunJump plan={0};
        BotRunJump other={0}; int both=0;
        if (bot.nodes[j].sector->flags&SITH_SECTOR_UNDERWATER) {
            int plain=Bot_RunDiveSolve(self,a,&bot.nodes[j],speedRank,0,&plan);
            int fast=speedRank>0 && Bot_RunDiveSolve(self,a,&bot.nodes[j],speedRank,1,plain ? &other : &plan);
            if (!plain && !fast) continue;
            both=plain && fast;
        } else {
            if (!Bot_RunJumpSolve(self,a,&bot.nodes[j],speedRank,jumpRank,&plan)) continue;
            if (speedRank>0 && nav.runCount+1<BOT_RUNJUMPS) {
                if (!plan.sped) {
                    if (Bot_RunJumpSolveEx(self,a,&bot.nodes[j],speedRank,jumpRank,1,1,1,&other)) both=1;
                } else if (!plan.force && jumpRank>0) {
                    if (Bot_RunJumpSolveEx(self,a,&bot.nodes[j],speedRank,jumpRank,0,0,1,&other)) both=1;
                }
            }
        }
        plan.from=i; plan.to=j; plan.speedRank=speedRank; plan.jumpRank=jumpRank;
        if (a->nEdges>=BOT_EDGES || nav.runCount+both>=BOT_RUNJUMPS) continue;
        nav.runEdges[nav.runCount++]=plan;
        if (both) { other.from=i; other.to=j; other.speedRank=speedRank; other.jumpRank=jumpRank; nav.runEdges[nav.runCount++]=other; }
        Bot_AddEdge(i,j,BOT_ROUTE_RUNJUMP); rjAdded++; rjDives+=plan.dive;
        if ((!plan.force && !plan.dive && !plan.surf) || (both && !other.force && !other.dive && !other.surf)) {
            for (int ei=0;ei<a->nEdges;ei++) {
                if (a->edges[ei].to==j && a->edges[ei].drop==BOT_ROUTE_RUNJUMP) {
                    a->edges[ei].cost=Bot_Distance(a->pos,bot.nodes[j].pos)+0.35f;
                    break;
                }
            }
        }
        rdVector3 gap=Bot_Sub(bot.nodes[j].pos,a->pos);
        fprintf(stderr,"BOT_RUNJUMP name=%s event=edge from=%d to=%d at=%.2f,%.2f,%.2f land=%.2f,%.2f,%.2f distance=%.2f rise=%.2f "
            "speed=%.2f force_speed=%d strafe=%d force_jump=%d hold=%.2f runway=%.2f sprint=%.2f flight=%.2f saved=%.1f dive=%d walk=%d speed_states=%d\n",
            bot.name,i,j,(double)a->pos.x,(double)a->pos.y,(double)a->pos.z,
            (double)bot.nodes[j].pos.x,(double)bot.nodes[j].pos.y,(double)bot.nodes[j].pos.z,
            (double)Bot_Horizontal(gap),(double)gap.z,(double)plan.speed,plan.sped,plan.boost,plan.force,
            (double)plan.hold,(double)plan.runway,(double)plan.sprint,(double)plan.seconds,(double)worth,plan.dive,plan.walk,1+both);
    }
    if (rjOrder>=14 || rjAdded>=2 || nav.runCount>=BOT_RUNJUMPS) {
        rjNode=-1;
        nav.runCursor++;
    }
done:
    if (nav.runCursor>=bot.nNodes) {
        fprintf(stderr,"BOT_RUNJUMP name=%s event=ready edges=%d speed_rank=%d jump_rank=%d short_detour=%d no_launch=%d no_runway=%d blocked=%d\n",
            bot.name,nav.runCount,speedRank,jumpRank,runJumpDropped[0],runJumpDropped[1],runJumpDropped[2],runJumpDropped[3]);
        memset(runJumpDropped,0,sizeof(runJumpDropped));
        fflush(stderr);
    }
}

/* Set the edge aside: briefly when the moment was wrong, for a minute after
   a miss, for the map when the run-up itself cannot be walked. */
static void RunJump_Fail(SithThing *self,BotRunJump *plan,const char *why,flex_t seconds)
{
    flex_t cooldown=seconds;
    if (!plan->force && !plan->dive && !plan->surf && !nav.runUpgradedForce) {
        Bot_RecordRegJumpFail(plan->from,plan->to);
        if (seconds<900.0f && plan->from>=0 && plan->from<bot.nNodes &&
            plan->to>=0 && plan->to<bot.nNodes &&
            Bot_PlanUpgradedRunForceJump(self,plan,&bot.nodes[plan->from],&bot.nodes[plan->to],NULL))
            cooldown=Bot_Min(seconds,1.5f);
    } else if (nav.runUpgradedForce) {
        Bot_ClearRegJumpFail(plan->from,plan->to);
        cooldown=Bot_Max(seconds,600.0f);
    }
    plan->failedUntil=bot.now+cooldown;
    if (bot.forceBin==SITHBIN_F_JUMP) bot.forceUntil=bot.now;
    fprintf(stderr,"BOT_RUNJUMP name=%s t=%.2f event=fail why=%s from=%d to=%d phase=%d pos=%.2f,%.2f,%.2f health=%.0f\n",
        bot.name,(double)bot.now,why,plan->from,plan->to,nav.runPhase,
        (double)self->position.x,(double)self->position.y,(double)self->position.z,(double)self->actorParams.health);
    nav.runPhase=0; nav.runFrom=nav.runTo=nav.runActive=nav.runSalvage=nav.runHeld=0;
    nav.runUpgradedForce=0;
    bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
}

/* Accept broad-ledge overshoot landings up to 1.45u away when standing safely
   at the destination's level with an unbroken walkable path back to b. */
static int RunJump_LandedOk(SithThing *self,const BotRunJump *plan,BotNode *b,flex_t miss,flex_t dz,int dead,int wet)
{
    if (plan->dive) return !dead && wet;
    if (dead || wet || fabsf(dz)>0.25f) return 0;
    if (miss<=0.9f) return 1;
    if (miss<=1.45f && self && self->sector && b && b->sector) {
        BotNode land={.pos=self->position,.sector=self->sector};
        int drop=0;
        if (Bot_WalkableSpan(&land,b,&drop,0.001f) && !drop) return 1;
    }
    return 0;
}

/* The route follower may move on to the next leg before the feet touch.
   Every flight is followed to its end here, for the log and for the edge's
   record: a landing anywhere but the foothold sets the edge aside. */
static void Bot_RunJumpWatch(SithThing *self)
{
    if ((nav.runPhase || nav.runHeld) && bot.now-nav.runSeen>0.6f) {
        if (nav.runHeld && bot.forceBin==SITHBIN_F_JUMP) bot.forceUntil=bot.now;
        nav.runPhase=nav.runHeld=nav.runActive=0;
        if (!nav.runFlight) nav.runUpgradedForce=0;
    }
    /* Force Speed lasts 5 + 2.5 a rank from the moment it comes up. */
    if (self->actorParams.extraSpeed<=0.01f) nav.runSpedAt=0;
    else if (nav.runSpedAt<=0) nav.runSpedAt=bot.now;
    if (nav.runFlight<1 || nav.runFlight>nav.runCount) { nav.runFlight=0; return; }
    BotRunJump *plan=&nav.runEdges[nav.runFlight-1];
    BotNode *b=&bot.nodes[plan->to];
    int dead=(self->flags&SITH_TF_DEAD)!=0 || self->actorParams.health<=0;
    int wet=(self->sector->flags&SITH_SECTOR_UNDERWATER)!=0;
    if (!dead && !wet && !(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE))) return;
    flex_t miss=Bot_Horizontal(Bot_Sub(b->pos,self->position)),dz=self->position.z-b->pos.z;
    int ok=RunJump_LandedOk(self,plan,b,miss,dz,dead,wet);
    fprintf(stderr,"BOT_RUNJUMP name=%s t=%.2f event=land from=%d to=%d ok=%d miss=%.2f dz=%.2f lost=%.0f health=%.0f dead=%d wet=%d\n",
        bot.name,(double)bot.now,plan->from,plan->to,ok,(double)miss,(double)dz,
        (double)(nav.runHealth-self->actorParams.health),(double)self->actorParams.health,dead,wet);
    if (ok) {
        Bot_ClearRegJumpFail(plan->from,plan->to);
    } else {
        flex_t cooldown=60.0f;
        if (!plan->force && !plan->dive && !plan->surf && !nav.runUpgradedForce) {
            Bot_RecordRegJumpFail(plan->from,plan->to);
            if (plan->from>=0 && plan->from<bot.nNodes &&
                plan->to>=0 && plan->to<bot.nNodes &&
                Bot_PlanUpgradedRunForceJump(self,plan,&bot.nodes[plan->from],&bot.nodes[plan->to],NULL))
                cooldown=1.5f;
        } else if (nav.runUpgradedForce) {
            Bot_ClearRegJumpFail(plan->from,plan->to);
            cooldown=600.0f;
        }
        plan->failedUntil=bot.now+cooldown;
    }
    nav.runFlight=0; nav.runLogged=0; nav.runUpgradedForce=0;
}

static void RunJump_Fail(SithThing *self,BotRunJump *plan,const char *why,flex_t seconds);

/* Out of the water: float at the start of a short swim toward the bank,
   face it, then time the Force Jump key and the swim back from one release,
   as on land, so the key comes up a little short of the wall. */
static int RunJump_SurfMove(SithThing *self,BotRunJump *plan,BotNode *a,BotNode *b)
{
    (void)a;
    nav.runSeen=bot.now; nav.waitUntil=bot.now+0.3f;
    bot.routeMode=BOT_ROUTE_RUNJUMP; bot.routeAim=1; bot.moveRun=bot.moveBoost=0;
    if (bot.nextPlan<bot.now+1.0f) bot.nextPlan=bot.now+1.0f;
    if (nav.runPhase==0) { nav.runPhase=1; nav.runUntil=bot.now+12.0f; nav.runAir=nav.runHeld=0; }
    if (bot.now>nav.runUntil) { RunJump_Fail(self,plan,"timeout",60.0f); return 1; }
    int wet=(self->sector->flags&SITH_SECTOR_UNDERWATER)!=0;
    int grounded=(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE))!=0;
    int floating=Bot_ActuallyOnWaterSurface(self);
    rdVector3 gap=Bot_Sub(b->pos,plan->launch); gap.z=0;
    flex_t span=Bot_Horizontal(gap);
    if (span<0.01f) { RunJump_Fail(self,plan,"no-line",900.0f); return 1; }
    rdVector3 direction={gap.x/span,gap.y/span,0};
    rdVector3 toBank=Bot_Sub(b->pos,self->position); toBank.z=0;
    flex_t reach=Bot_Horizontal(toBank);
    rdVector3 level={self->position.x+direction.x,self->position.y+direction.y,self->position.z};
    if (nav.runPhase==3 && !wet && !grounded && bot.targetSlot>=0) bot.routeAim=0;
    else Bot_Aim(self,level,0);
    if (nav.runPhase==1) {
        if (!wet) { RunJump_Fail(self,plan,"not-in-water",15.0f); return 1; }
        rdVector3 start={plan->launch.x-plan->runway*direction.x,plan->launch.y-plan->runway*direction.y,plan->launch.z};
        rdVector3 offset=Bot_Sub(start,self->position); offset.z=0;
        if (Bot_Horizontal(offset)>0.07f || !floating) {
            if (floating) start.z=self->position.z;
            if (!Bot_NavDirectMove(self,start,1)) RunJump_Fail(self,plan,"blocked",60.0f);
            return 1;
        }
        if (Bot_Dot(direction,self->orient.lvec)<0.985f || Bot_Horizontal(self->physicsParams.vel)>0.08f ||
            bot.forceBin>=0 || bot.now<bot.nextForce) return 1;
        /* The key stays down for the whole swim. With Force Speed the swim
           is shorter, so it starts later and the hold is the same. */
        flex_t speed,swim; RunJump_Swim(self,plan->runway,&speed,&swim);
        if (!Bot_ForceReady(self,SITHBIN_F_JUMP,Bot_ForceCost(self,SITHBIN_F_JUMP)) ||
            !Bot_RequestForce(self,SITHBIN_F_JUMP,1.40f,-1)) { RunJump_Fail(self,plan,"no-jump",15.0f); return 1; }
        nav.runPhase=2; nav.runHeld=1; nav.runAir=0; nav.runActive=(int)(plan-nav.runEdges)+1;
        nav.runRelease=bot.now; nav.runSwim=bot.now+Bot_Max(0.0f,plan->sprint-swim);
        fprintf(stderr,"BOT_RUNJUMP name=%s t=%.2f event=start from=%d to=%d swim=%.2f boost=%.1f surface=1 pos=%.2f,%.2f,%.2f\n",
            bot.name,(double)bot.now,plan->from,plan->to,(double)swim,(double)self->actorParams.extraSpeed,
            (double)self->position.x,(double)self->position.y,(double)self->position.z);
    }
    if (nav.runPhase==2) {
        if (!wet && !grounded) {
            nav.runPhase=3; nav.runAir=1; nav.runFlight=(int)(plan-nav.runEdges)+1; nav.runHealth=self->actorParams.health;
            fprintf(stderr,"BOT_RUNJUMP name=%s t=%.2f event=launch from=%d to=%d pace=%.2f up=%.2f held=%.2f pos=%.2f,%.2f surface=1\n",
                bot.name,(double)bot.now,plan->from,plan->to,(double)Bot_Dot(self->physicsParams.vel,direction),
                (double)self->physicsParams.vel.z,(double)(bot.now-nav.runRelease),(double)self->position.x,(double)self->position.y);
        } else {
            rdVector3 left=Bot_Sub(plan->launch,self->position); left.z=0;
            flex_t remaining=Bot_Dot(left,direction),pace=Bot_Dot(self->physicsParams.vel,direction);
            if (bot.now>=nav.runSwim) Bot_ThrustAxes(self,direction,0);
            /* At the launch point: let the key up. */
            if (bot.forceBin==SITHBIN_F_JUMP && bot.now-nav.runRelease>=plan->sprint-0.06f && remaining<=0.5f*Bot_Max(pace,0.0f)*bot.frameDt+0.01f)
                bot.forceUntil=bot.now;
            if (bot.now>nav.runRelease+2.2f) { RunJump_Fail(self,plan,"no-takeoff",60.0f); return 1; }
            return 1;
        }
    }
    if (nav.runPhase==3) {
        if (!wet && !grounded) { if (reach>0.03f) Bot_ThrustAxes(self,toBank,0); return 1; }
        if (wet) { RunJump_Fail(self,plan,"fell-back",60.0f); return 1; }
        if (fabsf(self->position.z-b->pos.z)>0.25f || reach>0.9f) { RunJump_Fail(self,plan,"missed",60.0f); return 1; }
        nav.runPhase=4;
    }
    if (reach>0.03f) { bot.moveRun=BT_ON(ALWAYS_RUN); Bot_Move(self,toBank,0); }
    return 1;
}

/* Verify a rolling pre-jump windup step stays on safe level ground at the
   launch ledge's elevation (never stepping off cliffs or into water). */
static int RunJump_SafeStep(SithThing *self,const BotNode *a,rdVector3 dir,flex_t dist)
{
    flex_t hl=Bot_Horizontal(dir);
    if (hl<0.05f) return 0;
    dir.x/=hl; dir.y/=hl; dir.z=0;
    rdVector3 blk;
    if (Bot_NearLethalDropDir(self,self->position,self->sector,dir,dist+0.15f) ||
        Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,dir,dist+0.12f,0,0.30f) ||
        !Bot_SafeDirection(self,dir,0,dist,&blk)) return 0;
    rdVector3 probe={self->position.x+dir.x*dist,self->position.y+dir.y*dist,self->position.z+0.04f}, flr;
    SithSector *fsec=NULL;
    return Bot_Floor(probe,self->sector,BOT_FOOT_HEIGHT+0.25f,&flr,&fsec) &&
           !(fsec && (fsec->flags&SITH_SECTOR_UNDERWATER)) &&
           fabsf(flr.z-a->pos.z)<=0.16f;
}

/* Phases: 0 rolling approach to runway (activating Force Speed / charging max
   Force Jump on the move — ZERO Force-Speed expiry wait, ZERO dead-stop brake);
   1 rolling charge windup + full-speed sprint to lip with exact release;
   2 flight; 4 landed. */
static int Bot_RunJumpMove(SithThing *self,int from,int nodeIndex)
{
    int fresh=(nav.runFrom!=from+1 || nav.runTo!=nodeIndex+1 || bot.now-nav.runSeen>0.6f);
    if (fresh) {
        nav.runFrom=from+1; nav.runTo=nodeIndex+1; nav.runPhase=0; nav.runActive=0; nav.runSalvage=0;
        nav.runUntil=bot.now+7.0f; nav.runAir=nav.runLogged=nav.runHeld=0;
        nav.runUpgradedForce=0;
        nav.runWeaveSide=1;
    }
    BotRunJump *plan=nav.runPhase>0 && nav.runActive>0 && nav.runActive<=nav.runCount ? &nav.runEdges[nav.runActive-1]
                                                                                   : Bot_RunJumpPlan(self,from,nodeIndex);
    if (plan && plan->dive && (self->sector->flags&SITH_SECTOR_UNDERWATER)) return 0; /* in the water: the swim takes over */
    if (!plan) {
        /* Nothing solved for the speed the bot has right now. */
        if (nav.runHeld && bot.forceBin==SITHBIN_F_JUMP) bot.forceUntil=bot.now;
        nav.runPhase=0; nav.runFrom=nav.runTo=nav.runActive=nav.runSalvage=nav.runHeld=0;
        nav.runUpgradedForce=0;
        bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
        return 1;
    }
    BotNode *a=&bot.nodes[from],*b=&bot.nodes[nodeIndex];
    BotNode lipLaunch;
    if (plan->hasLaunch && !plan->surf) {
        lipLaunch=*a;
        lipLaunch.pos=plan->launch;
        SithSector *lsec=Bot_SectorAt(&lipLaunch.pos,a->sector);
        if (lsec) lipLaunch.sector=lsec;
        a=&lipLaunch;
    }
    if (plan->surf) return RunJump_SurfMove(self,plan,a,b);
    rdVector3 delta=Bot_Sub(b->pos,a->pos);
    flex_t distance=Bot_Horizontal(delta);
    rdVector3 direction={delta.x/distance,delta.y/distance,0};
    rdVector3 runDir=Bot_Horizontal(plan->runDir)>0.5f ? plan->runDir : direction;
    rdVector3 perp={-runDir.y,runDir.x,0};
    if (fresh && plan->boost) {
        /* Choose diagonal ±45° boost side by wider lateral wall & ledge
           clearance along the runway (never by node-ID parity `from & 1`). */
        flex_t r=(self->moveSize>=0.02f && self->moveSize<=0.25f) ? self->moveSize : 0.065f;
        flex_t sideScore[2]={0.0f, 0.0f};
        static const flex_t probeD[3]={0.10f, 0.22f, 0.38f};
        static const flex_t alongF[2]={0.0f, -0.5f};
        for (int si=0;si<2;si++) {
            flex_t s=si ? 1.0f : -1.0f;
            for (int ai=0;ai<2;ai++) {
                rdVector3 base={a->pos.x+alongF[ai]*plan->runway*runDir.x,
                                a->pos.y+alongF[ai]*plan->runway*runDir.y, a->pos.z};
                SithSector *bsec=Bot_SectorAt(&base,a->sector);
                if (!Bot_SectorSafe(bsec)) continue;
                for (int pi=0;pi<3;pi++) {
                    rdVector3 to={base.x+s*probeD[pi]*perp.x, base.y+s*probeD[pi]*perp.y, base.z};
                    if (!Bot_Clear(self,bsec,base,to,r,1)) break;
                    SithSector *tsec=Bot_SectorAt(&to,bsec);
                    rdVector3 flr; SithSector *fsec=NULL;
                    if (!Bot_SectorSafe(tsec) || (tsec->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST)) ||
                        !Bot_Floor((rdVector3){to.x,to.y,to.z+0.04f},tsec,BOT_FOOT_HEIGHT+0.26f,&flr,&fsec) ||
                        fabsf(flr.z-a->pos.z)>0.20f) break;
                    sideScore[si]+=probeD[pi];
                }
            }
        }
        nav.runWeaveSide=(sideScore[1]>=sideScore[0]) ? 1 : -1;
    }
    nav.runSeen=bot.now; nav.waitUntil=bot.now+0.3f;
    bot.routeMode=BOT_ROUTE_RUNJUMP; bot.routeAim=1; bot.moveRun=bot.moveBoost=0;
    if (bot.nextPlan<bot.now+1.0f) bot.nextPlan=bot.now+1.0f;
    if ((self->sector->flags&SITH_SECTOR_UNDERWATER) || bot.now>nav.runUntil) { RunJump_Fail(self,plan,"timeout",60.0f); return 1; }
    int grounded=(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE))!=0;
    flex_t turn=plan->boost ? ((nav.runWeaveSide>=0) ? BOT_DIAGONAL_ANGLE : -BOT_DIAGONAL_ANGLE) : 0;
    rdVector3 look={runDir.x*cosf(turn)-runDir.y*sinf(turn),runDir.x*sinf(turn)+runDir.y*cosf(turn),0};
    rdVector3 lookAt={self->position.x+look.x,self->position.y+look.y,self->position.z};
    rdVector3 airLook={direction.x*cosf(turn)-direction.y*sinf(turn),direction.x*sinf(turn)+direction.y*cosf(turn),0};
    rdVector3 airLookAt={self->position.x+airLook.x,self->position.y+airLook.y,self->position.z};
    flex_t extra=plan->sped ? RunJump_Boost(plan->speedRank) : 0;
    int jumpRank=Bot_RunJumpRank(self,SITHBIN_F_JUMP);
    flex_t maxDur=Bot_Clamp(0.35f*(flex_t)jumpRank,0.35f,1.40f);
    flex_t safeMinHold=Bot_SafeForceJumpMinHold();
    int useForce=plan->force;
    flex_t targetHold=plan->force ? Bot_Clamp(plan->hold,Bot_Max(0.18f,safeMinHold),maxDur) : 0.0f;
    if (!plan->force && !plan->dive && !plan->surf) {
        if (nav.runUpgradedForce) {
            useForce=1;
            targetHold=nav.runHeld ? Bot_Clamp(nav.runRelease-bot.forceStart,safeMinHold,maxDur) : safeMinHold;
            if (!nav.runHeld) {
                flex_t uHold=0;
                if (Bot_PlanUpgradedRunForceJump(self,plan,a,b,&uHold)) targetHold=uHold;
            }
        } else if (nav.runPhase==0 && Bot_RegJumpFailCount(from,nodeIndex)>=2) {
            flex_t uHold=0;
            if (Bot_PlanUpgradedRunForceJump(self,plan,a,b,&uHold)) {
                nav.runUpgradedForce=1;
                useForce=1;
                targetHold=uHold;
                fprintf(stderr,"BOT_JUMP name=%s t=%.2f event=force-upgrade from=%d to=%d fails=%d hold=%.2f runjump=1\n",
                    bot.name,(double)bot.now,from,nodeIndex,Bot_RegJumpFailCount(from,nodeIndex),(double)targetHold);
                fflush(stderr);
            }
        }
    }
    int isMaxHold=useForce && targetHold>=Bot_Min(maxDur,1.35f)-0.03f;
    if (isMaxHold) targetHold=Bot_Min(maxDur,Bot_Max(targetHold,1.38f));
    if (nav.runPhase==0 && nav.runHeld && bot.forceBin!=SITHBIN_F_JUMP) nav.runHeld=0;

    if (nav.runPhase==0) {
        if (!grounded) return 1;
        /* The leg may have been planned from the nearest node, not from where
           the bot stands: the run-up must be level ground it can walk. */
        BotNode actual={.pos=self->position,.sector=self->sector}; int drop=0;
        if (Bot_Horizontal(Bot_Sub(a->pos,self->position))>0.05f
                ? (!Bot_WalkableSpan(&actual,a,&drop,0.001f) || (drop && self->position.z-a->pos.z>0.40f))
                : fabsf(self->position.z-a->pos.z)>0.08f) {
            RunJump_Fail(self,plan,"not-at-launch",15.0f); return 1;
        }
        /* Bring up Force Speed immediately on the move if needed — NEVER wait
           for active Force Speed to expire! */
        int speedOk=1;
        if (plan->sped) {
            if (self->actorParams.extraSpeed<=0.01f) {
                speedOk=0;
                if (bot.forceBin<0 && bot.now>=bot.nextForce) {
                    flex_t cost=Bot_ForceCost(self,SITHBIN_F_SPEED)+(useForce ? Bot_ForceCost(self,SITHBIN_F_JUMP) : 0);
                    if (!Bot_ForceReady(self,SITHBIN_F_SPEED,cost) || !Bot_RequestForce(self,SITHBIN_F_SPEED,0.10f,-1)) {
                        RunJump_Fail(self,plan,"no-speed",15.0f); return 1;
                    }
                }
            } else if (fabsf(self->actorParams.extraSpeed-extra)>0.05f) {
                RunJump_Fail(self,plan,"speed-rank",60.0f); return 1;
            }
        } else if (self->actorParams.extraSpeed>0.01f) {
            speedOk=0; /* next tick Bot_RunJumpPlan swaps to the sped=1 plan */
        }
        /* For max-charge Force Jumps, begin holding Force Jump right away
           while running into the runway so zero time is wasted standing still! */
        if (isMaxHold && speedOk && !nav.runHeld && bot.forceBin<0 && bot.now>=bot.nextForce) {
            if (!Bot_ForceReady(self,SITHBIN_F_JUMP,Bot_ForceCost(self,SITHBIN_F_JUMP))) {
                RunJump_Fail(self,plan,"no-mana",15.0f); return 1;
            }
            if (Bot_RequestForce(self,SITHBIN_F_JUMP,1.40f,-1)) {
                nav.runHeld=1; nav.runActive=(int)(plan-nav.runEdges)+1;
            }
        }
        if (isMaxHold && nav.runHeld && bot.forceBin==SITHBIN_F_JUMP)
            bot.forceUntil=bot.now+0.25f;

        rdVector3 start=a->pos; start.x-=plan->runway*runDir.x; start.y-=plan->runway*runDir.y;
        rdVector3 toStart=Bot_Sub(start,self->position); toStart.z=0;
        flex_t distToStart=Bot_Horizontal(toStart);
        rdVector3 rel=Bot_Sub(self->position,a->pos); rel.z=0;
        flex_t along=Bot_Dot(rel,runDir);
        flex_t lat=Bot_Horizontal((rdVector3){rel.x-along*runDir.x,rel.y-along*runDir.y,0});
        flex_t paceNow=Bot_Dot(self->physicsParams.vel,runDir);
        /* Require full runway behind the lip (scaled cleanly for short 0.15u
           runways so the sprint always reaches full plan->speed at takeoff!). */
        flex_t startTol=Bot_Min(0.08f,0.28f*plan->runway);
        flex_t rollFrac=(plan->runway<0.25f) ? 0.80f : 0.55f;
        int fullRunway=(along<=-0.92f*plan->runway && along>=-(plan->runway+0.42f) && lat<=0.12f);
        int rollingFast=(!plan->walk && paceNow>=0.72f*plan->speed &&
                         along<=-rollFrac*plan->runway && along>=-plan->runway && lat<=0.10f) ||
                        (!useForce && !plan->walk && !plan->dive && speedOk &&
                         paceNow>=0.85f*plan->speed && along<=-0.08f &&
                         along>=-(plan->runway+0.45f) && lat<=0.12f);
        int inZone=(distToStart<=startTol && along<=-0.85f*plan->runway) || fullRunway || rollingFast;
        if (!inZone) {
            start.z=self->position.z;
            Bot_Aim(self,start,0);
            if (!Bot_NavDirectMove(self,start,0)) { RunJump_Fail(self,plan,"runway-blocked",900.0f); return 1; }
            if (!plan->walk && distToStart>0.65f && Bot_RunAllowed(self,toStart,0))
                bot.keys[INPUT_FUNC_FAST]=1;
            return 1;
        }
        Bot_Aim(self,lookAt,0);
        if (!speedOk) return 1;
        if ((!nav.runHeld && (bot.forceBin>=0 || (useForce && bot.now<bot.nextForce))) ||
            Bot_Dot(look,self->orient.lvec)<0.90f || (plan->walk && paceNow>plan->speed*1.08f)) {
            if (distToStart>0.06f) Bot_NavDirectMove(self,start,0);
            return 1;
        }
        if (useForce && !nav.runHeld && !Bot_ForceReady(self,SITHBIN_F_JUMP,Bot_ForceCost(self,SITHBIN_F_JUMP))) {
            RunJump_Fail(self,plan,"no-mana",15.0f); return 1;
        }
        /* Rolling transition straight into Phase 1 — ZERO dead-stop brake! */
        nav.runPhase=1; nav.runAir=0; nav.runActive=(int)(plan-nav.runEdges)+1;
        flex_t remaining=Bot_Max(0.10f,-along);
        flex_t sprintEst=plan->sprint*Bot_Clamp(remaining/Bot_Max(plan->runway,0.15f),0.65f,1.65f);
        if (paceNow>0.25f)
            sprintEst*=Bot_Clamp(1.0f-0.28f*(paceNow/Bot_Max(plan->speed,0.5f)),0.60f,1.0f);
        if (isMaxHold) {
            if (!nav.runHeld) {
                if (!Bot_RequestForce(self,SITHBIN_F_JUMP,1.40f,-1)) { RunJump_Fail(self,plan,"no-jump",15.0f); return 1; }
                nav.runHeld=1;
            }
            bot.forceUntil=bot.now+0.25f;
            nav.runRelease=bot.forceStart+targetHold;
        } else {
            nav.runRelease=bot.now+Bot_Max(targetHold,sprintEst)+bot.frameDt;
        }
        fprintf(stderr,"BOT_RUNJUMP name=%s t=%.2f event=start from=%d to=%d runway=%.2f speed=%.2f hold=%.2f sprint=%.2f boost=%.1f\n",
            bot.name,(double)bot.now,from,nodeIndex,(double)plan->runway,(double)plan->speed,(double)(useForce ? targetHold : plan->hold),
            (double)plan->sprint,(double)self->actorParams.extraSpeed);
    }
    if (nav.runPhase==1) {
        Bot_Aim(self,lookAt,0);
        if (!plan->sped && self->actorParams.extraSpeed>0.01f && grounded && !nav.runHeld) {
            nav.runPhase=0; nav.runActive=0;
            return 1;
        }
        if (!plan->sped && (plan->dive || !useForce || nav.runHeld)) bot.nextForce=Bot_Max(bot.nextForce,bot.now+0.25f);
        if (!grounded && !plan->dive && self->physicsParams.vel.z<1.2f &&
            (useForce ? (!nav.runHeld || bot.now-bot.forceStart<Bot_Max(0.165f,targetHold-0.14f))
                      : (bot.now<nav.runRelease-0.12f))) {
            RunJump_Fail(self,plan,"knocked-off",15.0f); return 1;
        }
        if (!grounded) { nav.runPhase=2; nav.runAir=1; nav.runHeld=0; }
        else {
            rdVector3 rel=Bot_Sub(self->position,a->pos); rel.z=0;
            flex_t along=Bot_Dot(rel,runDir);
            flex_t remaining=-along;
            rdVector3 latVec={rel.x-along*runDir.x,rel.y-along*runDir.y,0};
            flex_t latDot=Bot_Dot(latVec,perp);
            flex_t paceNow=Bot_Dot(self->physicsParams.vel,runDir);
            flex_t dt=Bot_Clamp(bot.frameDt,0.008f,0.06f);
            rdVector3 start=a->pos; start.x-=plan->runway*runDir.x; start.y-=plan->runway*runDir.y;

            /* Begin Force Jump hold timed dynamically to arrival at the lip. */
            if (useForce && !nav.runHeld) {
                flex_t eta=remaining>0.04f ? remaining/Bot_Max(0.5f*(Bot_Max(paceNow,0.0f)+plan->speed),0.6f) : 0.0f;
                if (isMaxHold || bot.now>=nav.runRelease-targetHold-0.5f*dt || eta<=targetHold+dt) {
                    flex_t reqHold=isMaxHold ? 1.40f : Bot_Clamp(targetHold,safeMinHold,1.40f);
                    if (!Bot_RequestForce(self,SITHBIN_F_JUMP,reqHold,-1)) { RunJump_Fail(self,plan,"no-jump",15.0f); return 1; }
                    nav.runHeld=1;
                    nav.runRelease=bot.forceStart+targetHold;
                }
            }

            flex_t held=(useForce && nav.runHeld) ? (bot.now-bot.forceStart) : 0.0f;
            flex_t remHold=useForce
                ? (nav.runHeld ? Bot_Max(0.0f,targetHold-held) : Bot_Max(0.0f,nav.runRelease-bot.now))
                : 0.0f;
            flex_t effDist=Bot_Clamp(remaining,plan->runway,plan->runway+0.60f);
            flex_t sprintNeed=plan->sprint+(effDist-plan->runway)/Bot_Max(0.85f*plan->speed,0.8f);
            if (paceNow>0.25f)
                sprintNeed*=Bot_Clamp(1.0f-0.25f*(paceNow/Bot_Max(plan->speed,0.5f)),0.65f,1.0f);
            else if (paceNow<-0.05f)
                sprintNeed+=(-paceNow)/Bot_Max(RunJump_Drag(self)*2.0f,4.0f)+0.06f;

            /* Manage Force Jump release at the exact lip with full speed! */
            if (useForce && nav.runHeld && bot.forceBin==SITHBIN_F_JUMP) {
                flex_t minRel=Bot_Max(0.18f,safeMinHold-0.015f);
                if (isMaxHold) {
                    int readyRelease=held>=targetHold-0.015f && held>=minRel &&
                        ((remaining<=Bot_Max(paceNow,0.5f)*dt+0.045f && paceNow>=plan->speed*0.85f) ||
                         remaining<=0.02f ||
                         (remaining<=0.10f && paceNow>=plan->speed*0.97f) ||
                         held>=targetHold+0.80f);
                    if (readyRelease) {
                        bot.forceUntil=bot.now;
                        nav.runRelease=bot.now;
                    } else {
                        bot.forceUntil=bot.now+0.25f;
                    }
                } else {
                    if (held>=targetHold-0.03f && held>=minRel &&
                        remaining<=Bot_Max(paceNow,0.4f)*dt+0.025f && paceNow>=plan->speed*0.85f) {
                        bot.forceUntil=bot.now;
                        nav.runRelease=bot.now;
                    } else {
                        bot.forceUntil=nav.runRelease;
                    }
                }
            }

            /* Rolling windup while charging vs final full-speed sprint to lip:
               - Stay strictly behind -plan->runway and tight on centerline (|lat|<=0.10)
                 so we NEVER start the final sprint short of runway or moving backward!
               - Keep smooth continuous motion (ZERO standstill freeze!). */
            if (useForce && remHold>sprintNeed+0.04f) {
                rdVector3 windDir={0,0,0};
                int wantRunWind=0;
                if (remaining<0.96f*plan->runway) {
                    /* Drifted too close to lip: step back onto full runway start! */
                    rdVector3 toSt=Bot_Sub(start,self->position); toSt.z=0;
                    if (Bot_Horizontal(toSt)>0.03f) windDir=toSt;
                } else if (remHold<=sprintNeed+0.26f) {
                    /* Final pre-sprint alignment: roll smoothly onto start centerline
                       with slight forward bias so paceNow >= 0 when sprint triggers! */
                    rdVector3 lead={start.x-latVec.x*0.5f+runDir.x*0.04f,
                                    start.y-latVec.y*0.5f+runDir.y*0.04f,0};
                    rdVector3 toLead=Bot_Sub(lead,self->position); toLead.z=0;
                    if (Bot_Horizontal(toLead)>0.04f && RunJump_SafeStep(self,a,toLead,0.16f)) {
                        windDir=toLead;
                    } else if (remaining>plan->runway+0.06f) {
                        windDir=runDir;
                    }
                } else {
                    /* Early charge windup: extend straight runway behind start if open,
                       else weave smoothly along safe +-perp within +-0.09u of start! */
                    rdVector3 backDir={-runDir.x,-runDir.y,0};
                    if (remHold>sprintNeed+0.42f && remaining<plan->runway+0.35f &&
                        RunJump_SafeStep(self,a,backDir,0.24f)) {
                        windDir=backDir;
                    } else {
                        if (latDot*(flex_t)nav.runWeaveSide>=0.09f) nav.runWeaveSide=-nav.runWeaveSide;
                        rdVector3 w1={perp.x*(flex_t)nav.runWeaveSide,perp.y*(flex_t)nav.runWeaveSide,0};
                        rdVector3 w2={-w1.x,-w1.y,0};
                        if (RunJump_SafeStep(self,a,w1,0.20f)) windDir=w1;
                        else if (RunJump_SafeStep(self,a,w2,0.20f)) { nav.runWeaveSide=-nav.runWeaveSide; windDir=w2; }
                        else {
                            rdVector3 toSt=Bot_Sub(start,self->position); toSt.z=0;
                            if (Bot_Horizontal(toSt)>0.04f && RunJump_SafeStep(self,a,toSt,0.14f)) windDir=toSt;
                        }
                    }
                }
                if (Bot_Horizontal(windDir)>0.04f) {
                    Bot_ThrustAxes(self,windDir,0);
                    bot.keys[INPUT_FUNC_FAST]=wantRunWind;
                }
            } else if (isMaxHold && remHold>0.08f && remaining<0.14f) {
                /* Do not run off the cliff before charge finishes; step back onto start. */
                rdVector3 toSt=Bot_Sub(start,self->position); toSt.z=0;
                if (Bot_Horizontal(toSt)>0.04f) {
                    Bot_ThrustAxes(self,toSt,0);
                    bot.keys[INPUT_FUNC_FAST]=0;
                }
            } else {
                rdVector3 desired={runDir.x-1.6f*latVec.x,runDir.y-1.6f*latVec.y,0};
                Bot_ThrustAxes(self,desired,plan->boost);
                int wantFast=!plan->walk && (isMaxHold || plan->dive || paceNow<plan->speed*1.04f);
                bot.keys[INPUT_FUNC_FAST]=wantFast;
            }
            {
                flex_t lipThresh=0.055f;
                if (!useForce && !plan->dive &&
                    (remaining<=Bot_Max(paceNow,0.35f)*(1.8f*dt)+lipThresh ||
                     (bot.now>=nav.runRelease && (remaining<=0.10f || paceNow>=0.85f*plan->speed)))) {
                    bot.keys[INPUT_FUNC_JUMP]=1;
                }
            }
            flex_t maxDeadline=isMaxHold ? (bot.forceStart+3.2f) : (nav.runRelease+(plan->dive ? 0.8f : 0.35f));
            if (bot.now>maxDeadline) { RunJump_Fail(self,plan,"no-takeoff",60.0f); return 1; }
            return 1;
        }
    }
    if (nav.runPhase==2) {
        if (!grounded) {
            if (!nav.runLogged) {
                nav.runLogged=1; nav.runFlight=(int)(plan-nav.runEdges)+1; nav.runHealth=self->actorParams.health;
                flex_t pace=Bot_Dot(self->physicsParams.vel,direction);
                fprintf(stderr,"BOT_RUNJUMP name=%s t=%.2f event=launch from=%d to=%d pace=%.2f wanted=%.2f up=%.2f pos=%.2f,%.2f late=%.2f\n",
                    bot.name,(double)bot.now,from,nodeIndex,(double)pace,(double)plan->speed,
                    (double)self->physicsParams.vel.z,(double)self->position.x,(double)self->position.y,(double)(bot.now-nav.runRelease));
                /* jump_margin: gripped, blocked or knocked during the run-up,
                   the held Force Jump still goes off when its key is let go.
                   Far too slow to reach, come back down where it took off
                   instead of drifting off the edge toward the far side. */
                nav.runSalvage=BT_ON(JUMP_MARGIN) && !plan->dive && pace<0.7f*plan->speed;
            }
            if (nav.runSalvage) {
                Bot_Aim(self,airLookAt,0);
                rdVector3 back=Bot_Sub(a->pos,self->position); back.z=0;
                if (Bot_Horizontal(back)>0.04f) Bot_ThrustAxes(self,back,0);
                return 1;
            }
            if (bot.targetSlot>=0) {
                bot.routeAim=0;
            } else {
                Bot_Aim(self,airLookAt,0);
            }
            Bot_ThrustAxes(self,direction,plan->boost); return 1;
        }
        Bot_Aim(self,airLookAt,0);
        nav.runLogged=0;
        if (nav.runSalvage) { nav.runSalvage=0; RunJump_Fail(self,plan,"slow-launch",15.0f); return 1; }
        flex_t landMiss=Bot_Horizontal(Bot_Sub(b->pos,self->position)), landDz=self->position.z-b->pos.z;
        if (!RunJump_LandedOk(self,plan,b,landMiss,landDz,0,0)) { RunJump_Fail(self,plan,"missed",60.0f); return 1; }
        nav.runPhase=4; nav.runUpgradedForce=0;
    }
    /* Landed: an ordinary walk to the node. */
    rdVector3 toNode=Bot_Sub(b->pos,self->position);
    if (Bot_Horizontal(toNode)>0.03f) { bot.moveRun=BT_ON(ALWAYS_RUN); Bot_Move(self,toNode,0); }
    return 1;
}
