/* Copyright (c) 2026 Coda Lilitari. SPDX-License-Identifier: MIT */
#include "Primitives/rdMatrix.h"

static int Bot_CombatJumpRecoilGun(int weapon)
{
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) return Bot_IsExplosiveWeapon(weapon);
#endif
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) return 0;
#endif
    return weapon==SITHBIN_CONCUSSION_RIFLE || weapon==SITHBIN_RAIL_DETONATOR;
}

/* Both heavy guns kick the shooter 80 force units back along the body.
   A dodge is a hop in place: fire there when the landing, pushed back by
   the kick, still has floor (or a wall stops the push). */
static int Bot_RecoilLandingSafe(SithThing *self)
{
    if (!nav.dodgeHop || !nav.dodgeSector) return 0;
    flex_t h=Bot_Horizontal(self->orient.lvec);
    if (h<0.01f) return 1;
    rdVector3 back=nav.dodgeFrom, floor;
    back.x-=self->orient.lvec.x/h*0.70f; back.y-=self->orient.lvec.y/h*0.70f;
    SithSector *sector;
    if (!Bot_Clear(self,nav.dodgeSector,nav.dodgeFrom,back,self->moveSize,1)) return 1;
    back.z+=0.02f;
    return Bot_Floor(back,nav.dodgeSector,0.43f+0.30f,&floor,&sector) &&
        !(sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_FALLDEATH));
}
/* Check whether firing a recoil heavy gun (Conc primary / Rail) is safe:
   will not abort a narrow-gap run-jump before 70% of its span, and the
   backward recoil vector (~0.70 units along -orient.lvec) stays over safe
   dry floor without crossing off a ledge into a >1.5u drop or FALLDEATH. */
static int Bot_AirRecoilSafe(SithThing *self)
{
    if (!self || !self->sector || (self->sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_FALLDEATH))) return 0;
    if (nav.runPhase==2 && nav.runActive>0 && nav.runActive<=nav.runCount) {
        const BotRunJump *plan=&nav.runEdges[nav.runActive-1];
        if (!plan->dive && plan->from>=0 && plan->from<bot.nNodes && plan->to>=0 && plan->to<bot.nNodes) {
            rdVector3 span=Bot_Sub(bot.nodes[plan->to].pos,bot.nodes[plan->from].pos);
            flex_t total=Bot_Horizontal(span);
            if (total>0.1f) {
                rdVector3 prog=Bot_Sub(self->position,bot.nodes[plan->from].pos);
                flex_t along=(prog.x*span.x+prog.y*span.y)/total;
                if (along<0.70f*total) return 0;
            }
        }
    }
    if (nav.jumpUntil>bot.now && nav.jumpFrom>0 && nav.jumpFrom<=bot.nNodes &&
        nav.jumpTo>0 && nav.jumpTo<=bot.nNodes) {
        rdVector3 span=Bot_Sub(bot.nodes[nav.jumpTo-1].pos,bot.nodes[nav.jumpFrom-1].pos);
        flex_t total=Bot_Horizontal(span);
        if (total>0.4f) {
            rdVector3 prog=Bot_Sub(self->position,bot.nodes[nav.jumpFrom-1].pos);
            flex_t along=(prog.x*span.x+prog.y*span.y)/total;
            if (along<0.70f*total) {
                rdVector3 under=self->position, ufloor; SithSector *usec=NULL;
                under.z+=0.05f;
                if (!Bot_Floor(under,self->sector,1.50f,&ufloor,&usec) ||
                    (usec->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_FALLDEATH)) ||
                    self->position.z-ufloor.z>1.50f) return 0;
            }
        }
    }
    /* Verify safe dry floor directly beneath self (never kick off while already
       airborne over a FALLDEATH shaft or lethal dry drop; allow Force-Jump
       apexes up to 2.65u during active kite/splash-hop tricks so apex Conc/Rail
       shots fire cleanly, while still avoiding recoil knockback into water!). */
    int activeTrick=(bot.now<bot.kiteAirUntil || bot.now<bot.splashHopUntil);
    flex_t maxSafeDrop=activeTrick ? 2.65f : 1.75f;
    flex_t probeDepth=maxSafeDrop+0.15f;
    rdVector3 under=self->position, ufloor; SithSector *usec=NULL;
    under.z+=0.05f;
    if (!Bot_Floor(under,self->sector,probeDepth,&ufloor,&usec) ||
        (usec->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_FALLDEATH)) ||
        self->position.z-ufloor.z>maxSafeDrop) return 0;
    flex_t h=Bot_Horizontal(self->orient.lvec);
    if (h>=0.01f) {
        flex_t bx=-self->orient.lvec.x/h, by=-self->orient.lvec.y/h;
        static const flex_t steps[]={0.24f,0.48f,0.70f};
        rdVector3 prev=self->position;
        SithSector *prevSec=self->sector;
        for (unsigned i=0;i<sizeof(steps)/sizeof(steps[0]);i++) {
            rdVector3 probe={self->position.x+bx*steps[i],self->position.y+by*steps[i],self->position.z};
            /* A solid wall stops the recoil kick before reaching probe; prev
               already passed the safe-floor check. */
            if (!Bot_Clear(self,prevSec,prev,probe,self->moveSize,1)) break;
            SithSector *psec=Bot_SectorAt(&probe,prevSec);
            if (psec && (psec->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_FALLDEATH))) return 0;
            rdVector3 fp=probe, floor; SithSector *sector=NULL;
            fp.z+=0.05f;
            if (!Bot_Floor(fp,psec ? psec : prevSec,probeDepth,&floor,&sector) ||
                (sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_FALLDEATH)) ||
                self->position.z-floor.z>maxSafeDrop) return 0;
            prev=probe; prevSec=sector;
        }
    }
    return 1;
}

static int Bot_HeavyGrounded(SithThing *self,int weapon)
{
    if (!Bot_CombatJumpRecoilGun(weapon)) return 0;
    if (bot.now<bot.kiteAirUntil && Bot_AirRecoilSafe(self)) return 0;
    if (bot.now<bot.splashHopUntil && Bot_AirRecoilSafe(self)) return 0;
    if (nav.combatJumpUntil>bot.now) {
        if (BT_ON(HEAVY_HOLD) && Bot_RecoilLandingSafe(self)) return 0;
        return !(BT_ON(HEAVY_HOLD) && botMidairFireCommit && Bot_AirRecoilSafe(self));
    }
    if (!self->attach_flags) return !(botMidairFireCommit && Bot_AirRecoilSafe(self));
    /* Even while grounded near a vertical ledge/pit (e.g. Bespin catwalks &
       reactor rim), refuse heavy recoil if backward kick crosses off floor
       into a >1.5u drop or FALLDEATH (Conc alt beam stays free to fire). */
    if (!Bot_AirRecoilSafe(self)) return 1;
    return 0;
}

static int Bot_HasWeapon(SithThing *self, int weapon)
{
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) return Bot_MotsHasWeapon(self,weapon);
#endif
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) return Bot_SbxHasWeapon(self,weapon);
#endif
    if (!sithInventory_IsInventoryAvailable(self,weapon) || sithInventory_GetInventory(self,weapon)<=0) return 0;
    switch (weapon) {
        case SITHBIN_BRYARPISTOL: case SITHBIN_STORMTROOPER_RIFLE:
            return sithInventory_GetInventory(self,SITHBIN_ENERGY)>=1;
        case SITHBIN_TUSKEN_PROD: return sithInventory_GetInventory(self,SITHBIN_POWER)>=2;
        case SITHBIN_REPEATER: return sithInventory_GetInventory(self,SITHBIN_POWER)>=1;
        case SITHBIN_CONCUSSION_RIFLE: return sithInventory_GetInventory(self,SITHBIN_POWER)>=8;
        case SITHBIN_RAIL_DETONATOR: return sithInventory_GetInventory(self,SITHBIN_RAILCHARGES)>=1;
        default: return 1;
    }
}
static int Bot_HasHeavierGun(SithThing *self)
{
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) return Bot_MotsHasHeavierGun(self);
#endif
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) return 0;
#endif
    return Bot_HasWeapon(self,SITHBIN_CONCUSSION_RIFLE) ||
           Bot_HasWeapon(self,SITHBIN_RAIL_DETONATOR) ||
           Bot_HasWeapon(self,SITHBIN_TUSKEN_PROD) ||
           Bot_HasWeapon(self,SITHBIN_REPEATER);
}
static int Bot_ProtectedPlayer(SithThing *self, int slot)
{
    SithPlayer *p=&jkPlayer_playerInfos[slot]; SithThing *t=p->pLocalPlayer;
    if (!(p->flags&1) || !p->playerNetId || !t || t==self || t->type!=SITH_THING_PLAYER ||
        (t->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED))) return 0;
    return !Bot_EnemyBase(self,slot) || Bot_IsPeaceful(self,slot);
}
static int Bot_ProtectedNear(SithThing *self, rdVector3 position, flex_t radius)
{
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++)
        if (Bot_ProtectedPlayer(self,(int)i) &&
            Bot_Distance(position,jkPlayer_playerInfos[i].pLocalPlayer->position)<radius) return 1;
    return 0;
}
static int Bot_PeacefulNear(SithThing *self, rdVector3 position, flex_t radius)
{
    if (!bot.fistsPeace) return 0;
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        SithPlayer *p=&jkPlayer_playerInfos[i]; SithThing *t=p->pLocalPlayer;
        if (!(p->flags&1) || !p->playerNetId || !t || t==self || t->type!=SITH_THING_PLAYER ||
            (t->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED))) continue;
        if (Bot_IsPeaceful(self,(int)i) && Bot_Distance(position,t->position)<radius) return 1;
    }
    return 0;
}
static int Bot_SafeLine(SithThing *self, SithThing *target, rdVector3 aim, flex_t spread, flex_t radius)
{
    rdVector3 line=Bot_Sub(aim,self->position); flex_t length=Bot_Len(line);
    if (!target || length<0.01f || !Bot_KineticEnemyAllowed(self,Bot_PlayerSlot(target))) return 0;
    if (!Bot_Clear(self,self->sector,self->position,aim,radius,1)) return 0;
    int ffTeam=(sithNet_MultiModeFlags&MULTIMODEFLAG_TEAMS) && !(sithNet_MultiModeFlags&0x2);
    flex_t maxAlong=ffTeam ? length+0.45f : length+0.2f;
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        if (!Bot_ProtectedPlayer(self,(int)i)) continue;
        SithThing *peer=jkPlayer_playerInfos[i].pLocalPlayer;
        rdVector3 delta=Bot_Sub(peer->position,self->position);
        flex_t along=Bot_Dot(delta,line)/length;
        flex_t width=peer->collideSize+0.12f+along*spread;
        if (along>0 && along<maxAlong &&
            Bot_Dot(delta,delta)-along*along<width*width) return 0;
        if (ffTeam && along>-0.35f && along<maxAlong+0.35f) {
            /* Guard strafing teammates moving across the projectile path during
               flight time (e.g. close melee beside the enemy in 2v2 FF-ON). */
            flex_t tFlight=Bot_Clamp(Bot_Max(along,0.2f)/3.8f,0.06f,0.40f);
            flex_t ts[2]={tFlight*0.5f,tFlight};
            for (int k=0;k<2;k++) {
                rdVector3 pp={peer->position.x+peer->physicsParams.vel.x*ts[k],
                              peer->position.y+peer->physicsParams.vel.y*ts[k],
                              peer->position.z+peer->physicsParams.vel.z*ts[k]};
                rdVector3 pdelta=Bot_Sub(pp,self->position);
                flex_t palong=Bot_Dot(pdelta,line)/length;
                flex_t pwidth=peer->collideSize+0.15f+palong*spread;
                if (palong>0 && palong<maxAlong &&
                    Bot_Dot(pdelta,pdelta)-palong*palong<pwidth*pwidth) return 0;
            }
        }
    }
    return 1;
}
static int Bot_BowSafe(SithThing *self, SithThing *target, rdVector3 aim)
{
    if (!target || Bot_PeacefulNear(self,self->position,8.0f)) return 0;
    if (!Bot_SafeLine(self,target,aim,0.20f,0.03f)) return 0;
    rdVector3 line=Bot_Sub(aim,self->position); flex_t length=Bot_Len(line);
    if (length<0.01f) return 0;
    /* Guard teammates standing just behind or beside target along the bolt/ricochet corridor. */
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        if (!Bot_ProtectedPlayer(self,(int)i)) continue;
        SithThing *peer=jkPlayer_playerInfos[i].pLocalPlayer;
        if (Bot_Distance(peer->position,target->position)<0.45f) return 0;
        rdVector3 delta=Bot_Sub(peer->position,self->position);
        flex_t along=Bot_Dot(delta,line)/length;
        flex_t width=peer->collideSize+0.20f+along*0.16f;
        if (along>0 && along<length+2.0f &&
            Bot_Dot(delta,delta)-along*along<width*width &&
            sithCollision_HasLOS(self,peer,0)) return 0;
    }
    return 1;
}
static int Bot_SafeShot(SithThing *self, SithThing *target, rdVector3 aim, flex_t splash, flex_t spread)
{
    if (splash>0 && (!target || Bot_Distance(self->position,aim)<splash+0.4f ||
        Bot_ProtectedNear(self,target->position,splash+0.3f))) return 0;
    return Bot_SafeLine(self,target,aim,spread,0.015f);
}

