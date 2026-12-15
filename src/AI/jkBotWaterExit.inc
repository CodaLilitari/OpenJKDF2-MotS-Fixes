/* Copyright (c) 2026 Coda Lilitari. SPDX-License-Identifier: MIT */
/* Arc segments are short enough that the ordinary steering probe's endpoint
   tolerance could hide a rim hit. Check their complete swept volume. */
static int Bot_WaterClearNorm(SithSector *sector,rdVector3 from,rdVector3 to,flex_t radius,rdVector3 *hitNormOut)
{
    if (hitNormOut) *hitNormOut=(rdVector3){0,0,0};
    rdVector3 dir=Bot_Sub(to,from);
    flex_t length=Bot_Len(dir);
    if (length<0.00001f) return 1;
    dir.x/=length; dir.y/=length; dir.z/=length;
    sithCollision_SearchForCollisions(sector,NULL,&from,&dir,length,radius,RAYCAST_200|RAYCAST_2000);
    int clear=1;
    SithCollision *hit;
    while ((hit=sithCollision_PopStack())) {
        if (hit->distance>length) continue;
        if ((hit->type&SITHCOLLISION_WORLD) ||
            ((hit->type&SITHCOLLISION_THING) && Bot_StaticFixture(hit->pThingCollided))) {
            if (hitNormOut) {
                rdVector3 n=hit->hitNorm;
                if (Bot_Len(n)<0.1f && (hit->type&SITHCOLLISION_WORLD) && hit->surface)
                    n=hit->surface->surfaceInfo.face.normal;
                *hitNormOut=n;
            }
            clear=0; break;
        }
        if ((hit->type&SITHCOLLISION_ADJOINCROSS) && hit->surface && hit->surface->pAdjoin) {
            SithSurfaceAdjoin *a=hit->surface->pAdjoin;
            if (!Bot_SectorSafe(a->sector) || !(a->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) ||
                (a->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY)) { clear=0; break; }
        }
    }
    sithCollision_DecreaseStackLevel();
    return clear;
}

static int Bot_WaterClear(SithSector *sector,rdVector3 from,rdVector3 to,flex_t radius)
{
    return Bot_WaterClearNorm(sector,from,to,radius,NULL);
}

/* A surface jump uses ordinary JUMP at the real water/air boundary.
   An underwater waypoint is not itself a jump launch point. */
static int Bot_WaterSurface(const BotNode *wet, flex_t radius, rdVector3 *surface)
{
    rdVector3 up={0,0,1};
    int found=0;
    sithCollision_SearchForCollisions(wet->sector,NULL,&wet->pos,&up,0.62f,0,RAYCAST_1);
    SithCollision *hit;
    while ((hit=sithCollision_PopStack())) {
        if (hit->type&SITHCOLLISION_WORLD) break;
        if (!(hit->type&SITHCOLLISION_ADJOINCROSS) || !hit->surface || !hit->surface->pAdjoin) continue;
        SithSurfaceAdjoin *adjoin=hit->surface->pAdjoin;
        if (!(adjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) || (adjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) ||
            !Bot_SectorSafe(adjoin->sector)) break;
        if (adjoin->sector->flags&SITH_SECTOR_UNDERWATER) continue;
        if (hit->surface->surfaceInfo.face.normal.z < -0.85f) {
            *surface=wet->pos; surface->z+=hit->distance;
            found=1;
        }
        break;
    }
    sithCollision_DecreaseStackLevel();
    if (!found) return 0;
    rdVector3 above=*surface; above.z+=radius;
    return Bot_WaterClear(wet->sector,wet->pos,above,radius);
}

/* Stock unattached controls apply full forward thrust, scaled by 0.6 in
   water or 0.3 in air. Sample both sides of the boundary in 20-ms steps. */