/* OpenJKDF2 names actor flag 0x2000 SITH_AF_BLEEDS (types_enums.h:1409);
   stock weap_saber.cog uses SetActorFlags/ClearActorFlags(player, 0x2000) for
   lightsaber autoblock (checked in jkSaber.c:266 & sithWeapon.c:725, and
   network-synced in sithDSSThing.c:164,274,906,1093). */
#define BOT_AF_SABER_AUTOBLOCK 0x2000u

typedef struct BotGunShot {
    rdVector3 aim;
    flex_t blast, radius, flight, muzzleRight;
    SithThing *beam;
    int floorAim, surfaceSplash, antiSaberRim;
} BotGunShot;

#ifdef JKBOT_MOTS_ACTIVE
static BotGunShot Bot_MotsPlanGunShot(SithThing *self, SithThing *target, int weapon);
static BotGunShot Bot_MotsChooseGunShot(SithThing *self, SithThing *target, int weapon);
static int Bot_MotsFireWeapon(SithThing *self, SithThing *target, int weapon,
                              const BotGunShot *shot, flex_t error, flex_t distance);
#endif

static rdVector3 Bot_PredictedPosition(const SithThing *thing, flex_t flight);
static flex_t Bot_SaberBlockConeDot(const SithThing *target, rdVector3 hitPoint);

/* Check whether detonating at impact is clear of self and all protected allies. */
static int Bot_SplashPointSafe(SithThing *self, rdVector3 impact, flex_t blast, flex_t radius, flex_t flight, flex_t muzzleRight)
{
    rdVector3 line=Bot_Sub(impact,self->position);
    flex_t length=Bot_Len(line), horizontal=Bot_Horizontal(line);
    flex_t selfBuf=0.14f+Bot_Min(0.14f,Bot_Horizontal(self->physicsParams.vel)*0.08f);
    if (length<=blast+self->collideSize+radius+selfBuf || horizontal<0.001f) return 0;
    if (!Bot_Clear(self,self->sector,self->position,impact,radius,1)) return 0;
    rdVector3 end=impact;
    end.x+=muzzleRight*line.y/horizontal;
    end.y-=muzzleRight*line.x/horizontal;
    rdVector3 muzzle=Bot_Mix(self->position,impact,0.15f/length);
    muzzle.x+=end.x-impact.x; muzzle.y+=end.y-impact.y;
    SithSector *mSec=Bot_SectorAt(&muzzle,self->sector);
    if (!mSec || !Bot_Clear(self,self->sector,self->position,muzzle,radius,1) ||
        !Bot_Clear(self,mSec,muzzle,end,radius,1)) return 0;
    if (Main_bMotsCompat) {
        flex_t safeLen=Bot_Min(length,blast+self->collideSize+radius+selfBuf);
        rdVector3 bSafe=Bot_Mix(self->position,impact,safeLen/length);
        rdVector3 mSafe=Bot_Mix(muzzle,end,Bot_Max(0.0f,(safeLen-0.15f)/length));
        if (!Bot_Clear(self,self->sector,self->position,bSafe,radius,0) ||
            !Bot_Clear(self,mSec,muzzle,mSafe,radius,0)) return 0;
    }
    for (int slot=-1;slot<(int)jkPlayer_maxPlayers && slot<JKPLAYER_NUM_INFOS;slot++) {
        if (slot>=0 && !Bot_ProtectedPlayer(self,slot)) continue;
        SithThing *p=slot<0 ? self : jkPlayer_playerInfos[slot].pLocalPlayer;
        flex_t margin=slot<0 ? selfBuf : 0.14f;
        flex_t limit=blast+p->collideSize+radius+margin;
        rdVector3 pPred=Bot_PredictedPosition(p,Bot_Max(flight,0.08f));
        if (Bot_Distance(p->position,impact)<=limit || Bot_Distance(pPred,impact)<=limit ||
            Bot_Distance(p->position,end)<=limit || Bot_Distance(pPred,end)<=limit) return 0;
    }
    return 1;
}

/* Probe 8 horizontal directions (+-X, +-Y, diagonals) + +Z ceiling around center
   up to 0.68*blast to find the nearest solid wall/pillar/doorway/ceiling surface
   visible from self and safe for self/allies to detonate splash against. */
static int Bot_FindSurfaceSplash(SithThing *self, rdVector3 center, SithSector *centerSec,
                                 flex_t blast, flex_t radius, flex_t flight, flex_t muzzleRight,
                                 rdVector3 *outImpact, flex_t *outDist)
{
    if (!self || !self->sector || !centerSec || !(blast>0.05f)) return 0;
    static const flex_t dirs[9][3]={
        {1,0,0},{-1,0,0},{0,1,0},{0,-1,0},
        {0.7071f,0.7071f,0},{-0.7071f,0.7071f,0},{0.7071f,-0.7071f,0},{-0.7071f,-0.7071f,0},
        {0,0,1}
    };
    flex_t maxProbe=blast*0.68f, bestDist=1e9f;
    int found=0;
    rdVector3 bestPt={0,0,0};
    for (int i=0;i<9;i++) {
        rdVector3 dir={dirs[i][0],dirs[i][1],dirs[i][2]};
        sithCollision_SearchForCollisions(centerSec,NULL,&center,&dir,maxProbe,0.0f,RAYCAST_200|RAYCAST_2000);
        SithCollision *hit;
        flex_t hitDist=-1.0f;
        rdVector3 hitNorm={0,0,0};
        while ((hit=sithCollision_PopStack())!=NULL) {
            if ((hit->type&SITHCOLLISION_WORLD) ||
                ((hit->type&SITHCOLLISION_THING) && Bot_StaticFixture(hit->pThingCollided))) {
                hitDist=hit->distance;
                hitNorm=hit->hitNorm;
                break;
            }
        }
        sithCollision_DecreaseStackLevel();
        if (hitDist<=0.0f || hitDist>maxProbe || hitDist>=bestDist) continue;
        rdVector3 impact={
            center.x+dir.x*hitDist+hitNorm.x*(radius+0.012f),
            center.y+dir.y*hitDist+hitNorm.y*(radius+0.012f),
            center.z+dir.z*hitDist+hitNorm.z*(radius+0.012f)
        };
        if (!Bot_SplashPointSafe(self,impact,blast,radius,flight,muzzleRight)) continue;
        bestDist=hitDist; bestPt=impact; found=1;
    }
    if (found) {
        if (outImpact) *outImpact=bestPt;
        if (outDist) *outDist=bestDist;
    }
    return found;
}

static rdVector3 Bot_PredictedPosition(const SithThing *thing, flex_t flight)
{
    rdVector3 p=thing->position;
    p.x+=thing->physicsParams.vel.x*flight;
    p.y+=thing->physicsParams.vel.y*flight;
    if (!thing->attach_flags && !(thing->sector && (thing->sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_NOGRAVITY)))) {
        flex_t g=(bot.world && bot.world->gravity>0.0f && isfinite(bot.world->gravity)) ? bot.world->gravity : 4.0f;
        flex_t dz=Bot_Clamp(thing->physicsParams.vel.z*flight-0.5f*g*flight*flight,-1.25f,0.90f);
        p.z+=dz;
        if (thing->sector && dz<0.0f) {
            rdVector3 probe={p.x,p.y,thing->position.z+0.05f}, floor;
            SithSector *fsec=NULL;
            flex_t depth=-dz+BOT_FOOT_HEIGHT+0.25f;
            if (!Bot_Floor(probe,thing->sector,depth,&floor,&fsec)) {
                probe=thing->position; probe.z+=0.05f;
                if (Bot_Floor(probe,thing->sector,depth,&floor,&fsec) && p.z<floor.z) p.z=floor.z;
            } else if (p.z<floor.z) {
                p.z=floor.z;
            }
        }
    } else {
        p.z+=Bot_Clamp(thing->physicsParams.vel.z*flight,-0.12f,0.12f);
    }
    return isfinite(p.x) && isfinite(p.y) && isfinite(p.z) ? p : thing->position;
}

static BotGunShot Bot_PlanGunShot(SithThing *self, SithThing *target, int weapon)
{
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) return Bot_MotsPlanGunShot(self,target,weapon);
#endif
    static const char *names[]={"", "", "+bryarbolt", "+stlaser", "", "+crossbowbolt3",
        "+repeaterball", "+raildet", "", "+concbullet", ""};
    BotGunShot shot={.aim=target->position,.radius=0.015f};
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) return shot;
#endif
    if (weapon<2 || weapon>9 || !*names[weapon]) return shot;
    SithThing *projectile=sithTemplate_GetTemplate(names[weapon]);
    int explosive=weapon==SITHBIN_CONCUSSION_RIFLE || weapon==SITHBIN_RAIL_DETONATOR;
    if (explosive) {
        shot.blast=-1; /* Unknown mod template: do not authorize the primary. */
        if (!projectile) return shot;
        SithThing *wall=projectile->weaponParams.pExplosionTemplate;
        SithThing *body=projectile->weaponParams.fleshHitTemplate;
        if (!wall || !body || wall->type!=SITH_THING_EXPLOSION || body->type!=SITH_THING_EXPLOSION ||
            !isfinite(wall->explosionParams.range) || !isfinite(body->explosionParams.range)) return shot;
        shot.blast=Bot_Max(wall->explosionParams.range,body->explosionParams.range);
        if (shot.blast<=0) { shot.blast=-1; return shot; }
        shot.radius=projectile->moveSize;
        shot.muzzleRight=weapon==SITHBIN_CONCUSSION_RIFLE ? 0.0200f : 0.0214f;
    }
    flex_t speed=projectile ? Bot_Len(projectile->physicsParams.vel) : 0;
    if (!(speed>0.1f) || !isfinite(speed) || !(shot.radius>=0) || !isfinite(shot.radius)) {
        if (explosive) shot.blast=-1;
        return shot;
    }
    /* WSRelay publishes synchronized pose and velocity together. Only the
       projectile's future flight needs lead. Bound prediction on direction changes. */
    flex_t horizon=explosive ? 0.65f : 0.35f;
    shot.flight=Bot_Min(horizon,Bot_Distance(self->position,target->position)/speed);
    rdVector3 lead=Bot_PredictedPosition(target,shot.flight);
    if (explosive) {
        shot.flight=Bot_Min(horizon,Bot_Distance(self->position,lead)/speed);
        lead=Bot_PredictedPosition(target,shot.flight);
        if (!Bot_Clear(NULL,target->sector,target->position,lead,target->moveSize,1))
            lead=target->position; /* No prediction through solid terrain. */
    }
    int directClear=Bot_Clear(self,self->sector,self->position,lead,shot.radius,1);
    if (directClear) shot.aim=lead;
    /* Grazing-rim anti-saber aim (sithCollision.c:747 + sithActor.c:441-451):
       against an active 0x2000 saber guard within 3.20u, dead-center hits the
       front pole (dot=1.00 >= fov=0.71 -> 100% reflected), while grazing impact
       parameter b=0.78*R still lands 100% damage at dot=sqrt(1-0.78^2)=0.626 < 0.71
       -> 0% blocked, 0% reflected even head-on! For Repeater at 0.65..1.20u with
       POWER>=3, keep centered lead so triangle alt-fire straddles the rim on 3 sides. */
    if (bot.elite && !explosive && projectile && directClear &&
        (weapon==SITHBIN_REPEATER || weapon==SITHBIN_STORMTROOPER_RIFLE ||
         weapon==SITHBIN_BRYARPISTOL || weapon==SITHBIN_TUSKEN_PROD) &&
        (projectile->weaponParams.flags&SITH_WF_IMPACTSOUND) &&
        (target->actorParams.flags&BOT_AF_SABER_AUTOBLOCK) &&
        !(self->actorParams.flags&SITH_AF_INVISIBLE) &&
        isfinite(target->collideSize) && target->collideSize>0.01f &&
        isfinite(projectile->moveSize) && projectile->moveSize>=0.0f) {
        rdVector3 toLead=Bot_Sub(lead,self->position);
        flex_t distToLead=Bot_Len(toLead);
        flex_t R=target->collideSize+projectile->moveSize;
        int repeaterTriZone=(weapon==SITHBIN_REPEATER && distToLead>=0.65f && distToLead<=1.20f &&
                             sithInventory_GetInventory(self,SITHBIN_POWER)>=3);
        if (!repeaterTriZone && distToLead>R+0.10f && distToLead<=3.20f && R>=0.02f) {
            rdVector3 shotDir={toLead.x/distToLead,toLead.y/distToLead,toLead.z/distToLead};
            flex_t fov=(target->actorParams.fov>0.05f && target->actorParams.fov<=1.0f) ?
                target->actorParams.fov : 0.71f;
            rdVector3 frontPt={target->position.x-shotDir.x*R,
                               target->position.y-shotDir.y*R,
                               target->position.z-shotDir.z*R};
            if (Bot_SaberBlockConeDot(target,frontPt)>=fov-0.02f) {
                rdVector3 uRight={shotDir.y,-shotDir.x,0.0f};
                flex_t rh=Bot_Len(uRight);
                if (rh<0.001f) uRight=(rdVector3){1.0f,0.0f,0.0f};
                else { uRight.x/=rh; uRight.y/=rh; uRight.z=0.0f; }
                rdVector3 uUp={
                    uRight.y*shotDir.z-uRight.z*shotDir.y,
                    uRight.z*shotDir.x-uRight.x*shotDir.z,
                    uRight.x*shotDir.y-uRight.y*shotDir.x
                };
                flex_t uh=Bot_Len(uUp);
                if (uh>0.001f) {
                    uUp.x/=uh; uUp.y/=uh; uUp.z/=uh;
                    rdMatrix34 defAim=target->orient;
                    rdMatrix_PreRotate34(&defAim,&target->actorParams.headPYR);
                    flex_t flankSign=(Bot_Dot(defAim.lvec,uRight)>=0.0f) ? -1.0f : 1.0f;
                    rdVector3 cands[4]={
                        {-uUp.x,-uUp.y,-uUp.z},
                        {uRight.x*flankSign,uRight.y*flankSign,uRight.z*flankSign},
                        {-uRight.x*flankSign,-uRight.y*flankSign,-uRight.z*flankSign},
                        {uUp.x,uUp.y,uUp.z}
                    };
                    flex_t b=0.78f*R;
                    for (int ci=0;ci<4;ci++) {
                        rdVector3 candAim={lead.x+cands[ci].x*b,lead.y+cands[ci].y*b,lead.z+cands[ci].z*b};
                        rdVector3 rVec=Bot_Sub(candAim,self->position);
                        flex_t rLen=Bot_Len(rVec);
                        if (!(rLen>0.05f)) continue;
                        rdVector3 rDir={rVec.x/rLen,rVec.y/rLen,rVec.z/rLen};
                        flex_t proj=Bot_Dot(toLead,rDir);
                        flex_t d2=Bot_Dot(toLead,toLead)-proj*proj;
                        if (d2>=R*R) continue;
                        flex_t tHit=proj-sqrtf(Bot_Max(0.0f,R*R-d2));
                        if (tHit<=0.0f) continue;
                        rdVector3 testPt={
                            target->position.x+(self->position.x+rDir.x*tHit-lead.x),
                            target->position.y+(self->position.y+rDir.y*tHit-lead.y),
                            target->position.z+(self->position.z+rDir.z*tHit-lead.z)
                        };
                        if (Bot_SaberBlockConeDot(target,testPt)<fov-0.03f &&
                            Bot_Clear(self,self->sector,self->position,candAim,shot.radius,1)) {
                            shot.aim=candAim;
                            shot.antiSaberRim=1;
                            break;
                        }
                    }
                }
            }
        }
    }
    if (explosive && shot.blast>0.0f) {
        /* Concussion Rifle (0.80u blast): always prefer floor-aim + pit ring-out +
           landing-spot prediction. Rail Detonator (0.50u blast, 130 direct dmg):
           prefer direct lead hit when directClear & grounded; use floor-aim /
           landing-spot / wall-splash only when !directClear or target airborne! */
        rdVector3 splashRef=lead;
        SithSector *splashSec=target->sector;
        int airLanding=0;
        if (!target->attach_flags && target->physicsParams.vel.z<0.45f && target->sector &&
            !(target->sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_NOGRAVITY))) {
            rdVector3 airProbe=lead, airFloor; SithSector *airSec=NULL;
            airProbe.z=target->position.z+0.04f;
            if (Bot_Floor(airProbe,target->sector,2.2f,&airFloor,&airSec)) {
                flex_t dz=target->position.z-airFloor.z;
                if (dz>0.12f) {
                    flex_t g=(bot.world && bot.world->gravity>0.0f && isfinite(bot.world->gravity)) ? bot.world->gravity : 4.0f;
                    flex_t vz=target->physicsParams.vel.z;
                    flex_t disc=vz*vz+2.0f*g*dz;
                    if (disc>=0.0f) {
                        flex_t tLand=(vz+sqrtf(disc))/g;
                        if (tLand>=0.05f && tLand<=shot.flight+0.25f) {
                            flex_t tPredict=Bot_Max(tLand,shot.flight);
                            rdVector3 landXY={target->position.x+target->physicsParams.vel.x*tPredict,
                                              target->position.y+target->physicsParams.vel.y*tPredict,
                                              airFloor.z};
                            if (Bot_Clear(NULL,target->sector,target->position,landXY,target->moveSize,1)) {
                                splashRef=landXY; splashSec=airSec ? airSec : target->sector;
                                airLanding=1;
                            }
                        }
                    }
                }
            }
        }
        int wantFloorSplash=(weapon==SITHBIN_CONCUSSION_RIFLE) || !directClear || airLanding;
        if (wantFloorSplash) {
            rdVector3 probe=splashRef, floor; SithSector *sector=NULL;
            probe.z+=0.025f;
            if (Bot_Floor(probe,splashSec,shot.blast*0.60f+0.025f,&floor,&sector)) {
                /* Environmental ring-out angling: if target stands within 0.85u of a
                   FALLDEATH / lethal pit edge, bias Concussion/Rail splash 0.32u inboard
                   (opposite the pit) so blast knockback launches them into the abyss! */
                if (bot.elite && sector && !(sector->flags&SITH_SECTOR_UNDERWATER)) {
                    static const flex_t cdirs[4][2]={{1,0},{-1,0},{0,1},{0,-1}};
                    for (int ci=0;ci<4;ci++) {
                        rdVector3 p0=splashRef; p0.z+=0.04f;
                        rdVector3 sh={p0.x+cdirs[ci][0]*0.85f,p0.y+cdirs[ci][1]*0.85f,p0.z};
                        if (Bot_Clear(NULL,splashSec,p0,sh,0.03f,1) && Bot_DropIsLethal(sh,splashSec)) {
                            rdVector3 inboard={splashRef.x-cdirs[ci][0]*0.32f,
                                               splashRef.y-cdirs[ci][1]*0.32f,
                                               splashRef.z+0.04f};
                            rdVector3 inFloor; SithSector *inSec=NULL;
                            if (Bot_Floor(inboard,splashSec,shot.blast*0.50f,&inFloor,&inSec)) {
                                rdVector3 inImpact=inFloor;
                                inImpact.z+=2*shot.radius+0.001f-BOT_FOOT_HEIGHT;
                                if (inImpact.z<self->position.z-0.03f &&
                                    Bot_SplashPointSafe(self,inImpact,shot.blast,shot.radius,shot.flight,shot.muzzleRight)) {
                                    floor=inFloor; sector=inSec; break;
                                }
                            }
                        }
                    }
                }
                /* Bot_Floor returns a standing center. Aim at the shell's contact
                   height, including clearance on the walkable slopes it accepted. */
                floor.z+=2*shot.radius+0.001f-BOT_FOOT_HEIGHT;
                if (floor.z<self->position.z-0.03f && Bot_Clear(self,self->sector,self->position,floor,shot.radius,1)) {
                    shot.aim=floor; shot.floorAim=1;
                }
            }
        }
        /* Radial wall/pillar/doorway/ceiling splash probe when floor-aim wasn't
           available: only override directClear when target is right next to a
           surface (<= 0.30*blast for >=91% splash) or airborne/occluded! */
        if (!shot.floorAim) {
            rdVector3 surfPt; flex_t surfDist=1e9f;
            SithSector *leadSec=Bot_SectorAt(&lead,target->sector);
            if (leadSec && Bot_FindSurfaceSplash(self,lead,leadSec,shot.blast,shot.radius,
                                                 shot.flight,shot.muzzleRight,&surfPt,&surfDist)) {
                int allowSurface=!directClear ||
                    (weapon==SITHBIN_CONCUSSION_RIFLE && (!target->attach_flags || surfDist<=shot.blast*0.30f)) ||
                    (weapon==SITHBIN_RAIL_DETONATOR && !target->attach_flags && surfDist<=shot.blast*0.30f);
                if (allowSurface) {
                    shot.aim=surfPt; shot.surfaceSplash=1;
                }
            }
        }
    }
    return shot;
}

/* With a low-angle floor shot, a small pitch error can carry the shell
   well past the target even when the normal gun's angular tolerance passes,
   or undershoot into the shooter's own splash radius. */
static int Bot_FloorAimAligned(SithThing *self,const BotGunShot *shot)
{
    if (!shot->floorAim) return 1;
    rdVector3 line=Bot_Sub(shot->aim,self->position);
    if (line.z>=-0.025f) return 1; /* Flat/uphill: never stall, barrel check guards safety. */
    flex_t slope=tanf(self->actorParams.headPYR.x/BOT_DEG);
    if (slope>=-0.0001f) return 0;
    flex_t hitHoriz=line.z/slope;
    flex_t hitDist=sqrtf(hitHoriz*hitHoriz+line.z*line.z);
    if (hitDist<=shot->blast+self->collideSize+shot->radius+0.14f) return 0;
    return fabsf(hitHoriz-Bot_Horizontal(line))<=shot->blast*0.55f;
}

/* Mirror the first-impact query without spawning a projectile. The weapon
   collision profile and its parent matter for actors, doors and moving lifts. */
static int Bot_BeamHits(SithThing *self,SithThing *target,const SithThing *beam,rdVector3 direction)
{
    flex_t length=Bot_Len(direction);
    if (!self->sector || !(length>0.001f)) return 0;
    direction.x/=length; direction.y/=length; direction.z/=length;
    SithThing probe=*beam;
    probe.pParent=self; probe.parentSignature=self->signature;
    probe.position=self->position; probe.sector=self->sector;
    sithCollision_SearchForCollisions(self->sector,&probe,&self->position,&direction,
        beam->weaponParams.range,beam->moveSize,0);
    SithCollision *hit;
    do { hit=sithCollision_PopStack(); } while (hit && (hit->type&SITHCOLLISION_ADJOINCROSS));
    int reaches=hit && (hit->type&SITHCOLLISION_THING) && hit->pThingCollided==target;
    sithCollision_DecreaseStackLevel();
    return reaches;
}

/* Why the last explosive shot was refused, for the switch log. */
static const char *bot_unsafeWhy="";
static int Bot_GunSafe(SithThing *self, SithThing *target, const BotGunShot *shot, flex_t spread)
{
    bot_unsafeWhy="";
    if (shot->beam)
        return Bot_KineticEnemyAllowed(self,Bot_PlayerSlot(target)) &&
            Bot_BeamHits(self,target,shot->beam,Bot_Sub(shot->aim,self->position));
    if (shot->blast<0) { bot_unsafeWhy="plan"; return 0; }
    if (!shot->blast) return Bot_SafeShot(self,target,shot->aim,0,spread);
    rdVector3 line=Bot_Sub(shot->aim,self->position);
    flex_t length=Bot_Len(line), horizontal=Bot_Horizontal(line);
    flex_t selfBuf=0.12f+Bot_Min(0.14f,Bot_Horizontal(self->physicsParams.vel)*0.08f);
    if (length<=shot->blast+self->collideSize+shot->radius+selfBuf || horizontal<0.001f) { bot_unsafeWhy="close"; return 0; }
    /* Stock primaries spawn 0.15 forward and slightly right. A thin piece
       of level geometry may block this path even when the camera can see. */
    rdVector3 end=shot->aim;
    end.x+=shot->muzzleRight*line.y/horizontal;
    end.y-=shot->muzzleRight*line.x/horizontal;
    rdVector3 muzzle=Bot_Mix(self->position,shot->aim,0.15f/length);
    muzzle.x+=end.x-shot->aim.x; muzzle.y+=end.y-shot->aim.y;
    SithSector *sector=Bot_SectorAt(&muzzle,self->sector);
    if (!sector || !Bot_Clear(self,self->sector,self->position,muzzle,shot->radius,1) ||
        !Bot_Clear(self,sector,muzzle,end,shot->radius,1)) { bot_unsafeWhy="muzzle"; return 0; }
    {
        flex_t safeLen=Bot_Min(length,shot->blast+self->collideSize+shot->radius+selfBuf);
        rdVector3 bSafe=Bot_Mix(self->position,shot->aim,safeLen/length);
        rdVector3 mSafe=Bot_Mix(muzzle,end,Bot_Max(0.0f,(safeLen-0.15f)/length));
        if (!Bot_Clear(self,self->sector,self->position,bSafe,shot->radius,0) ||
            !Bot_Clear(self,sector,muzzle,mSafe,shot->radius,0)) { bot_unsafeWhy="muzzle"; return 0; }
    }
    rdVector3 predTarget=Bot_PredictedPosition(target,Bot_Max(shot->flight,0.06f));
    for (int slot=-1;slot<(int)jkPlayer_maxPlayers && slot<JKPLAYER_NUM_INFOS;slot++) {
        if (slot>=0 && !Bot_ProtectedPlayer(self,slot)) continue;
        SithThing *p=slot<0 ? self : jkPlayer_playerInfos[slot].pLocalPlayer;
        flex_t margin=slot<0 ? selfBuf : 0.08f;
        flex_t limit=shot->blast+p->collideSize+shot->radius+margin;
        rdVector3 pPred=Bot_PredictedPosition(p,Bot_Max(shot->flight,0.08f));
        if (Bot_Distance(p->position,end)<=limit || Bot_Distance(p->position,target->position)<=limit ||
            Bot_Distance(p->position,predTarget)<=limit ||
            Bot_Distance(pPred,end)<=limit || Bot_Distance(pPred,target->position)<=limit) {
            bot_unsafeWhy=slot<0 ? "self" : "ally"; return 0;
        }
    }
    if (!Bot_SafeLine(self,target,shot->aim,spread,shot->radius)) { bot_unsafeWhy="line"; return 0; }
    return 1;
}