static int Bot_WaterFlight(SithThing *self,const BotNode *wet,const BotNode *dry,
                           rdVector3 start,flex_t surfaceZ,flex_t initialSpeed,flex_t sideSpeed,flex_t initialZ,flex_t *seconds)
{
    const flex_t dt=0.02f,drag=self->physicsParams.airDrag,radius=self->moveSize;
    rdVector3 direction=Bot_Sub(dry->pos,start), previous=start, points[51];
    flex_t distance=Bot_Horizontal(direction);
    if (distance<0.04f) return 0;
    direction.x/=distance; direction.y/=distance;
    flex_t speed=initialSpeed, vz=nav.jumpVelocity+initialZ, along=0, lateral=0;
    int last=0;
    for (int i=1;i<=50;i++) {
        int submerged=previous.z<surfaceZ;
        flex_t decay=1.0f-dt*drag*(submerged ? 4.0f : 1.0f);
        speed=speed*decay+dt*self->actorParams.maxThrust*(submerged ? 0.6f : 0.3f);
        sideSpeed*=decay;
        vz=vz*decay-dt*bot.world->gravity*(submerged ? self->physicsParams.buoyancy : 1.0f);
        flex_t z=previous.z+dt*vz;
        int lands=vz<0 && z<=dry->pos.z;
        if (lands && previous.z<=dry->pos.z) return 0;
        flex_t step=lands ? (dry->pos.z-previous.z)/vz : dt;
        along+=speed*step; lateral+=sideSpeed*step;
        points[i]=(rdVector3){start.x+along*direction.x-lateral*direction.y,
            start.y+along*direction.y+lateral*direction.x,previous.z+step*vz};
        if (lands) {
            if (fabsf(along-distance)>0.16f) return 0;
            *seconds=(i-1)*dt+step; last=i; break;
        }
        previous=points[i];
    }
    if (!last) return 0;
    SithSector *sector=wet->sector;
    previous=start;
    for (int i=1;i<=last;i++) {
        if (!Bot_WaterClear(sector,previous,points[i],radius)) return 0;
        sector=Bot_SectorAt(&points[i],sector);
        if (!Bot_SectorSafe(sector) || (sector->flags&(SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY))) return 0;
        previous=points[i];
    }
    rdVector3 landing; SithSector *support;
    if (sector!=dry->sector ||
        !sithIntersect_IsSphereInSector(&previous,radius,sector) ||
        !Bot_Floor(previous,sector,BOT_FOOT_HEIGHT+0.04f,&landing,&support) ||
        support!=sector || fabsf(landing.z-previous.z)>=0.035f) return 0;
    if (Bot_WaterClear(sector,previous,dry->pos,radius)) return 1;
    BotNode actual={.pos=landing,.sector=support}; int drop=0;
    return Bot_Horizontal(Bot_Sub(dry->pos,landing))<=0.18f &&
        Bot_WalkableSpan(&actual,(BotNode *)dry,&drop,0.001f) && !drop;
}

/* FindFloor retries a missed center ray using the player radius. A bank rim
   can support a landing before the center passes over its top face. */
static int Bot_BankRimSupport(SithThing *self,rdVector3 pos,BotNode *dry,rdVector3 *standing)
{
    rdVector3 down={0,0,-1};
    int flags=RAYCAST_10|RAYCAST_2000|RAYCAST_800|RAYCAST_2;
    for (int pass=0;pass<2;pass++) {
        flex_t radius=pass ? self->moveSize : 0.0f;
        sithCollision_SearchForCollisions(dry->sector,NULL,&pos,&down,self->moveSize+0.005f,radius,flags);
        SithCollision *hit;
        while ((hit=sithCollision_PopStack())) {
            /* This predictor only accepts the dry world face. A standable
               thing can consume FindFloor's center or radius query first. */
            if ((hit->type&SITHCOLLISION_THING) && hit->pThingCollided!=self) {
                sithCollision_DecreaseStackLevel();
                return 0;
            }
            if (!(hit->type&SITHCOLLISION_WORLD)) continue;
            SithSurface *face=hit->surface;
            sithCollision_DecreaseStackLevel();
            if (!face || face->pSector!=dry->sector || face->surfaceInfo.face.normal.z<=0.85f ||
                (face->flags&(SITH_SURFACE_WATER|SITH_SURFACE_VERYDEEPWATER))) return 0;
            rdVector3 vertex=bot.world->aVertices[face->surfaceInfo.face.vertexPosIdx[0]];
            rdVector3 normal=face->surfaceInfo.face.normal;
            *standing=pos;
            standing->z=vertex.z-((pos.x-vertex.x)*normal.x+(pos.y-vertex.y)*normal.y)/normal.z+BOT_FOOT_HEIGHT;
            return 1;
        }
        sithCollision_DecreaseStackLevel();
    }
    return 0;
}

/* Verify the live jump against a dry floor contact and the short supported
   walk from that contact to the graph anchor. Stock physics repeatedly scales
   the same acceleration between control reads in stepped multiplayer. */