/* The stock concussion secondary starts at the shooter and stops at the
   first hit. Its template supplies range and radius. It has no blast and
   needs no projectile lead. The COG checks eight cells for either mode. */
static SithThing *Bot_ConcBeam(void)
{
    SithThing *beam=sithTemplate_GetTemplate("+concblast2");
    if (!beam || beam->type!=SITH_THING_WEAPON || !(beam->weaponParams.flags&SITH_WF_INSTANT_IMPACT) ||
        beam->weaponParams.pExplosionTemplate || !(beam->weaponParams.damage>0) ||
        !isfinite(beam->weaponParams.range) || !isfinite(beam->moveSize) || beam->moveSize<0) return NULL;
    return beam;
}

/* Check a visible mesh opponent at saber range with the stock world query.
   Face colliders can have empty space at the thing origin; sphere colliders
   have their hit volume centered on that origin regardless of skin. */
static int Bot_SaberSeesBand(SithThing *self,SithThing *target,rdVector3 point,flex_t radius)
{
    rdVector3 dir=Bot_Sub(point,self->position);
    flex_t len=Bot_Len(dir);
    if (len<0.001f || !self->sector) return 0;
    dir.x/=len; dir.y/=len; dir.z/=len;
    sithCollision_SearchForCollisions(self->sector,self,&self->position,&dir,len+radius,0,0);
    SithCollision *hit;
    do { hit=sithCollision_PopStack(); } while (hit && (hit->type&SITHCOLLISION_ADJOINCROSS));
    int visible=hit && (hit->type&SITHCOLLISION_THING) && hit->pThingCollided==target;
    sithCollision_DecreaseStackLevel();
    return visible;
}

/* Exact jkSaber.c:302-329 frontal auto-block cone dot-product test:
   dot(normalize(PreRotate(target.orient, target.headPYR).lvec),
       normalize(hitPoint - target.position)) >= target.actorParams.fov (0.71). */
static flex_t Bot_SaberBlockConeDot(const SithThing *target, rdVector3 hitPoint)
{
    if (!target) return -1.0f;
    rdVector3 toPt=Bot_Sub(hitPoint,target->position);
    flex_t len=Bot_Len(toPt);
    if (!isfinite(len) || len<0.001f) return 1.0f;
    toPt.x/=len; toPt.y/=len; toPt.z/=len;
    rdMatrix34 aim=target->orient;
    rdMatrix_PreRotate34(&aim,&target->actorParams.headPYR);
    flex_t lookLen=Bot_Len(aim.lvec);
    if (!isfinite(lookLen) || lookLen<0.001f) return 0.0f;
    return (aim.lvec.x*toPt.x+aim.lvec.y*toPt.y+aim.lvec.z*toPt.z)/lookLen;
}

static rdVector3 Bot_SaberAimPoint(SithThing *self,SithThing *target)
{
    rdVector3 aim=target->position;
    flex_t radius=target->collideSize;
    if (target->collide==SITH_COLLIDE_SPHERE_TREE) radius=target->treeSize;
    if (!isfinite(radius) || radius<=0) return aim;
    if ((target->collide==SITH_COLLIDE_FACE || target->collide==SITH_COLLIDE_SPHERE_TREE) &&
        target->renderData.model3 && Bot_Distance(self->position,aim)<0.75f &&
        !Bot_SaberSeesBand(self,target,aim,radius)) {
        static const flex_t heights[]={-0.45f,0.45f,-0.85f,0.85f};
        for (unsigned i=0;i<sizeof(heights)/sizeof(*heights);i++) {
            rdVector3 point=aim; point.z+=radius*heights[i];
            if (Bot_SaberSeesBand(self,target,point,radius)) { aim=point; break; }
        }
    }
    /* Flank-wrap outside exact jkSaber.c auto-block cone (fov=0.71, 44.76 deg):
       whenever opponent has 0x2000 autoblock active and we are inside or near
       their frontal cone (including dead head-on coneDot=1.00!), shift aim onto
       the 0.80*radius flank rim so blade contact local_54 hits at dot~0.58 < 0.71! */
    if ((target->actorParams.flags&BOT_AF_SABER_AUTOBLOCK) &&
        !(self->actorParams.flags&SITH_AF_INVISIBLE) &&
        Bot_Distance(self->position,target->position)<0.75f) {
        flex_t fov=(target->actorParams.fov>0.05f && target->actorParams.fov<=1.0f) ?
            target->actorParams.fov : 0.71f;
        flex_t coneDot=Bot_SaberBlockConeDot(target,self->position);
        if (coneDot>=fov-0.25f) {
            rdVector3 toSelf=Bot_Sub(self->position,target->position);
            flex_t sideDot=toSelf.x*target->orient.rvec.x+toSelf.y*target->orient.rvec.y;
            flex_t sideSign=(fabsf(sideDot)>0.015f) ? ((sideDot>=0.0f) ? 1.0f : -1.0f) :
                (bot.saberSwingDir ? (flex_t)bot.saberSwingDir : (bot.strafeSide ? (flex_t)bot.strafeSide : 1.0f));
            flex_t shift=Bot_Min(radius*0.80f,0.055f);
            aim.x+=target->orient.rvec.x*sideSign*shift-target->orient.lvec.x*0.025f;
            aim.y+=target->orient.rvec.y*sideSign*shift-target->orient.lvec.y*0.025f;
        }
    }
    /* Lead at most one body radius and at most 0.08 world units. Estimate
       relative rise/fall over the next 80 ms, including our own jump. */
    flex_t vz=target->physicsParams.vel.z-self->physicsParams.vel.z;
    flex_t bound=Bot_Min(radius,0.08f);
    if (isfinite(vz)) aim.z+=Bot_Clamp(vz*0.08f,-bound,bound);
    return aim;
}

static BotGunShot Bot_ChooseGunShot(SithThing *self,SithThing *target,int weapon)
{
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) return Bot_MotsChooseGunShot(self,target,weapon);
#endif
    BotGunShot primary=Bot_PlanGunShot(self,target,weapon);
    if ((weapon==SITHBIN_LIGHTSABER
#ifdef JKBOT_SBX_ACTIVE
         || (Bot_SbxActive() && jkBotSbx_IsSaberWeapon(weapon))
#endif
        ) && botSaberTrack) primary.aim=Bot_SaberAimPoint(self,target);
    /* Doorframe right-muzzle recovery: if primary Conc/Rail fails on why=muzzle
       (right-offset 0.020u clipping a jamb), probe a slight left-shifted splash
       point past the doorway still inside 0.62*blast of target! */
    if (bot.elite && (weapon==SITHBIN_CONCUSSION_RIFLE || weapon==SITHBIN_RAIL_DETONATOR) &&
        primary.blast>0.0f && !Bot_GunSafe(self,target,&primary,0.02f) &&
        !strcmp(bot_unsafeWhy,"muzzle")) {
        rdVector3 toT=Bot_Sub(primary.aim,self->position);
        flex_t th=Bot_Horizontal(toT);
        if (th>0.1f) {
            /* Left vector perpendicular to horizontal line-to-target: (-dy/h, dx/h, 0). */
            rdVector3 left={-toT.y/th,toT.x/th,0};
            static const flex_t shifts[]={0.14f,0.28f,0.42f};
            for (unsigned si=0;si<sizeof(shifts)/sizeof(shifts[0]);si++) {
                if (shifts[si]>primary.blast*0.62f) break;
                BotGunShot alt=primary;
                alt.aim.x+=left.x*shifts[si]; alt.aim.y+=left.y*shifts[si];
                alt.floorAim=0; alt.surfaceSplash=1;
                if (Bot_Distance(alt.aim,target->position)<=primary.blast*0.68f &&
                    Bot_GunSafe(self,target,&alt,0.02f)) {
                    primary=alt; break;
                }
            }
        }
    }
    if (!bot.elite || weapon!=SITHBIN_CONCUSSION_RIFLE) return primary;
    SithThing *beam=Bot_ConcBeam();
    flex_t distance=Bot_Distance(self->position,target->position);
    if (!beam || distance>beam->weaponParams.range) return primary;
    if ((!self->attach_flags || nav.combatJumpUntil<=bot.now) && Bot_HeavyGrounded(self,weapon)) {
        BotGunShot direct={.aim=target->position,.radius=beam->moveSize,.beam=beam};
        if (Bot_GunSafe(self,target,&direct,0.02f)) return direct;
    }
    if (BT(CONC_ALT_RANGE)<beam->weaponParams.range) {
        /* The shell at range (or during mid-air kite/splash-hop tricks >= 1.15u);
           the beam when the shell would catch the shooter, or when its path is
           not safe. Never fall back to explosive primary inside CONC_ALT_RANGE
           while grounded. */
        BotGunShot direct={.aim=target->position,.radius=beam->moveSize,.beam=beam};
        int airSplashTrick=!self->attach_flags &&
            (bot.now<bot.kiteAirUntil || bot.now<bot.splashHopUntil) && distance>=1.15f;
        if ((distance>=BT(CONC_ALT_RANGE) || airSplashTrick) && Bot_GunSafe(self,target,&primary,0.02f)) return primary;
        if (Bot_GunSafe(self,target,&direct,0.02f)) return direct;
        if (distance<BT(CONC_ALT_RANGE)) { primary.blast=-1; return primary; }
        return primary;
    }
    /* A safe floor blast remains useful against a grounded, predictable target.
       Prefer the beam for a direct or crossing shot, unsafe splash, or a low cell reserve. */
    if (primary.floorAim && sithInventory_GetInventory(self,SITHBIN_POWER)>=16 &&
        Bot_Distance(Bot_PredictedPosition(target,primary.flight),target->position)<=target->collideSize &&
        Bot_GunSafe(self,target,&primary,0.02f)) return primary;
    BotGunShot direct={.aim=target->position,.radius=beam->moveSize,.beam=beam};
    if (beam->weaponParams.range>0 && Bot_GunSafe(self,target,&direct,0.02f)) return direct;
    if (distance<BT(CONC_ALT_RANGE)) primary.blast=-1;
    return primary;
}

/* In a gun match, draw a blade for contact that should still be there after
   a short approach. Bolt defense is useful a little farther out when both
   players face one another and the opponent actually holds a light blaster. */
static int Bot_CloseSaberOpportunity(SithThing *self,SithThing *target,flex_t distance)
{
    if (!target || distance>0.45f || !self->sector || !target->sector ||
        ((self->sector->flags|target->sector->flags)&SITH_SECTOR_UNDERWATER)) return 0;
    rdVector3 delta=Bot_Sub(target->position,self->position);
    flex_t body=Bot_Clamp(self->collideSize+target->collideSize,0.08f,0.20f);
    if (fabsf(delta.z)>body || !sithCollision_HasLOS(self,target,0)) return 0;
    flex_t reach=body+0.10f;
    int enemyGun=target->playerInfo ? Bot_WeaponFromModel(target->playerInfo->rd_thing.model3) : -1;
    /* Splash weapons give no bolt-defense reason to draw or pursue. */
    if (Bot_IsExplosiveWeapon(enemyGun)) return 0;
    if ((Bot_IsPistolWeapon(enemyGun) || Bot_IsRifleWeapon(enemyGun)) &&
        Bot_Dot(target->orient.lvec,delta)<-0.75f*distance &&
        Bot_Dot(self->orient.lvec,delta)>0.5f*distance) reach+=0.12f;
    if (distance>reach) return 0;
    rdVector3 relative=Bot_Sub(target->physicsParams.vel,self->physicsParams.vel);
    rdVector3 future={delta.x+0.25f*relative.x,delta.y+0.25f*relative.y,delta.z+0.25f*relative.z};
    return fabsf(future.z)<=body && Bot_Len(future)<=reach+0.025f;
}

/* saber_heavy: the stock lightsaber COG's secondary is a heavy swing of
   160 damage, against 40 to 60 for the primary's attacks, with the longest
   blade ray (0.3, against 0.15 to 0.25). Its blade does damage 0.33 to 0.67
   and 0.8 to 1.13 s into the swing, a quick slash's 0.17 to 0.4, and it
   keeps the blade from swinging again for 2 s, against 0.25 to 1. Shields
   stop only half of a saber hit, so one heavy hit kills a player with no
   shields and leaves one with full health and 100 shields at 2. Swing only
   from contact, where the 2 s are not spent on air: the heavy swing where
   the target will still be in reach as its blade comes down, the quick
   primary where it is pulling away, and the primary too with a protected
   player near (the shorter blade) or underwater (one attack there for both
   triggers). -1: hold the swing. */
/* True when target has saber autoblock (0x2000) active AND self lies inside
   target's exact 3D jkSaber.c frontal block cone (dot >= target.fov ~ 0.71). */
static int Bot_EnemySaberGuarding(const SithThing *self, const SithThing *target)
{
    if (!self || !target || (self->actorParams.flags&SITH_AF_INVISIBLE)) return 0;
    if (target->type!=SITH_THING_PLAYER && target->type!=SITH_THING_ACTOR) return 0;
    if (!(target->actorParams.flags&BOT_AF_SABER_AUTOBLOCK)) return 0;
    flex_t dot=Bot_SaberBlockConeDot(target,self->position);
    flex_t fov=(target->actorParams.fov>0.05f && target->actorParams.fov<=1.0f) ?
        target->actorParams.fov : 0.71f;
    return dot>=fov-0.02f;
}

/* Legal stock saber active-swing yaw acceleration & Heavy FIRE2 off-angle windup snap:
 * - KYcharge.key (FIRE2, 160 dmg, 0.30 len) has 0..0.33s windup, Window 1 (0.33..0.67s,
 *   right-to-left +yaw), Window 2 (0.80..1.13s, left-to-right -yaw). Hold slightly
 *   off-angle during windup, then snap across their shoulder into Window 1 & sweep back
 *   on Window 2!
 * - Quick combo (KYsabrf1/2) & Standing snap (KYsnap1/2) activate 0.16..0.44s: yaw-accel
 *   into the natural blade arc to wrap outside the opponent's 44.76 deg block cone! */
static void Bot_SaberSwingYawAccel(SithThing *self, SithThing *target)
{
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) {
        Bot_SbxCombatAim(self, target);
        return;
    }
#endif
    if (!self || !target || bot.routeAim || bot.saberSwingAt<=0.0f) return;
    int curWep=sithInventory_GetCurrentWeapon(self);
    int isSaber=(curWep==SITHBIN_LIGHTSABER);
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) isSaber=Bot_IsSaberWeapon(curWep);
#endif
    if (!isSaber) { bot.saberSwingAt=0.0f; return; }
    flex_t age=bot.now-bot.saberSwingAt;
    flex_t maxAge=bot.saberSwingHeavy ? 1.16f : 0.48f;
    if (age<0.0f || age>maxAge) { bot.saberSwingAt=0.0f; return; }
    if (Bot_Distance(self->position,target->position)>0.75f) return;
    flex_t maxStep=(BT(TURN_RATE)>0.0f ? BT(TURN_RATE) : 400.0f)*Bot_Max(bot.frameDt,0.001f);
    flex_t extraYaw=0.0f;
    if (bot.saberSwingHeavy) {
        if (age<0.27f) {
            /* Off-angle windup: hold ~24 deg right before frame 5 activates damage. */
            extraYaw=-24.0f;
            if (!bot.saberSwingSnapped) { bot.saberSwingSnapped=1; bot.tele.saberHeavySnaps++; }
        } else if (age<=0.67f) {
            /* Window 1 (0.33..0.67s): snap right-to-left (+yaw) across target flank! */
            extraYaw=22.0f*((age-0.27f)/0.40f);
        } else if (age>=0.76f && age<=1.14f) {
            /* Window 2 (0.80..1.13s, JKFLAG_40 reset): backhand sweep left-to-right (-yaw)! */
            extraYaw=-20.0f*((age-0.76f)/0.38f);
        }
    } else if (age>=0.14f && age<=0.44f) {
        /* Quick/snap/directional FIRE1 active window: accelerate yaw into blade arc. */
        flex_t phase=(age-0.14f)/0.30f;
        extraYaw=(flex_t)bot.saberSwingDir*(16.0f*phase);
    }
    if (fabsf(extraYaw)>0.5f) {
        bot.rawTurn=Bot_Clamp(bot.rawTurn+extraYaw,-maxStep,maxStep);
        bot.axes[INPUT_FUNC_TURN]=0;
    }
}

/* High-Ground Anchor & Strafe-Snipe Geometry Control (100% general stock geometry):
 * Active when well-armed with a ranged gun, healthy HP/shields, holding elevation
 * advantage (self.z > target.z + 0.15) with clean LOS/downward fire line and a ridge
 * or drop lip ahead toward the lower enemy — anchor along the upper lip and strafe
 * side-to-side instead of rushing headfirst off high ground! */
static int Bot_HighGroundAnchorActive(SithThing *self, SithThing *target, int weapon,
                                      flex_t distance, const BotGunShot *shot)
{
    if (!bot.elite || bot.sabersOnly || !self || !target || !self->sector || !shot) return 0;
    if (!(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) ||
        (self->sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY))) return 0;
    if (nav.ctf && nav.objective!=BOT_OBJECTIVE_NONE) return 0;
    flex_t dz=self->position.z-target->position.z;
    if (dz<=0.15f) return 0;
    int strongRanged=
        (weapon==SITHBIN_CONCUSSION_RIFLE && sithInventory_GetInventory(self,SITHBIN_POWER)>=16) ||
        (weapon==SITHBIN_RAIL_DETONATOR && sithInventory_GetInventory(self,SITHBIN_RAILCHARGES)>=2) ||
        (weapon==SITHBIN_TUSKEN_PROD && sithInventory_GetInventory(self,SITHBIN_POWER)>=10) ||
        (weapon==SITHBIN_REPEATER && sithInventory_GetInventory(self,SITHBIN_POWER)>=20) ||
        (weapon==SITHBIN_STORMTROOPER_RIFLE && dz>=0.45f && sithInventory_GetInventory(self,SITHBIN_ENERGY)>=30);
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) {
        strongRanged=
            (weapon==JKBM_CONC && sithInventory_GetInventory(self,JKBM_POWER)>=16) ||
            (weapon==JKBM_SEEKER && sithInventory_GetInventory(self,JKBM_SEEKRAILS)>=2) ||
            (weapon==JKBM_RAIL && sithInventory_GetInventory(self,JKBM_RAILCHARGES)>=2) ||
            (weapon==JKBM_SCOPE && sithInventory_GetInventory(self,JKBM_ENERGY)>=12) ||
            (weapon==JKBM_CROSSBOW && sithInventory_GetInventory(self,JKBM_POWER)>=10) ||
            (weapon==JKBM_REPEATER && sithInventory_GetInventory(self,JKBM_POWER)>=20) ||
            (weapon==JKBM_STRIFLE && dz>=0.45f && sithInventory_GetInventory(self,JKBM_ENERGY)>=30);
    }
#endif
    if (!strongRanged) return 0;
    /* Yield high ground for urgent survival (low HP/shields) or ammo starvation. */
    flex_t effHp=self->actorParams.health+sithInventory_GetInventory(self,SITHBIN_SHIELDS);
    if (self->actorParams.health<45.0f || effHp<75.0f) return 0;
    rdVector3 d=Bot_Sub(target->position,self->position);
    flex_t hDist=Bot_Horizontal(d);
    flex_t minHDist=(dz>=0.65f) ? 1.05f : 1.35f;
    if (hDist<minHDist || hDist>9.5f) return 0;
    /* Yield for a clean 1-shot finish on an almost-dead close target when safe. */
    if (target->actorParams.health<=25.0f && distance<2.1f &&
        !Bot_NearLethalDropDir(self,self->position,self->sector,d,0.45f)) return 0;
    if (!sithCollision_HasLOS(self,target,0)) return 0;
    if (!shot->floorAim && !shot->beam && !Bot_GunSafe(self,target,shot,0.02f)) return 0;
    /* Verify we actually command elevated ridge/balcony geometry (drop lip ahead or dz >= 0.35). */
    if (dz>=0.35f) return 1;
    rdVector3 dir={d.x/hDist,d.y/hDist,0};
    for (flex_t step=0.25f;step<=0.85f;step+=0.30f) {
        rdVector3 p={self->position.x+dir.x*step,self->position.y+dir.y*step,self->position.z+0.04f}, flr;
        SithSector *fsec=NULL;
        if (!Bot_Clear(self,self->sector,self->position,p,self->moveSize*0.75f,1)) break;
        if (!Bot_Floor(p,self->sector,0.42f,&flr,&fsec) || self->position.z-flr.z>=0.20f) return 1;
    }
    return 0;
}

/* Compute safe side-to-side strafe-snipe motion along the upper ledge/ridge lip
 * preserving our elevation (never stepping off the drop into low ground!). */
static int Bot_HighGroundAnchorMove(SithThing *self, SithThing *target, rdVector3 *moveOut)
{
    if (!self || !target || !moveOut) return 0;
    rdVector3 d=Bot_Sub(target->position,self->position);
    flex_t h=Bot_Horizontal(d);
    if (h<0.05f) return 0;
    d.x/=h; d.y/=h; d.z=0;
    int side=bot.strafeSide ? bot.strafeSide : 1;
    /* Check if toes are right at the drop lip: if so, blend slight inward safety margin. */
    rdVector3 toe={self->position.x+d.x*0.24f,self->position.y+d.y*0.24f,self->position.z+0.04f}, tflr;
    SithSector *tsec=NULL;
    int nearLip=!Bot_Floor(toe,self->sector,0.34f,&tflr,&tsec) || (self->position.z-tflr.z>=0.18f);
    flex_t inward=nearLip ? -0.22f : 0.0f;
    for (int attempt=0;attempt<2;attempt++) {
        flex_t s=(flex_t)(attempt==0 ? side : -side);
        rdVector3 cand={-d.y*s+d.x*inward,d.x*s+d.y*inward,0}, blk;
        flex_t cl=Bot_Horizontal(cand);
        if (cl<0.05f) continue;
        cand.x/=cl; cand.y/=cl;
        if (Bot_NearLethalDropDir(self,self->position,self->sector,cand,0.38f) ||
            Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,cand,0.42f,0,0.38f)) continue;
        if (!Bot_SafeDirection(self,cand,0,0.38f,&blk)) continue;
        rdVector3 stepP={self->position.x+cand.x*0.32f,self->position.y+cand.y*0.32f,self->position.z+0.04f}, flr;
        SithSector *fsec=NULL;
        if (Bot_Floor(stepP,self->sector,0.35f,&flr,&fsec) &&
            !(fsec && (fsec->flags&SITH_SECTOR_UNDERWATER)) &&
            flr.z>=self->position.z-0.18f) {
            if (attempt==1) {
                bot.strafeSide=-side;
                bot.strafeUntil=bot.now+0.9f+Bot_Unit()*0.8f;
            }
            *moveOut=cand;
            return 1;
        }
    }
    /* Both primary tangents blocked: try angled inward ledge strafes (never
       return 1 with a zero move vector that freezes the bot dead still!). */
    static const flex_t altAngles[][2]={{0.75f,-0.65f},{-0.75f,-0.65f},{0.0f,-1.0f},{0.65f,0.40f},{-0.65f,0.40f}};
    for (unsigned ai=0;ai<sizeof(altAngles)/sizeof(altAngles[0]);ai++) {
        flex_t tComp=altAngles[ai][0]*(flex_t)side;
        flex_t fComp=altAngles[ai][1];
        if (nearLip && fComp>0.0f) continue;
        rdVector3 cand={-d.y*tComp+d.x*fComp,d.x*tComp+d.y*fComp,0}, blk;
        flex_t cl=Bot_Horizontal(cand);
        if (cl<0.05f) continue;
        cand.x/=cl; cand.y/=cl;
        if (Bot_NearLethalDropDir(self,self->position,self->sector,cand,0.36f) ||
            Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,cand,0.36f,0,0.38f)) continue;
        if (!Bot_SafeDirection(self,cand,0,0.24f,&blk)) continue;
        rdVector3 stepP={self->position.x+cand.x*0.24f,self->position.y+cand.y*0.24f,self->position.z+0.04f}, flr;
        SithSector *fsec=NULL;
        if (Bot_Floor(stepP,self->sector,0.35f,&flr,&fsec) &&
            !(fsec && (fsec->flags&SITH_SECTOR_UNDERWATER)) &&
            flr.z>=self->position.z-0.18f) {
            if (ai==1 || ai==4) {
                bot.strafeSide=-side;
                bot.strafeUntil=bot.now+0.9f+Bot_Unit()*0.8f;
            }
            *moveOut=cand;
            return 1;
        }
    }
    *moveOut=(rdVector3){0,0,0};
    return 0;
}

/* Guard free-combat lateral strafing against unplanned >0.38u cliff drops and
   unplanned dry-to-water slips: flip strafeSide inward if the opposite tangent
   is safe, else hold walkway centerline (pure forward/back along d) or anchor! */