static int Bot_WaterLanding(SithThing *self,const BotNode *wet,BotNode *dry,
                            flex_t speed,flex_t lateral,flex_t *seconds)
{
    if (self->physicsParams.flags&SITH_PF_CROUCHING) return 0;
    if (bot.physicsStep<=0 || bot.frameDt<=0) return 0;
    flex_t dt=bot.physicsStep, control=Bot_Max(dt,bot.frameDt);
    flex_t surface=self->position.z+self->field_48, contact=dry->pos.z-BOT_FOOT_HEIGHT+self->moveSize+0.001f;
    rdVector3 direction=Bot_Sub(dry->pos,self->position);
    flex_t distance=Bot_Horizontal(direction);
    if (distance<0.04f) return 0;
    direction.x/=distance; direction.y/=distance;
    flex_t vz=self->physicsParams.vel.z+nav.jumpVelocity, nextControl=0, thrust=0;
    rdVector3 pos=self->position, swept=pos;
    SithSector *sector=wet->sector;
    for (int i=0;i*dt<1.0f;i++) {
        flex_t time=i*dt;
        if (time+0.5f*dt>=nextControl) {
            thrust=self->actorParams.maxThrust;
            nextControl+=control;
        }
        int water=pos.z<surface;
        flex_t decay=1.0f-dt*self->physicsParams.airDrag*(water ? 4.0f : 1.0f);
        thrust*=water ? 0.6f : 0.3f;
        speed=speed*decay+dt*thrust; lateral*=decay;
        vz=vz*decay-dt*bot.world->gravity*(water ? self->physicsParams.buoyancy : 1.0f);
        int landing=vz<0 && pos.z+dt*vz<=contact;
        if (landing && pos.z<contact) return 0;
        flex_t step=landing ? (contact-pos.z)/vz : dt;
        pos.x+=step*(speed*direction.x-lateral*direction.y);
        pos.y+=step*(speed*direction.y+lateral*direction.x); pos.z+=step*vz;
        if (!landing && (i%3)!=2) continue;
        if (!Bot_WaterClear(sector,swept,pos,self->moveSize)) return 0;
        sector=Bot_SectorAt(&pos,sector); swept=pos;
        if (!Bot_SectorSafe(sector) || (sector->flags&(SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY))) return 0;
        if (landing) {
            rdVector3 floor; SithSector *support;
            if (sector!=dry->sector) return 0;
            if (!Bot_Floor(pos,sector,BOT_FOOT_HEIGHT+0.04f,&floor,&support)) {
                if (vz < -2.0f || !(self->physicsParams.flags&SITH_PF_FLOORSTICK) ||
                    !Bot_BankRimSupport(self,pos,dry,&floor)) return 0;
                support=dry->sector;
            }
            if (support!=dry->sector || fabsf(floor.z-dry->pos.z)>0.025f) return 0;
            BotNode actual={.pos=floor,.sector=support}; int drop=0;
            flex_t walk=Bot_Horizontal(Bot_Sub(dry->pos,floor));
            if (walk>0.16f || (walk>=0.001f && (!Bot_WalkableSpan(&actual,dry,&drop,0.001f) || drop))) return 0;
            *seconds=time+step; return 1;
        }
    }
    return 0;
}

static int Bot_WaterExitArc(const BotNode *wet,const BotNode *dry,rdVector3 *launch,flex_t *duration)
{
    SithThing *self=sithPlayer_g_pLocalPlayerThing;
    if (!self || !Bot_SectorSafe(wet->sector) || !Bot_SectorSafe(dry->sector) ||
        !(wet->sector->flags&SITH_SECTOR_UNDERWATER) ||
        ((wet->sector->flags|dry->sector->flags)&(SITH_SECTOR_NOGRAVITY|SITH_SECTOR_USETHRUST)) ||
        (dry->sector->flags&SITH_SECTOR_UNDERWATER)) return 0;
    flex_t radius=self->moveSize, drag=self->physicsParams.airDrag;
    rdVector3 direction=Bot_Sub(dry->pos,wet->pos);
    flex_t distance=Bot_Horizontal(direction);
    if (!(radius>=0.02f && radius<=0.25f && distance>=0.08f && distance<=0.78f &&
          direction.z>0 && direction.z<=0.70f && nav.jumpVelocity>0 && nav.maxRunSpeed>0 &&
          self->actorParams.maxThrust>0 && drag>=0 && drag<10 && bot.world->gravity>0) ||
        !Bot_WaterSurface(wet,radius,launch)) return 0;
    direction.x/=distance; direction.y/=distance;
    flex_t surfaceZ=launch->z;
    launch->z=Bot_Max(wet->pos.z,surfaceZ-0.025f);
    if (dry->pos.z<=launch->z || !sithIntersect_IsSphereInSector(&dry->pos,radius,dry->sector)) return 0;
    rdVector3 floor; SithSector *support;
    if (!Bot_Floor(dry->pos,dry->sector,BOT_FOOT_HEIGHT+0.04f,&floor,&support) ||
        support!=dry->sector || fabsf(floor.z-dry->pos.z)>0.03f) return 0;
    /* Build momentum along the surface before asking for a fresh jump,
       including fine offsets for tight vertical water chimneys (e.g. m10 sec 54). */
    rdVector3 center=*launch;
    static const flex_t backOffs[]={0.16f,0.10f,0.06f,0.02f,0.0f};
    for (unsigned bi=0;bi<sizeof(backOffs)/sizeof(backOffs[0]);bi++) {
        rdVector3 start={center.x-direction.x*backOffs[bi],center.y-direction.y*backOffs[bi],center.z};
        if (Bot_SectorAt(&start,wet->sector)!=wet->sector || !Bot_WaterClear(wet->sector,center,start,radius)) continue;
        *launch=start;
        flex_t speed=0,along=0;
        for (int i=0;i<45 && along<distance-0.04f;i++) {
            if (Bot_WaterFlight(self,wet,dry,*launch,surfaceZ,speed,0,0,duration)) { *launch=start; return 1; }
            speed=speed*(1.0f-0.02f*4.0f*drag)+0.02f*0.6f*self->actorParams.maxThrust;
            along+=0.02f*speed;
            rdVector3 next={start.x+direction.x*along,start.y+direction.y*along,start.z};
            if (!Bot_WaterClear(wet->sector,*launch,next,radius) || Bot_SectorAt(&next,wet->sector)!=wet->sector) break;
            *launch=next;
        }
    }
    return 0;
}