static int Bot_ClampCombatMoveAgainstCliff(SithThing *self, rdVector3 d,
                                           flex_t forward, flex_t lateral,
                                           rdVector3 *moveOut)
{
    if (!self || !moveOut) return 0;
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) return Bot_SbxClampCombatMove(self, d, forward, lateral, moveOut);
#endif
    rdVector3 cand={d.x*forward-d.y*lateral,d.y*forward+d.x*lateral,0};
    if (Bot_Horizontal(cand)<0.001f) {
        *moveOut=cand;
        return 1;
    }
    flex_t maxDrop=0.38f;
    if (!Main_bMotsCompat && (bot.sabersOnly || sithInventory_GetCurrentWeapon(self)==10)) {
        maxDrop=1.05f; /* zero-damage dry drop on ship decks / rock terraces */
        if (self->actorParams.health>=40.0f &&
            bot.targetSlot>=0 && bot.targetSlot<(int)jkPlayer_maxPlayers) {
            SithThing *ct=jkPlayer_playerInfos[bot.targetSlot].pLocalPlayer;
            if (ct && !(ct->flags&SITH_TF_DEAD) && ct->actorParams.health>0.0f &&
                ct->position.z<self->position.z-0.30f &&
                Bot_Horizontal(Bot_Sub(ct->position,self->position))<7.5f) {
                maxDrop=(self->actorParams.health>=70.0f) ? 2.12f :
                    (self->actorParams.health>=55.0f ? 1.95f : 1.55f);
            }
        }
    }
    if (!Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,cand,0.42f,0,maxDrop)) {
        *moveOut=cand;
        return 1;
    }
    rdVector3 blk;
    if (fabsf(lateral)>0.001f) {
        rdVector3 flipped={d.x*forward+d.y*lateral,d.y*forward-d.x*lateral,0};
        if (Bot_Horizontal(flipped)>0.001f &&
            !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,flipped,0.42f,0,maxDrop) &&
            Bot_SafeDirection(self,flipped,0,0.36f,&blk)) {
            bot.strafeSide=-bot.strafeSide;
            bot.strafeUntil=bot.now+0.9f+Bot_Unit()*0.8f;
            *moveOut=flipped;
            return 1;
        }
    }
    if (fabsf(forward)>0.05f) {
        rdVector3 center={d.x*forward,d.y*forward,0};
        if (!Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,center,0.42f,0,maxDrop) &&
            Bot_SafeDirection(self,center,0,0.34f,&blk)) {
            *moveOut=center;
            return 1;
        }
    }
    /* Never freeze motionless on a dry lip/corner when 0.42u probes trip:
       try shorter inward/radial headings (0.22u) to step smoothly back onto
       solid floor instead of outputting {0,0,0}! */
    for (int ri=1;ri<=8;ri++) for (int sign=-1;sign<=1;sign+=2) {
        flex_t a=(flex_t)(sign*ri)*(flex_t)(M_PI/8);
        rdVector3 safeDir={d.x*cosf(a)-d.y*sinf(a),d.x*sinf(a)+d.y*cosf(a),0};
        if (!Bot_NearLethalDropDir(self,self->position,self->sector,safeDir,0.26f) &&
            !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,safeDir,0.22f,0,maxDrop) &&
            Bot_SafeDirection(self,safeDir,0,0.20f,&blk)) {
            *moveOut=safeDir;
            return 1;
        }
    }
    *moveOut=(rdVector3){0,0,0};
    return 0;
}

/* Ledge/crest pop-up crouch-peek: on high ground behind a ridge/lip overlooking
 * an enemy below, crouch-cover between slow-weapon shots (during fireWait cooldown)
 * when crouching ducks behind the lip/cover, then pop up 0.12s before ready to fire!
 * NEVER triggers on dry nav routing, on lifts, near FALLDEATH cliffs, or vs explosives. */
static int Bot_CombatCrouchPeek(SithThing *self, SithThing *target, int weapon,
                                flex_t distance, int evadeKind)
{
    if (!bot.elite || bot.sabersOnly || !self || !target || !self->sector || !self->actorParams.pPlayer) return 0;
    if (evadeKind==2 || distance<1.5f || distance>10.0f) return 0;
    if (!(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) ||
        (self->sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY))) return 0;
    if (nav.liftStep || nav.liftWaitAt>0 || bot.routeMode==BOT_ROUTE_LIFT ||
        (self->attach_flags&SITH_ATTACH_THINGFACE) ||
        Bot_NearLethalDrop(self,self->position,self->sector,0.35f)) return 0;
    if (bot.keys[INPUT_FUNC_JUMP] || nav.combatJumpUntil>bot.now || bot.forceBin==SITHBIN_F_JUMP) return 0;
    if (weapon!=SITHBIN_CONCUSSION_RIFLE && weapon!=SITHBIN_RAIL_DETONATOR &&
        weapon!=SITHBIN_TUSKEN_PROD && weapon!=SITHBIN_BRYARPISTOL) return 0;
    if (self->position.z<=target->position.z+0.15f) return 0;
    flex_t waitRem=(sithWeapon_fireWait>0.0f) ? (sithWeapon_fireWait-sithTime_g_secGameTime) : 0.0f;
    if (waitRem<=0.12f) { bot.peekDuckUntil=0.0f; return 0; }
    /* Verify crouching lowers body behind the crest/lip (either world blocks
       low eye line to enemy or sharp ridge lip sits immediately in front). */
    rdVector3 standEye={self->position.x,self->position.y,self->position.z+0.03f};
    rdVector3 crouchEye={self->position.x,self->position.y,self->position.z-0.045f};
    SithSector *cSec=Bot_SectorAt(&crouchEye,self->sector);
    int crestCover=cSec && !Bot_Clear(NULL,cSec,crouchEye,target->position,0.015f,1) &&
        Bot_Clear(NULL,self->sector,standEye,target->position,0.015f,1);
    if (!crestCover) {
        rdVector3 d=Bot_Sub(target->position,self->position);
        flex_t h=Bot_Horizontal(d);
        if (h>0.1f) {
            rdVector3 lip={self->position.x+(d.x/h)*0.30f,self->position.y+(d.y/h)*0.30f,self->position.z+0.04f}, flr;
            SithSector *fsec=NULL;
            if (!Bot_Floor(lip,self->sector,0.38f,&flr,&fsec) || self->position.z-flr.z>=0.22f)
                crestCover=1;
        }
    }
    if (!crestCover) return 0;
    if (bot.peekDuckUntil<=bot.now) {
        bot.peekDuckUntil=bot.now+Bot_Clamp(waitRem-0.11f,0.14f,0.42f);
        bot.tele.cbtPeeks++;
    }
    return bot.now<bot.peekDuckUntil;
}

static int Bot_IsSplashWeaponThing(const SithThing *w);

/* Pulse duck-dodge (0.15..0.25s) under flat upper-torso direct bolts (Bryar, ST,
 * Bowcaster, Repeater, non-floor Rail): 0-mana vertical dip lets shots sail overhead!
 * NEVER static-crouches against floor explosives (evadeKind == 2 aborts immediately). */
static int Bot_CombatDuckDodge(SithThing *self, int evadeKind)
{
    if (!bot.elite || !self || !self->sector || !bot.world || !bot.world->aThings) return 0;
    if (evadeKind==2 || !(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) ||
        (self->sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY)) ||
        bot.keys[INPUT_FUNC_JUMP] || nav.combatJumpUntil>bot.now || bot.forceBin==SITHBIN_F_JUMP) {
        bot.duckDodgeUntil=0.0f;
        return 0;
    }
    if (bot.now<bot.duckDodgeUntil) return 1;
    if (bot.now<bot.nextDuckDodge) return 0;
    int nThings=Bot_ThingCount();
    for (int i=0;i<nThings;i++) {
        SithThing *w=&bot.world->aThings[i];
        if (w->type!=SITH_THING_WEAPON || !w->sector ||
            (w->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED))) continue;
        /* Never duck-dodge splash explosives (Concussion / Thermals / Floor Rail)! */
        if (Bot_IsSplashWeaponThing(w)) continue;
        SithThing *owner=w;
        for (int hop=0;owner && owner->type!=SITH_THING_PLAYER && hop<4;hop++) {
            if (!owner->pParent || owner->pParent==owner ||
                owner->parentSignature!=owner->pParent->signature) { owner=NULL; break; }
            owner=owner->pParent;
        }
        if (owner==self) continue;
        if (owner && owner->type==SITH_THING_PLAYER && !Bot_EnemyBase(self,Bot_PlayerSlot(owner))) continue;
        flex_t sp=Bot_Len(w->physicsParams.vel);
        if (!isfinite(sp) || sp<1.2f) continue;
        rdVector3 vdir={w->physicsParams.vel.x/sp,w->physicsParams.vel.y/sp,w->physicsParams.vel.z/sp};
        /* Must be a flat direct bolt (|vz| < 0.28), not aimed steeply at our feet. */
        if (fabsf(vdir.z)>0.28f) continue;
        rdVector3 toMe=Bot_Sub(self->position,w->position);
        flex_t along=Bot_Dot(toMe,vdir);
        if (along<=0.05f) continue;
        flex_t eta=along/sp;
        if (eta<0.04f || eta>0.30f) continue;
        rdVector3 atSelf={w->position.x+vdir.x*along,w->position.y+vdir.y*along,w->position.z+vdir.z*along};
        flex_t hMiss=Bot_Horizontal(Bot_Sub(atSelf,self->position));
        flex_t zOff=atSelf.z-self->position.z;
        /* Upper-torso/head band: crouching drops center by 0.045u so bolt sails overhead! */
        if (hMiss<0.15f && zOff>=-0.01f && zOff<=0.085f &&
            Bot_Clear(self,w->sector,w->position,self->position,0.0f,1)) {
            bot.duckDodgeUntil=bot.now+Bot_Clamp(eta+0.10f,0.16f,0.24f);
            bot.nextDuckDodge=bot.now+1.20f;
            bot.tele.cbtDucks++;
            return 1;
        }
    }
    return 0;
}

/* True in FF-ON team play (or fistsPeace) when a live teammate/protected player
   lies inside the lightsaber's horizontal blade-sweep zone or close enough to
   step into a swing. Optionally returns the closest hazardous ally's position. */
static int Bot_SaberAllyHazard(SithThing *self, rdVector3 *allyPosOut)
{
    int ffTeams=(sithNet_MultiModeFlags&MULTIMODEFLAG_TEAMS) && !(sithNet_MultiModeFlags&0x2);
    if (!ffTeams && !bot.fistsPeace) return 0;
    int hazard=0;
    flex_t bestDist=1e20f;
    rdVector3 selfPred=Bot_PredictedPosition(self,0.22f);
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        if (!Bot_ProtectedPlayer(self,(int)i)) continue;
        SithThing *peer=jkPlayer_playerInfos[i].pLocalPlayer;
        rdVector3 d=Bot_Sub(peer->position,self->position);
        flex_t dist=Bot_Len(d), h=Bot_Horizontal(d);
        rdVector3 peerPred=Bot_PredictedPosition(peer,0.22f);
        flex_t predDist=Bot_Distance(selfPred,peerPred);
        int danger=0;
        if (dist<0.48f || predDist<0.45f) {
            danger=1;
        } else if ((dist<0.78f || predDist<0.72f) && fabsf(d.z)<0.45f) {
            flex_t dot=(h>0.001f) ? (d.x*self->orient.lvec.x+d.y*self->orient.lvec.y)/h : 1.0f;
            if (dot>-0.25f && sithCollision_HasLOS(self,peer,0)) danger=1;
        }
        if (danger && dist<bestDist) {
            bestDist=dist; hazard=1;
            if (allyPosOut) *allyPosOut=peer->position;
        }
    }
    return hazard;
}

static int Bot_SaberHeavy(SithThing *self,SithThing *target,flex_t distance)
{
    flex_t body=Bot_Clamp(self->collideSize+target->collideSize,0.08f,0.20f), contact=body+0.10f;
    int underwater=(self->puppet && self->puppet->majorMode==5) ||
        Bot_ActuallyOnWaterSurface(self) ||
        (self->sector && (self->sector->flags&SITH_SECTOR_UNDERWATER));
    int dryGround=(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) && !underwater;
    /* Heavy alt-fire (FIRE2, 160 dmg, bladeLen=0.30) has the longest blade reach
       and executes both grounded and airborne whenever not underwater
       (stock weap_saber.cog mode 1 only collapses to primary when majorMode==5). */
    if (distance>contact+(underwater ? 0.0f : 0.06f)) return -1;
    if (underwater) return 0;
    rdVector3 delta=Bot_Sub(target->position,self->position), relative=Bot_Sub(target->physicsParams.vel,self->physicsParams.vel);
    flex_t sepRate=distance>0.01f ? Bot_Dot(relative,delta)/distance : 0.0f;
    flex_t laterZ=delta.z+0.35f*relative.z;
    int ffTeams=(sithNet_MultiModeFlags&MULTIMODEFLAG_TEAMS) && !(sithNet_MultiModeFlags&0x2);
    if (Bot_ProtectedNear(self,self->position,ffTeams ? 1.05f : 0.65f)) return 0;
    if (fabsf(laterZ)>body+0.06f) return 0;
    /* Only yield to quick FIRE1 when the target is actively pulling straight
       away out of Heavy's 0.33s windup (never reject circling/closing targets!). */
    if (sepRate>0.35f && distance+0.35f*sepRate>contact+0.08f) return 0;
    /* Outer reach band (contact .. contact+0.06): fire Heavy FIRE2 (0.30 blade)
       when closing, against immobile/gripped enemies, or punishing an open/unguarded
       angle; keep Standing Snap FIRE1 when static against a frontal guard. */
    if (distance>contact) {
        if (dryGround && sepRate>=-0.25f && !(target->actorParams.flags&0x40000u) &&
            Bot_EnemySaberGuarding(self,target))
            return 0;
    }
    return 1;
}

/* True only for real splash explosives (Concussion / Rail / Thermal), not
   cosmetic wall-hit spark templates (+laserhit / +repeaterhit / +crossbowhit). */
static int Bot_IsSplashWeaponThing(const SithThing *w)
{
    const SithThing *exp=w ? w->weaponParams.pExplosionTemplate : NULL;
    return exp && exp->type==SITH_THING_EXPLOSION &&
        exp->explosionParams.damage>0.0f && exp->explosionParams.range>0.0f;
}

/* Scan live hostile deflectable projectiles (SITH_WF_IMPACTSOUND and non-splash)
   heading toward self (ETA < 0.75s, miss < 0.45). */
static int Bot_IncomingDeflectable(SithThing *self, rdVector3 *threatPos)
{
    if (!self || !self->sector || !bot.world) return 0;
    int count=0;
    flex_t bestEta=1e9f;
    int nThings=Bot_ThingCount();
    for (int i=0;i<nThings;i++) {
        SithThing *w=&bot.world->aThings[i];
        if (w->type!=SITH_THING_WEAPON || !w->sector ||
            (w->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED))) continue;
        if (!(w->weaponParams.flags&SITH_WF_IMPACTSOUND) || Bot_IsSplashWeaponThing(w)) continue;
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
        if (!isfinite(dist) || dist<0.05f || dist>16.0f) continue;
        flex_t along=Bot_Dot(toMe,w->physicsParams.vel)/speed;
        if (along<=0.0f) continue;
        flex_t eta=along/speed;
        if (eta>=0.75f) continue;
        flex_t miss2=Bot_Dot(toMe,toMe)-along*along;
        if (miss2>=0.45f*0.45f) continue;
        if (!Bot_Clear(self,w->sector,w->position,self->position,0.0f,1)) continue;
        count++;
        if (eta<bestEta) {
            bestEta=eta;
            if (threatPos) *threatPos=w->position;
        }
    }
    return count;
}

/* Splash threats (Concussion / Rail / Thermals) bypass lightsaber autoblock. */
static int Bot_EnemySplashThreat(SithThing *self, SithThing *target)
{
    if (target && target->playerInfo && target->playerInfo->rd_thing.model3) {
        int ew=Bot_WeaponFromModel(target->playerInfo->rd_thing.model3);
#ifdef JKBOT_SBX_ACTIVE
        if (Bot_SbxActive() && jkBotSbx_IsSaberWeapon(ew)) ew=-1;
#endif
        if (Bot_IsExplosiveWeapon(ew) || ew==SITHBIN_THERMAL_DETONATOR || ew==JKBM_THERMAL) return 1;
    }
    if (!self || !self->sector || !bot.world) return 0;
    int nThings=Bot_ThingCount();
    for (int i=0;i<nThings;i++) {
        SithThing *w=&bot.world->aThings[i];
        if (w->type!=SITH_THING_WEAPON || !w->sector || !Bot_IsSplashWeaponThing(w) ||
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
        flex_t along=Bot_Dot(toMe,w->physicsParams.vel)/speed;
        if (along<=0.0f || along/speed>=1.2f) continue;
        flex_t miss2=Bot_Dot(toMe,toMe)-along*along;
        if (miss2<1.2f*1.2f) return 1;
    }
    return 0;
}

static void Bot_FireGunShot(SithThing *self,SithThing *target,int weapon,
                            const BotGunShot *shot,flex_t error,flex_t distance)
{
    int heavy=Bot_CombatJumpRecoilGun(weapon) && Bot_HasWeapon(self,weapon);
    if (heavy) bot.tele.heavy+=bot.frameDt;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat && Bot_MotsFireWeapon(self,target,weapon,shot,error,distance)) return;
#endif
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) { Bot_SbxFireSaber(self,target,weapon,error,distance); return; }
#endif
    int isFists=(weapon==SITHBIN_FISTS);
    int isSaber=(weapon==SITHBIN_LIGHTSABER);
    int isRepeater=(weapon==SITHBIN_REPEATER);
    int isRifle=(weapon==SITHBIN_STORMTROOPER_RIFLE);
    int isBow=(weapon==SITHBIN_TUSKEN_PROD);
    int isRail=(weapon==SITHBIN_RAIL_DETONATOR);
    int validWep=(weapon>=SITHBIN_FISTS && weapon<=SITHBIN_LIGHTSABER &&
                  weapon!=SITHBIN_THERMAL_DETONATOR && weapon!=SITHBIN_SEQUENCER_CHARGE);
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) {
        isFists=Bot_IsFistsWeapon(weapon);
        isSaber=Bot_IsSaberWeapon(weapon);
        isRepeater=Bot_IsRepeaterWeapon(weapon);
        isRifle=(weapon==JKBM_STRIFLE);
        isBow=Bot_IsCrossbowWeapon(weapon);
        isRail=Bot_IsRailWeapon(weapon);
        validWep=Bot_IsValidCombatWeapon(weapon,1) && !Bot_IsOrdnanceWeapon(weapon);
    }
#endif
    if (!validWep || (bot.sabersOnly && !isSaber) ||
        (!shot->beam && Bot_HeavyGrounded(self,weapon)) || (!bot.elite && bot.now<bot.reactionUntil) || !Bot_HasWeapon(self,weapon)) return;
    if (isSaber && bot.now<bot.saberGuardUntil) {
        flex_t contact=Bot_Clamp(self->collideSize+target->collideSize,0.08f,0.20f)+0.10f;
        if (distance>contact) return; /* Keep guard up to deflect bolts outside contact. */
    }
    int melee=isFists || isSaber;
    if (melee && distance>=0.60f) return;
    if (isSaber && Bot_SaberAllyHazard(self,NULL)) {
        bot.saberTapTicks=0; return;
    }
    if (isBow && !Bot_BowSafe(self,target,shot->aim)) return;
    flex_t tolerance=melee ? 12.0f : distance>5.0f ? 3.5f : 6.0f;
    if (shot->beam) {
        /* Bot_BeamHits below proves exact physical collision along aim.lvec;
           in competitive mode relax the angular pre-gate from 0.8 to 2.0 deg
           so Conc alt-beam fires immediately instead of staring. */
        if (BT(CONC_ALT_RANGE)>=50.0f)
            tolerance=Bot_Min(0.8f,atan2f(target->collideSize*0.5f,distance)*BOT_DEG);
        else
            tolerance=2.0f;
    }
    if (shot->blast>0) {
        flex_t blastTol=atan2f(shot->blast*(Main_bMotsCompat ? 0.35f : 0.24f),distance)*BOT_DEG;
        if (Main_bMotsCompat && blastTol<2.8f) blastTol=2.8f;
        tolerance=Bot_Min(tolerance,blastTol);
    }
    if (shot->antiSaberRim && distance>0.1f)
        tolerance=Bot_Clamp(atan2f(0.015f,distance)*BOT_DEG,Main_bMotsCompat ? 3.2f : 0.45f,tolerance);
    if (error>=tolerance || !Bot_FloorAimAligned(self,shot)) return;
    if (!Bot_GunSafe(self,target,shot,isRifle ? 0.06f : 0.02f)) {
        if (heavy) {
            bot.tele.heavyUnsafe+=bot.frameDt;
            if (!strcmp(bot_unsafeWhy,"muzzle")) {
                if (bot.muzzleBlockSince<=0.0f || bot.now-bot.muzzleBlockAt>0.18f || bot.muzzleBlockWeapon!=weapon)
                    bot.muzzleBlockSince=bot.now;
                bot.muzzleBlockAt=bot.now; bot.muzzleBlockWeapon=weapon;
            }
        }
        return;
    }
    if (heavy) bot.muzzleBlockSince=0.0f;
    if (shot->beam) {
        rdMatrix34 aim=self->orient;
        rdMatrix_PreRotate34(&aim,&self->actorParams.headPYR);
        if (!Bot_BeamHits(self,target,shot->beam,aim.lvec)) return;
    } else if (shot->blast>0) {
        /* Verify actual barrel ray (up to 6 deg off target) does not clip a
           doorframe or wall inside self-blast range. */
        rdMatrix34 aim=self->orient;
        rdMatrix_PreRotate34(&aim,&self->actorParams.headPYR);
        flex_t safeDist=shot->blast+self->collideSize+shot->radius+0.12f;
        rdVector3 barrelEnd={self->position.x+aim.lvec.x*safeDist,
                             self->position.y+aim.lvec.y*safeDist,
                             self->position.z+aim.lvec.z*safeDist};
        int barrelStaticOnly=!Main_bMotsCompat;
        if (!Bot_Clear(self,self->sector,self->position,barrelEnd,shot->radius,barrelStaticOnly)) return;
        rdVector3 muzzle={self->position.x+aim.lvec.x*0.15f+aim.rvec.x*shot->muzzleRight,
                          self->position.y+aim.lvec.y*0.15f+aim.rvec.y*shot->muzzleRight,
                          self->position.z+aim.lvec.z*0.15f+aim.rvec.z*shot->muzzleRight};
        SithSector *mSec=Bot_SectorAt(&muzzle,self->sector);
        rdVector3 muzzleEnd={muzzle.x+aim.lvec.x*(safeDist-0.15f),
                             muzzle.y+aim.lvec.y*(safeDist-0.15f),
                             muzzle.z+aim.lvec.z*(safeDist-0.15f)};
        if (!mSec || !Bot_Clear(self,mSec,muzzle,muzzleEnd,shot->radius,barrelStaticOnly)) return;
    }
    /* Bow primary releases a shot even on an ordinary key-up. Use its
       immediate secondary throughout so a lost target cannot fire that release. */
    int alternate=shot->beam!=NULL || isBow;
    if (isRepeater && sithInventory_GetInventory(self,SITHBIN_POWER)>=3) {
        if (bot.elite && !shot->antiSaberRim && distance>=0.65f && distance<=1.60f &&
            Bot_EnemySaberGuarding(self,target) && Bot_SafeShot(self,target,shot->aim,0,0.12f)) {
            /* Repeater triangle alt-fire (+4 deg, -2.5/-+2.5 deg) straddles
               the 0.052..0.068u unblockable annulus around a guarding saber. */
            alternate=1;
        } else if (!shot->antiSaberRim && distance<1.4f) {
            /* Three rounds instead of one land together only at close range. The
               farthest bolt is four degrees off center, with a 0.0186 muzzle offset. */
            flex_t spreadRadius=0.019f+distance*tanf((4.0f+1.415f*error)/BOT_DEG);
            alternate=(!bot.elite || spreadRadius<=target->collideSize) &&
                Bot_SafeShot(self,target,shot->aim,0,0.12f);
        }
    }
    int saberFlankHit=0;
    if (isSaber && BT_ON(SABER_HEAVY)) {
        /* Pressing either trigger disables stock autoblock: out of contact
           the guard stays up. */
        int heavy=Bot_SaberHeavy(self,target,distance);
        if (heavy<0) { bot.saberGuardWaitSince=0; bot.saberTapTicks=0; return; }
        alternate=heavy;
    } else if (isSaber && bot.elite && !bot.sabersOnly) {
        /* Pressing either trigger disables stock autoblock. Hold guard when
           outside ordinary contact, including while closing on a light blaster. */
        flex_t contact=Bot_Clamp(self->collideSize+target->collideSize,0.08f,0.20f)+0.10f;
        if (distance>contact) { bot.saberGuardWaitSince=0; bot.saberTapTicks=0; return; }
        alternate=(target->actorParams.flags&SITH_AF_IMMOBILE) && self->attach_flags &&
            (!self->puppet || self->puppet->majorMode!=5) && !Bot_ActuallyOnWaterSurface(self) &&
            Bot_CloseSaberOpportunity(self,target,distance) && !Bot_ProtectedNear(self,self->position,0.65f);
    }
    if (isSaber) {
        int prevFire=bot.previous[INPUT_FUNC_FIRE1] || bot.previous[INPUT_FUNC_FIRE2];
        flex_t waitRem=(sithWeapon_fireWait>0.0f) ? (sithWeapon_fireWait-sithTime_g_secGameTime) : 0.0f;
        /* Tap-to-reblock: after releasing a 1-2 tick trigger pulse, keep the
           trigger off during the release window and active fireWait recovery so
           stock weap_saber.cog deactivated: restores our 0x2000 autoblock 0.5s
           after release instead of sending phantom swings during cooldown. */
        if (!prevFire && (bot.now<bot.saberReleaseUntil || waitRem>0.08f)) return;
        if (!prevFire) {
            int enemyGuard=Bot_EnemySaberGuarding(self,target);
            int tslot=Bot_PlayerSlot(target);
            BotPeer *tpeer=tslot>=0 ? Bot_Peer(tslot) : NULL;
            if (enemyGuard) {
                if (bot.saberGuardWaitSince<=0.0f || bot.now-bot.saberGuardWaitSince>1.0f) {
                    bot.saberGuardWaitSince=bot.now;
                    bot.tele.saberGuardWaits++;
                }
                if (bot.now-bot.saberGuardWaitSince<0.28f) return;
                bot.saberGuardWaitSince=0.0f;
            } else {
                /* Guard-bait counter-punish: enemy just dropped 0x2000 to swing! */
                if (tpeer && tpeer->saberGuardDropAt>0.0f && bot.now-tpeer->saberGuardDropAt<0.75f) {
                    bot.tele.saberGuardBaits++;
                    tpeer->saberGuardDropAt=0.0f;
                    saberFlankHit=1;
                } else if (bot.saberGuardWaitSince>0.0f || (target->actorParams.flags&BOT_AF_SABER_AUTOBLOCK)) {
                    saberFlankHit=1;
                }
                bot.saberGuardWaitSince=0.0f;
            }
        }
    }
    /* Release the old mode for one control frame. The stock handler checks
       secondary before primary and may otherwise reactivate both on a swap. */
    if (!bot.previous[alternate ? INPUT_FUNC_FIRE1 : INPUT_FUNC_FIRE2]) {
        int key=alternate ? INPUT_FUNC_FIRE2 : INPUT_FUNC_FIRE1;
        if (isSaber) {
            if (!bot.previous[key]) {
                bot.saberTapTicks=1;
                if (alternate) {
                    bot.tele.saberHeavy++;
                    bot.saberSwingAt=bot.now; bot.saberSwingHeavy=1;
                    bot.saberSwingDir=1; bot.saberSwingSnapped=0;
                    bot.saberWantThrust=0;
                } else {
                    bot.tele.saberLight++;
                    flex_t body=Bot_Clamp(self->collideSize+target->collideSize,0.08f,0.20f);
                    flex_t contact=body+0.10f;
                    int dryGround=(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) &&
                        (!self->puppet || self->puppet->majorMode!=5) &&
                        !Bot_ActuallyOnWaterSurface(self) &&
                        (!self->sector || !(self->sector->flags&SITH_SECTOR_UNDERWATER));
                    /* Stock weap_saber.cog checks VectorX(thrust) BEFORE forward/standing!
                       On the FIRE1 press tick, request clean thrust:
                       - Outer reach (distance > contact - 0.02): STANDING Snap (0.25 len!)
                       - Inner contact: FORWARD Quick-Combo (0.25s/0.25s cadence!) */
                    if (dryGround && !saberFlankHit && distance>=contact-0.01f && distance<=contact+0.06f &&
                        error<18.0f && bot.now>=bot.saberSnapNext) {
                        bot.saberWantThrust=2; /* Standing 0.25-reach snap (<=0.08s trigger window only) */
                        bot.saberSnapNext=bot.now+0.45f;
                        bot.tele.saberSnapReach++;
                    } else if (dryGround && !saberFlankHit) {
                        bot.saberWantThrust=1; /* Forward 0.25s quick-slash combo (full run%) */
                        bot.tele.saberQuickCombo++;
                    } else {
                        bot.saberWantThrust=0;
                    }
                    bot.saberSwingAt=bot.now; bot.saberSwingHeavy=0;
                    bot.saberSwingDir=bot.saberSwingDir>0 ? -1 : 1;
                    bot.saberSwingSnapped=0;
                    bot.tele.saberYawSweeps++;
                }
                if (saberFlankHit) bot.tele.saberFlankSwings++;
                bot.keys[key]=1;
            } else if (bot.saberTapTicks<2) {
                bot.saberTapTicks++;
                bot.saberReleaseUntil=bot.now+(alternate ? 0.58f : (bot.saberWantThrust==1 ? 0.20f : 0.22f));
                bot.keys[key]=1;
            } else {
                bot.saberTapTicks=0;
                bot.saberWantThrust=0;
            }
        } else {
            if (!bot.previous[key]) {
                if (isRail && shot->floorAim) bot.tele.railFloorSplash++;
                if (shot->surfaceSplash) bot.tele.surfaceSplash++;
                if ((bot.now<bot.kiteAirUntil || bot.now<bot.splashHopUntil) && Bot_CombatJumpRecoilGun(weapon)) bot.tele.kiteShots++;
            }
            bot.keys[key]=1;
        }
    }
}

/* Log only changes in the final attack input, after Force and navigation
   have had their say. This records a requested mode, not a shot or a hit. */
static void Bot_TraceFireInput(SithThing *self)
{
    if (!bot.traceForce || bot.now<bot.nextFireTrace ||
        (!bot.keys[INPUT_FUNC_FIRE1] && !bot.keys[INPUT_FUNC_FIRE2])) return;
    int weapon=sithInventory_GetCurrentWeapon(self), alternate=!!bot.keys[INPUT_FUNC_FIRE2];
    int mode=weapon*2+alternate;
    if (mode==bot.tracedFireMode) return;
    bot.tracedFireMode=mode; bot.nextFireTrace=bot.now+0.50f;
    fprintf(stderr,"BOT_FIRE_INPUT name=%s t=%.2f weapon=%d alternate=%d\n",
            bot.name,(double)bot.now,weapon,alternate);
    fflush(stderr);
}

static int Bot_SelectWeapon(SithThing *self, flex_t distance)
{
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) return Bot_MotsSelectWeapon(self,distance);
#endif
    int chosen=0, current=sithInventory_GetCurrentWeapon(self);
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) return current;
#endif
    flex_t best=-1e9f;
    if (nav.minePhase || nav.thermalPhase || nav.breakPhase) return current; /* ordnance/grate owns the selection */
    SithThing *target=Bot_KineticEnemyAllowed(self,bot.targetSlot) ? jkPlayer_playerInfos[bot.targetSlot].pLocalPlayer : NULL;
    if (bot.now<bot.saberGuardUntil && !Bot_HasHeavierGun(self) && Bot_HasWeapon(self,SITHBIN_LIGHTSABER) &&
        !(self->sector->flags&SITH_SECTOR_UNDERWATER) && !Bot_EnemySplashThreat(self,target)) {
        if (current!=SITHBIN_LIGHTSABER &&
            (bot.now>=bot.nextSelect || !bot.previous[INPUT_FUNC_SELECT1+SITHBIN_LIGHTSABER-1])) {
#ifdef JKBOT_MOTS_ACTIVE
            Bot_RequestWeaponSelect(self,SITHBIN_LIGHTSABER);
#else
            bot.keys[INPUT_FUNC_SELECT1+SITHBIN_LIGHTSABER-1]=1;
#endif
            bot.nextSelect=bot.now+0.35f;
        }
        return current;
    }
    int guns=bot.elite && !bot.sabersOnly && !(companion.policy.mode && companion.policy.weapon);
    int hasRealGun=Bot_HasWeapon(self,SITHBIN_STORMTROOPER_RIFLE) ||
        Bot_HasWeapon(self,SITHBIN_TUSKEN_PROD) ||
        Bot_HasWeapon(self,SITHBIN_REPEATER) ||
        Bot_HasWeapon(self,SITHBIN_RAIL_DETONATOR) ||
        Bot_HasWeapon(self,SITHBIN_CONCUSSION_RIFLE);
    int spawnSaberFF=guns && bot.forceEnabled && !hasRealGun &&
        Bot_HasWeapon(self,SITHBIN_LIGHTSABER) &&
        !(self->sector->flags&SITH_SECTOR_UNDERWATER);
    int readyHeavy=guns && !target && (Bot_HasWeapon(self,SITHBIN_CONCUSSION_RIFLE) ||
                                       Bot_HasWeapon(self,SITHBIN_RAIL_DETONATOR));
    /* heavy_hold: a combat jump does not put a heavy gun away; it only holds fire. */
    int hold=BT_ON(HEAVY_HOLD);
    int airHeavyOk=botMidairFireCommit && Bot_AirRecoilSafe(self);
    SithThing *concBeam=bot.elite ? Bot_ConcBeam() : NULL;
    const char *why="score";
    if (!target && !readyHeavy && !(nav.combatJumpUntil>bot.now && Bot_CombatJumpRecoilGun(current) && !hold && !airHeavyOk) &&
        !bot.sabersOnly && current>=SITHBIN_BRYARPISTOL && current<=SITHBIN_CONCUSSION_RIFLE &&
        !(guns && (current==SITHBIN_BRYARPISTOL || current==SITHBIN_LIGHTSABER)) &&
        current!=SITHBIN_THERMAL_DETONATOR && current!=SITHBIN_SEQUENCER_CHARGE &&
        (!companion.policy.mode || !companion.policy.weapon || companion.policy.weapon==current) &&
        Bot_HasWeapon(self,current)) return current;
    for (int weapon=1;weapon<=10;weapon++) {
        int concBeamReady=weapon==SITHBIN_CONCUSSION_RIFLE && concBeam && target && distance<=concBeam->weaponParams.range;
        if ((nav.combatJumpUntil>bot.now && Bot_CombatJumpRecoilGun(weapon) && !(hold && weapon==current) && !airHeavyOk && !concBeamReady) ||
            !Bot_HasWeapon(self,weapon) || (bot.sabersOnly && weapon!=SITHBIN_LIGHTSABER)) continue;
        /* Mines/hand grenades need authored traps and ballistic arcs; do not
           blindly drop them in crowds. All ordinary guns have a policy below. */
        if (weapon==SITHBIN_THERMAL_DETONATOR || weapon==SITHBIN_SEQUENCER_CHARGE) continue;
        flex_t score=0;
        switch (weapon) {
            case SITHBIN_FISTS: score=distance<0.25f ? 12 : -20; break;
            case SITHBIN_LIGHTSABER:
                if (guns) {
                    /* Super-Grip close execution: instant swap to Saber for 160-dmg heavy slash! */
                    if (target && Bot_ActiveCompetitiveGrip(self) && distance<0.55f &&
                        !(self->sector->flags&SITH_SECTOR_UNDERWATER) && !Bot_SaberAllyHazard(self,NULL))
                        score=110;
                    else if (Bot_CloseSaberOpportunity(self,target,distance)) score=95;
                    else if (spawnSaberFF) {
                        /* On FF spawn with no real gun yet, prefer Lightsaber over
                           Bryar while roaming (free 0x2000 autoblock) and in close/mid
                           fights against non-splash opponents; keep Bryar for long
                           pokes (>1.8u) or vs splash guns (Conc/Rail). */
                        if (!target) score=38;
                        else if (!Bot_EnemySplashThreat(self,target) && distance<1.8f) score=42;
                        else score=20;
                    } else score=20;
                } else score=distance<0.60f ? 95 : distance<1.0f ? 55 : 5;
                break;
            case SITHBIN_BRYARPISTOL: score=!guns && distance>4.0f ? 55 : 32; break;
            case SITHBIN_STORMTROOPER_RIFLE: score=distance<3.5f ? 63 : 40; break;
            case SITHBIN_REPEATER: score=distance<2.0f ? 77 : distance<4 ? 60 : 35; break;
            case SITHBIN_TUSKEN_PROD:
                score=distance>2 && distance<7 ? 65 : 45;
                if (guns && target && !Bot_BowSafe(self,target,target->position)) score=24;
                break;
            case SITHBIN_CONCUSSION_RIFLE: score=88; break;
            case SITHBIN_RAIL_DETONATOR:
                score=guns ? (distance<9 ? 85 : 66) : (distance<9 ? 72 : 35);
                if (target && self->attach_flags && !Bot_AirRecoilSafe(self)) score=45;
                break;
        }
        if (companion.policy.mode && companion.policy.weapon==weapon && score>0)
            score+=24.0f;
        if (weapon==SITHBIN_CONCUSSION_RIFLE || weapon==SITHBIN_RAIL_DETONATOR) {
            if (target) {
                BotGunShot shot=Bot_ChooseGunShot(self,target,weapon);
                if (!Bot_GunSafe(self,target,&shot,guns ? 0.02f : 0)) {
                    const char *reason=bot_unsafeWhy;
                    if (weapon==current) why=*reason ? reason : "unsafe";
                    SithThing *beam=weapon==SITHBIN_CONCUSSION_RIFLE && bot.elite ? Bot_ConcBeam() : NULL;
                    /* Splash on the shooter or an ally is a reason to change guns.
                       A path blocked this instant blocks any gun: hold briefly while
                       strafing left to clear a doorframe, then switch if still blocked >0.25s. */
                    int muzzleStuck=!strcmp(reason,"muzzle") && bot.muzzleBlockSince>0.0f &&
                        bot.muzzleBlockWeapon==weapon && bot.now-bot.muzzleBlockSince>0.25f &&
                        sithCollision_HasLOS(self,target,0);
                    int blocked=(!strcmp(reason,"muzzle") && !muzzleStuck) || !strcmp(reason,"line");
                    int keep=hold && ((beam && distance<=beam->weaponParams.range) || blocked ||
                                      !sithCollision_HasLOS(self,target,0));
                    if (!keep) continue;
                }
            } else if (!readyHeavy) continue;
        }
        /* Keep range boundaries stable, but let starter pistol (or spawn saber
           once a real gun is picked up) yield immediately to upgrades. */
        if (weapon==current && !(guns && (weapon==SITHBIN_BRYARPISTOL || (weapon==SITHBIN_LIGHTSABER && hasRealGun)))) score+=7;
        if (score>best) { best=score; chosen=weapon; }
    }
    if (chosen && current!=chosen && bot.now>=bot.nextSelect) {
#ifdef JKBOT_MOTS_ACTIVE
        Bot_RequestWeaponSelect(self,chosen);
#else
        bot.keys[INPUT_FUNC_SELECT1+chosen-1]=1;
#endif
        bot.nextSelect=bot.now+0.8f;
        Bot_BrainWeapon(self,current,chosen,best,distance,
            target ? sithCollision_HasLOS(self,target,0) : 0,nav.combatJumpUntil>bot.now,
            Bot_HasWeapon(self,current) ? why : "ammo");
        if (target && Bot_CombatJumpRecoilGun(current)) {
            bot.tele.heavySwitch++;
            fprintf(stderr,"BOT_SWITCH name=%s from=%d to=%d dist=%.2f los=%d air=%d why=%s\n",bot.name,current,chosen,
                (double)distance,sithCollision_HasLOS(self,target,0),nav.combatJumpUntil>bot.now,
                Bot_HasWeapon(self,current) ? why : "ammo");
        }
    }
    return current;
}
