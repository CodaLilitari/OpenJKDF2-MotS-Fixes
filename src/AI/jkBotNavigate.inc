/* Movement execution for jkBotNavigation.inc; ordinary inputs only. */
/* Stock FreeCam tilts forward thrust with head pitch. Keep the extra
   upward stroke inside checked water clearance, including its lateral drift. */
static void Bot_SwimUp(SithThing *self)
{
    if (self->actorParams.headPYR.x<=55 || Bot_ActuallyOnWaterSurface(self)) return;
    flex_t pitch=self->actorParams.headPYR.x/BOT_DEG;
    rdVector3 up=self->position;
    flex_t reach=0.16f*cosf(pitch);
    up.x+=self->orient.lvec.x*reach; up.y+=self->orient.lvec.y*reach;
    up.z+=0.16f*sinf(pitch);
    if (Bot_WaterClear(self->sector,self->position,up,self->moveSize)) bot.axes[INPUT_FUNC_FORWARD]=1;
}

/* When a swim route is obstructed, a directly reachable breathing surface
   takes precedence. Recheck the open column as the swimmer drifts. */
static int Bot_SeekSurface(SithThing *self)
{
    nav.seekingSurface=0;
    if (!Bot_NeedsAir(self) || !self->actorParams.endurance ||
        Bot_ActuallyOnWaterSurface(self)) return 0;
    BotNode actual={.pos=self->position,.sector=self->sector};
    rdVector3 surface;
    if (!Bot_WaterSurface(&actual,self->moveSize,&surface)) return 0;
    surface.x+=self->orient.lvec.x*0.01f; surface.y+=self->orient.lvec.y*0.01f;
    bot.followingRoute=0; bot.routeAim=1;
    Bot_Aim(self,surface,0); Bot_SwimUp(self);
    bot.keys[INPUT_FUNC_JUMP]=1; nav.seekingSurface=1;
    return 1;
}

/* Match the acceleration used to validate a precision jump even if stock
   Speed activates or expires between two control frames. */
static flex_t Bot_PrecisionThrottle(SithThing *self)
{
    flex_t thrust=self->actorParams.maxThrust, extra=self->actorParams.extraSpeed;
    return extra>0 && thrust>0 ? thrust/(thrust+extra) : 1.0f;
}

static int Bot_NavDirectMove(SithThing *self, rdVector3 target, int swim)
{
    rdVector3 delta=Bot_Sub(target,self->position);
    flex_t horizontal=Bot_Horizontal(delta), length=Bot_Len(delta);
    if (length<0.025f) return 1;
    rdVector3 probe=Bot_Mix(self->position,target,Bot_Min(1.0f,0.16f/length));
    if (!Bot_Clear(self,self->sector,self->position,probe,self->collideSize*0.8f,0)) return 0;
    if (horizontal>0.035f) {
        bot.tele.moved=1;
        rdVector3 direction={delta.x/horizontal,delta.y/horizontal,0};
        flex_t throttle=horizontal<0.13f ? 0.4f : 1.0f;
        flex_t minFwd=(!swim && !self->attach_flags) ? -1.0f : -0.65f;
        bot.axes[INPUT_FUNC_FORWARD]=Bot_Clamp(Bot_Dot(direction,self->orient.lvec)*throttle,minFwd,1.0f);
        bot.axes[INPUT_FUNC_SLIDE]=Bot_Clamp(Bot_Dot(direction,self->orient.rvec)*throttle,-1.0f,1.0f);
        if (!swim && nav.jumpUntil>bot.now) {
            flex_t scale=Bot_PrecisionThrottle(self);
            bot.axes[INPUT_FUNC_FORWARD]*=scale;
            bot.axes[INPUT_FUNC_SLIDE]*=scale;
        }
    }
    if (swim && BT_ON(SWIM_PITCH) && (self->sector->flags&SITH_SECTOR_UNDERWATER) &&
        !Bot_ActuallyOnWaterSurface(self) && fabsf(delta.z)>0.20f && fabsf(delta.z)>1.5f*horizontal) {
        /* Stock swimming thrusts along the view, twice as hard as the rise
           and sink keys. Look up or down a steep leg and push forward. */
        flex_t want=Bot_Clamp(atan2f(delta.z,Bot_Max(horizontal,0.02f))*BOT_DEG,-75.0f,75.0f);
        flex_t pitch=self->actorParams.headPYR.x/BOT_DEG;
        bot.axes[INPUT_FUNC_PITCH]=Bot_Clamp((want-self->actorParams.headPYR.x)*4.0f/90.0f,-0.8f,0.8f);
        if (self->actorParams.headPYR.x*delta.z>0 && fabsf(self->actorParams.headPYR.x)>35) {
            rdVector3 ahead=self->position;
            ahead.x+=0.16f*cosf(pitch)*self->orient.lvec.x; ahead.y+=0.16f*cosf(pitch)*self->orient.lvec.y;
            ahead.z+=0.16f*sinf(pitch);
            if (Bot_WaterClear(self->sector,self->position,ahead,self->moveSize)) { bot.axes[INPUT_FUNC_FORWARD]=1; bot.tele.pitched+=bot.frameDt; }
        }
    }
    if (swim) {
        if (delta.z>0.05f) {
            if (Bot_NeedsAir(self) && delta.z>0.16f &&
                (horizontal<0.035f || Bot_Dot(delta,self->orient.lvec)>0.5f*horizontal))
                Bot_SwimUp(self);
            /* Surface jump needs a fresh key press; underwater ascent may be held. */
            if (!(self->physicsParams.flags&SITH_PF_ONWATERSURFACE) || fmodf(bot.now,0.5f)<0.32f)
                bot.keys[INPUT_FUNC_JUMP]=1;
        } else if (delta.z < -0.05f) bot.keys[INPUT_FUNC_DUCK]=1;
    }
    return 1;
}

static int Bot_EnterWater(SithThing *self, const BotNode *node, int mode, int from)
{
    if ((self->sector->flags&SITH_SECTOR_UNDERWATER) || !(node->sector->flags&SITH_SECTOR_UNDERWATER)) return 0;
    if (Bot_DeferSupplyApproaches(self) && Bot_ApproachDeferred(Bot_ApproachBank(self),node->sector)) {
        SithThing *gear=Bot_NavThing(bot.armItem-1);
        int optional=Bot_OptionalSupply(self,gear);
        if (!gear && !nav.pursuitNet && nav.objective==BOT_OBJECTIVE_NONE &&
            bot.goal>=0 && bot.goal<bot.nNodes && nav.supplyApproach.lastResortGoal!=bot.goal+1) {
            BotNode *goal=&bot.nodes[bot.goal];
            optional=Bot_OptionalPatrolNode(self,goal,Bot_ItemValue(self,goal->item));
        }
        if (optional) {
            /* This older route may have been valid before recovery/rearming. */
            bot.goal=-1; bot.routeCount=bot.routePos=0; bot.armNext=bot.nextPlan=0;
            return 1;
        }
    }
    BotNode actual={.pos=self->position,.sector=self->sector};
    if (Bot_WaterEntry(&actual,node)) {
        rdVector3 opening=node->pos; opening.z=self->position.z;
        Bot_NavDirectMove(self,opening,0); return 1;
    }
    if (mode==BOT_ROUTE_WATER_ENTRY && self->attach_flags) {
        /* First edges start at a graph anchor, which may still lie ahead.
           Approach it on supported ground before retrying the water entry. */
        if (from>=0 && bot.nodes[from].sector==self->sector) {
            BotNode *anchor=&bot.nodes[from];
            rdVector3 toward=Bot_Sub(anchor->pos,self->position);
            int drop=0;
            if (Bot_WaterEntry(anchor,node) && Bot_WalkableSpan(&actual,anchor,&drop,0.001f) && !drop) {
                Bot_Move(self,toward,0);
                return 1;
            }
        }
        bot.goal=-1; bot.nextPlan=0; return 1;
    }
    return 0;
}

/* Only ordinary movement axes are used throughout the swim run-up and jump. */
static void Bot_WaterSteer(SithThing *self,rdVector3 direction)
{
    /* Stock Force Speed adds to the actor's thrust. Use the same planned
       acceleration by easing the analog input during this precision jump. */
    flex_t throttle=Bot_PrecisionThrottle(self);
    bot.axes[INPUT_FUNC_FORWARD]=Bot_Clamp(Bot_Dot(direction,self->orient.lvec),-1,1)*throttle;
    bot.axes[INPUT_FUNC_SLIDE]=Bot_Clamp(Bot_Dot(direction,self->orient.rvec)/0.7f,-1,1)*throttle;
}

/* water_fight: swim along a direction while the view stays on a fight. The
   stock swim pushes forward along the view (head pitch tilts it, except on
   the surface), strafes at 0.7 along the body's right, and rises or sinks at
   half thrust on jump or crouch. Solve those keys for the wanted direction. */
static void Bot_SwimThrust(SithThing *self,rdVector3 want)
{
    flex_t length=Bot_Len(want);
    if (length<0.025f) { bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0; return; }
    want.x/=length; want.y/=length; want.z/=length;
    int surface=(self->physicsParams.flags&SITH_PF_ONWATERSURFACE)!=0;
    flex_t pitch=surface ? 0 : self->actorParams.headPYR.x/BOT_DEG, c=cosf(pitch), s=sinf(pitch);
    if (c<0.35f) return; /* looking steeply up or down: keep the route's own keys */
    flex_t forward=Bot_Dot(want,self->orient.lvec)/c, slide=Bot_Dot(want,self->orient.rvec)/0.7f;
    flex_t scale=Bot_Max(1.0f,Bot_Max(fabsf(forward),fabsf(slide)));
    forward/=scale; slide/=scale;
    flex_t rise=want.z/scale-forward*s; /* what the jump and crouch keys must add */
    bot.axes[INPUT_FUNC_FORWARD]=Bot_Clamp(forward,-1,1);
    bot.axes[INPUT_FUNC_SLIDE]=Bot_Clamp(slide,-1,1);
    bot.keys[INPUT_FUNC_JUMP]=!surface && rise>0.25f;
    bot.keys[INPUT_FUNC_DUCK]=rise<-0.25f;
}

/* water_fight: the climb out needs full thrust along the line to the bank,
   not a particular facing. Forward and strafe together give it with the
   body turned up to 43 degrees off that line, facing either way along it,
   and on the surface or in the air the head pitch tilts nothing. Look as
   near the shot as that allows. Under the surface the pitch tilts the
   stroke, so the swimmer stays level and faces the bank. */
static void Bot_ExitAim(SithThing *self,rdVector3 bank,rdVector3 line)
{
    int submerged=(self->sector->flags&SITH_SECTOR_UNDERWATER) && !(self->physicsParams.flags&SITH_PF_ONWATERSURFACE);
    rdVector3 d=Bot_Sub(nav.exitLook,self->position);
    flex_t h=Bot_Horizontal(d);
    if (!nav.exitLookValid || submerged || h<0.01f || Bot_Horizontal(line)<0.5f) { Bot_Aim(self,bank,0); return; }
    const flex_t limit=0.75f, pi=3.14159265f;
    flex_t want=atan2f(d.y,d.x), along=atan2f(line.y,line.x), off=want-along, chosen=want;
    while (off>pi) off-=2*pi;
    while (off<=-pi) off+=2*pi;
    if (fabsf(off)>limit && fabsf(off)<pi-limit) {
        flex_t sign=off>0 ? 1.0f : -1.0f;
        chosen=fabsf(off)<pi/2 ? along+sign*limit : along+sign*(pi-limit);
    }
    rdVector3 at={self->position.x+cosf(chosen)*h,self->position.y+sinf(chosen)*h,nav.exitLook.z};
    Bot_Aim(self,at,0);
}

/* Is the body headed so the forward and strafe keys can push along the line
   to the bank at full thrust? The old exit insisted on facing it, level. */
static int Bot_ExitHeaded(SithThing *self,rdVector3 toward)
{
    if (!BT_ON(WATER_FIGHT))
        return fabsf(self->actorParams.headPYR.x)<=5 && Bot_Dot(toward,self->orient.lvec)>=0.97f;
    return fabsf(toward.x*self->orient.lvec.y-toward.y*self->orient.lvec.x)<=0.69f;
}

/* water_fight: two swimmers settling on one launch spot shove each other and
   neither leaves. The spot belongs to whoever is nearer it; anyone standing
   on the landing also blocks it. */
static int Bot_ExitTaken(SithThing *self,const BotNode *dry)
{
    flex_t mine=Bot_Horizontal(Bot_Sub(nav.waterExitStart,self->position));
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        SithPlayer *p=&jkPlayer_playerInfos[i]; SithThing *t=p->pLocalPlayer;
        if (!(p->flags&1) || !p->playerNetId || !t || t==self || t->type!=SITH_THING_PLAYER ||
            (t->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED))) continue;
        flex_t room=self->moveSize+t->moveSize+0.06f;
        rdVector3 at=Bot_Sub(t->position,nav.waterExitStart);
        flex_t theirs=Bot_Horizontal(at);
        if (Bot_Distance(t->position,dry->pos)<room) return 1;
        if (fabsf(at.z)<0.35f && theirs<room+0.08f &&
            (theirs<mine || (theirs==mine && t->idx<self->idx))) return 1;
    }
    return 0;
}

static int Bot_StockWaterMotion(SithThing *self)
{
    uint32_t required=SITH_PF_USETHRUST|SITH_PF_USEGRAVITY;
    uint32_t altered=SITH_PF_FLY|SITH_PF_PARTIALGRAVITY|SITH_PF_200000;
    return (self->physicsParams.flags&required)==required && !(self->physicsParams.flags&altered) &&
        self->physicsParams.mass>0 && self->actorParams.maxThrust>0 &&
        isfinite(self->actorParams.extraSpeed) && self->actorParams.extraSpeed>=0 &&
        fabsf(self->actorParams.jumpSpeed-nav.jumpVelocity)<0.001f &&
        !(self->actorParams.flags&(SITH_AF_IMMOBILE|SITH_AF_CONTROLSDISABLED));
}

static void Bot_ExitWaterMove(SithThing *self)
{
    BotNode *wet=&bot.nodes[nav.waterExitFrom], *dry=&bot.nodes[nav.waterExitTo];
    rdVector3 toward=Bot_Sub(dry->pos,self->position), aim=dry->pos;
    flex_t distance=Bot_Horizontal(toward);
    aim.z=self->position.z;
    if (BT_ON(WATER_FIGHT) && distance>0.001f) {
        rdVector3 line={toward.x/distance,toward.y/distance,0};
        Bot_ExitAim(self,aim,line);
    } else Bot_Aim(self,aim,0);
    if (self->sector==dry->sector && self->attach_flags && distance<0.14f && fabsf(toward.z)<0.15f) {
        nav.waterExitUntil=0;
        return;
    }
    /* A fast normal ascent can breach the surface before the run-up. Keep
       the checked shore while gravity returns the swimmer to the same column. */
    if ((nav.waterExitPhase==0 || nav.waterExitPhase==3) && !self->attach_flags &&
        self->sector!=wet->sector && Bot_SectorSafe(self->sector) &&
        !(self->sector->flags&SITH_SECTOR_UNDERWATER) &&
        Bot_Horizontal(Bot_Sub(self->position,nav.waterExitStart))<0.25f &&
        self->position.z>=nav.waterExitStart.z) {
        nav.waterExitPhase=4; nav.waterExitUntil=bot.now+2;
    }
    if (bot.now>=nav.waterExitUntil || !Bot_StockWaterMotion(self) || !Bot_SectorSafe(self->sector) ||
        (nav.waterExitPhase<2 && self->sector!=wet->sector)) {
        Bot_AvoidNode(dry,5);
        nav.waterExitUntil=0; bot.goal=-1; bot.routeCount=0; bot.nextPlan=0;
        return;
    }
    if (nav.waterExitPhase>=3) {
        /* The stock dry controls release the crouch bit above the water.
           Let this ordinary vertical hop return to the checked swim start. */
        if (nav.waterExitPhase==4 && self->sector==wet->sector &&
            (self->physicsParams.flags&SITH_PF_ONWATERSURFACE)) {
            nav.waterExitPhase=0; nav.waterExitUntil=bot.now+4;
        }
        return;
    }
    if (distance<0.01f) return;
    toward.x/=distance; toward.y/=distance; toward.z=0;
    if (nav.waterExitPhase==2) {
        if (distance>0.04f) Bot_WaterSteer(self,toward);
        return;
    }
    int surface=(self->physicsParams.flags&SITH_PF_ONWATERSURFACE)!=0;
    if (!nav.waterExitPhase) {
        if (BT_ON(WATER_FIGHT) && Bot_ExitTaken(self,dry)) {
            /* Leave this way out to whoever is nearer it for a while. */
            Bot_AvoidNode(dry,4.0f);
            fprintf(stderr,"BOT_WATER name=%s t=%.2f event=yield node=%d\n",bot.name,(double)bot.now,nav.waterExitTo);
            bot.tele.exitYields++;
            nav.waterExitUntil=0; bot.goal=-1; bot.routeCount=0; bot.nextPlan=0;
            return;
        }
        if (!surface && Bot_NeedsAir(self) && self->position.z<nav.waterExitStart.z-0.075f) {
            rdVector3 above=nav.waterExitStart;
            above.z=self->position.z+0.8f;
            if (Bot_Horizontal(Bot_Sub(above,self->position))<0.001f) {
                above.x+=self->orient.lvec.x*0.01f; above.y+=self->orient.lvec.y*0.01f;
            }
            Bot_Aim(self,above,0); Bot_SwimUp(self);
            bot.keys[INPUT_FUNC_JUMP]=1;
            return;
        }
        /* Center and settle at the checked swim start. Approach with velocity
           feedback so momentum from the preceding edge does not carry over. */
        rdVector3 adjust=Bot_Sub(nav.waterExitStart,self->position);
        flex_t error=Bot_Horizontal(adjust);
        adjust.x=5.0f*(3.0f*adjust.x-self->physicsParams.vel.x);
        adjust.y=5.0f*(3.0f*adjust.y-self->physicsParams.vel.y); adjust.z=0;
        Bot_WaterSteer(self,adjust);
        if (!surface) {
            /* The surface controller captures rise below 0.2 units/s. A
               long swim can arrive faster, coast into air and lose its run-up.
               Brake with the ordinary dive input over its stopping distance. */
            flex_t vz=self->physicsParams.vel.z;
            flex_t remaining=nav.waterExitStart.z-self->position.z;
            flex_t braking=(vz*vz-0.15f*0.15f)/(0.6f*self->actorParams.maxThrust);
            if (vz>0.15f && remaining<=0.05f+vz*bot.frameDt+braking)
                bot.keys[INPUT_FUNC_DUCK]=1;
            else bot.keys[INPUT_FUNC_JUMP]=1;
        }
        if (!surface || self->position.z<nav.waterExitStart.z || error>0.025f ||
            Bot_Horizontal(self->physicsParams.vel)>0.085f || !Bot_ExitHeaded(self,toward)) return;
        if (self->physicsParams.flags&SITH_PF_CROUCHING) {
            /* A crouched water jump has only 70% of normal impulse. Clear
               crouch through the usual dry controls before the bank run-up. */
            rdVector3 up=self->position; up.z+=0.23f;
            SithSector *air=Bot_SectorAt(&up,self->sector);
            if (!bot.previous[INPUT_FUNC_JUMP] && Bot_SectorSafe(air) &&
                !(air->flags&SITH_SECTOR_UNDERWATER) &&
                Bot_WaterClear(self->sector,self->position,up,self->moveSize)) {
                bot.keys[INPUT_FUNC_JUMP]=1; nav.waterExitPhase=3; nav.waterExitUntil=bot.now+2;
            }
            return;
        }
        nav.waterExitPhase=1; nav.waterExitUntil=bot.now+4;
    }
    /* Release underwater ascent first. Take off only while an actual fresh
       press is available and the measured velocity still clears the rim. */
    Bot_WaterSteer(self,toward);
    if (!surface || bot.previous[INPUT_FUNC_JUMP]) return;
    flex_t speed=Bot_Dot(toward,self->physicsParams.vel);
    flex_t lateral=toward.x*self->physicsParams.vel.y-toward.y*self->physicsParams.vel.x;
    flex_t flight;
    if (speed>=0 && fabsf(lateral)<0.035f &&
        Bot_WaterLanding(self,wet,dry,speed,lateral,&flight)) {
        bot.keys[INPUT_FUNC_JUMP]=1;
        nav.waterExitPhase=2; nav.waterExitUntil=bot.now+flight+0.65f;
    }
}

/* lift_call: how long the lift thing has stood still. */
static flex_t Bot_LiftStill(const SithThing *thing,int id)
{
    if (nav.liftTrack!=id) { nav.liftLastAt=0; nav.liftRate=0; }
    if (nav.liftTrack!=id || Bot_Distance(thing->position,nav.liftSeen)>0.002f) {
        nav.liftTrack=id; nav.liftSeen=thing->position; nav.liftMovedAt=bot.now;
    }
    /* lift_hop: how fast the deck climbs (falls, if negative). */
    if (nav.liftLastAt>0 && bot.now>nav.liftLastAt+0.001f)
        nav.liftRate=(thing->position.z-nav.liftLastZ)/(bot.now-nav.liftLastAt);
    if (bot.now>nav.liftLastAt+0.001f) { nav.liftLastZ=thing->position.z; nav.liftLastAt=bot.now; }
    return bot.now-nav.liftMovedAt;
}

static int Bot_LiftPress(SithThing *self,const BotLift *lift,int id,int riding);

/* lift_hop: from a ledge halfway up the shaft onto the deck. Wait at the
   lip facing the shaft; go when the deck stands below within a drop the
   bot can take, or is about to pass just under the ledge, and call the
   lift with the ledge's own button when it stands still out of reach.
   Bespin's railgun and concussion rifle sit on such ledges, and two of its
   spawns: the graph had no way off them. */
static int Bot_LiftHop(SithThing *self,const BotLift *lift,int id,SithThing *thing,int from,int to,flex_t still)
{
    const BotNode *ledge=&bot.nodes[from], *deck=&bot.nodes[to];
    rdVector3 over={deck->pos.x,deck->pos.y,self->position.z}, toward=Bot_Sub(over,ledge->pos);
    flex_t span=Bot_Horizontal(toward);
    if (span<0.01f) return 0;
    flex_t floor=self->position.z-BOT_FOOT_HEIGHT, below=floor-(thing->position.z+lift->top);
    /* Where the deck will be by the time the bot is over it. */
    flex_t soon=below-nav.liftRate*0.15f;
    int moving=still<0.2f, onLedge=(self->attach_flags&SITH_ATTACH_SURFACE)!=0;
    int shaftHazard=0;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat && thing->trackParams.aFrames && thing->trackParams.loadedFrames>=2) {
        flex_t lowTop=Bot_Min(thing->trackParams.aFrames[0].pos.z,thing->trackParams.aFrames[1].pos.z)+lift->top;
        /* Note: Bot_DropIsLethal uses RAYCAST_2000 (static-only), ignoring the
           SITH_MT_PATH lift deck itself! When the car is stationary below us
           within a safe <=1.35u drop, the car IS our solid landing floor. */
        if (!(!moving && below>=0.01f && below<=1.35f)) {
            shaftHazard=Bot_DropIsLethal(over,self->sector) ||
                Bot_InLiftPit((rdVector3){over.x,over.y,lowTop});
        }
    }
#endif
    int go=shaftHazard
        ? (moving ? (nav.liftRate>=-0.45f && soon>=0.01f && soon<=0.28f)
                  : (still>=0.20f && below>=0.01f && below<=0.45f))
        : (moving ? soon>=0.02f && soon<=0.35f :
           still>=0.3f && below>=0.02f && below<=1.6f && (below<=1.0f || self->actorParams.health>=50));
    Bot_Aim(self,over,0);
    if (nav.hopUntil>bot.now) {
        /* Committed; but not into the empty shaft once the deck has risen past. */
        if (onLedge && below<0.0f) { nav.hopUntil=0; bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0; return 1; }
        if (!Bot_NavDirectMove(self,over,0)) Bot_Move(self,Bot_Sub(over,self->position),1);
        return 1;
    }
    if (go && onLedge) {
        nav.hopUntil=bot.now+0.8f; bot.tele.liftHops++;
        fprintf(stderr,"BOT_LIFT name=%s t=%.2f event=hop lift=%d below=%.2f rate=%.2f\n",bot.name,(double)bot.now,id-1,(double)below,(double)nav.liftRate);
        fflush(stderr);
        if (!Bot_NavDirectMove(self,over,0)) Bot_Move(self,Bot_Sub(over,self->position),1);
        return 1;
    }
    nav.waitUntil=bot.now+0.4f;
    /* Call it where it stands still out of reach; otherwise wait at the lip. */
    if (!moving && still>=0.8f && !go && Bot_LiftPress(self,lift,id,0)) return 1;
    flex_t lip=Bot_Max(0.0f,span-0.148f-self->collideSize-0.01f);
    rdVector3 at={ledge->pos.x+toward.x/span*lip,ledge->pos.y+toward.y/span*lip,self->position.z};
    if (Bot_Horizontal(Bot_Sub(at,self->position))>0.02f) Bot_NavDirectMove(self,at,0);
    else bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
    Bot_Aim(self,over,0);
    return 1;
}

/* Verify a point lies solidly on a moving lift's standable top deck.
   Bot_FloorProbe excludes moving lifts (loadedFrames >= 2), so deck checks
   must test both deck AABB and a direct downward ray against liftThing. */
static int Bot_LiftOnDeckMargin(SithThing *self,const BotLift *lift,SithThing *liftThing,rdVector3 pos,flex_t margin)
{
    if (!self || !lift || !liftThing || !self->sector) return 0;
    if (lift->maxX>lift->minX && lift->maxY>lift->minY) {
        flex_t rx=pos.x-liftThing->position.x, ry=pos.y-liftThing->position.y;
        if (rx<lift->minX+margin || rx>lift->maxX-margin ||
            ry<lift->minY+margin || ry>lift->maxY-margin) return 0;
    }
    rdVector3 origin={pos.x,pos.y,pos.z+0.03f}, down={0,0,-1};
    SithSector *sec=Bot_SectorAt(&origin,self->sector);
    if (!sec) sec=self->sector;
    int found=0;
    sithCollision_SearchForCollisions(sec,self,&origin,&down,0.35f,0.0f,
                                      RAYCAST_200|RAYCAST_800|RAYCAST_2000);
    SithCollision *hit;
    while ((hit=sithCollision_PopStack())!=NULL) {
        if (hit->type&SITHCOLLISION_ADJOINCROSS) continue;
        if ((hit->type&SITHCOLLISION_THING) && hit->pThingCollided==liftThing && hit->hitNorm.z>=0.55f) {
            found=1; break;
        }
        if ((hit->type&SITHCOLLISION_WORLD) ||
            ((hit->type&SITHCOLLISION_THING) && hit->pThingCollided!=self)) break;
    }
    sithCollision_DecreaseStackLevel();
    return found;
}

static int Bot_LiftOnDeck(SithThing *self,const BotLift *lift,SithThing *liftThing,rdVector3 pos)
{
    return Bot_LiftOnDeckMargin(self,lift,liftThing,pos,0.02f);
}

static int Bot_StandingLiftFloor(SithThing *self, rdVector3 pos, rdVector3 *floorOut, SithSector **secOut)
{
    if (!self || !(self->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE)) || !self->attachedThing)
        return 0;
    for (int i=0;i<nav.liftCount;i++) {
        const BotLift *lift=&nav.lifts[i];
        SithThing *lt=Bot_NavThing(lift->thing);
        if (lt!=self->attachedThing) continue;
        rdVector3 check={pos.x,pos.y,self->position.z};
        if (!Bot_LiftOnDeckMargin(self,lift,lt,check,-0.005f)) return 0;
        if (floorOut) *floorOut=(rdVector3){pos.x,pos.y,lt->position.z+lift->top+BOT_FOOT_HEIGHT};
        if (secOut) {
            SithSector *s=Bot_SectorAt(&check,self->sector);
            *secOut=s ? s : self->sector;
        }
        return 1;
    }
    return 0;
}

/* lift_call: press one of the lift's buttons on this level that faces the
   bot and that the stock use ray reaches, turning to it in full 3D (yaw+pitch)
   and stepping up to it. A rider stays strictly on the lift deck.
   0: no such button here. */
static int Bot_LiftPress(SithThing *self,const BotLift *lift,int id,int riding)
{
    SithThing *liftThing=Bot_NavThing(lift->thing);
    flex_t reach=self->moveSize+0.1f, room=riding ? 0.45f : 1.8f, nearest=1e20f, bestScore=1e20f;
    int hasFootprint=(liftThing && lift->maxX>lift->minX+0.06f && lift->maxY>lift->minY+0.06f);
    int verticalLift=(liftThing && liftThing->trackParams.aFrames && liftThing->trackParams.loadedFrames>=2 &&
                      Bot_Horizontal(Bot_Sub(liftThing->trackParams.aFrames[0].pos,
                                             liftThing->trackParams.aFrames[1].pos))<0.05f);
    rdVector3 eye=self->position, at={0,0,0}, spot={0,0,0};
    eye.x+=self->actorParams.eyeOffset.x; eye.y+=self->actorParams.eyeOffset.y; eye.z+=self->actorParams.eyeOffset.z;
    int best=-1, bestFloor=0;
    for (int i=0;i<lift->buttons;i++) {
        SithSurface *s=&bot.world->surfaces[lift->button[i]];
        rdVector3 c, n=s->surfaceInfo.face.normal;
        flex_t nh=Bot_Horizontal(n);
        int isFloorBtn=(n.z>0.7f && nh<0.5f);
        if (!Bot_FaceCenter(s,&c)) continue;
        if (isFloorBtn) {
            if (fabsf(c.z+BOT_FOOT_HEIGHT-self->position.z)>(riding ? 0.35f : 0.45f)) continue;
        } else {
            if (nh<0.7f || fabsf(c.z-eye.z)>(riding ? 0.35f : 0.25f)) continue;
            n.x/=nh; n.y/=nh;
            /* Behind the button's own wall the ray meets the wall first. */
            if ((eye.x-c.x)*n.x+(eye.y-c.y)*n.y<0.02f) continue;
        }
        flex_t d=Bot_Distance(eye,c);
        if (d>reach+room) continue;
        rdVector3 rawCand;
        if (isFloorBtn) {
            /* Stand slightly offset from a floor-mounted switch toward our
               walkable approach side so Bot_Aim pitches cleanly down within
               minHeadPitch (-80 deg) and Bot_UseTarget's 0.025u sphere ray
               strikes the switch face inside moveSize+0.10 reach. */
            rdVector3 away={self->position.x-c.x,self->position.y-c.y,0};
            flex_t ah=Bot_Horizontal(away);
            if (ah<0.02f && liftThing) {
                away.x=c.x-liftThing->position.x;
                away.y=c.y-liftThing->position.y;
                ah=Bot_Horizontal(away);
            }
            flex_t ox=(ah>=0.01f) ? (away.x/ah)*0.042f : 0.042f;
            flex_t oy=(ah>=0.01f) ? (away.y/ah)*0.042f : 0.0f;
            rawCand=(rdVector3){c.x+ox,c.y+oy,self->position.z};
            if (!Bot_Clear(self,self->sector,(rdVector3){c.x,c.y,self->position.z},rawCand,self->collideSize*0.5f,0))
                rawCand=(rdVector3){c.x+ox*0.4f,c.y+oy*0.4f,self->position.z};
        } else {
            flex_t back=self->collideSize+0.03f;
            rawCand=(rdVector3){c.x+n.x*back,c.y+n.y*back,self->position.z};
        }
        rdVector3 cand=rawCand;
        flex_t score=d;
        if (!riding && verticalLift && hasFootprint) {
            /* Reject interior shaft-wall switches (e.g. inside an empty shaft)
               when calling from outside so the bot uses exterior call buttons. */
            flex_t rx=cand.x-liftThing->position.x, ry=cand.y-liftThing->position.y;
            if (rx>=lift->minX-0.01f && rx<=lift->maxX+0.01f &&
                ry>=lift->minY-0.01f && ry<=lift->maxY+0.01f) continue;
        }
        if (riding && liftThing) {
            /* Never step off the lift deck to press a wall call button. Clamp
               cand safely inboard, verify against liftThing's 3DO top face,
               and strongly prefer in-car buttons over exterior rim buttons. */
            if (hasFootprint) {
                flex_t inMargin=(lift->maxX-lift->minX>0.16f && lift->maxY-lift->minY>0.16f) ? 0.045f : 0.025f;
                cand.x=Bot_Clamp(cand.x,liftThing->position.x+lift->minX+inMargin,
                                        liftThing->position.x+lift->maxX-inMargin);
                cand.y=Bot_Clamp(cand.y,liftThing->position.y+lift->minY+inMargin,
                                        liftThing->position.y+lift->maxY-inMargin);
            }
            flex_t clampDist=Bot_Horizontal(Bot_Sub(cand,rawCand));
            int onDeck=Bot_LiftOnDeck(self,lift,liftThing,cand);
            if (!onDeck) {
                for (int step=1;step<=4 && !onDeck;step++) {
                    flex_t t=1.0f-0.22f*step;
                    rdVector3 mid={liftThing->position.x+(cand.x-liftThing->position.x)*t,
                                   liftThing->position.y+(cand.y-liftThing->position.y)*t,
                                   self->position.z};
                    if (Bot_LiftOnDeck(self,lift,liftThing,mid)) {
                        cand=mid; onDeck=1;
                    }
                }
            }
            if (!onDeck && Bot_LiftOnDeck(self,lift,liftThing,self->position)) {
                cand=self->position; onDeck=1;
            }
            if (!onDeck) continue;
            rdVector3 candEye={cand.x+self->actorParams.eyeOffset.x,
                               cand.y+self->actorParams.eyeOffset.y,
                               cand.z+self->actorParams.eyeOffset.z};
            if (Bot_Distance(candEye,c)>reach+0.045f) continue;
            if (clampDist>0.02f) score+=1.5f+clampDist*2.0f;
        }
        if (score>=bestScore) continue;
        bestScore=score; nearest=d; best=i; bestFloor=isFloorBtn; at=c; spot=cand;
    }
    if (best<0) return 0;
    SithSurface *button=&bot.world->surfaces[lift->button[best]];
    bot.routeAim=1;
    Bot_Aim(self,Bot_Sub(at,self->actorParams.eyeOffset),0);
    int hitBtn=Bot_UseTarget(self) && botUseSurface==button;
    flex_t spotDist=Bot_Horizontal(Bot_Sub(spot,self->position));
    flex_t btnHoriz=Bot_Horizontal(Bot_Sub(at,self->position));
    int needStep=!hitBtn && (bestFloor ? (btnHoriz>0.060f || btnHoriz<0.015f) : (nearest>reach-0.025f || (riding && spotDist>0.03f)));
    if (needStep) {
        rdVector3 moveTo=spot;
        if (!riding && verticalLift && hasFootprint) {
            /* If the direct segment to an exterior call button clips the empty
               shaft box guarded by Bot_GuardGround, route via the nearest clear
               outside shaft corner so the bot walks cleanly around the corner. */
            flex_t pad=self->moveSize*0.65f;
            flex_t sMinX=liftThing->position.x+lift->minX-pad, sMaxX=liftThing->position.x+lift->maxX+pad;
            flex_t sMinY=liftThing->position.y+lift->minY-pad, sMaxY=liftThing->position.y+lift->maxY+pad;
            int cutsShaft=0;
            for (int ti=1;ti<=3;ti++) {
                rdVector3 m=Bot_Mix(self->position,spot,0.25f*(flex_t)ti);
                if (m.x>=sMinX && m.x<=sMaxX && m.y>=sMinY && m.y<=sMaxY) { cutsShaft=1; break; }
            }
            if (cutsShaft) {
                rdVector3 corners[4]={
                    {sMinX-0.06f,sMinY-0.06f,self->position.z},
                    {sMaxX+0.06f,sMinY-0.06f,self->position.z},
                    {sMinX-0.06f,sMaxY+0.06f,self->position.z},
                    {sMaxX+0.06f,sMaxY+0.06f,self->position.z}
                };
                flex_t bestCornerCost=1e20f;
                for (int ci=0;ci<4;ci++) {
                    rdVector3 ck=corners[ci];
                    int ckCuts=0;
                    for (int ti=1;ti<=3;ti++) {
                        rdVector3 m=Bot_Mix(self->position,ck,0.25f*(flex_t)ti);
                        if (m.x>=sMinX && m.x<=sMaxX && m.y>=sMinY && m.y<=sMaxY) { ckCuts=1; break; }
                    }
                    if (ckCuts) continue;
                    flex_t cost=Bot_Horizontal(Bot_Sub(ck,self->position))+Bot_Horizontal(Bot_Sub(spot,ck));
                    if (Bot_Clear(self,self->sector,self->position,ck,self->collideSize*0.75f,0)) cost-=0.25f;
                    if (cost<bestCornerCost) { bestCornerCost=cost; moveTo=ck; }
                }
            }
        }
        if (!Bot_NavDirectMove(self,moveTo,0)) {
            if (riding && liftThing && Bot_LiftOnDeck(self,lift,liftThing,spot)) {
                rdVector3 step=Bot_Sub(spot,self->position); step.z=0;
                if (Bot_Horizontal(step)>0.02f) {
                    Bot_ThrustAxes(self,step,0);
                    bot.axes[INPUT_FUNC_FORWARD]*=0.5f;
                    bot.axes[INPUT_FUNC_SLIDE]*=0.5f;
                    bot.keys[INPUT_FUNC_FAST]=0;
                }
            } else if (!riding) {
                Bot_Move(self,Bot_Sub(moveTo,self->position),0);
            }
        }
    } else if (riding || bestFloor) {
        bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
    }
    if (bot.now>=bot.nextUse && !bot.previous[INPUT_FUNC_ACTIVATE] && hitBtn) {
        bot.keys[INPUT_FUNC_ACTIVATE]=1; bot.nextUse=bot.now+1.2f; bot.tele.uses++; bot.tele.liftCalls++;
        nav.liftCallUntil=bot.now+2.2f;
        if (riding) { nav.liftBoardedId=id; nav.liftBoardedAt=bot.now; }
        fprintf(stderr,"BOT_LIFT name=%s t=%.2f event=press lift=%d button=%d riding=%d\n",bot.name,(double)bot.now,id-1,lift->button[best],riding);
        fflush(stderr);
    }
    return 1;
}

/* lift_call: a threshold adjoin at this level with the bot on the shaft
   side, and the landing node beyond it. Crossing one onto the platform is
   what sets the stock elevators going (00_elev_switch2.cog); a rider that
   boarded while the lift was still moving never crossed it. */
static int Bot_LiftThreshold(SithThing *self,const BotLift *lift,rdVector3 *at,rdVector3 *normal,int *landing)
{
    for (int i=0;i<lift->thresholds;i++) {
        SithSurface *s=&bot.world->surfaces[lift->threshold[i]];
        rdVector3 c, n=s->surfaceInfo.face.normal;
        flex_t nh=Bot_Horizontal(n);
        if (!Bot_FaceCenter(s,&c) || nh<0.7f || fabsf(c.z-self->position.z)>0.5f) continue;
        n.x/=nh; n.y/=nh; n.z=0;
        /* The face looks into its own sector, the landing. */
        if ((self->position.x-c.x)*n.x+(self->position.y-c.y)*n.y>0) continue;
        int best=-1;
        flex_t nearest=1.5f;
        for (int j=0;j<bot.nNodes;j++) {
            const BotNode *node=&bot.nodes[j];
            flex_t side=(node->pos.x-c.x)*n.x+(node->pos.y-c.y)*n.y, d=Bot_Distance(node->pos,c);
            if (nav.liftForNode[j] || side<self->collideSize+0.05f || d>=nearest ||
                fabsf(node->pos.z-self->position.z)>0.3f) continue;
            best=j; nearest=d;
        }
        if (best<0) continue;
        *at=c; *normal=n; *landing=best;
        return 1;
    }
    return 0;
}

/* leg_square: whether the whole body can set off along a heading. The
   engine stops a body moving toward a wall wherever the point where it
   would touch the wall's plane lies within the body's radius of a solid
   face, its corners included, and a body stopped at a jamb's corner slides
   no further. The steering probe is slimmer than the body, so at a narrow
   opening it passes moves the body cannot make. A short sweep a little
   above the feet's level, so that a walkable ramp ahead does not count. */
static int Bot_BodyClear(SithThing *self,rdVector3 toward)
{
    flex_t length=Bot_Horizontal(toward);
    if (!BT_ON(LEG_SQUARE) || length<0.001f) return 1;
    rdVector3 from=self->position;
    from.z+=0.03f;
    rdVector3 to={from.x+toward.x/length*0.04f,from.y+toward.y/length*0.04f,from.z};
    return Bot_Clear(self,self->sector,from,to,self->moveSize,0);
}

/* leg_axis: walk to a point along the line from another, first getting
   back onto that line where the straight way is not clear: Bespin's lift
   decks and door alcoves are reached through openings 0.2 wide. */
static int Bot_AxisMove(SithThing *self,rdVector3 from,rdVector3 to)
{
    rdVector3 leg=Bot_Sub(to,from), toward=Bot_Sub(to,self->position);
    flex_t length=Bot_Horizontal(leg);
    flex_t ux=length>=0.05f ? leg.x/length : 0, uy=length>=0.05f ? leg.y/length : 0;
    flex_t along=(self->position.x-from.x)*ux+(self->position.y-from.y)*uy;
    flex_t off=(self->position.y-from.y)*ux-(self->position.x-from.x)*uy;
    /* leg_square: off the line, the straight way must suit the whole body. */
    int offLine=BT_ON(LEG_AXIS) && length>=0.05f && fabsf(off)>0.015f && Bot_Horizontal(toward)>0.05f;
    if ((!offLine || Bot_BodyClear(self,toward)) && Bot_NavDirectMove(self,to,0)) return 1;
    if (!BT_ON(LEG_AXIS) || length<0.05f) return 0;
    flex_t ahead=Bot_Clamp(along,0,length)+0.04f;
    rdVector3 onto={from.x+ux*ahead,from.y+uy*ahead,self->position.z};
    if (Bot_Horizontal(Bot_Sub(onto,self->position))<0.01f) return 0;
    if (!Bot_BodyClear(self,Bot_Sub(onto,self->position)) || !Bot_NavDirectMove(self,onto,0)) {
        /* leg_square: a body against the wall beside the opening meets its
           jamb on that slant too. Step square onto the line, along the
           wall, at least far enough for the move to register; the straight
           way opens once the body is clear of the jamb. Bespin's lift 2: a
           rider stood 25 s in the corner of the shaft beside the opening. */
        if (!BT_ON(LEG_SQUARE) || fabsf(off)<=0.015f) return 0;
        flex_t back=Bot_Max(fabsf(off),0.036f)*(off>0 ? 1.0f : -1.0f);
        rdVector3 foot={self->position.x+uy*back,self->position.y-ux*back,self->position.z};
        if (!Bot_NavDirectMove(self,foot,0)) return 0;
        bot.tele.legSquare+=bot.frameDt;
    }
    bot.tele.legAxis+=bot.frameDt;
    return 1;
}

static int Bot_LiftUnderDeck(SithThing *self,const BotLift *lift,const SithThing *deck)
{
    if (!deck || !deck->trackParams.aFrames || deck->trackParams.loadedFrames<2 ||
        lift->maxX<=lift->minX || lift->maxY<=lift->minY) return 0;
    const SithPathFrame *frames=deck->trackParams.aFrames;
    if (Bot_Horizontal(Bot_Sub(frames[0].pos,frames[1].pos))>=0.025f) return 0;
    flex_t foot=self->position.z-BOT_FOOT_HEIGHT;
    flex_t lowBottom=Bot_Min(frames[0].pos.z,frames[1].pos.z)+lift->bottom;
    if (Main_bMotsCompat && lowBottom>=foot+0.21f) return 0;
    if (deck->position.z+lift->bottom < foot+0.025f ||
        foot < lowBottom-0.35f) return 0;
    flex_t radius=Bot_Max(self->moveSize,0.025f);
    flex_t margin=Main_bMotsCompat ? (Bot_Max(radius,0.065f)+0.045f)
        : ((deck->position.z+lift->bottom < foot+0.65f || nav.liftRate<-0.02f) ? (radius+0.025f) : (radius*0.65f));
    rdVector3 pos=Bot_Sub(self->position,deck->position);
    return pos.x>=lift->minX-margin && pos.x<=lift->maxX+margin &&
           pos.y>=lift->minY-margin && pos.y<=lift->maxY+margin;
}

static int Bot_LiftExitShaft(SithThing *self,const BotLift *lift,const SithThing *deck,int from)
{
    rdVector3 bestTarget={0,0,0};
    int haveTarget=0;
    flex_t bestDist=1e20f;
    for (int i=0;i<lift->plates;i++) {
        SithSurface *s=&bot.world->surfaces[lift->plate[i]];
        rdVector3 c;
        if (!Bot_FaceCenter(s,&c) || fabsf(c.z+BOT_FOOT_HEIGHT-self->position.z)>0.55f) continue;
        flex_t d=Bot_Horizontal(Bot_Sub(c,self->position));
        if (d<bestDist) { bestDist=d; bestTarget=c; bestTarget.z+=BOT_FOOT_HEIGHT; haveTarget=1; }
    }
    if (!haveTarget) for (int i=0;i<lift->thresholds;i++) {
        SithSurface *s=&bot.world->surfaces[lift->threshold[i]];
        rdVector3 c, n=s->surfaceInfo.face.normal;
        flex_t nh=Bot_Horizontal(n);
        if (!Bot_FaceCenter(s,&c) || nh<0.7f || fabsf(c.z-self->position.z)>0.55f) continue;
        n.x/=nh; n.y/=nh; n.z=0;
        rdVector3 out={c.x+n.x*0.25f,c.y+n.y*0.25f,c.z};
        flex_t d=Bot_Horizontal(Bot_Sub(out,self->position));
        if (d<bestDist) { bestDist=d; bestTarget=out; haveTarget=1; }
    }
    if (!haveTarget && from>=0 && !nav.liftForNode[from]) {
        bestTarget=bot.nodes[from].pos; haveTarget=1;
    }
    if (haveTarget) {
        rdVector3 dir=Bot_Sub(bestTarget,self->position);
        flex_t h=Bot_Horizontal(dir);
        if (h>0.02f) {
            dir.x/=h; dir.y/=h; dir.z=0;
            Bot_Aim(self,bestTarget,0);
            if (!Bot_AxisMove(self,deck->position,bestTarget)) Bot_ThrustAxes(self,dir,0);
            if ((self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) &&
                (bestTarget.z>self->position.z+0.04f || Bot_Horizontal(self->physicsParams.vel)<0.08f) &&
                bot.now>=bot.nextJump) {
                bot.keys[INPUT_FUNC_JUMP]=1; bot.nextJump=bot.now+0.6f;
            }
            bot.keys[INPUT_FUNC_FAST]=0;
            return 1;
        }
    }
    rdVector3 pos=Bot_Sub(self->position,deck->position);
    flex_t margin=Main_bMotsCompat ? (Bot_Max(self->moveSize,0.065f)+0.045f) : (Bot_Max(self->moveSize,0.025f)*0.65f);
    flex_t distances[4]={pos.x-lift->minX+margin,lift->maxX-pos.x+margin,
                         pos.y-lift->minY+margin,lift->maxY-pos.y+margin};
    rdVector3 dirs[4]={{-1,0,0},{1,0,0},{0,-1,0},{0,1,0}};
    int escape=-1; flex_t best=1e6f, escFloorZ=self->position.z;
    flex_t maxClimb=0.26f;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) maxClimb=0.60f;
#endif
    for (int j=0;j<4;j++) {
        rdVector3 probe={self->position.x+dirs[j].x*(distances[j]+0.18f),
                         self->position.y+dirs[j].y*(distances[j]+0.18f),
                         self->position.z+(maxClimb>0.30f ? 0.62f : 0.32f)};
        rdVector3 floor; SithSector *sec;
        if (distances[j]<best && Bot_Floor(probe,self->sector,maxClimb>0.30f ? 0.90f : 0.65f,&floor,&sec) &&
            floor.z<=self->position.z+maxClimb) { escape=j; best=distances[j]; escFloorZ=floor.z; }
    }
    if (escape>=0) {
        Bot_ThrustAxes(self,dirs[escape],0);
        int needClimbJump=!Main_bMotsCompat || escFloorZ>self->position.z+0.08f;
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat && needClimbJump && Bot_ForceReady(self,SITHBIN_F_JUMP,20)) {
            Bot_RequestForce(self,SITHBIN_F_JUMP,0.22f,-1);
        } else
#endif
        if (needClimbJump && (self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) && bot.now>=bot.nextJump) {
            bot.keys[INPUT_FUNC_JUMP]=1; bot.nextJump=bot.now+0.6f;
        }
        bot.keys[INPUT_FUNC_FAST]=0;
        return 1;
    }
    return 0;
}

static void Bot_AvoidOverheadLiftCrush(SithThing *self)
{
    if (!self) return;
    for (int i=0;i<nav.liftCount;i++) {
        const BotLift *lift=&nav.lifts[i];
        SithThing *deck=Bot_NavThing(lift->thing);
        if (!deck || !deck->trackParams.aFrames || deck->trackParams.loadedFrames<2) continue;
        const SithPathFrame *frames=deck->trackParams.aFrames;
        if ((self->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE)) && self->attachedThing==deck) {
            /* Keep rider safely centered inside lift->minX..maxX (margin >= moveSize+0.03f)
               on a moving vertical lift even during combat so strafing never clips a doorway
               ceiling lintel or high-speed 10.0 JKU/s shaft rim (m4, mdm02, mdm17)!
               Sample Bot_LiftStill directly while riding so arrival clears nav.liftRate
               immediately instead of freezing on a stale rate after Bot_LiftMove ends. */
            Bot_LiftStill(deck,i+1);
            flex_t d0=Bot_Distance(deck->position,frames[0].pos);
            flex_t d1=Bot_Distance(deck->position,frames[1].pos);
            int movingVert=Bot_Horizontal(Bot_Sub(frames[0].pos,frames[1].pos))<0.025f &&
                ((d0>=0.05f && d1>=0.05f) ||
                 (nav.liftTrack==i+1 && bot.now-nav.liftLastAt<0.25f &&
                  fabsf(nav.liftRate)>0.05f && d0>=0.02f && d1>=0.02f));
            if (movingVert) {
                rdVector3 center=(lift->maxX>lift->minX && lift->maxY>lift->minY)
                    ? (rdVector3){deck->position.x+0.5f*(lift->minX+lift->maxX),
                                  deck->position.y+0.5f*(lift->minY+lift->maxY),self->position.z}
                    : (rdVector3){deck->position.x,deck->position.y,self->position.z};
                flex_t margin=Bot_Max(self->moveSize,0.04f)+0.03f;
                rdVector3 rel=Bot_Sub(self->position,deck->position);
                int nearEdge=(lift->maxX>lift->minX && lift->maxY>lift->minY) &&
                    (rel.x<lift->minX+margin || rel.x>lift->maxX-margin ||
                     rel.y<lift->minY+margin || rel.y>lift->maxY-margin);
                rdVector3 toCtr=Bot_Sub(center,self->position); toCtr.z=0;
                bot.keys[INPUT_FUNC_FAST]=0;
                bot.keys[INPUT_FUNC_JUMP]=0;
                bot.moveRun=bot.moveBoost=0;
                if ((nearEdge || Bot_Horizontal(toCtr)>0.06f) && Bot_LiftOnDeck(self,lift,deck,center)) {
                    Bot_ThrustAxes(self,toCtr,0);
                    bot.axes[INPUT_FUNC_FORWARD]*=nearEdge ? 0.65f : 0.45f;
                    bot.axes[INPUT_FUNC_SLIDE]*=nearEdge ? 0.65f : 0.45f;
                } else {
                    bot.axes[INPUT_FUNC_FORWARD]=0;
                    bot.axes[INPUT_FUNC_SLIDE]=0;
                }
                return;
            }
            continue;
        }
        if (Bot_LiftUnderDeck(self,lift,deck)) {
            Bot_LiftExitShaft(self,lift,deck,-1);
            return;
        }
    }
#ifdef JKBOT_MOTS_ACTIVE
    /* Throttle pre-existing Force Speed (2.25x velocity) when traversing narrow
       suspended catwalks within 0.95u of SITH_SECTOR_FALLDEATH (Sec 225/226/229/230)! */
    if (Main_bMotsCompat && sithInventory_IsInventoryActivated(self,SITHBIN_F_SPEED) &&
        !(bot.followingRoute && bot.routeMode==BOT_ROUTE_RUNJUMP) &&
        Bot_NearLethalDrop(self,self->position,self->sector,0.95f)) {
        bot.moveRun=0;
        bot.moveBoost=0;
        bot.keys[INPUT_FUNC_FAST]=0;
        bot.axes[INPUT_FUNC_FORWARD]*=0.48f;
        bot.axes[INPUT_FUNC_SLIDE]*=0.48f;
    }
#endif
}

/* Trigger a pressure-plate / cross-adjoin elevator (e.g. C3_MTRIGELEV.COG)
   from outside its shaft footprint when it rests at the opposite stop. */
static int Bot_LiftTrigger(SithThing *self,const BotLift *lift,int id,const SithThing *deck)
{
    if (!lift->plates && !lift->thresholds) return 0;
    if (bot.now<nav.liftCallUntil) {
        /* Recently triggered: hold still outside the shaft while the deck arrives. */
        bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
        return 1;
    }
    /* Prefer a floor pressure plate (plate0..plate3) at our level, strongly
       preferring a plate we are NOT currently standing on so stepping onto it
       fires a fresh COG entered: message immediately without needing to back off. */
    int bestPlate=-1, bestOffPlate=0; flex_t bestDist=3.0f; rdVector3 platePos={0,0,0};
    for (int i=0;i<lift->plates;i++) {
        SithSurface *s=&bot.world->surfaces[lift->plate[i]];
        rdVector3 c;
        if (!Bot_FaceCenter(s,&c) || s->surfaceInfo.face.normal.z<0.5f) continue;
        if (fabsf(c.z+BOT_FOOT_HEIGHT-self->position.z)>0.55f) continue;
        /* Ignore any plate inside the lift shaft footprint itself. */
        if (lift->maxX>lift->minX && lift->maxY>lift->minY) {
            rdVector3 rel=Bot_Sub(c,deck->position);
            if (rel.x>lift->minX && rel.x<lift->maxX && rel.y>lift->minY && rel.y<lift->maxY) continue;
        }
        int isCurrent=(self->attach_flags&SITH_ATTACH_SURFACE) && self->attachedSurface==s;
        int offThis=!isCurrent;
        flex_t d=Bot_Horizontal(Bot_Sub(c,self->position));
        if (d<3.0f && (bestPlate<0 || (offThis && !bestOffPlate) || (offThis==bestOffPlate && d<bestDist))) {
            bestDist=d; bestPlate=i; bestOffPlate=offThis; platePos=c; platePos.z+=BOT_FOOT_HEIGHT;
        }
    }
    if (bestPlate>=0) {
        SithSurface *ps=&bot.world->surfaces[lift->plate[bestPlate]];
        int onPlate=(self->attach_flags&SITH_ATTACH_SURFACE) && self->attachedSurface==ps;
        if (!nav.liftCallStep) {
            /* If already standing on the plate, step off first (step=1);
               otherwise walk directly onto the plate from outside (step=2). */
            nav.liftCallStep=onPlate ? 1 : 2;
        }
        if (nav.liftCallStep==1) {
            if (!onPlate) {
                nav.liftCallStep=2;
            } else {
                /* Compute actual horizontal extent of ps so large plates (0.77+ wide)
                   are exited cleanly instead of stalling inside them. */
                rdFace *face=&ps->surfaceInfo.face;
                flex_t minX=1e20f,maxX=-1e20f,minY=1e20f,maxY=-1e20f;
                for (unsigned v=0;v<face->numVertices;v++) {
                    rdVector3 p=bot.world->aVertices[face->vertexPosIdx[v]];
                    if (p.x<minX) minX=p.x;
                    if (p.x>maxX) maxX=p.x;
                    if (p.y<minY) minY=p.y;
                    if (p.y>maxY) maxY=p.y;
                }
                /* Prefer a nearby safe non-lift graph node outside this plate's bbox. */
                int escapeNode=-1; flex_t escapeDist=2.2f;
                for (int n=0;n<bot.nNodes;n++) {
                    if (nav.liftForNode[n]) continue;
                    rdVector3 np=bot.nodes[n].pos;
                    if (fabsf(np.z-self->position.z)>0.32f) continue;
                    if (np.x>=minX-0.02f && np.x<=maxX+0.02f && np.y>=minY-0.02f && np.y<=maxY+0.02f) continue;
                    if (lift->maxX>lift->minX && lift->maxY>lift->minY) {
                        rdVector3 rel=Bot_Sub(np,deck->position);
                        if (rel.x>lift->minX-0.05f && rel.x<lift->maxX+0.05f &&
                            rel.y>lift->minY-0.05f && rel.y<lift->maxY+0.05f) continue;
                    }
                    flex_t nd=Bot_Horizontal(Bot_Sub(np,self->position));
                    if (nd<escapeDist && Bot_Clear(self,self->sector,self->position,np,self->collideSize*0.8f,0)) {
                        escapeDist=nd; escapeNode=n;
                    }
                }
                if (escapeNode>=0) {
                    rdVector3 tgt=bot.nodes[escapeNode].pos;
                    Bot_Aim(self,tgt,0);
                    if (!Bot_NavDirectMove(self,tgt,0)) Bot_Move(self,Bot_Sub(tgt,self->position),0);
                    return 1;
                }
                /* Fallback: step past the nearest clear bounding edge of ps. */
                rdVector3 edgeTargets[4]={
                    {minX-0.16f,self->position.y,self->position.z},
                    {maxX+0.16f,self->position.y,self->position.z},
                    {self->position.x,minY-0.16f,self->position.z},
                    {self->position.x,maxY+0.16f,self->position.z}
                };
                for (int k=0;k<4;k++) {
                    if (lift->maxX>lift->minX && lift->maxY>lift->minY) {
                        rdVector3 rel=Bot_Sub(edgeTargets[k],deck->position);
                        if (rel.x>lift->minX-0.04f && rel.x<lift->maxX+0.04f &&
                            rel.y>lift->minY-0.04f && rel.y<lift->maxY+0.04f) continue;
                    }
                    if (Bot_NavDirectMove(self,edgeTargets[k],0)) {
                        Bot_Aim(self,edgeTargets[k],0);
                        return 1;
                    }
                }
                /* If surrounded by walls (tiny alcove plate) and lift also has a
                   threshold adjoin, fall through to threshold triggering below! */
                if (!lift->thresholds) nav.liftCallStep=2;
            }
        }
        if (nav.liftCallStep!=1) {
            /* Walk onto the plate center (or until attachedSurface == ps) to fire entered:. */
            Bot_Aim(self,platePos,0);
            if (!onPlate && bestDist>0.06f) {
                if (!Bot_NavDirectMove(self,platePos,0)) Bot_Move(self,Bot_Sub(platePos,self->position),0);
                return 1;
            }
            if (onPlate) {
                nav.liftCallStep=0; nav.liftCallUntil=bot.now+4.5f;
                bot.tele.liftCalls++;
                fprintf(stderr,"BOT_LIFT name=%s t=%.2f event=trigger-plate lift=%d plate=%d\n",
                    bot.name,(double)bot.now,id-1,lift->plate[bestPlate]);
                fflush(stderr);
                return 1;
            }
        }
    }
    /* Fallback: threshold adjoin (cross0..cross3) at our level. */
    int bestThr=-1; bestDist=2.5f; rdVector3 thrPos={0,0,0}, thrNorm={0,0,0};
    for (int i=0;i<lift->thresholds;i++) {
        SithSurface *s=&bot.world->surfaces[lift->threshold[i]];
        rdVector3 c, n=s->surfaceInfo.face.normal;
        flex_t nh=Bot_Horizontal(n);
        if (!Bot_FaceCenter(s,&c) || nh<0.7f || fabsf(c.z-self->position.z)>0.65f) continue;
        flex_t d=Bot_Horizontal(Bot_Sub(c,self->position));
        if (d<bestDist) { bestDist=d; bestThr=i; thrPos=c; thrNorm=(rdVector3){n.x/nh,n.y/nh,0}; }
    }
    if (bestThr>=0) {
        /* Pick the side of the threshold away from the shaft as safe side. */
        rdVector3 toDeck=Bot_Sub(deck->position,thrPos);
        flex_t sign=(toDeck.x*thrNorm.x+toDeck.y*thrNorm.y)>0 ? -1.0f : 1.0f;
        rdVector3 safeSide={thrPos.x+thrNorm.x*sign*0.24f,thrPos.y+thrNorm.y*sign*0.24f,self->position.z};
        rdVector3 crossSide={thrPos.x-thrNorm.x*sign*0.10f,thrPos.y-thrNorm.y*sign*0.10f,self->position.z};
        flex_t sideDist=(self->position.x-thrPos.x)*thrNorm.x*sign+(self->position.y-thrPos.y)*thrNorm.y*sign;
        if (!nav.liftCallStep) nav.liftCallStep=(sideDist>0.04f) ? 1 : 2;
        if (nav.liftCallStep==1) {
            if (sideDist< -0.02f) {
                nav.liftCallStep=2;
            } else {
                Bot_Aim(self,crossSide,0);
                Bot_NavDirectMove(self,crossSide,0);
                return 1;
            }
        }
        if (sideDist<0.16f) {
            Bot_Aim(self,safeSide,0);
            Bot_NavDirectMove(self,safeSide,0);
            return 1;
        }
        nav.liftCallStep=0; nav.liftCallUntil=bot.now+4.5f;
        bot.tele.liftCalls++;
        fprintf(stderr,"BOT_LIFT name=%s t=%.2f event=trigger-cross lift=%d surf=%d\n",
            bot.name,(double)bot.now,id-1,lift->threshold[bestThr]);
        fflush(stderr);
        return 1;
    }
#ifdef JKBOT_MOTS_ACTIVE
    /* Self-activated MotS platform thing (e.g. mdm02_freezer Sector 232 rounddoor4
       bound as `thing platform` in MDM02_carboserver.cog): aim down at the deck
       underfoot and press ACTIVATE so GetSenderRef()==platform fires MoveToFrame! */
    if (Main_bMotsCompat && deck &&
        (self->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE)) &&
        self->attachedThing==deck &&
        !lift->buttons && !lift->plates && !lift->thresholds && !lift->autoCycle) {
        rdVector3 downAim={self->position.x+self->orient.lvec.x*0.08f,
                           self->position.y+self->orient.lvec.y*0.08f,
                           deck->position.z-0.18f};
        bot.routeAim=1;
        Bot_Aim(self,downAim,1);
        if (self->actorParams.headPYR.x<=-35.0f && bot.now>=bot.nextUse) {
            bot.keys[INPUT_FUNC_ACTIVATE]=1;
            bot.nextUse=bot.now+1.0f;
            nav.liftCallUntil=bot.now+2.5f;
            bot.tele.liftCalls++;
            bot.tele.uses++;
            fprintf(stderr,"BOT_LIFT name=%s t=%.2f event=press-deck lift=%d thing=%d\n",
                bot.name,(double)bot.now,id-1,lift->thing);
            fflush(stderr);
        }
        return 1;
    }
#endif
    return 0;
}

static int Bot_LiftMove(SithThing *self, int from, int to)
{
    int id=nav.liftForNode[to];
    if (!id && from>=0) id=nav.liftForNode[from];
    if (!id && nav.liftStep && nav.liftTrack>0 && nav.liftTrack<=nav.liftCount) id=nav.liftTrack;
    if (id<1 || id>nav.liftCount) return 0;
    BotLift *lift=&nav.lifts[id-1]; SithThing *thing=Bot_NavThing(lift->thing);
    if (!thing || thing->moveType!=SITH_MT_PATH || !thing->trackParams.aFrames || thing->trackParams.loadedFrames<2) return 0;
    int riding=(self->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE)) && self->attachedThing==thing;
    int frame=(lift->node[1]==to || (nav.liftForNode[to]==0 && lift->node[1]==from)) ? 1 : 0;
    if (nav.liftStep) {
        rdVector3 off=Bot_Sub(self->position,nav.liftStepAt), aim=bot.nodes[nav.liftStep-1].pos;
        if (off.x*nav.liftStepNormal.x+off.y*nav.liftStepNormal.y>self->collideSize+0.04f || bot.now>nav.liftStepUntil) {
            int timeout=bot.now>nav.liftStepUntil;
            fprintf(stderr,"BOT_LIFT name=%s t=%.2f event=%s lift=%d\n",bot.name,(double)bot.now,timeout ? "step-timeout" : "stepped-off",id-1);
            fflush(stderr);
            nav.liftStep=0; nav.waitUntil=0;
            nav.liftBoardedId=0; nav.liftBoardedAt=0;
            if (!timeout) nav.liftWaitAt=0;
            bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
            return 1;
        }
        aim.z=self->position.z+self->actorParams.eyeOffset.z;
        Bot_Aim(self,aim,0);
        rdVector3 inside={nav.liftStepAt.x-nav.liftStepNormal.x*0.3f,nav.liftStepAt.y-nav.liftStepNormal.y*0.3f,self->position.z};
        rdVector3 outside={nav.liftStepAt.x+nav.liftStepNormal.x*0.2f,nav.liftStepAt.y+nav.liftStepNormal.y*0.2f,self->position.z};
        if (BT_ON(LEG_AXIS) ? !Bot_AxisMove(self,inside,outside) : !Bot_NavDirectMove(self,bot.nodes[nav.liftStep-1].pos,0))
            Bot_Move(self,Bot_Sub(bot.nodes[nav.liftStep-1].pos,self->position),0);
        return 1;
    }
    if (!nav.liftWaitAt) { nav.liftWaitAt=bot.now; nav.liftCallStep=0; }
    int atStop=Bot_Distance(thing->position,thing->trackParams.aFrames[frame].pos)<0.09f;
    flex_t still=Bot_LiftStill(thing,id);
    if (riding) {
        if (nav.liftBoardedId!=id || nav.liftBoardedAt<=0.0f || still<0.20f) {
            nav.liftBoardedId=id; nav.liftBoardedAt=bot.now;
        }
    } else if (nav.liftBoardedId==id) {
        nav.liftBoardedId=0; nav.liftBoardedAt=0;
    }
    flex_t rideWait=(riding && nav.liftBoardedId==id && nav.liftBoardedAt>0.0f)
                    ? (bot.now-nav.liftBoardedAt) : 0.0f;
    flex_t limit=(still<0.3f) ? 22.0f : 12.0f;
    if (bot.now-nav.liftWaitAt>limit) {
        lift->failUntil[frame]=bot.now+120.0f;
        if (riding) lift->failUntil[1-frame]=bot.now+120.0f;
        Bot_AvoidNode(&bot.nodes[to],45.0f);
        int otherNode=(lift->node[0]==to) ? lift->node[1] : lift->node[0];
        if (otherNode>=0 && otherNode<bot.nNodes) Bot_AvoidNode(&bot.nodes[otherNode],45.0f);
        fprintf(stderr,"BOT_LIFT name=%s t=%.2f event=timeout lift=%d riding=%d still=%.1f\n",
            bot.name,(double)bot.now,id-1,riding,(double)still);
        fflush(stderr);
        if (riding) {
            /* Physically step off a stalled deck onto any adjacent non-lift landing
               so the bot does not sit on the lift and re-select it indefinitely. */
            int bestLand=-1; flex_t bestD=2.5f;
            for (int k=0;k<2;k++) {
                int cn=lift->node[k];
                for (int e=0;e<bot.nodes[cn].nEdges;e++) {
                    int ln=bot.nodes[cn].edges[e].to;
                    if (nav.liftForNode[ln]) continue;
                    flex_t dz=fabsf(bot.nodes[ln].pos.z-self->position.z);
                    flex_t dh=Bot_Horizontal(Bot_Sub(bot.nodes[ln].pos,self->position));
                    if (dz<0.35f && dh>0.10f && dh<bestD) { bestD=dh; bestLand=ln; }
                }
            }
            if (bestLand<0) {
                for (int ln=0;ln<bot.nNodes;ln++) {
                    if (nav.liftForNode[ln]) continue;
                    flex_t dz=fabsf(bot.nodes[ln].pos.z-self->position.z);
                    flex_t dh=Bot_Horizontal(Bot_Sub(bot.nodes[ln].pos,self->position));
                    if (dz<0.40f && dh>0.12f && dh<bestD &&
                        Bot_Clear(self,self->sector,self->position,bot.nodes[ln].pos,0.045f,1)) {
                        bestD=dh; bestLand=ln;
                    }
                }
            }
            if (bestLand>=0) {
                rdVector3 dir=Bot_Sub(bot.nodes[bestLand].pos,self->position);
                flex_t dh=Bot_Horizontal(dir);
                nav.liftStep=bestLand+1;
                nav.liftStepAt=Bot_Mix(self->position,bot.nodes[bestLand].pos,0.5f);
                nav.liftStepNormal=(rdVector3){dir.x/dh,dir.y/dh,0};
                nav.liftStepUntil=bot.now+3.0f;
            }
        }
        bot.goal=-1; bot.routeCount=0; bot.nextPlan=0;
        nav.liftWaitAt=0; nav.waitUntil=0; nav.liftCallStep=0;
        nav.liftBoardedId=0; nav.liftBoardedAt=0; return 1;
    }
    if (!BT_ON(LIFT_CALL) && bot.now>=bot.nextUse) {
        bot.keys[INPUT_FUNC_ACTIVATE]=1; bot.nextUse=bot.now+1.2f;
    }
    int shelfLeg=BT_ON(LIFT_HOP) && from>=0 && nav.liftForNode[from] && !nav.liftForNode[to] &&
        fabsf(bot.nodes[to].pos.z-bot.nodes[from].pos.z)>0.3f;
    if (shelfLeg && (lift->speed>8.5f || fabsf(nav.liftRate)>8.5f) &&
        Bot_CeilingHeightAt(self,bot.nodes[to].pos,bot.nodes[to].sector,0.65f)<0.55f)
        shelfLeg=0;
    if (shelfLeg && nav.shelfBackUntil<=bot.now) {
        const BotNode *shelf=&bot.nodes[to];
        if (!riding && bot.now<nav.ledgeUntil && nav.ledgeTo==to+1 &&
            fabsf(self->position.z-shelf->pos.z)<0.28f) {
            rdVector3 dir=Bot_Sub(shelf->pos,self->position);
            Bot_Aim(self,shelf->pos,0);
            if (Bot_Horizontal(dir)>0.035f) Bot_ThrustAxes(self,dir,0);
            return 1;
        }
        if (!riding && (self->attach_flags&SITH_ATTACH_SURFACE) && self->sector==shelf->sector &&
            fabsf(self->position.z-shelf->pos.z)<0.18f) {
            nav.waitUntil=nav.liftWaitAt=0;
            Bot_Aim(self,shelf->pos,0);
            Bot_AxisMove(self,bot.nodes[from].pos,shelf->pos);
            return 1;
        }
        if (riding) {
            bot.nextPlan=bot.now+0.6f;
            rdVector3 aim=shelf->pos;
            flex_t dz=self->position.z-shelf->pos.z;
            aim.z=self->position.z;
            if ((nav.liftRate>0.02f && dz>=-0.40f && dz<=0.19f) ||
                (nav.liftRate< -0.02f && dz>=0.015f && dz<=0.42f)) {
                nav.waitUntil=bot.now+0.4f;
                Bot_Aim(self,aim,0);
                nav.shelfLift=id; nav.shelfItem=shelf->item+1;
                nav.shelfBackUntil=0;
                Bot_ThrustAxes(self,Bot_Sub(aim,self->position),0);
                if (dz>=-0.015f && dz<0.22f) { nav.ledgeTo=to+1; nav.ledgeUntil=bot.now+0.45f; }
                return 1;
            }
            atStop=0;
        }
    }
    int atFrame0=Bot_Distance(thing->position,thing->trackParams.aFrames[0].pos)<0.09f;
    int stuck=BT_ON(LIFT_CALL) && !atStop && still>=0.8f;
    int autoCycleLift=0;
    flex_t minHopDz=0.25f;
#ifdef JKBOT_MOTS_ACTIVE
    autoCycleLift=lift->autoCycle;
    if (Main_bMotsCompat) minHopDz=0.15f;
#endif
    if (!riding && BT_ON(LIFT_HOP) && from>=0 && !nav.liftForNode[from] && nav.liftForNode[to] &&
        fabsf(bot.nodes[from].pos.z-bot.nodes[to].pos.z)>minHopDz &&
        Bot_LiftHop(self,lift,id,thing,from,to,still)) return 1;
    nav.hopUntil=0;
    int diagonal=Bot_Horizontal(Bot_Sub(thing->trackParams.aFrames[0].pos,thing->trackParams.aFrames[1].pos))>0.25f;
    if (riding) {
        nav.waitUntil=bot.now+0.4f; nav.liftCallStep=0;
        int buttonOnly=(!lift->thresholds && !lift->plates);
        if (stuck && bot.now>=nav.liftCallUntil && (buttonOnly || rideWait>=1.15f) &&
            (bot.now-nav.liftWaitAt<5.0f || buttonOnly) &&
            Bot_LiftPress(self,lift,id,1)) return 1;
        /* Only step off to re-trigger after dwelling >= 1.15s on the deck so
           stock crossed:/entered: start_wait sleeps (0.25s + tick latency)
           always finish before any step-off triggers! */
        flex_t stepDelay=(shelfLeg || !lift->plates) ? 1.5f : 4.5f;
        int canStepOff=stuck && !autoCycleLift && rideWait>=1.15f && (atFrame0 || still>=stepDelay);
        rdVector3 at,normal; int landing;
        if (canStepOff && Bot_LiftThreshold(self,lift,&at,&normal,&landing)) {
            nav.liftStep=landing+1; nav.liftStepAt=at; nav.liftStepNormal=normal; nav.liftStepUntil=bot.now+3.0f;
            bot.tele.liftSteps++;
            fprintf(stderr,"BOT_LIFT name=%s t=%.2f event=step-off lift=%d landing=%d still=%.1f ride=%.1f\n",bot.name,(double)bot.now,id-1,landing,(double)still,(double)rideWait);
            fflush(stderr);
            return 1;
        }
        /* On plate/enter-triggered lifts (including C3 lifts whose cross0 threshold
           is upstairs while the rider is stranded downstairs on frame 0), step off
           onto an adjacent landing node to re-trigger entered:. */
        if (canStepOff && still>=1.2f && !lift->buttons &&
            (lift->plates>0 || atFrame0)) {
            int curNode=lift->node[atFrame0 ? 0 : 1];
            int bestLand=-1; flex_t bestD=1.6f;
            for (int e=0;e<bot.nodes[curNode].nEdges;e++) {
                int ln=bot.nodes[curNode].edges[e].to;
                if (nav.liftForNode[ln]) continue;
                flex_t dz=fabsf(bot.nodes[ln].pos.z-self->position.z);
                flex_t dh=Bot_Horizontal(Bot_Sub(bot.nodes[ln].pos,self->position));
                if (dz<0.28f && dh>0.12f && dh<bestD) { bestD=dh; bestLand=ln; }
            }
            if (bestLand>=0) {
                rdVector3 dir=Bot_Sub(bot.nodes[bestLand].pos,self->position);
                flex_t dh=Bot_Horizontal(dir);
                nav.liftStep=bestLand+1;
                nav.liftStepAt=Bot_Mix(self->position,bot.nodes[bestLand].pos,0.5f);
                nav.liftStepNormal=(rdVector3){dir.x/dh,dir.y/dh,0};
                nav.liftStepUntil=bot.now+3.0f;
                bot.tele.liftSteps++;
                fprintf(stderr,"BOT_LIFT name=%s t=%.2f event=step-off-plate lift=%d landing=%d still=%.1f ride=%.1f\n",
                    bot.name,(double)bot.now,id-1,bestLand,(double)still,(double)rideWait);
                fflush(stderr);
                return 1;
            }
        }
        if (!atStop) {
            if (diagonal) {
                /* On a diagonal transporter (e.g. JHS trooptran), position toward
                   the forward half of the deck along travel direction so dismount
                   clears the upper lip before the timer returns the car. */
                rdVector3 travel=Bot_Sub(thing->trackParams.aFrames[frame].pos,thing->trackParams.aFrames[1-frame].pos);
                flex_t th=Bot_Horizontal(travel);
                if (th>0.1f) {
                    travel.x/=th; travel.y/=th; travel.z=0;
                    rdVector3 desired={thing->position.x+travel.x*0.30f,thing->position.y+travel.y*0.30f,self->position.z};
                    rdVector3 diff=Bot_Sub(desired,self->position);
                    flex_t dh=Bot_Horizontal(diff);
                    Bot_Aim(self,desired,0);
                    if (dh>0.06f) {
                        Bot_ThrustAxes(self,diff,0);
                        bot.axes[INPUT_FUNC_FORWARD]*=0.65f; bot.axes[INPUT_FUNC_SLIDE]*=0.65f;
                        if (dh>0.16f && (self->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE)) && bot.now>=bot.nextJump) {
                            bot.keys[INPUT_FUNC_JUMP]=1; bot.nextJump=bot.now+0.55f;
                        }
                        return 1;
                    }
                }
            } else {
                rdVector3 center=(lift->maxX>lift->minX && lift->maxY>lift->minY)
                    ? (rdVector3){thing->position.x+0.5f*(lift->minX+lift->maxX),
                                  thing->position.y+0.5f*(lift->minY+lift->maxY),self->position.z}
                    : (rdVector3){thing->position.x,thing->position.y,self->position.z};
                flex_t margin=Bot_Max(self->moveSize,0.04f)+0.03f;
                rdVector3 rel=Bot_Sub(self->position,thing->position);
                int nearEdge=(lift->maxX>lift->minX && lift->maxY>lift->minY) &&
                    (rel.x<lift->minX+margin || rel.x>lift->maxX-margin ||
                     rel.y<lift->minY+margin || rel.y>lift->maxY-margin);
                rdVector3 toCtr=Bot_Sub(center,self->position); toCtr.z=0;
                if ((nearEdge || Bot_Horizontal(toCtr)>0.06f) && Bot_LiftOnDeck(self,lift,thing,center)) {
                    Bot_ThrustAxes(self,toCtr,0);
                    bot.axes[INPUT_FUNC_FORWARD]*=nearEdge ? 0.65f : 0.45f;
                    bot.axes[INPUT_FUNC_SLIDE]*=nearEdge ? 0.65f : 0.45f;
                    bot.keys[INPUT_FUNC_FAST]=0;
                    return 1;
                }
            }
            bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0; return 1;
        }
        if (!nav.liftForNode[to]) { nav.waitUntil=0; nav.liftWaitAt=0; }
        if (diagonal && !nav.liftForNode[to]) {
            rdVector3 target=bot.nodes[to].pos;
            Bot_Aim(self,target,0);
            Bot_ThrustAxes(self,Bot_Sub(target,self->position),0);
            if ((target.z>self->position.z+0.03f || Bot_Horizontal(self->physicsParams.vel)<0.12f) &&
                bot.now>=bot.nextJump) {
                bot.keys[INPUT_FUNC_JUMP]=1; bot.nextJump=bot.now+0.45f;
            }
            return 1;
        }
        if (!nav.liftForNode[to]) {
            rdVector3 target=bot.nodes[to].pos;
            rdVector3 outDir=Bot_Sub(target,thing->position);
            flex_t outH=Bot_Horizontal(outDir);
            if (outH>0.02f && Bot_Horizontal(Bot_Sub(target,self->position))<0.15f) {
                rdVector3 beyond={target.x+outDir.x/outH*0.12f,target.y+outDir.y/outH*0.12f,target.z};
                if (Bot_Clear(self,self->sector,self->position,beyond,self->collideSize*0.8f,0))
                    target=beyond;
            }
            if (!Bot_AxisMove(self,from>=0 ? bot.nodes[from].pos : thing->position,target)) {
                bot.moveRun=BT_ON(ALWAYS_RUN); bot.moveBoost=0;
                Bot_Move(self,Bot_Sub(target,self->position),0);
            } else {
                rdVector3 remExit=Bot_Sub(target,self->position);
                if (BT_ON(ALWAYS_RUN) && Bot_Horizontal(remExit)>0.16f && Bot_RunSafe(self,remExit,0)) {
                    bot.keys[INPUT_FUNC_FAST]=1; bot.tele.asked=1;
                }
            }
            if (Bot_Horizontal(Bot_Sub(target,self->position))>0.02f)
                Bot_ThrustAxes(self,Bot_Sub(target,self->position),0);
            return 1;
        }
        if (!Bot_AxisMove(self,from>=0 ? bot.nodes[from].pos : self->position,bot.nodes[to].pos)) {
            bot.moveRun=BT_ON(ALWAYS_RUN); bot.moveBoost=0;
            Bot_Move(self,Bot_Sub(bot.nodes[to].pos,self->position),0);
        }
        return 1;
    }
    if (!atStop || (BT_ON(LIFT_CALL) && still<0.3f)) {
        nav.waitUntil=bot.now+0.4f;
        /* Never sit underneath a raised deck: exit the shaft footprint immediately
           so descending decks do not bounce off the player's head (blocked:). */
        if (Bot_LiftUnderDeck(self,lift,thing)) {
            Bot_LiftExitShaft(self,lift,thing,from);
            return 1;
        }
        /* An enter-only lift (e.g. SPEEDER.COG) parked at the opposite stop with
           zero buttons/thresholds/plates cannot be called from here: abandon
           quickly instead of waiting 18s forever (only after Bot_BindLifts ran!). */
        flex_t uncallSec=1.5f;
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat) uncallSec=8.0f;
#endif
        if (nav.liftsBound && !autoCycleLift && !atStop && still>=uncallSec && !lift->buttons && !lift->thresholds && !lift->plates) {
            fprintf(stderr,"BOT_LIFT name=%s t=%.2f event=uncallable lift=%d node=%d\n",
                bot.name,(double)bot.now,id-1,to);
            fflush(stderr);
            lift->failUntil[frame]=bot.now+30.0f;
            Bot_AvoidNode(&bot.nodes[to],25.0f);
            bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
            nav.liftWaitAt=0; nav.waitUntil=0; nav.liftCallStep=0;
            return 1;
        }
        if (stuck && bot.now>=nav.liftCallUntil) {
            if (!Bot_LiftPress(self,lift,id,0) && !Bot_LiftTrigger(self,lift,id,thing)) {
#ifdef JKBOT_MOTS_ACTIVE
                /* MotS 00_elev_switch.cog upper stop with button=-1 and lower_adjoin
                   thresholds at the bottom (e.g. mdm02_freezer lifts 13 & 16): when
                   routing downward while the car rests safely <=1.35u below at frame 0,
                   step directly onto the shaft to drop 0-damage onto the resting car
                   instead of stalling 12s waiting for an uncallable lift! */
                flex_t dzCar=self->position.z-bot.nodes[lift->node[0]].pos.z;
                if (Main_bMotsCompat && !autoCycleLift && atFrame0 &&
                    dzCar>0.25f && dzCar<=1.35f) {
                    rdVector3 dropTarget={thing->position.x,thing->position.y,self->position.z};
                    nav.waitUntil=0;
                    nav.hopUntil=bot.now+0.55f;
                    bot.tele.moved=1;
                    Bot_Aim(self,dropTarget,0);
                    if (!Bot_NavDirectMove(self,dropTarget,0))
                        Bot_ThrustAxes(self,Bot_Sub(dropTarget,self->position),0);
                    if (bot.routePos+1<bot.routeCount && bot.route[bot.routePos]==lift->node[1])
                        bot.routePos++;
                    return 1;
                }
#endif
            }
            return 1;
        }
        /* While waiting for a called/approaching lift, stage cleanly at the
           landing waiting node facing the shaft so boarding finishes well
           inside short sleeptime stops (e.g. 2.0s in 00_elev_switch.cog). */
        if (from>=0 && !nav.liftForNode[from] && !lift->plates &&
            fabsf(bot.nodes[from].pos.z-self->position.z)<0.35f) {
            rdVector3 waitPos=bot.nodes[from].pos;
            flex_t waitDist=Bot_Horizontal(Bot_Sub(waitPos,self->position));
            if (waitDist>0.12f) {
                Bot_Aim(self,waitPos,0);
                if (!Bot_NavDirectMove(self,waitPos,0))
                    Bot_Move(self,Bot_Sub(waitPos,self->position),0);
            } else {
                rdVector3 lookShaft=bot.nodes[to].pos;
                lookShaft.z=self->position.z;
                Bot_Aim(self,lookShaft,0);
            }
        }
        return 1;
    }
    nav.waitUntil=0; nav.liftCallStep=0;
    if (diagonal && nav.liftForNode[to]) {
        /* Boarding a diagonal transporter: aim straight onto deck center and hop if lip blocks. */
        rdVector3 target=bot.nodes[to].pos;
        Bot_Aim(self,target,0);
        if (!Bot_AxisMove(self,from>=0 ? bot.nodes[from].pos : self->position,target)) {
            Bot_ThrustAxes(self,Bot_Sub(target,self->position),0);
            if ((self->attach_flags&SITH_ATTACH_SURFACE) && bot.now>=bot.nextJump) {
                bot.keys[INPUT_FUNC_JUMP]=1; bot.nextJump=bot.now+0.55f;
            }
        }
        return 1;
    }
    if (!Bot_AxisMove(self,from>=0 ? bot.nodes[from].pos : self->position,bot.nodes[to].pos)) {
        bot.moveRun=BT_ON(ALWAYS_RUN); bot.moveBoost=0;
        Bot_Move(self,Bot_Sub(bot.nodes[to].pos,self->position),0);
    }
    return 1;
}

static int Bot_JoinMove(SithThing *self)
{
    if (!nav.ctf || !self->actorParams.pPlayer || self->actorParams.pPlayer->teamNum!=0) {
        if (nav.crossingEntry) {
            nav.crossingEntry=0; nav.crossingUntil=0; nav.waitUntil=0;
            bot.goal=-1; bot.nextPlan=0;
        }
        return 0;
    }
    int index=nav.crossingEntry ? nav.crossingEntry-1 : nav.selectedEntry;
    if (nav.objective!=BOT_OBJECTIVE_JOIN || index<0 || index>=nav.entryCount) return 0;
    BotTeamEntry *entry=&nav.entries[index];
    if (entry->team!=nav.requestedTeam || entry->node<0 || entry->node>=bot.nNodes) return 0;
    if (nav.crossingEntry && bot.now>=nav.crossingUntil) {
        Bot_AvoidNode(&bot.nodes[entry->node],8.0f);
        nav.crossingEntry=0; nav.selectedEntry=-1; nav.waitUntil=0;
        bot.goal=-1; bot.nextPlan=0; return 0;
    }
    if (!nav.crossingEntry) {
        rdVector3 delta=Bot_Sub(bot.nodes[entry->node].pos,self->position);
        flex_t maxReach=entry->chute ? 1.25f : 1.0f;
        SithSector *inSec=entry->insideSector ? entry->insideSector : entry->sector;
        if (Bot_Horizontal(delta)>0.18f || fabsf(delta.z)>0.20f ||
            Bot_Horizontal(Bot_Sub(entry->inside,self->position))>maxReach ||
            !sithIntersect_IsSphereInSector(&entry->inside,0.04f,inSec) ||
            !Bot_Clear(self,self->sector,self->position,entry->inside,self->collideSize*0.85f,0)) return 0;
        nav.crossingEntry=index+1; nav.crossingUntil=bot.now+(entry->chute ? 2.2f : 1.25f);
    }
    nav.waitUntil=bot.now+0.2f;
    if (self->sector==entry->sector ||
        (entry->chute && self->sector==entry->insideSector &&
         Bot_Horizontal(Bot_Sub(entry->inside,self->position))<0.10f)) {
        /* Wait for gravity drop / ordinary server COG response after crossing. */
        bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
        return 1;
    }
    Bot_Aim(self,entry->inside,0);
    /* Only this bounded, verified stock trigger entrance bypasses the
       ordinary floor-depth guard. It never walks toward the shaft bottom. */
    Bot_NavDirectMove(self,entry->inside,0);
    return 1;
}

/* jump_memory: a Jump or Force Jump leg that lands somewhere else is
   struck off for that many seconds, and so is every spot on the ledge it
   was aimed at: the next plan has to find another way up, or another goal. */
static int Bot_JumpFailed(int from, int to)
{
    for (int i=0;i<24;i++)
        if ((nav.failedJumps[i].perm || nav.failedJumps[i].until>bot.now) &&
            nav.failedJumps[i].from==from+1 && nav.failedJumps[i].to==to+1) return 1;
    return 0;
}
/* Strike one Jump or Force Jump leg off the planner's map (permanently for
   the remainder of the map when permanent==1, or 2*JUMP_MEMORY otherwise). */
static void Bot_StrikeJumpEx(int from, int to, int permanent)
{
    if (from<0 || to<0 || !(BT(JUMP_MEMORY)>0)) return;
    int slot=-1, oldest=-1;
    for (int i=0;i<24;i++) {
        if (nav.failedJumps[i].from==from+1 && nav.failedJumps[i].to==to+1) { slot=i; break; }
        if (!nav.failedJumps[i].perm &&
            (oldest<0 || nav.failedJumps[i].until<nav.failedJumps[oldest].until)) oldest=i;
    }
    if (slot<0) slot=oldest>=0 ? oldest : 0;
    nav.failedJumps[slot].from=from+1; nav.failedJumps[slot].to=to+1;
    nav.failedJumps[slot].perm=permanent ? 1 : nav.failedJumps[slot].perm;
    nav.failedJumps[slot].until=nav.failedJumps[slot].perm ? 1e9f : (bot.now+2*BT(JUMP_MEMORY));
}
static void Bot_StrikeJump(int from, int to) { Bot_StrikeJumpEx(from,to,0); }
static void Bot_JumpLanded(SithThing *self)
{
    int to=nav.jumpTo-1, from=nav.jumpFrom-1, wasForce=nav.jumpWasForce;
    nav.jumpTo=nav.jumpFrom=0; nav.jumpWasForce=0;
    if (to<0 || to>=bot.nNodes || !(BT(JUMP_MEMORY)>0)) return;
    rdVector3 miss=Bot_Sub(self->position,nav.jumpTarget);
    if (Bot_Horizontal(miss)<=0.35f && fabsf(miss.z)<=(wasForce ? 0.16f : 0.30f)) {
        Bot_ClearRegJumpFail(from,to);
        return;
    }
    /* On the target's level a short, walkable way from the mark: made it. */
    if (fabsf(miss.z)<=0.10f && Bot_Horizontal(miss)<=1.2f) {
        BotNode here={.pos=self->position,.sector=self->sector}; int drop=0;
        if (Bot_Walkable(&here,&bot.nodes[to],&drop) && !drop) {
            Bot_ClearRegJumpFail(from,to);
            return;
        }
    }
    int permStrike=0, keepRegFails=0;
    if (!wasForce && from>=0 && from<bot.nNodes) {
        int fails=Bot_RecordRegJumpFail(from,to);
        int canUpgrade=Bot_PlanUpgradedForceJumpFrom(self,&bot.nodes[from],&bot.nodes[to],NULL,NULL);
        if (canUpgrade && fails<=2) {
            bot.tele.jumpMisses++;
            fprintf(stderr,"BOT_JUMP name=%s event=miss from=%d to=%d off=%.2f dz=%.2f struck=0 reg_fails=%d pos=%.2f,%.2f,%.2f\n",
                bot.name,from,to,(double)Bot_Horizontal(miss),(double)miss.z,fails,
                (double)self->position.x,(double)self->position.y,(double)self->position.z);
            fflush(stderr);
            /* Keep edge active on fail #1/#2 only when a verified ceiling-safe
               Force Jump exists to promote attempt #3. */
            return;
        }
        if (!canUpgrade) {
            if (fails>=2) permStrike=1;
            else keepRegFails=1;
        }
    }
    flex_t seconds=BT(JUMP_MEMORY);
    Bot_StrikeJumpEx(from,to,permStrike);
    if (!keepRegFails) Bot_ClearRegJumpFail(from,to);
    const BotNode *aim=&bot.nodes[to];
    int struck=0;
    for (int i=0;i<bot.nNodes;i++) {
        rdVector3 d=Bot_Sub(bot.nodes[i].pos,aim->pos);
        if (Bot_Horizontal(d)<1.2f && fabsf(d.z)<0.35f) { Bot_AvoidNode(&bot.nodes[i],seconds); struck++; }
    }
    bot.tele.jumpMisses++;
    fprintf(stderr,"BOT_JUMP name=%s event=miss from=%d to=%d off=%.2f dz=%.2f struck=%d perm=%d pos=%.2f,%.2f,%.2f\n",bot.name,from,to,
        (double)Bot_Horizontal(miss),(double)miss.z,struck,permStrike,(double)self->position.x,(double)self->position.y,(double)self->position.z);
    fflush(stderr);
    bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
}

static int Bot_StartForceJump(SithThing *self,BotNode *landing,flex_t flight,flex_t hold)
{
    if (!Bot_RequestForce(self,SITHBIN_F_JUMP,hold,-1)) return 0;
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) {
        if (hold<0.15f) {
            /* SBX force_jump.cog <0.15s tap launches at full +3.90 Z and adds to playerVel:
               preserve full sprint momentum toward landing instead of zeroing axes! */
            bot.axes[INPUT_FUNC_FORWARD]=1.0f;
            bot.axes[INPUT_FUNC_SLIDE]=0.0f;
            bot.keys[INPUT_FUNC_FAST]=1;
            Bot_SbxOnNavForceJumpStart(self->position,landing->pos,flight,hold);
        } else {
            /* Standstill graph-solved Force Jump: let jkBotNavigate.inc's own calibrated
               air-steering land the solved arc (never hijack with modeNavChain!). */
            bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
            Bot_SbxCountNavForceJump();
        }
    } else
#endif
    {
        bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
    }
    bot.keys[INPUT_FUNC_JUMP]=0;
    nav.forceJumpPending=1; nav.forceChargeUntil=bot.now+hold;
    nav.forceFlight=flight; nav.jumpTarget=landing->pos; nav.jumpWasForce=1;
    bot.nextJump=bot.now+hold+flight+0.25f;
    bot.routeAim=1;
    Bot_Aim(self,landing->pos,0);
    return 1;
}

/* At the existing stuck or confinement deadline, consider a nearby upper
   foothold even when the current lower anchor has no edge to it. When
   forceEscape==1 (called from dry-ground confinement, e.g. under Bespin's
   central bridge sec 15), ignore goal distance and prefer escaping upward. */
static int Bot_RecoveryForceJump(SithThing *self,int waypoint,int forceEscape)
{
    if (!bot.graphDone || (self->sector->flags&SITH_SECTOR_UNDERWATER) ||
        !(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) ||
        (!forceEscape && (nav.objectiveValid || Bot_ObjectiveUrgent(self))) ||
        bot.forceBin>=0 || bot.forceCancel || bot.forceAvoid || bot.now<bot.nextForce ||
        Bot_Horizontal(self->physicsParams.vel)>(forceEscape ? 0.45f : 0.12f) ||
        !Bot_ForceReady(self,SITHBIN_F_JUMP,20)) return 0;
    if (!forceEscape && waypoint<0 && !bot.keys[INPUT_FUNC_JUMP] && !bot.keys[INPUT_FUNC_ACTIVATE] &&
        fabsf(bot.axes[INPUT_FUNC_FORWARD])+fabsf(bot.axes[INPUT_FUNC_SLIDE])<0.1f) return 0;
    int rank=(int)sithInventory_GetInventory(self,SITHBIN_F_JUMP);
    if (rank<1 || rank>4) return 0;
    int goal=forceEscape ? -1 : bot.goal;
    flex_t remaining=(goal>=0 && goal<bot.nNodes) ? Bot_Distance(self->position,bot.nodes[goal].pos) : -1;
    int candidates[6]={-1,-1,-1,-1,-1,-1}; flex_t scores[6]={1e20f,1e20f,1e20f,1e20f,1e20f,1e20f};
    for (int i=0;i<bot.nNodes;i++) {
        BotNode *n=&bot.nodes[i]; rdVector3 delta=Bot_Sub(n->pos,self->position);
        flex_t h=Bot_Horizontal(delta);
        if (!Bot_SectorSafe(n->sector) || (n->sector->flags&SITH_SECTOR_UNDERWATER) || nav.liftForNode[i] ||
            (!forceEscape && n->avoidUntil>bot.now) || delta.z<=BOT_STEP_UP || delta.z>1.6f ||
            h<0.14f || h>(forceEscape ? 1.15f : 0.90f)) continue;
        if (forceEscape && Bot_Distance(n->pos,self->position)<0.35f) continue;
        flex_t score=forceEscape ? (h-0.35f*delta.z) : h;
        if (remaining>=0) {
            flex_t next=Bot_Distance(n->pos,bot.nodes[goal].pos);
            if (next>=remaining-0.05f) continue;
            score+=next;
        }
        for (int j=0;j<6;j++) if (score<scores[j]) {
            for (int k=5;k>j;k--) { scores[k]=scores[k-1]; candidates[k]=candidates[k-1]; }
            scores[j]=score; candidates[j]=i; break;
        }
    }
    BotNode actual={.pos=self->position,.sector=self->sector}; flex_t flight,hold=0.35f*rank;
    for (int i=0;i<6 && candidates[i]>=0;i++) {
        BotNode *landing=&bot.nodes[candidates[i]];
        int drop=0;
        if ((!forceEscape && (Bot_Walkable(&actual,landing,&drop) || Bot_Jumpable(&actual,landing,&flight))) ||
            !Bot_ForceJumpProfile(&actual,landing,rank,&flight,&hold)) continue;
        /* Let the ordinary key hold cover the turn to the landing. */
        rdVector3 d=Bot_Sub(landing->pos,self->position);
        flex_t yaw=fabsf(atan2f(Bot_Dot(d,self->orient.rvec),Bot_Dot(d,self->orient.lvec))*BOT_DEG);
        if (!forceEscape && yaw>Bot_Max(0,hold-0.10f)*self->actorParams.maxRotVelocity*0.70f) continue;
        if (Bot_StartForceJump(self,landing,flight,hold)) {
            bot.goal=-1; bot.routeCount=0; bot.nextPlan=0;
            return 1;
        }
    }
    return 0;
}

/* Hold a reachable, supported shore after a breach. If the lip blocks
   the underwater chord, rise through a checked column before stroking in. */
static int Bot_ApproachShore(SithThing *self,const BotNode *bank)
{
    if ((bank->sector->flags&SITH_SECTOR_UNDERWATER) || Bot_Distance(self->position,bank->pos)>=0.9f) return 0;
    if (Bot_WaterClear(self->sector,self->position,bank->pos,self->moveSize) &&
        Bot_NavDirectMove(self,bank->pos,1)) {
        bot.routeMode=BOT_ROUTE_SWIM; bot.routeAim=1; Bot_Aim(self,bank->pos,0);
        return 1;
    }
    if (!(self->sector->flags&SITH_SECTOR_UNDERWATER)) return 0;
    BotNode wet={.sector=self->sector,.pos=self->position};
    rdVector3 surface;
    if (!Bot_WaterSurface(&wet,self->moveSize,&surface)) return 0;
    surface.z+=self->moveSize;
    SithSector *air=Bot_SectorAt(&surface,self->sector);
    if (!Bot_SectorSafe(air) || (air->flags&SITH_SECTOR_UNDERWATER) ||
        !Bot_WaterClear(air,surface,bank->pos,self->moveSize)) return 0;
    bot.routeMode=BOT_ROUTE_SWIM; bot.routeAim=1; Bot_Aim(self,bank->pos,0);
    bot.keys[INPUT_FUNC_JUMP]=!(self->physicsParams.flags&SITH_PF_ONWATERSURFACE) || !bot.previous[INPUT_FUNC_JUMP];
    return 1;
}

/* Length of plain, nearly straight walking ahead on the current route. A
   jump, drop, lift, swim or Force leg, a corner sharper than about 25
   degrees and the end of the route each end the stretch. */
static flex_t Bot_StraightWalk(SithThing *self,flex_t enough)
{
    rdVector3 heading=Bot_Sub(bot.nodes[bot.route[bot.routePos]].pos,self->position);
    flex_t total=Bot_Horizontal(heading);
    if (total<0.001f) return 0;
    heading.x/=total; heading.y/=total;
    for (int i=bot.routePos+1;i<bot.routeCount && total<enough;i++) {
        int a=bot.route[i-1], b=bot.route[i], mode=-1;
        for (int k=0;k<bot.nodes[a].nEdges;k++)
            if (bot.nodes[a].edges[k].to==b) { mode=bot.nodes[a].edges[k].drop; break; }
        rdVector3 leg=Bot_Sub(bot.nodes[b].pos,bot.nodes[a].pos);
        flex_t length=Bot_Horizontal(leg);
        if (mode==BOT_ROUTE_GATE) mode=BOT_ROUTE_WALK; /* an open field is walked */
        if ((mode!=BOT_ROUTE_WALK && mode!=BOT_ROUTE_DROP) || nav.liftForNode[b] || length<0.001f ||
            leg.x*heading.x+leg.y*heading.y<0.9f*length) break;
        if (mode==BOT_ROUTE_DROP &&
#ifdef JKBOT_SBX_ACTIVE
            (Bot_SbxActive() ? Bot_SbxDropIsTrueHazard(self,bot.nodes[b].pos,bot.nodes[b].sector,NULL,NULL)
                             : Bot_NearLethalDrop(self,bot.nodes[b].pos,bot.nodes[b].sector,0.30f))
#else
            Bot_NearLethalDrop(self,bot.nodes[b].pos,bot.nodes[b].sector,0.30f)
#endif
           ) break;
        heading.x=leg.x/length; heading.y=leg.y/length; total+=length;
    }
    return total;
}

/* always_run: whether a precision jump, lift, Force Jump or lethal-rim drop
   starts within this distance along the route. Non-lethal step-downs and
   planned water entries stay at full human Always-Run speed. */
static int Bot_BrakeAhead(SithThing *self,flex_t within)
{
    flex_t total=Bot_Horizontal(Bot_Sub(bot.nodes[bot.route[bot.routePos]].pos,self->position));
    flex_t dropProbe=Main_bMotsCompat ? 0.65f : 0.30f;
    for (int i=bot.routePos+1;i<bot.routeCount && total<within;i++) {
        int a=bot.route[i-1], b=bot.route[i], mode=-1;
        for (int k=0;k<bot.nodes[a].nEdges;k++)
            if (bot.nodes[a].edges[k].to==b) { mode=bot.nodes[a].edges[k].drop; break; }
        int safeDrop=(mode==BOT_ROUTE_DROP &&
                      Bot_DropSafeForHealth(self,bot.nodes[a].pos.z-bot.nodes[b].pos.z) &&
#ifdef JKBOT_SBX_ACTIVE
                      !(Bot_SbxActive() ? Bot_SbxDropIsTrueHazard(self,bot.nodes[b].pos,bot.nodes[b].sector,NULL,NULL)
                                        : Bot_NearLethalDrop(self,bot.nodes[b].pos,bot.nodes[b].sector,dropProbe))
#else
                      !Bot_NearLethalDrop(self,bot.nodes[b].pos,bot.nodes[b].sector,dropProbe)
#endif
                     );
        int safeJump=(mode==BOT_ROUTE_JUMP &&
                      bot.nodes[b].pos.z>=bot.nodes[a].pos.z-0.18f &&
                      !Bot_NearLethalDrop(self,bot.nodes[b].pos,bot.nodes[b].sector,dropProbe));
        if ((mode!=BOT_ROUTE_WALK && mode!=BOT_ROUTE_GATE && mode!=BOT_ROUTE_WATER_ENTRY &&
             mode!=BOT_ROUTE_RUNJUMP && !safeDrop && !safeJump) ||
            nav.liftForNode[b]) return 1;
        if (Main_bMotsCompat && self->actorParams.extraSpeed>0.01f &&
            Bot_NearLethalDrop(self,bot.nodes[b].pos,bot.nodes[b].sector,0.55f)) return 1;
        total+=Bot_Horizontal(Bot_Sub(bot.nodes[b].pos,bot.nodes[a].pos));
    }
    return 0;
}

/* Without a reachable graph leg, move on Red's collision-checked floor.
 * Objective headings are retained, including the stock CTF lobby objective. */
static int Transfer_Explore(SithThing *self)
{
    if (!transfer.initialized || !transfer.map[0] || bot.nextRecovery>0 || nav.seekingSurface ||
        !(self->attach_flags & (SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) ||
        self->sector->flags&SITH_SECTOR_UNDERWATER || Bot_NavigationWaiting(self)) return 0;
    /* Do not blindly steer across unrailed CTF start-room bridges before the
       nav graph is ready (prevents C2/C3 pre-ready FALLDEATH pit deaths). */
    if (!bot.graphDone && nav.ctf && nav.objective==BOT_OBJECTIVE_JOIN) return 0;
    rdVector3 desired=self->orient.lvec;
    if (nav.objectiveValid) desired=Bot_Sub(nav.objectivePos,self->position);
    else if (nav.ctf || nav.objective==BOT_OBJECTIVE_AIR) return 0;
    if (Bot_Horizontal(desired)<0.12f) return 0;
    static const flex_t angles[]={0,0.45f,-0.45f,0.95f,-0.95f};
    for (int i=0;i<5;++i) {
        flex_t a=angles[i]; rdVector3 blocked;
        rdVector3 dir={desired.x*cosf(a)-desired.y*sinf(a),desired.x*sinf(a)+desired.y*cosf(a),0};
        if (!Bot_SafeDirection(self,dir,0,0.30f,&blocked)) continue;
        rdVector3 aim={self->position.x+dir.x,self->position.y+dir.y,self->position.z};
        Bot_Aim(self,aim,0);
        bot.moveRun=BT_ON(ALWAYS_RUN); bot.moveBoost=0;
        Bot_Move(self,dir,0);
        if (transfer.trace && bot.now>=transfer.nextExploreLog) {
            transfer.nextExploreLog=bot.now+1;
            fprintf(stderr,"BOT_NAV_FALLBACK name=%s t=%.3f objective=%d sector=%u fwd=%.5f slide=%.5f\n",
                bot.name,(double)bot.now,nav.objective,(unsigned)self->sector->id,
                (double)bot.axes[INPUT_FUNC_FORWARD],(double)bot.axes[INPUT_FUNC_SLIDE]);
        }
        return 1;
    }
    return 0;
}

/* Final ordinary-ground input check. A lateral coast can put the body over
   a catwalk even if the next requested direction is along the catwalk, and
   keeps actors outside raised elevator shaft pits. */
#define JKBOT_MESH_COAST_GUARD 1
static void Bot_GuardGround(SithThing *self)
{
    /* Escape-only dry-land crouch assist: hold DUCK only when already inside
       a tight ceiling (<0.215u) or during a temporary confinement crouch escape. */
    if (self && self->sector && !(self->sector->flags&SITH_SECTOR_UNDERWATER) &&
        self->attach_flags &&
        (Bot_LowCeilingAt(self,self->position,self->sector) || nav.crouchEscapeUntil>bot.now)) {
        bot.keys[INPUT_FUNC_DUCK]=1;
        bot.keys[INPUT_FUNC_FAST]=0;
    }
    if (nav.shelfBackUntil>bot.now && nav.shelfLift>0 && nav.shelfLift<=nav.liftCount) {
        SithThing *deck=Bot_NavThing(nav.lifts[nav.shelfLift-1].thing);
        if (deck && self->attachedThing==deck) {
            rdVector3 back=Bot_Sub(deck->position,self->position);
            if (Bot_Horizontal(back)>0.035f) Bot_ThrustAxes(self,back,0);
            else bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
            bot.keys[INPUT_FUNC_FAST]=bot.keys[INPUT_FUNC_JUMP]=0;
            nav.waitUntil=bot.now+0.2f;
            return;
        }
    }
    if (nav.dismountUntil>bot.now && nav.shelfLift>0 && nav.shelfLift<=nav.liftCount) {
        const BotLift *lift=&nav.lifts[nav.shelfLift-1];
        SithThing *deck=Bot_NavThing(lift->thing);
        if (deck && self->attachedThing==deck) {
            nav.waitUntil=bot.now+0.25f;
            for (int k=0;k<2;k++) {
                const BotNode *stop=&bot.nodes[lift->node[k]];
                if (fabsf(deck->position.z+lift->top+BOT_FOOT_HEIGHT-stop->pos.z)>0.045f) continue;
                int best=-1; flex_t nearest=1e6f;
                for (int j=0;j<stop->nEdges;j++) {
                    const BotEdge *edge=&stop->edges[j]; const BotNode *next=&bot.nodes[edge->to];
                    flex_t dist=Bot_Horizontal(Bot_Sub(stop->pos,next->pos));
                    if (edge->drop==BOT_ROUTE_LIFT && !nav.liftForNode[edge->to] &&
                        fabsf(next->pos.z-stop->pos.z)<0.16f && dist>0.12f && dist<nearest) {
                        best=edge->to; nearest=dist;
                    }
                }
                if (best>=0) {
                    Bot_Aim(self,bot.nodes[best].pos,0); Bot_AxisMove(self,stop->pos,bot.nodes[best].pos);
                    bot.keys[INPUT_FUNC_FAST]=bot.keys[INPUT_FUNC_JUMP]=0;
                    return;
                }
            }
            bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
            bot.keys[INPUT_FUNC_FAST]=bot.keys[INPUT_FUNC_JUMP]=0;
            return;
        }
        if (self->attach_flags&SITH_ATTACH_SURFACE) nav.dismountUntil=0;
    }
    int onCatwalk=(self->attach_flags&SITH_ATTACH_THINGFACE) &&
        (Bot_StaticFixture(self->attachedThing) || Bot_StandableFloorDoor(self->attachedThing)) &&
        (self->attachedThing->flags&SITH_TF_STANDABLE) && self->sector &&
        !(self->sector->flags&SITH_SECTOR_FALLDEATH);
    if ((!(self->attach_flags&SITH_ATTACH_SURFACE) && !onCatwalk) || !self->sector ||
        (self->sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_NOGRAVITY)) ||
        Bot_SectorHasActiveThrust(self->sector)) return;
    flex_t radius=Bot_Max(self->moveSize,0.025f);
    flex_t f=bot.axes[INPUT_FUNC_FORWARD], s=bot.axes[INPUT_FUNC_SLIDE]*BOT_STRAFE_GAIN;
    if (f<0) f*=0.5f;
    rdVector3 input={f*self->orient.lvec.x+s*self->orient.rvec.x,f*self->orient.lvec.y+s*self->orient.rvec.y,0};
    rdVector3 velocity=self->physicsParams.vel;
    flex_t speed=Bot_Horizontal(velocity), drag=self->physicsParams.surfDrag;
    for (int i=0;i<nav.liftCount;i++) {
        if (Main_bMotsCompat && nav.hopUntil>bot.now) break;
        const BotLift *lift=&nav.lifts[i];
        SithThing *deck=Bot_NavThing(lift->thing);
        if (!deck || !deck->trackParams.aFrames || deck->trackParams.loadedFrames<2 ||
            lift->maxX<=lift->minX || lift->maxY<=lift->minY) continue;
        const SithPathFrame *frames=deck->trackParams.aFrames;
        if (Bot_Horizontal(Bot_Sub(frames[0].pos,frames[1].pos))>=0.025f) continue;
        flex_t foot=self->position.z-BOT_FOOT_HEIGHT;
        /* Walkable underpass below a lift whose lowest frame clears a standing
           player's head (e.g. Bespin sec 45/52) is not a crush shaft. */
        if (Bot_Min(frames[0].pos.z,frames[1].pos.z)+lift->bottom>=foot+0.21f) continue;
        if (deck->position.z+lift->bottom < foot+0.025f ||
            foot<Bot_Min(frames[0].pos.z,frames[1].pos.z)+lift->bottom-0.35f) continue;
        rdVector3 pos=Bot_Sub(self->position,deck->position);
        flex_t margin=radius*0.55f;
        flex_t distances[4]={pos.x-lift->minX+margin,lift->maxX-pos.x+margin,
                             pos.y-lift->minY+margin,lift->maxY-pos.y+margin};
        int nearest=0;
        for (int j=1;j<4;j++) if (distances[j]<distances[nearest]) nearest=j;
        rdVector3 dirs[4]={{-1,0,0},{1,0,0},{0,-1,0},{0,1,0}};
        if (distances[nearest]<0) {
            /* Only refuse walking into a shaft from outside when the shaft is
               actually hazardous: a recessed pit (>0.09 deep, e.g. C3 380/530),
               the deck is low/descending (<1.0 overhead), or we are actively
               waiting for this lift. Allows walking out of alcoves that share
               a pass-through lift shaft (e.g. JHS sec 197 -> sec 76) when the
               lift is parked high overhead. */
            int waitingThis=(bot.routeMode==BOT_ROUTE_LIFT && nav.liftTrack==i+1);
            int lowDeck=(deck->position.z+lift->bottom < foot+1.6f);
            int recessedPit=0;
            if (!waitingThis && !lowDeck) {
                rdVector3 pitProbe={deck->position.x,deck->position.y,self->position.z+0.15f};
                rdVector3 pitFloor; SithSector *pitSec=NULL;
                if (!Bot_Floor(pitProbe,self->sector,1.2f,&pitFloor,&pitSec) ||
                    self->position.z-pitFloor.z>0.18f) recessedPit=1;
            }
            if (!waitingThis && !lowDeck && !recessedPit) continue;
            rdVector3 next={pos.x+input.x*0.13f+velocity.x*0.09f,pos.y+input.y*0.13f+velocity.y*0.09f,0};
            if (next.x<lift->minX-margin || next.x>lift->maxX+margin ||
                next.y<lift->minY-margin || next.y>lift->maxY+margin) continue;
            if (Bot_Dot(velocity,dirs[nearest])<-0.06f) Bot_ThrustAxes(self,dirs[nearest],0);
            else bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
            bot.keys[INPUT_FUNC_FAST]=bot.keys[INPUT_FUNC_JUMP]=0;
            return;
        } else {
            rdVector3 blocked;
            int escape=-1; flex_t best=1e6f;
            for (int j=0;j<4;j++) if (distances[j]<best &&
                Bot_GroundCorridor(self,dirs[j],0,distances[j]+radius,0,&blocked)) { escape=j; best=distances[j]; }
            if (escape>=0) {
                Bot_ThrustAxes(self,dirs[escape],0);
                bot.keys[INPUT_FUNC_FAST]=bot.keys[INPUT_FUNC_JUMP]=0;
                return;
            }
            /* Recessed elevator pit (e.g. C3 380/530): floor outside shaft is
               0.10-0.25 higher than pit floor; thrust + jump out onto landing! */
            if (Bot_LiftExitShaft(self,lift,deck,-1)) return;
            continue;
        }
    }
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) { Bot_SbxGuardGround(self); return; }
#endif

    if (Main_bMotsCompat && bot.keys[INPUT_FUNC_JUMP] &&
        !(nav.jumpUntil>bot.now || nav.forceJumpPending ||
          bot.routeMode==BOT_ROUTE_JUMP || bot.routeMode==BOT_ROUTE_RUNJUMP ||
          bot.routeMode==BOT_ROUTE_FORCEJUMP) &&
        Bot_NearLethalDrop(self,self->position,self->sector,1.20f)) {
        bot.keys[INPUT_FUNC_JUMP]=0;
    }
    int onChuteApproach=bot.followingRoute && bot.routePos>=0 && bot.routePos<bot.routeCount &&
        (Bot_IsChuteMouthNode(bot.route[bot.routePos]) ||
         (bot.routePos+1<bot.routeCount && Bot_IsChuteMouthNode(bot.route[bot.routePos+1])) ||
         (bot.routePos>0 && Bot_IsChuteMouthNode(bot.route[bot.routePos-1])));
    if (onChuteApproach || bot.keys[INPUT_FUNC_JUMP] || nav.jumpUntil>bot.now || nav.forceJumpPending ||
        nav.hopUntil>bot.now || nav.liftStep || nav.deadDropUntil>bot.now || nav.crossingEntry ||
        (bot.routeMode==BOT_ROUTE_LIFT && (!Main_bMotsCompat || (self->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE)))) ||
        bot.routeMode==BOT_ROUTE_DROP || bot.routeMode==BOT_ROUTE_JUMP ||
        bot.routeMode==BOT_ROUTE_RUNJUMP || bot.routeMode==BOT_ROUTE_WATER_ENTRY ||
        bot.routeMode==BOT_ROUTE_WATER_EXIT) return;
    rdVector3 pos=self->position, floor;
    SithSector *sector;
    pos.z+=0.03f;
    if (!Bot_Floor(pos,self->sector,BOT_FOOT_HEIGHT+0.31f,&floor,&sector)) {
        rdVector3 toward={0};
        for (int i=0;i<8;i++) {
            flex_t angle=(flex_t)i*(flex_t)M_PI/4.0f;
            rdVector3 dir={cosf(angle),sinf(angle),0};
            rdVector3 foot={pos.x+dir.x*radius*1.35f,pos.y+dir.y*radius*1.35f,pos.z};
            if (Bot_Floor(foot,self->sector,BOT_FOOT_HEIGHT+0.12f,&floor,&sector) &&
                fabsf(floor.z-self->position.z)<0.09f && Bot_Clear(self,self->sector,self->position,floor,radius*0.8f,0)) {
                toward.x+=dir.x; toward.y+=dir.y;
            }
        }
        if (Bot_Horizontal(toward)>0.1f) {
            Bot_ThrustAxes(self,toward,0);
            bot.keys[INPUT_FUNC_FAST]=speed>0.2f && Bot_Dot(toward,velocity)<0;
        }
        return;
    }
    /* Narrow unrailed catwalk & lethal-abyss safety: distinguish truly narrow
       unrailed beams (drops on BOTH sides) or sheer lethal/deep-shaft drops
       (>BOT_MAX_DROP / no safe floor, e.g. Bespin sec 35/36/37 over sec 87
       falldeath or upper lift shafts) from ordinary safe balconies/stairs.
       Preserve full strafe-run sprint on safe walkways; cut sprint, recenter
       inward, and brake early whenever risking a fall into a lethal drop! */
    flex_t inLen=Bot_Horizontal(input);
    rdVector3 moveRef=inLen>0.1f ? (rdVector3){input.x/inLen,input.y/inLen,0} :
        speed>0.1f ? (rdVector3){velocity.x/speed,velocity.y/speed,0} :
        (rdVector3){self->orient.lvec.x,self->orient.lvec.y,0};
    flex_t refLen=Bot_Horizontal(moveRef);
    flex_t curDropDz=(bot.followingRoute && bot.routePos>=0 && bot.routePos<bot.routeCount &&
                      bot.route[bot.routePos]>=0 && bot.route[bot.routePos]<bot.nNodes)
                     ? (self->position.z-bot.nodes[bot.route[bot.routePos]].pos.z) : 99.0f;
    int allowDrop=(bot.followingRoute && bot.routeMode==BOT_ROUTE_DROP &&
                   Bot_DropSafeForHealth(self,curDropDz));
    int nextIsDrop=0;
    flex_t nextDropDz=0.0f;
    if (!allowDrop && bot.followingRoute && bot.routeMode==BOT_ROUTE_WALK &&
        bot.routePos>=0 && bot.routePos+1<bot.routeCount) {
        for (int look=0;look<2 && !nextIsDrop && bot.routePos+look+1<bot.routeCount;look++) {
            int curN=bot.route[bot.routePos+look], nxtN=bot.route[bot.routePos+look+1];
            if (curN<0 || curN>=bot.nNodes || nxtN<0 || nxtN>=bot.nNodes) break;
            if (look==1 && Bot_Horizontal(Bot_Sub(bot.nodes[curN].pos,self->position))>1.35f) break;
            flex_t ndz=bot.nodes[curN].pos.z-bot.nodes[nxtN].pos.z;
            if (!Bot_DropSafeForHealth(self,ndz)) continue;
            for (int ei=0;ei<bot.nodes[curN].nEdges;ei++) {
                if (bot.nodes[curN].edges[ei].to==nxtN && bot.nodes[curN].edges[ei].drop==BOT_ROUTE_DROP) {
                    nextIsDrop=1; nextDropDz=Bot_Max(0.0f,ndz); break;
                }
            }
        }
    }
    /* In melee/saber combat on high ground (e.g. BGJ ship deck or cliffs),
       allow jumping/dropping down onto a lower opponent across non-lethal
       dry drops instead of braking back onto the ledge forever. */
    flex_t combatDropCap=0.0f;
    if (!allowDrop && !Main_bMotsCompat &&
        bot.targetSlot>=0 && bot.targetSlot<(int)jkPlayer_maxPlayers &&
        self->actorParams.health>=40.0f &&
        (bot.sabersOnly || sithInventory_GetCurrentWeapon(self)==10)) {
        SithThing *ct=jkPlayer_playerInfos[bot.targetSlot].pLocalPlayer;
        if (ct && !(ct->flags&SITH_TF_DEAD) && ct->actorParams.health>0.0f &&
            ct->position.z<self->position.z-0.30f &&
            Bot_Horizontal(Bot_Sub(ct->position,self->position))<7.5f) {
            combatDropCap=(self->actorParams.health>=70.0f) ? 2.12f :
                (self->actorParams.health>=55.0f ? 1.95f : 1.55f);
        }
    }
    int freeZeroDmgDrop=(!Main_bMotsCompat && !bot.followingRoute);
    int allowWater=Bot_IntentionalWaterLeg(self);
    int narrowBeam=0, nearLethal=0, lethalAhead=0, bridgeRunOk=0;
    if (refLen>0.1f) {
        rdVector3 perp={-moveRef.y/refLen,moveRef.x/refLen,0};
        /* Detect a true lethal drop straight ahead along movement heading
           (e.g. m2 sec 78 over sec 79, or Force Speed exiting m4 sec 17 onto
           the narrow sec 88/71 rim over sec 87). Extend lookahead under Speed. */
        {
            flex_t maxLook=0.32f;
            if (self->actorParams.extraSpeed>0.01f && drag>=1.0f)
                maxLook+=Bot_Min(0.95f,speed/drag*0.85f);
            else if (Main_bMotsCompat && drag>=1.0f)
                maxLook=Bot_Max(maxLook,0.30f+Bot_Min(0.60f,speed/drag*0.75f));
            flex_t startLook=(Main_bMotsCompat || self->actorParams.extraSpeed>0.01f) ? 0.16f : 0.24f;
            flex_t lethalDist=0.0f;
            rdVector3 prevP=pos;
            for (flex_t d=startLook;d<=maxLook+0.01f;d+=0.12f) {
                flex_t probeD=Bot_Min(d,maxLook);
                rdVector3 fwdP={pos.x+moveRef.x/refLen*probeD,pos.y+moveRef.y/refLen*probeD,pos.z};
                if (!Bot_Clear(self,self->sector,prevP,fwdP,radius*0.65f,0)) break;
                if (Bot_DropIsLethal(fwdP,self->sector)) {
                    lethalAhead=1; nearLethal=1; narrowBeam=1; lethalDist=probeD;
                    bot.keys[INPUT_FUNC_FAST]=0;
                    break;
                }
                prevP=fwdP;
            }
            if (lethalAhead &&
                lethalDist<=(self->actorParams.extraSpeed>0.01f ? 0.58f : 0.36f) &&
                inLen>0.05f && Bot_Dot(input,moveRef)>0.0f) {
                rdVector3 back={-moveRef.x/refLen,-moveRef.y/refLen,0};
                if (speed>0.12f && Bot_Dot(velocity,moveRef)>0.05f) Bot_ThrustAxes(self,back,0);
                else bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
                f=bot.axes[INPUT_FUNC_FORWARD]; s=bot.axes[INPUT_FUNC_SLIDE]*BOT_STRAFE_GAIN;
                if (f<0) f*=0.5f;
                input=(rdVector3){f*self->orient.lvec.x+s*self->orient.rvec.x,
                                  f*self->orient.lvec.y+s*self->orient.rvec.y,0};
                inLen=Bot_Horizontal(input);
            }
            /* High-momentum corner coasting guard (Speed Jedi / MotS classes):
               when turning sharply or strafing near a window/ledge, moveRef may
               point along the ledge while velocity still carries the body toward
               a lethal drop ahead. Brake along -velDir! */
            if ((Main_bMotsCompat || self->actorParams.extraSpeed>0.01f) && speed>0.16f) {
                rdVector3 velDir={velocity.x/speed,velocity.y/speed,0};
                flex_t vMaxLook=0.22f+Bot_Min(1.05f,speed/Bot_Max(drag,1.0f)*0.95f);
                rdVector3 vPrev=pos;
                int velLethal=0;
                for (flex_t vd=0.14f;vd<=vMaxLook+0.01f;vd+=0.11f) {
                    flex_t pd=Bot_Min(vd,vMaxLook);
                    rdVector3 vp={pos.x+velDir.x*pd,pos.y+velDir.y*pd,pos.z};
                    if (!Bot_Clear(self,self->sector,vPrev,vp,radius*0.65f,0)) break;
                    if (Bot_DropIsLethal(vp,self->sector)) { velLethal=1; break; }
                    vPrev=vp;
                }
                if (velLethal) {
                    nearLethal=1; narrowBeam=1;
                    bot.keys[INPUT_FUNC_FAST]=0;
                    flex_t vIn=Bot_Dot(input,velDir);
                    rdVector3 braked={input.x-velDir.x*(Bot_Max(0.0f,vIn)+0.95f),
                                      input.y-velDir.y*(Bot_Max(0.0f,vIn)+0.95f),0};
                    if (Bot_Horizontal(braked)>0.05f) Bot_ThrustAxes(self,braked,0);
                    else Bot_ThrustAxes(self,(rdVector3){-velDir.x,-velDir.y,0},0);
                    f=bot.axes[INPUT_FUNC_FORWARD]; s=bot.axes[INPUT_FUNC_SLIDE]*BOT_STRAFE_GAIN;
                    if (f<0) f*=0.5f;
                    input=(rdVector3){f*self->orient.lvec.x+s*self->orient.rvec.x,
                                      f*self->orient.lvec.y+s*self->orient.rvec.y,0};
                    inLen=Bot_Horizontal(input);
                }
            }
        }
        if (!lethalAhead) {
            flex_t runDist=Bot_Max(Bot_Runway(self,1,0),0.55f);
            bridgeRunOk=Bot_BridgeRunAligned(self,self->position,self->sector,moveRef,runDist,0);
        }
        int shoulderDrops=0, shoulderLethal=0;
        for (int side=-1;side<=1;side+=2) {
            rdVector3 shoulder={pos.x+perp.x*side*0.26f,pos.y+perp.y*side*0.26f,pos.z};
            if (Bot_Clear(self,self->sector,pos,shoulder,radius*0.65f,0)) {
                if (!Bot_Floor(shoulder,self->sector,BOT_FOOT_HEIGHT+0.40f,&floor,&sector) ||
                    (!allowWater && sector && (sector->flags&SITH_SECTOR_UNDERWATER))) {
                    shoulderDrops++;
                    /* True lethal drop (SITH_SECTOR_FALLDEATH or >2.15u dry void) ->
                       track lethal shoulder; engage beam throttle immediately when
                       BOTH sides drop (narrow unrailed catwalk), while one-sided
                       wide balconies defer to the tighter +/-0.14u dropEdge check
                       when lethalAhead==0 && velLethal==0! */
                    if (Bot_DropIsLethal(shoulder,self->sector))
                        shoulderLethal=1;
                }
            }
        }
        if (shoulderDrops>=2) {
            narrowBeam=1;
            if (shoulderLethal) nearLethal=1;
            if (nearLethal && !bridgeRunOk) bot.keys[INPUT_FUNC_FAST]=0;
        } else if (nearLethal) {
            narrowBeam=1;
            if (!bridgeRunOk) bot.keys[INPUT_FUNC_FAST]=0;
        }
        int dropEdge[2]={0,0}, safeEdge[2]={0,0};
        flex_t sideDropAllow=(allowDrop || nextIsDrop) ? (Bot_MaxDropLimit()+0.35f) :
            (combatDropCap>0.0f ? combatDropCap : (freeZeroDmgDrop ? 1.05f : 0.38f));
        for (int k=0;k<2;k++) {
            int side=k ? 1 : -1;
            rdVector3 ep={pos.x+perp.x*side*0.14f,pos.y+perp.y*side*0.14f,pos.z};
            if (Bot_Clear(self,self->sector,pos,ep,radius*0.65f,0)) {
                if (Bot_Floor(ep,self->sector,BOT_FOOT_HEIGHT+sideDropAllow+0.06f,&floor,&sector) &&
                    !Bot_SectorLethalTrap(self,floor,sector) &&
                    !Bot_DropIsLethal(ep,self->sector) &&
                    (allowWater || !sector || !(sector->flags&SITH_SECTOR_UNDERWATER)) &&
                    (self->position.z-floor.z<=sideDropAllow)) {
                    safeEdge[k]=1;
                } else {
                    dropEdge[k]=1;
                    if (Bot_DropIsLethal(ep,self->sector)) {
                        nearLethal=1; narrowBeam=1;
                        if (!bridgeRunOk) bot.keys[INPUT_FUNC_FAST]=0;
                    }
                }
            }
        }
        if (dropEdge[0] && dropEdge[1]) {
            narrowBeam=1;
            if (nearLethal && !bridgeRunOk) bot.keys[INPUT_FUNC_FAST]=0;
        } else if (dropEdge[0]!=dropEdge[1]) {
            int dropIdx=dropEdge[1] ? 1 : 0;
            flex_t outSign=dropIdx ? 1.0f : -1.0f;
            rdVector3 outward={perp.x*outSign,perp.y*outSign,0};
            flex_t outIn=Bot_Dot(input,outward), outVel=Bot_Dot(velocity,outward);
            if (outIn>0.0f || outVel>(nearLethal ? 0.03f : 0.05f) || (nearLethal && safeEdge[1-dropIdx])) {
                rdVector3 fixed=input;
                if (outIn>0.0f) { fixed.x-=outward.x*outIn; fixed.y-=outward.y*outIn; }
                if (safeEdge[1-dropIdx]) {
                    flex_t nudge=(outVel>0.04f || nearLethal) ? 0.85f : 0.45f;
                    fixed.x-=outward.x*nudge; fixed.y-=outward.y*nudge;
                }
                if (Bot_Horizontal(fixed)>0.05f) {
                    int keepFast=bot.keys[INPUT_FUNC_FAST];
                    Bot_ThrustAxes(self,fixed,0);
                    bot.keys[INPUT_FUNC_FAST]=keepFast;
                }
                else if (narrowBeam) bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
                /* Preserve human Always-Run along safe walkways/centered bridges;
                   only kill sprint on unaligned lethal ledges or high outward drift. */
                if ((nearLethal && !bridgeRunOk) || outVel>0.30f) bot.keys[INPUT_FUNC_FAST]=0;
                f=bot.axes[INPUT_FUNC_FORWARD]; s=bot.axes[INPUT_FUNC_SLIDE]*BOT_STRAFE_GAIN;
                if (f<0) f*=0.5f;
                input=(rdVector3){f*self->orient.lvec.x+s*self->orient.rvec.x,
                                  f*self->orient.lvec.y+s*self->orient.rvec.y,0};
                inLen=Bot_Horizontal(input);
            }
        }
        /* When Force Speed is active on an unrailed ledge bordering a lethal
           abyss (e.g. m2 sec 78, m4 sec 88/37), throttle analog thrust so
           extraSpeed never launches the bot over the edge; on centered narrow
           catwalks (bridgeRunOk), keep FAST=1 with throttle so effective speed
           matches normal human sprint without extraSpeed overshoot. */
        if (nearLethal && self->actorParams.extraSpeed>0.01f) {
            flex_t scale=Bot_PrecisionThrottle(self);
            bot.axes[INPUT_FUNC_FORWARD]*=scale;
            bot.axes[INPUT_FUNC_SLIDE]*=scale;
            if (!bridgeRunOk) bot.keys[INPUT_FUNC_FAST]=0;
            f=bot.axes[INPUT_FUNC_FORWARD]; s=bot.axes[INPUT_FUNC_SLIDE]*BOT_STRAFE_GAIN;
            if (f<0) f*=0.5f;
            input=(rdVector3){f*self->orient.lvec.x+s*self->orient.rvec.x,
                              f*self->orient.lvec.y+s*self->orient.rvec.y,0};
            inLen=Bot_Horizontal(input);
        }
    }
    if (drag<1.0f) return;
    flex_t dt=Bot_Clamp(bot.frameDt,0.01f,0.06f);
    flex_t accel=(self->actorParams.maxThrust+self->actorParams.extraSpeed)*(bot.keys[INPUT_FUNC_FAST] ? 2.0f : 1.0f);
    rdVector3 predVel={velocity.x+(input.x*accel-velocity.x*drag)*dt,
                       velocity.y+(input.y*accel-velocity.y*drag)*dt,0};
    rdVector3 checkVels[2]={velocity,predVel};
    flex_t minSp=narrowBeam ? 0.08f : 0.24f;
    flex_t safeDropAllow=allowDrop ? (Bot_MaxDropLimit()+0.35f) :
        nextIsDrop ? Bot_Max(BOT_FOOT_HEIGHT+0.65f,nextDropDz+0.35f) :
        combatDropCap>0.0f ? (BOT_FOOT_HEIGHT+combatDropCap+0.15f) :
        freeZeroDmgDrop ? (BOT_FOOT_HEIGHT+1.15f) :
        (BOT_FOOT_HEIGHT+0.55f);
    flex_t dropLimit=safeDropAllow;
    for (int vi=0;vi<2;vi++) {
        flex_t sp=Bot_Horizontal(checkVels[vi]);
        if (sp<minSp) continue;
        rdVector3 dir={checkVels[vi].x/sp,checkVels[vi].y/sp,0};
        flex_t maxCoast=Main_bMotsCompat ? 1.55f : 0.85f;
        flex_t dtTerm=Main_bMotsCompat ? 2.0f*sp*dt : sp*dt;
        flex_t cMargin=nearLethal ? (Main_bMotsCompat ? 0.26f : 0.18f) : (narrowBeam ? 0.08f : 0.045f);
        flex_t coast=Bot_Min(maxCoast,sp/drag+dtTerm+cMargin);
        rdVector3 previous=pos;
        flex_t prevFloorZ=self->position.z;
        int clearPath=1;
        for (flex_t d=0;d<coast && clearPath;) {
            d=Bot_Min(coast,d+0.045f);
            rdVector3 ahead={pos.x+dir.x*d,pos.y+dir.y*d,previous.z};
            if (!Bot_Clear(self,self->sector,previous,ahead,radius*0.8f,0)) { clearPath=0; break; }
            int haveAheadFloor=Bot_Floor(ahead,self->sector,dropLimit,&floor,&sector);
            if (!haveAheadFloor || ahead.z-floor.z>(Main_bMotsCompat ? 0.36f : 0.035f)) {
                rdVector3 brFloor; SithSector *brSec=NULL;
                if (Bot_DoorPocketBridge(ahead,self->sector,&brFloor,&brSec)) {
                    floor=brFloor; sector=brSec; haveAheadFloor=1;
                }
            }
            int noSafeFloor=!haveAheadFloor ||
                Bot_SectorLethalTrap(self,floor,sector);
            int unplannedWater=!noSafeFloor && !allowWater && sector && (sector->flags&SITH_SECTOR_UNDERWATER);
            /* Distinguish a real discontinuous cliff ledge (prevFloorZ - floor.z > 0.25f)
               from a smooth continuous steep walkway ramp! */
            flex_t cliffAllow=nextIsDrop ? Bot_Max(0.68f,nextDropDz+0.25f) :
                combatDropCap>0.0f ? combatDropCap :
                freeZeroDmgDrop ? 1.05f : 0.58f;
            int steepCliff=!allowDrop && !noSafeFloor &&
                (prevFloorZ-floor.z>0.25f) && (self->position.z-floor.z>cliffAllow);
            if (noSafeFloor || unplannedWater || steepCliff) {
                int lethalAheadNow=nearLethal || Bot_DropIsLethal(ahead,self->sector);
                /* When walking onto a valid dry non-lethal waypoint near a cliff
                   lip (e.g. BGJ ship nose or east cliff), coast looks PAST the
                   waypoint over the edge: throttle off sprint instead of reversing
                   0.55u short of the waypoint forever! */
                if (!lethalAheadNow && !unplannedWater && !Main_bMotsCompat &&
                    bot.followingRoute && bot.routePos>=0 && bot.routePos<bot.routeCount &&
                    bot.route[bot.routePos]>=0 && bot.route[bot.routePos]<bot.nNodes) {
                    flex_t wpDist=Bot_Horizontal(Bot_Sub(bot.nodes[bot.route[bot.routePos]].pos,self->position));
                    if (wpDist>0.06f && wpDist<=0.55f && d>=wpDist+0.04f) {
                        bot.keys[INPUT_FUNC_FAST]=0;
                        break;
                    }
                }
                int cliffOrRiverBrake=lethalAheadNow ||
                    ((unplannedWater || steepCliff) && d<=0.35f && sp>0.55f);
                Bot_ThrustAxes(self,(rdVector3){-dir.x,-dir.y,0},0);
                /* Pixel-edge crouch braking at FALLDEATH and immediate (<=0.35u)
                   >0.55u cliffs / unplanned river drops: brief 2-tick crouch tap
                   kills slide overshoot while reversing inward, separately tagged
                   via cbtDuckActive=3 so dry nav dryDuck stays 0! */
                int onLiftNow=nav.liftStep || nav.liftWaitAt>0 || bot.routeMode==BOT_ROUTE_LIFT ||
                    (self->attach_flags&SITH_ATTACH_THINGFACE);
                if (cliffOrRiverBrake && !onLiftNow && sp>0.35f &&
                    (bot.edgeBrakeTicks>0 || bot.now>=bot.nextEdgeBrake)) {
                    if (bot.edgeBrakeTicks<=0) {
                        bot.edgeBrakeTicks=2;
                        bot.nextEdgeBrake=bot.now+0.70f;
                        bot.tele.edgeBrakes++;
                    }
                    bot.edgeBrakeTicks--;
                    bot.keys[INPUT_FUNC_DUCK]=1;
                    bot.keys[INPUT_FUNC_FAST]=0;
                    bot.cbtDuckActive=3;
                    bot.cbtDuckHoldUntil=bot.now+0.12f;
                } else {
                    bot.keys[INPUT_FUNC_FAST]=1;
                }
                return;
            }
            prevFloorZ=floor.z;
            previous=ahead; previous.z=floor.z+0.03f;
        }
    }
    if (bot.edgeBrakeTicks>0) {
        int onLiftNow=nav.liftStep || nav.liftWaitAt>0 || bot.routeMode==BOT_ROUTE_LIFT ||
            (self->attach_flags&SITH_ATTACH_THINGFACE);
        if (!onLiftNow && speed>0.12f) {
            bot.edgeBrakeTicks--;
            bot.keys[INPUT_FUNC_DUCK]=1;
            bot.keys[INPUT_FUNC_FAST]=0;
            bot.cbtDuckActive=3;
            bot.cbtDuckHoldUntil=bot.now+0.12f;
        } else {
            bot.edgeBrakeTicks=0;
        }
    }
    if (narrowBeam && !allowDrop && inLen>0.1f) {
        rdVector3 idir={input.x/inLen,input.y/inLen,0};
        rdVector3 previous=pos;
        flex_t beamDrop=BOT_FOOT_HEIGHT+(nextIsDrop ? 0.65f : 0.55f);
#ifdef JKBOT_SBX_ACTIVE
        if (Bot_SbxActive())
            beamDrop=BOT_FOOT_HEIGHT+Bot_SbxEffectiveWalkDrop(self,allowDrop,NULL)+0.35f;
#endif
        for (flex_t d=0.05f;d<=0.18f;d+=0.045f) {
            rdVector3 ahead={pos.x+idir.x*d,pos.y+idir.y*d,previous.z};
            if (!Bot_Clear(self,self->sector,previous,ahead,radius*0.8f,0)) break;
            int beamStop=(!Bot_Floor(ahead,self->sector,beamDrop,&floor,&sector) ||
                          Bot_SectorLethalTrap(self,floor,sector));
#ifdef JKBOT_SBX_ACTIVE
            if (Bot_SbxActive()) {
                beamStop=beamStop || Bot_SbxDropIsTrueHazard(self,ahead,self->sector,NULL,NULL) ||
                    (!allowWater && sector && (sector->flags&SITH_SECTOR_UNDERWATER));
            }
#endif
            if (beamStop) {
                bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
                bot.keys[INPUT_FUNC_FAST]=0;
                return;
            }
            previous=ahead; previous.z=floor.z+0.03f;
        }
    }
}

static void Bot_Navigate(SithThing *self)
{
    nav.breakPhase=0;
    bot.followingRoute=1;
    if (nav.combatJumpUntil>bot.now) {
        if (!self->attach_flags) nav.combatJumpAirborne=1;
        if ((self->attach_flags && (nav.combatJumpAirborne || bot.forceBin!=SITHBIN_F_JUMP)) ||
            (self->sector->flags&SITH_SECTOR_UNDERWATER)) nav.combatJumpUntil=0;
        else {
            if (!nav.dodgeHop || !self->attach_flags) {
                bot.axes[INPUT_FUNC_SLIDE]=bot.axes[INPUT_FUNC_FORWARD]=0;
                if (self->attach_flags) bot.axes[INPUT_FUNC_TURN]=bot.rawTurn=0;
            }
            return; /* Keep actual gun aim available through the ballistic coast. */
        }
    }
    if (nav.waterExitUntil>0) { bot.routeMode=BOT_ROUTE_WATER_EXIT; bot.routeAim=1; Bot_ExitWaterMove(self); return; }
    if (nav.seekingSurface && Bot_SeekSurface(self)) return;
    /* On breaching the surface, keep swimming toward the dry landing which
       brought us here. A nearest-anchor replan midair can send the swimmer
       backward down its last underwater segment before reaching the bank. */
    if (nav.diveEscape==BOT_DIVE_BANK && nav.diveBank>=0 && nav.diveBank<bot.nNodes &&
        bot.now<nav.diveBankUntil && !nav.forceJumpPending && nav.jumpUntil<=bot.now) {
        if (Bot_ApproachShore(self,&bot.nodes[nav.diveBank])) return;
    }
    if (Bot_JoinMove(self)) return;
    /* Immediately drop any active +healthpack goal the instant we reach full HP
       (>= 99.5) so bots that healed mid-route never continue routing onto it. */
    if (self->actorParams.health>=99.5f && bot.goal>=0 && bot.goal<bot.nNodes &&
        Bot_SkipFullHpHealthNode(self,&bot.nodes[bot.goal])) {
        bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
    }
    if (nav.liftStep) {
        /* Execute any active lift step-off even after a timeout cleared bot.goal. */
        rdVector3 off=Bot_Sub(self->position,nav.liftStepAt), aim=bot.nodes[nav.liftStep-1].pos;
        if (off.x*nav.liftStepNormal.x+off.y*nav.liftStepNormal.y>self->collideSize+0.04f || bot.now>nav.liftStepUntil) {
            int timeout=bot.now>nav.liftStepUntil;
            fprintf(stderr,"BOT_LIFT name=%s t=%.2f event=%s lift=%d\n",bot.name,(double)bot.now,timeout ? "step-timeout" : "stepped-off",-1);
            fflush(stderr);
            nav.liftStep=0; nav.waitUntil=0;
            nav.liftBoardedId=0; nav.liftBoardedAt=0;
            if (!timeout) nav.liftWaitAt=0;
            bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
        } else {
            aim.z=self->position.z+self->actorParams.eyeOffset.z;
            Bot_Aim(self,aim,0);
            rdVector3 inside={nav.liftStepAt.x-nav.liftStepNormal.x*0.3f,nav.liftStepAt.y-nav.liftStepNormal.y*0.3f,self->position.z};
            rdVector3 outside={nav.liftStepAt.x+nav.liftStepNormal.x*0.2f,nav.liftStepAt.y+nav.liftStepNormal.y*0.2f,self->position.z};
            if (BT_ON(LEG_AXIS) ? !Bot_AxisMove(self,inside,outside) : !Bot_NavDirectMove(self,bot.nodes[nav.liftStep-1].pos,0))
                Bot_Move(self,Bot_Sub(bot.nodes[nav.liftStep-1].pos,self->position),0);
            return;
        }
    }
    if (nav.forceJumpPending) {
        bot.routeMode=BOT_ROUTE_FORCEJUMP; bot.routeAim=1;
        if (!(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) &&
            !(nav.jumpFrom>0 && Bot_NodeSubmerged(&bot.nodes[nav.jumpFrom-1])) &&
            (bot.now<nav.forceChargeUntil || self->physicsParams.vel.z<=0)) {
            /* Knockback can remove support mid-charge. Release the real key;
               the stock script decides whether there is a takeoff. */
            if (bot.forceBin==SITHBIN_F_JUMP) bot.forceUntil=bot.now;
            if (nav.jumpWasForce && nav.jumpFrom>0 && nav.jumpTo>0) {
                Bot_StrikeJump(nav.jumpFrom-1,nav.jumpTo-1);
                Bot_ClearRegJumpFail(nav.jumpFrom-1,nav.jumpTo-1);
            }
            nav.forceJumpPending=0; bot.goal=-1; bot.routeCount=0; bot.nextPlan=0;
            nav.jumpFrom=nav.jumpTo=0; nav.jumpWasForce=0;
            return;
        }
        if (!self->attach_flags && bot.now>=nav.forceChargeUntil) {
            nav.forceJumpPending=0; nav.jumpStarted=bot.now;
            nav.jumpUntil=bot.now+nav.forceFlight+0.4f;
        } else if (bot.now<nav.forceChargeUntil+0.35f) {
            bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
            Bot_Aim(self,nav.jumpTarget,0); return;
        } else {
            if (nav.jumpWasForce && nav.jumpFrom>0 && nav.jumpTo>0) {
                Bot_StrikeJump(nav.jumpFrom-1,nav.jumpTo-1);
                Bot_ClearRegJumpFail(nav.jumpFrom-1,nav.jumpTo-1);
            }
            nav.forceJumpPending=0; bot.goal=-1; bot.nextPlan=0; nav.jumpFrom=nav.jumpTo=0; nav.jumpWasForce=0;
        }
    }
    if (nav.jumpUntil>0.0f) {
        if (bot.now>=nav.jumpUntil || (self->attach_flags && bot.now-nav.jumpStarted>0.2f)) { nav.jumpUntil=0; Bot_JumpLanded(self); }
        else {
            if (!self->attach_flags && bot.targetSlot>=0) {
                bot.routeAim=0;
            } else {
                bot.routeAim=1;
                Bot_Aim(self,nav.jumpTarget,0);
            }
            Bot_NavDirectMove(self,nav.jumpTarget,0);
            return;
        }
    }
    if (bot.now>=bot.nextPlan || bot.goal<0 || bot.routePos>=bot.routeCount) Bot_Plan(self);
    if (Bot_JoinMove(self)) return;
    if (bot.goal<0 || bot.routePos>=bot.routeCount) {
        if (Transfer_Explore(self)) return;
        if (self->sector->flags&SITH_SECTOR_UNDERWATER) {
            int onSurf=(self->physicsParams.flags&SITH_PF_ONWATERSURFACE)!=0;
            /* No-route underwater recovery: actively swim away from the pool
               rim toward open sector center or a clear radial heading, pulsing
               JUMP on rising edges instead of spinning motionless at z=-0.06! */
            rdVector3 swimTgt=self->sector->center;
            swimTgt.z=self->position.z;
            int haveSwim=Bot_Horizontal(Bot_Sub(swimTgt,self->position))>0.12f &&
                Bot_WaterClear(self->sector,self->position,swimTgt,self->moveSize);
            if (!haveSwim) {
                for (int ri=0;ri<8;ri++) {
                    flex_t a=(flex_t)ri*(flex_t)(M_PI/4)+fmodf(bot.now*0.25f,(flex_t)(M_PI/2));
                    rdVector3 probe={self->position.x+cosf(a)*0.40f,self->position.y+sinf(a)*0.40f,self->position.z};
                    if (Bot_WaterClear(self->sector,self->position,probe,self->moveSize)) {
                        swimTgt=probe; haveSwim=1; break;
                    }
                }
            }
            if (haveSwim) {
                Bot_Aim(self,swimTgt,0);
                Bot_NavDirectMove(self,swimTgt,1);
            } else {
                bot.axes[INPUT_FUNC_TURN]=0.45f;
            }
            /* Only hold JUMP while submerged to surface; never bob out of the
               surface in place without a checked bank exit! */
            if (!onSurf) bot.keys[INPUT_FUNC_JUMP]=1;
            return;
        }
        bot.axes[INPUT_FUNC_TURN]=0.35f;
        return;
    }
    int nodeIndex=bot.route[bot.routePos];
    BotNode *node=&bot.nodes[nodeIndex];
    rdVector3 d=Bot_Sub(node->pos,self->position);
    int waitingForBank=!(self->attach_flags&SITH_ATTACH_SURFACE) &&
        !(node->sector->flags&SITH_SECTOR_UNDERWATER) &&
        ((self->sector->flags&SITH_SECTOR_UNDERWATER) ||
         (bot.routePos>0 && (bot.nodes[bot.route[bot.routePos-1]].sector->flags&SITH_SECTOR_UNDERWATER)));
    int isChuteMouth=Bot_IsChuteMouthNode(nodeIndex);
    int inSlideChute=!waitingForBank && bot.routePos+1<bot.routeCount &&
        ((!self->attach_flags && self->position.z<node->pos.z-0.14f && Bot_Horizontal(d)<0.36f) ||
         (isChuteMouth && self->position.z<node->pos.z-0.16f && Bot_Horizontal(d)<0.42f)) &&
        bot.nodes[bot.route[bot.routePos+1]].pos.z<self->position.z-0.35f;
    int ridingLift=(self->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE)) &&
        Bot_IsLiftThing(self->attachedThing);
    int liftHoldArrival=isChuteMouth && self->position.z>=node->pos.z-0.16f;
    flex_t arriveHoriz=0.11f;
    if (ridingLift) {
        if (!nav.liftForNode[nodeIndex]) {
            if (Bot_Horizontal(d)>=0.025f) liftHoldArrival=1;
        } else {
            const BotLift *al=&nav.lifts[nav.liftForNode[nodeIndex]-1];
            SithThing *lt=Bot_NavThing(al->thing);
            int destFrame=(al->node[1]==nodeIndex) ? 1 : 0;
            if (lt && lt->trackParams.aFrames && lt->trackParams.loadedFrames>=2 &&
                Bot_Distance(lt->position,lt->trackParams.aFrames[destFrame].pos)>=0.09f)
                liftHoldArrival=1;
            else
                arriveHoriz=0.18f;
        }
    }
    /* Elevated touchable objective item (e.g. CTF flag suspended above standing
       height): center smoothly beneath the item on the final leg and jump only
       within its actual touch cylinder instead of jumping short or oscillating. */
    if (!waitingForBank && !liftHoldArrival && !inSlideChute &&
        bot.routePos+1>=bot.routeCount && bot.goal==nav.objectiveRouteNode && nav.objectiveValid &&
        (nav.objective==BOT_OBJECTIVE_CAPTURE || nav.objective==BOT_OBJECTIVE_RECOVER ||
         nav.objective==BOT_OBJECTIVE_RETURN)) {
        SithThing *objThing=(nav.objectiveThing>=0) ? Bot_NavThing(nav.objectiveThing) : NULL;
        rdVector3 objectiveDelta=Bot_Sub(nav.objectivePos,self->position);
        flex_t horizontal=Bot_Horizontal(objectiveDelta);
        if (objThing && objThing->type==SITH_THING_ITEM &&
            !(objThing->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE)) &&
            horizontal<0.65f && objectiveDelta.z>0.07f && objectiveDelta.z<0.38f &&
            Bot_Clear(self,self->sector,self->position,nav.objectivePos,0.025f,1) &&
            (horizontal<0.14f || !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,objectiveDelta,Bot_Min(horizontal,0.35f),0,0.38f))) {
            flex_t objCol=(objThing->collideSize>0.01f) ? objThing->collideSize : 0.05f;
            flex_t touchR=Bot_Max(self->moveSize+objCol,0.11f);
            flex_t vToward=(horizontal>0.001f)
                ? (self->physicsParams.vel.x*objectiveDelta.x+self->physicsParams.vel.y*objectiveDelta.y)/horizontal : 0.0f;
            Bot_Aim(self,nav.objectivePos,0);
            if (horizontal>0.03f) {
                Bot_ThrustAxes(self,objectiveDelta,0);
                if (horizontal<0.22f) {
                    flex_t scale=Bot_Clamp(horizontal/0.22f,0.22f,1.0f);
                    bot.axes[INPUT_FUNC_FORWARD]*=scale;
                    bot.axes[INPUT_FUNC_SLIDE]*=scale;
                    bot.keys[INPUT_FUNC_FAST]=0;
                } else {
                    bot.keys[INPUT_FUNC_FAST]=(horizontal>0.35f);
                }
            } else {
                bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
                bot.keys[INPUT_FUNC_FAST]=0;
            }
            int inTouch=(horizontal<=touchR+0.01f) ||
                (horizontal<=touchR+0.09f && vToward>0.15f && horizontal-vToward*0.20f<=touchR*0.75f);
            if (inTouch && self->attach_flags && bot.now>=bot.nextJump) {
                bot.keys[INPUT_FUNC_JUMP]=1; bot.nextJump=bot.now+0.50f;
            }
            return;
        }
    }
    if ((!waitingForBank && !liftHoldArrival && Bot_Horizontal(d)<arriveHoriz && fabsf(d.z)<0.18f &&
         (bot.routePos+1<bot.routeCount || !Bot_PickupNeedsContact(self,node))) || inSlideChute) {
        node->visited=bot.now;
        if (bot.routePos+1>=bot.routeCount && bot.goal==nav.objectiveRouteNode && nav.objectiveValid) {
            rdVector3 objectiveDelta=Bot_Sub(nav.objectivePos,self->position);
            flex_t horizontal=Bot_Horizontal(objectiveDelta);
#ifdef JKBOT_MOTS_ACTIVE
            /* KTFY Ysalamiri perched on ysalamiribranch.3do (dz ~ 0.14u, branch
               radius ~ 0.16u): drive right up to the branch and jump-touch ys.3do
               once the 30.0s kfy_main.cog pickup lockout ends! */
            if (Main_bMotsCompat && nav.ktfy &&
                (nav.objective==BOT_OBJECTIVE_CAPTURE || nav.objective==BOT_OBJECTIVE_RECOVER) &&
                horizontal<0.85f && fabsf(objectiveDelta.z)<0.50f) {
                Bot_Aim(self,nav.objectivePos,0);
                if (nav.ktfyPhase==JKBM_KTFY_CONVERGE_HOME && horizontal<0.32f) {
                    nav.waitUntil=bot.now+0.20f;
                    bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
                    return;
                }
                Bot_ThrustAxes(self,objectiveDelta,0);
                bot.keys[INPUT_FUNC_FAST]=(horizontal>0.28f);
                if (horizontal<0.34f && objectiveDelta.z>0.04f &&
                    self->attach_flags && bot.now>=bot.nextJump) {
                    bot.keys[INPUT_FUNC_JUMP]=1;
                    bot.nextJump=bot.now+0.48f;
                }
                return;
            }
#endif
            if (nav.objective!=BOT_OBJECTIVE_DEFEND && nav.objective!=BOT_OBJECTIVE_ESCORT &&
                horizontal<0.28f && objectiveDelta.z>0.07f && objectiveDelta.z<0.38f &&
                Bot_Clear(self,self->sector,self->position,nav.objectivePos,0.025f,1)) {
                Bot_Aim(self,nav.objectivePos,0);
                Bot_ThrustAxes(self,objectiveDelta,0);
                if (self->attach_flags && bot.now>=bot.nextJump) {
                    bot.keys[INPUT_FUNC_JUMP]=1; bot.nextJump=bot.now+0.50f;
                }
                return;
            }
            flex_t stop=nav.objective==BOT_OBJECTIVE_ESCORT ? 0.65f : nav.objective==BOT_OBJECTIVE_DEFEND ? 0.35f : 0.04f;
            if (horizontal<stop && fabsf(objectiveDelta.z)<0.35f) {
                if (nav.objective!=BOT_OBJECTIVE_DEFEND && nav.objective!=BOT_OBJECTIVE_ESCORT &&
                    objectiveDelta.z>0.08f && objectiveDelta.z<0.35f) {
                    if (self->attach_flags && bot.now>=bot.nextJump) {
                        bot.keys[INPUT_FUNC_JUMP]=1; bot.nextJump=bot.now+0.55f;
                    }
                    return;
                }
                nav.waitUntil=bot.now+0.3f;
                bot.axes[INPUT_FUNC_TURN]=nav.objective==BOT_OBJECTIVE_DEFEND ? 0.12f : 0;
                return;
            }
            if (horizontal<1.6f && fabsf(objectiveDelta.z)<0.4f &&
                Bot_Clear(self,self->sector,self->position,nav.objectivePos,0.025f,1)) {
                Bot_Aim(self,nav.objectivePos,0);
                bot.moveRun=BT_ON(ALWAYS_RUN); bot.moveBoost=BT_ON(ALWAYS_RUN) && horizontal>0.22f;
                Bot_Move(self,objectiveDelta,0);
                return;
            }
        }
        Transfer_Observe(nodeIndex,0);
        bot.routePos++;
        if (bot.routePos>=bot.routeCount) {
            if (bot.goal>=0) Bot_AvoidNode(&bot.nodes[bot.goal],3.0f);
            bot.goal=-1; bot.nextPlan=0; nav.liftWaitAt=0; return;
        }
        nodeIndex=bot.route[bot.routePos]; node=&bot.nodes[nodeIndex];
        d=Bot_Sub(node->pos,self->position);
    }
    int mode=BOT_ROUTE_WALK;
    int from=(bot.routePos>0) ? bot.route[bot.routePos-1] : Bot_Nearest(self);
    /* A run-up walks away from the launch node; the leg stays the same leg. */
    if (nav.runTo==nodeIndex+1 && nav.runFrom>0 && nav.runFrom<=bot.nNodes && bot.now-nav.runSeen<0.6f) from=nav.runFrom-1;
    if (from>=0) for (int i=0;i<bot.nodes[from].nEdges;i++) {
        BotEdge *edge=&bot.nodes[from].edges[i];
        if (edge->to==nodeIndex) { mode=edge->drop; break; }
    }
    if (bot.routePos==0 && from==nodeIndex && self->attach_flags && !nav.liftForNode[nodeIndex]) {
        /* An unreached nearest anchor has no graph edge from the actual
           player position. Validate that first segment instead of assuming
           it is a walk; a small supported lip can require a normal jump. */
        BotNode actual=*node; actual.pos=self->position; actual.sector=self->sector;
        int drop=0; flex_t duration;
        if (Bot_Walkable(&actual,node,&drop)) mode=drop ? BOT_ROUTE_DROP : BOT_ROUTE_WALK;
        else if (Bot_Jumpable(&actual,node,&duration)) mode=BOT_ROUTE_JUMP;
        else if (Bot_ForceReady(self,SITHBIN_F_JUMP,20)) {
            flex_t hold;
            if (Bot_ForceJumpProfile(&actual,node,(int)sithInventory_GetInventory(self,SITHBIN_F_JUMP),
                                     &duration,&hold)) mode=BOT_ROUTE_FORCEJUMP;
        }
    }
    if (mode==BOT_ROUTE_FORCEJUMP && self->attach_flags && self->sector==node->sector) {
        BotNode actual={.pos=self->position,.sector=self->sector}; int drop=0;
        if (Bot_Walkable(&actual,node,&drop) && !drop) mode=BOT_ROUTE_WALK;
    }
    if (mode==BOT_ROUTE_GATE) {
        /* Breakable adjoins (slashable grates & breakable glass) are cut/shot
           on arrival rather than looking for a wall switch. */
        int bkind=0, bside=0, bfield=-1;
        rdVector3 bcenter={0,0,0}, bnormal={0,0,0};
        if (from>=0 && Bot_GateBreakInfo(from,nodeIndex,&bkind,&bcenter,&bnormal,&bside,&bfield) &&
            !Bot_GateBreakOpen(bfield)) {
            if (!nav.breakUntil || nav.breakField!=bfield+1) {
                nav.breakField=bfield+1; nav.breakUntil=bot.now+6.0f;
            }
            if (bot.now>nav.breakUntil) {
                Bot_GateBreakFail(bfield,bside);
                nav.breakField=0; nav.breakUntil=0;
                bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
                return;
            }
            nav.breakPhase=1; bot.routeAim=1; nav.waitUntil=bot.now+0.25f;
            int horiz=fabsf(bnormal.z)>0.5f;
            rdVector3 stand=horiz ? (rdVector3){bcenter.x,bcenter.y,self->position.z}
                                  : (rdVector3){bcenter.x+bnormal.x*(flex_t)bside*0.22f,
                                                bcenter.y+bnormal.y*(flex_t)bside*0.22f,self->position.z};
            rdVector3 toStand=Bot_Sub(stand,self->position);
            flex_t distCenter=horiz ? Bot_Distance(bcenter,self->position) : Bot_Horizontal(Bot_Sub(bcenter,self->position));
            flex_t error=Bot_Aim(self,bcenter,0);
            if (Bot_Horizontal(toStand)>(horiz ? 0.14f : 0.06f)) {
                if (!Bot_NavDirectMove(self,stand,0)) Bot_Move(self,toStand,0);
            }
            int curWep=sithInventory_GetCurrentWeapon(self);
            int curExplosive=Bot_IsExplosiveWeapon(curWep) || Bot_IsOrdnanceWeapon(curWep);
            int saberBin=Main_bMotsCompat ? JKBM_SABER : SITHBIN_LIGHTSABER;
            int wantSaber=(bkind==1 || (bkind==2 && (distCenter<0.45f || (curExplosive && distCenter<1.35f)))) &&
                Bot_HasWeapon(self,saberBin);
            int curIsSaber=Bot_IsSaberWeapon(curWep);
#ifdef JKBOT_SBX_ACTIVE
            if (Bot_SbxActive()) {
                curExplosive=0;
                curIsSaber=jkBotSbx_IsSaberWeapon(curWep);
                wantSaber=(bkind==1 || bkind==2);
                if (curIsSaber) saberBin=curWep;
                else if (Bot_HasWeapon(self,JKBSBX_WEAP_SITH)) saberBin=JKBSBX_WEAP_SITH;
                else if (Bot_HasWeapon(self,JKBSBX_WEAP_LONG)) saberBin=JKBSBX_WEAP_LONG;
                else saberBin=JKBSBX_WEAP_SINGLE;
            }
#endif
            if (wantSaber && curWep!=saberBin) {
                if (bot.now>=bot.nextSelect && Bot_RequestWeaponSelect(self,saberBin))
                    bot.nextSelect=bot.now+0.4f;
                return;
            }
            if (!wantSaber && curExplosive && distCenter<1.35f) {
                /* Never fire explosive primaries point-blank at glass/grates:
                   switch to a safe weapon (or use Concussion alt-beam if held). */
                int safeWep=0;
                static const int safeJk[]={SITHBIN_LIGHTSABER,SITHBIN_BRYARPISTOL,
                    SITHBIN_STORMTROOPER_RIFLE,SITHBIN_REPEATER,SITHBIN_TUSKEN_PROD,SITHBIN_FISTS};
                static const int safeMots[]={JKBM_SABER,JKBM_BLASTECH,JKBM_BRYAR,
                    JKBM_STRIFLE,JKBM_REPEATER,JKBM_CROSSBOW,JKBM_FISTS};
                const int *safeList=Main_bMotsCompat ? safeMots : safeJk;
                unsigned nSafe=Main_bMotsCompat ? (unsigned)(sizeof(safeMots)/sizeof(safeMots[0]))
                                                : (unsigned)(sizeof(safeJk)/sizeof(safeJk[0]));
                for (unsigned si=0;si<nSafe;si++) {
                    if (Bot_HasWeapon(self,safeList[si])) { safeWep=safeList[si]; break; }
                }
                if (safeWep && safeWep!=curWep) {
                    if (bot.now>=bot.nextSelect && Bot_RequestWeaponSelect(self,safeWep))
                        bot.nextSelect=bot.now+0.4f;
                    return;
                }
                if (!(bkind==2 && Bot_IsConcussionWeapon(curWep) && Bot_ConcBeam())) return;
            }
            if (distCenter<=(wantSaber ? (horiz ? 0.65f : 0.48f) : 1.1f) && error<(horiz ? 35.0f : 20.0f)) {
                /* Jump-slash to reach overhead ceiling grates (e.g. JHS 1360/1276 at +0.51). */
                if (horiz && bcenter.z>self->position.z+0.30f && self->attach_flags && bot.now>=bot.nextJump) {
                    bot.keys[INPUT_FUNC_JUMP]=1; bot.nextJump=bot.now+0.55f;
                }
                /* Secondary saber heavy chop (FIRE2) reliably cuts recessed grates
                   (00_slashgrate.cog type==16); glass breaks on primary or saber
                   (use Concussion alt-beam FIRE2 if Concussion is the only gun). */
                int key=((bkind==1 && curIsSaber) ||
                         (bkind==2 && !curIsSaber && Bot_IsConcussionWeapon(curWep) && distCenter<1.35f)) ?
                    INPUT_FUNC_FIRE2 : INPUT_FUNC_FIRE1;
                if (!bot.previous[key]) {
                    bot.keys[key]=1;
                    fprintf(stderr,"BOT_BREAK name=%s t=%.2f event=attack field=%d kind=%s weapon=%d dist=%.2f\n",
                        bot.name,(double)bot.now,bfield,bkind==1 ? "grate" : "glass",curWep,(double)distCenter);
                    fflush(stderr);
                }
            }
            return;
        }
        if (nav.breakField) {
            fprintf(stderr,"BOT_BREAK name=%s t=%.2f event=opened field=%d\n",bot.name,(double)bot.now,nav.breakField-1);
            fflush(stderr);
            nav.breakField=0; nav.breakUntil=0;
        }
        /* A force field is walked through once it is open and never walked
           into while it is on. While the run to its switch is being set up,
           wait short of it; with no way to open it, plan again. */
        flex_t gate=from>=0 ? Bot_GateCost(from,nodeIndex) : -1.0f;
        if (gate<0) { bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0; return; }
        if (gate>0) { bot.tele.gateWait+=bot.frameDt; return; }
        mode=(node->pos.z>self->position.z+0.25f) ? BOT_ROUTE_FORCEJUMP :
             (node->pos.z<self->position.z-BOT_STEP_UP) ? BOT_ROUTE_DROP : BOT_ROUTE_WALK;
    }
    if (bot.routePos==0 && nav.dropEscapeUntil>bot.now && nav.dropEscapeNode==nodeIndex+1)
        mode=BOT_ROUTE_DROP;
    bot.routeMode=mode;
    if (mode==BOT_ROUTE_RUNJUMP && from>=0 && Bot_RunJumpMove(self,from,nodeIndex)) return;
    bot.routeAim=mode==BOT_ROUTE_JUMP || mode==BOT_ROUTE_FORCEJUMP || mode==BOT_ROUTE_WATER_EXIT;
    rdVector3 aim=node->pos;
    if (mode!=BOT_ROUTE_SWIM) aim.z=self->position.z;
    if (mode==BOT_ROUTE_WALK && bot.targetSlot<0 && bot.boostedAt>0 && bot.now-bot.boostedAt<0.25f &&
        BT_ON(STRAFE_RUN)) {
        /* While the diagonal is in use, turn the body off the path so the
           forward and strafe keys add up along it. */
        flex_t turn=(bot.goal&1) ? BOT_DIAGONAL_ANGLE : -BOT_DIAGONAL_ANGLE;
        rdVector3 path=Bot_Sub(aim,self->position);
        aim.x=self->position.x+path.x*cosf(turn)-path.y*sinf(turn);
        aim.y=self->position.y+path.x*sinf(turn)+path.y*cosf(turn);
    }
    Bot_Aim(self,aim,0);
    if (mode==BOT_ROUTE_WATER_EXIT && from>=0) {
        if (bot.forceBin>=0 || bot.forceAvoid || bot.forceCancel) return;
        flex_t flight;
        if (Bot_WaterExitArc(&bot.nodes[from],node,&nav.waterExitStart,&flight)) {
            nav.waterExitFrom=from; nav.waterExitTo=nodeIndex;
            nav.waterExitPhase=0; nav.waterExitUntil=bot.now+4.0f;
            Bot_ExitWaterMove(self);
        } else { Bot_AvoidNode(node,5); bot.goal=-1; bot.nextPlan=0; }
        return;
    }
    if (BT(DIVE_RETRY)>0 && from>=0 && !(self->sector->flags&SITH_SECTOR_UNDERWATER) &&
        !(bot.nodes[from].sector->flags&SITH_SECTOR_UNDERWATER) && (node->sector->flags&SITH_SECTOR_UNDERWATER)) {
        /* Before getting wet, judge the swim: a pickup on the bottom must be
           reachable before the bot would turn back for air, and a crossing
           to the far bank within about a breath and a half. */
        /* A pickup on the bottom must be reached before the bot would turn
           back for air; a swim to another bank may use the real air supply. */
        flex_t swim=0,seconds=0; int surfaces=0;
        for (int i=bot.routePos;i<bot.routeCount && !surfaces;i++) {
            rdVector3 leg=Bot_Sub(bot.nodes[bot.route[i]].pos,bot.nodes[i==bot.routePos ? from : bot.route[i-1]].pos);
            flex_t level=Bot_Horizontal(leg);
            swim+=Bot_Len(leg);
            seconds+=level/BOT_SWIM_LEVEL+fabsf(leg.z)/(BT_ON(SWIM_PITCH) ? BOT_SWIM_PITCHED : leg.z<0 ? BOT_SWIM_DOWN : BOT_SWIM_UP);
            surfaces=!(bot.nodes[bot.route[i]].sector->flags&SITH_SECTOR_UNDERWATER);
        }
        flex_t breath=surfaces ? Bot_Max(BT(CROSSING_SECONDS),BT(DIVE_SECONDS)) : BT(DIVE_SECONDS);
        if (seconds>breath) {
            Bot_RememberCrossing(bot.nodes[from].sector,node->sector);
            if (bot.goal>=0 && bot.nodes[bot.goal].avoidUntil<bot.now+BT(DIVE_RETRY))
                bot.nodes[bot.goal].avoidUntil=bot.now+BT(DIVE_RETRY);
            fprintf(stderr,"BOT_WATER name=%s t=%.2f event=refuse swim=%.2f seconds=%.1f breath=%.1f goal=%d gear=%d\n",
                bot.name,(double)bot.now,(double)swim,(double)seconds,(double)breath,bot.goal,bot.armItem-1);
            bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=bot.armNext=0;
            return;
        }
        bot.entryFrom=from+1; bot.entryTo=nodeIndex+1;
        bot.crossing=surfaces && BT(CROSSING_SECONDS)>0; bot.crossingAt=bot.now;
    }
    if (Bot_EnterWater(self,node,mode,from)) return;
    if (mode==BOT_ROUTE_SWIM || mode==BOT_ROUTE_WATER_ENTRY || (self->sector->flags&SITH_SECTOR_UNDERWATER)) {
        { static flex_t anchorLogAt;
          int canalSec=((int)self->sector->id>=440 && (int)self->sector->id<=488);
          if (Bot_DiagLog() && canalSec && bot.routePos==0 && bot.now-anchorLogAt>2.0f) { anchorLogAt=bot.now;
            rdVector3 fromPos = from>=0 ? bot.nodes[from].pos : self->position;
            int clearFrom = from>=0 ? Bot_WaterClear(self->sector,self->position,fromPos,self->moveSize) : -1;
            int clearNode = Bot_WaterClear(self->sector,self->position,node->pos,self->moveSize);
            fprintf(stderr,"BOT_ANCHOR name=%s t=%.2f sec=%u mode=%d from=%d to=%d goal=%d pos=%.2f,%.2f,%.2f frompos=%.2f,%.2f,%.2f nodepos=%.2f,%.2f,%.2f distfrom=%.2f distnode=%.2f clearfrom=%d clearnode=%d%c",
              bot.name,(double)bot.now,self->sector->id,mode,from,nodeIndex,bot.goal,
              (double)self->position.x,(double)self->position.y,(double)self->position.z,
              (double)fromPos.x,(double)fromPos.y,(double)fromPos.z,
              (double)node->pos.x,(double)node->pos.y,(double)node->pos.z,
              (double)(from>=0?Bot_Distance(self->position,fromPos):-1.0),
              (double)Bot_Distance(self->position,node->pos),clearFrom,clearNode,10);
            fflush(stderr); } }

        /* Dijkstra omits the start anchor. At a portal the actual swimmer
           may have to approach that anchor before the verified edge is clear. */
        if (mode==BOT_ROUTE_SWIM && from>=0 && (bot.nodes[from].sector->flags&SITH_SECTOR_UNDERWATER) &&
            !(node->sector->flags&SITH_SECTOR_UNDERWATER) && Bot_ApproachShore(self,node)) return;
        int shore=(self->sector->flags^node->sector->flags)&SITH_SECTOR_UNDERWATER;
        rdVector3 swimProbe=node->pos;
        flex_t span=Bot_Distance(self->position,node->pos);
        /* A surface stroke curves as buoyancy and dry gravity change. The
           shoreline edge already has a full-body chord between its anchors.
           Sweep this next stroke from the player's actual position too. */
        if (shore && span>0.16f) swimProbe=Bot_Mix(self->position,node->pos,0.16f/span);
        if (mode==BOT_ROUTE_SWIM &&
            !Bot_WaterClear(self->sector,self->position,swimProbe,self->moveSize)) {
            static flex_t strokeLogAt;
            int xlog=Bot_DiagLog() && ((self->sector->id==487 && node->sector->id==472)||(self->sector->id==472 && node->sector->id==487));
            if (xlog && bot.now-strokeLogAt>2.0f) { strokeLogAt=bot.now;
                fprintf(stderr,"BOT_STROKE name=%s t=%.2f branch=clear-fail from=%d to=%d fromsec=%u tosec=%u pos=%.2f,%.2f,%.2f nodepos=%.2f,%.2f,%.2f span=%.2f mode=%d\n",
                    bot.name,(double)bot.now,from,nodeIndex,self->sector->id,node->sector->id,
                    (double)self->position.x,(double)self->position.y,(double)self->position.z,
                    (double)node->pos.x,(double)node->pos.y,(double)node->pos.z,(double)span,mode);
                fflush(stderr); }
            /* During a surface hop the next stroke can clip the lip while
               falling in dry air. Keep the selected bank until landing or
               reentry instead of marking it unreachable for this one frame. */
            if (self->sector==node->sector && !(node->sector->flags&SITH_SECTOR_UNDERWATER) &&
                !self->attach_flags && self->physicsParams.vel.z<0) return;
            if (Bot_SeekSurface(self)) return;
            if (from>=0 && from!=nodeIndex && bot.nodes[from].sector==self->sector &&
                Bot_Distance(self->position,bot.nodes[from].pos)>0.025f &&
                Bot_WaterClear(self->sector,self->position,bot.nodes[from].pos,self->moveSize)) {
                Bot_Aim(self,bot.nodes[from].pos,0);
                Bot_NavDirectMove(self,bot.nodes[from].pos,1);
                return;
            }
            if (xlog) { fprintf(stderr,"BOT_STROKE name=%s t=%.2f branch=avoid from=%d to=%d\n",bot.name,(double)bot.now,from,nodeIndex); fflush(stderr); }
            if (span>0.16f) {
                rdVector3 probe=Bot_Mix(self->position,node->pos,0.16f/span);
                if (Bot_WaterClear(self->sector,self->position,probe,self->moveSize)) {
                    Bot_Aim(self,node->pos,0);
                    Bot_NavDirectMove(self,probe,1);
                    return;
                }
            }
            Bot_AvoidNode(node,5); bot.goal=-1; bot.routeCount=0; bot.nextPlan=0;
            return;
        }
        if (BT_ON(WATER_SLIP) && (self->sector->flags&SITH_SECTOR_UNDERWATER) &&
            !(node->sector->flags&SITH_SECTOR_UNDERWATER) &&
            mode!=BOT_ROUTE_SWIM && mode!=BOT_ROUTE_WATER_ENTRY && mode!=BOT_ROUTE_WATER_EXIT) {
            /* Slipped in on a leg meant for dry ground. A surface hop toward
               its ledge only splashes back; set the leg aside and let the
               planner pick a checked way out of this water. Only penalize/log
               when entering from actual dry supported footing rather than
               bobbing across SITH_PF_ONWATERSURFACE. */
            if (bot.wasDrySupported) {
                bot.wasDrySupported=0;
                if (bot.slipNode!=nodeIndex+1) {
                    bot.slipNode=nodeIndex+1;
                    fprintf(stderr,"BOT_WATER name=%s t=%.2f event=slip edge=%d node=%d goal=%d pos=%.3f,%.3f,%.3f\n",
                        bot.name,(double)bot.now,mode,nodeIndex,bot.goal,
                        (double)self->position.x,(double)self->position.y,(double)self->position.z);
                }
                Bot_AvoidNode(node,15.0f);
            } else {
                Bot_AvoidNode(node,2.0f);
            }
            bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
            return;
        }
        int directOk=Bot_NavDirectMove(self,node->pos,1);
        { static flex_t strokeOkAt; int xlog2=Bot_DiagLog() && ((self->sector->id==487 && node->sector->id==472)||(self->sector->id==472 && node->sector->id==487));
          if (xlog2 && bot.now-strokeOkAt>2.0f) { strokeOkAt=bot.now;
            fprintf(stderr,"BOT_STROKE name=%s t=%.2f branch=direct ok=%d from=%d to=%d pos=%.2f,%.2f,%.2f nodepos=%.2f,%.2f,%.2f\n",bot.name,(double)bot.now,directOk,from,nodeIndex,(double)self->position.x,(double)self->position.y,(double)self->position.z,(double)node->pos.x,(double)node->pos.y,(double)node->pos.z);
            fflush(stderr); } }
        if (!directOk) Bot_SeekSurface(self);
        return;
    }
    if (!(self->sector->flags&SITH_SECTOR_UNDERWATER) &&
        !Bot_ActuallyOnWaterSurface(self) &&
        (self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE))) {
        bot.slipNode=0;
        bot.wasDrySupported=1;
    }
    /* Finish any committed lift threshold step-off even if the active node mode changed. */
    if (nav.liftStep && Bot_LiftMove(self,from,nodeIndex)) return;
    if (mode==BOT_ROUTE_LIFT && Bot_LiftMove(self,from,nodeIndex)) return;
    nav.liftWaitAt=0; nav.liftStep=0; nav.liftCallStep=0; nav.liftBoardedId=0; nav.liftBoardedAt=0;
    if (mode==BOT_ROUTE_FORCEJUMP && BT_ON(FJUMP_STANDSTILL) && from>=0 && from!=nodeIndex &&
        (self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) && bot.now>=bot.nextJump) {
        /* fjump_standstill: the leg was checked from its launch node, and a
           standstill flight drifts only a tenth or two of a unit, so from a
           few hundredths off that spot it can fall short into the face. Step
           onto the launch spot first, still facing the landing. If the jump
           cannot be made from there either, strike the leg and replan. */
        BotNode actual=*node; actual.pos=self->position; actual.sector=self->sector;
        flex_t duration,hold;
        if (!Bot_ForceJumpProfile(&actual,node,(int)sithInventory_GetInventory(self,SITHBIN_F_JUMP),&duration,&hold)) {
            BotNode *launch=&bot.nodes[from];
            rdVector3 back=Bot_Sub(launch->pos,self->position);
            flex_t off=Bot_Horizontal(back);
            if (nav.launchFrom!=from+1 || nav.launchTo!=nodeIndex+1 || bot.now>nav.launchUntil+2.0f) {
                nav.launchFrom=from+1; nav.launchTo=nodeIndex+1; nav.launchUntil=bot.now+3.0f;
            }
            if (off>0.025f && off<0.6f && fabsf(back.z)<0.2f && bot.now<nav.launchUntil) {
                bot.moveRun=bot.moveBoost=0;
                Bot_Move(self,back,0);
                /* Arrive slowly enough to stop on the spot. */
                flex_t ease=Bot_Clamp(off/0.25f,0.25f,1.0f);
                bot.axes[INPUT_FUNC_FORWARD]*=ease; bot.axes[INPUT_FUNC_SLIDE]*=ease;
                return;
            }
            fprintf(stderr,"BOT_JUMP name=%s event=refuse from=%d to=%d off=%.2f pos=%.2f,%.2f,%.2f\n",bot.name,from,nodeIndex,
                (double)off,(double)self->position.x,(double)self->position.y,(double)self->position.z);
            fflush(stderr);
            Bot_StrikeJump(from,nodeIndex);
            bot.tele.jumpMisses++;
            nav.launchFrom=nav.launchTo=0; bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
            return;
        }
    }
    if (mode==BOT_ROUTE_FORCEJUMP && from>=0 && ((self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) || Bot_NodeSubmerged(&bot.nodes[from])) &&
        (bot.now>=bot.nextJump || Bot_NodeSubmerged(&bot.nodes[from]))) {
        BotNode actual=*node; actual.pos=self->position; actual.sector=self->sector;
        flex_t duration, hold, horizontal=Bot_Horizontal(d);
        int fjRank=(int)sithInventory_GetInventory(self,SITHBIN_F_JUMP);
        int fjProf=Bot_ForceJumpProfile(&actual,node,fjRank,&duration,&hold);
        if (!fjProf && Bot_NodeSubmerged(&bot.nodes[from]) && horizontal<0.45f && d.z>0.3f && d.z<1.0f && fjRank>=1) {
            /* Shaft deck climb: dry flight sim cannot validate a launch from
               bobbing water under the deck. Cap hold to overhead ceiling safety
               so low roofs over water shafts never cause ceiling-impact damage. */
            rdVector3 cn={0,0,-1};
            flex_t shaftH=Bot_MeasureCeilingClearance(self,(rdVector3){0,0,0},&cn);
            flex_t safeH=Bot_SafeMaxForceJumpHold(self,shaftH,cn,1);
            flex_t minH=Bot_SafeForceJumpMinHold();
            fjProf=1; duration=1.2f;
            hold=(safeH>=minH) ? safeH : Bot_Min(fjRank*0.35f,minH);
        }
        if (horizontal>0.001f && Bot_Dot(d,self->orient.lvec)/horizontal>0.65f &&
            fjProf &&
            Bot_ForceReady(self,SITHBIN_F_JUMP,(hold<0.15f && d.z>1.45f) ? 40.0f : 20.0f)) {
            bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
            nav.waitUntil=bot.now+0.3f;
            if (Bot_Horizontal(self->physicsParams.vel)>0.12f) return;
            if (Bot_StartForceJump(self,node,duration,hold)) {
                nav.jumpFrom=from+1; nav.jumpTo=nodeIndex+1; nav.jumpWasForce=1;
                if (Bot_NodeSubmerged(&bot.nodes[from])) nav.surfExitUntil=bot.now+0.85f;
            }
            return;
        }
        if (!bot.forceEnabled || sithInventory_GetInventory(self,SITHBIN_FORCEMANA)<20) {
            bot.goal=-1; bot.nextPlan=0; return;
        }
    }
    if (mode==BOT_ROUTE_JUMP && self->attach_flags && d.z < -0.18f && Bot_Horizontal(d)>0.001f) {
        bot.routeAim=1; Bot_Aim(self,node->pos,0);
        if (!Bot_NavDirectMove(self,node->pos,0)) Bot_ThrustAxes(self,d,0);
        return;
    }
    if (mode==BOT_ROUTE_JUMP && self->attach_flags && d.z>0.35f && bot.world) {
        /* Upward thrust-tube leg (e.g. m5 M5_ANTIGRAV Sec 235/243/248/256 or MotS airlifts):
           walk cleanly into the shaft center and hold steady during M5_ANTIGRAV.COG's 0.5s
           DetachThing delay instead of failing Bot_Jumpable and striking the edge! */
        if ((self->sector->flags&SITH_SECTOR_USETHRUST) && self->sector->thrust.z>0.5f) {
            rdVector3 toCtr={self->sector->center.x-self->position.x,self->sector->center.y-self->position.y,0};
            nav.waitUntil=bot.now+0.4f;
            bot.routeAim=1;
            Bot_Aim(self,node->pos,0);
            if (Bot_Horizontal(toCtr)>0.04f) {
                Bot_ThrustAxes(self,toCtr,0);
                bot.axes[INPUT_FUNC_FORWARD]*=0.45f;
                bot.axes[INPUT_FUNC_SLIDE]*=0.45f;
            } else {
                bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
            }
            bot.keys[INPUT_FUNC_FAST]=0;
            return;
        }
        SithSector *bestTs=NULL;
        flex_t bestTsD=1.35f;
        for (int si=0;si<bot.world->numSectors;si++) {
            SithSector *ts=&bot.world->aSectors[si];
            if (!Bot_SectorSafe(ts) || !(ts->flags&SITH_SECTOR_USETHRUST) || ts->thrust.z<=0.5f) continue;
            flex_t hdSelf=Bot_Horizontal(Bot_Sub(ts->center,self->position));
            if (hdSelf>=bestTsD) continue;
            if (Bot_Horizontal(Bot_Sub(node->pos,ts->center))>1.95f) continue;
            rdVector3 inCol={ts->center.x,ts->center.y,self->position.z+0.06f};
            SithSector *inSec=Bot_SectorAt(&inCol,ts);
            if (inSec && (inSec->flags&SITH_SECTOR_USETHRUST) && inSec->thrust.z>0.5f &&
                Bot_Clear(NULL,self->sector,self->position,inCol,0.04f,1)) {
                bestTs=ts; bestTsD=hdSelf;
            }
        }
        if (bestTs) {
            rdVector3 into={bestTs->center.x,bestTs->center.y,self->position.z};
            bot.routeAim=1;
            Bot_Aim(self,into,0);
            bot.moveRun=1; bot.moveBoost=0;
            Bot_Move(self,Bot_Sub(into,self->position),0);
            return;
        }
    }
    if (mode==BOT_ROUTE_JUMP && from>=0 && self->attach_flags && bot.now>=bot.nextJump) {
        BotNode actual=*node; /* Check the actual takeoff point, not just the graph edge. */
        actual.pos=self->position; actual.sector=self->sector;
        flex_t duration;
        flex_t horizontal=Bot_Horizontal(d);
        if (horizontal>0.001f && Bot_Dot(d,self->orient.lvec)/horizontal>0.65f) {
            /* After 2 failed regular jumps on this edge, automatically promote
               attempt #3 to a ceiling-safe Force Jump (strictly >= minHold
               above the 0.15s tap cliff, capped by overhead ceiling clearance). */
            int regFails=Bot_RegJumpFailCount(from,nodeIndex);
            if (regFails>=2) {
                flex_t fjDur=0, fjHold=0;
                if (Bot_PlanUpgradedForceJump(self,node,&fjDur,&fjHold)) {
                    bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
                    nav.waitUntil=bot.now+0.3f;
                    if (Bot_Horizontal(self->physicsParams.vel)>0.12f) return;
                    if (Bot_StartForceJump(self,node,fjDur,fjHold)) {
                        nav.jumpFrom=from+1; nav.jumpTo=nodeIndex+1; nav.jumpWasForce=1;
                        fprintf(stderr,"BOT_JUMP name=%s t=%.2f event=force-upgrade from=%d to=%d fails=%d hold=%.2f flight=%.2f\n",
                            bot.name,(double)bot.now,from,nodeIndex,regFails,(double)fjHold,(double)fjDur);
                        fflush(stderr);
                    }
                    return;
                }
            }
            if (Bot_Jumpable(&actual,node,&duration)) {
                bot.keys[INPUT_FUNC_JUMP]=1; bot.nextJump=bot.now+duration+0.5f;
                nav.jumpTarget=node->pos; nav.jumpStarted=bot.now; nav.jumpUntil=bot.now+duration+0.4f;
                nav.jumpFrom=from+1; nav.jumpTo=nodeIndex+1; nav.jumpWasForce=0;
                Bot_NavDirectMove(self,node->pos,0); return;
            }
            /* Off-anchor BOT_ROUTE_JUMP (e.g. gap lip where actual fails
               Bot_Jumpable): step cleanly back onto launch node `from` or
               promote / strike after 1.5s instead of pacing at the edge! */
            if (from!=nodeIndex) {
                BotNode *launch=&bot.nodes[from];
                rdVector3 back=Bot_Sub(launch->pos,self->position);
                flex_t off=Bot_Horizontal(back);
                if (nav.launchFrom!=from+1 || nav.launchTo!=nodeIndex+1 || bot.now>nav.launchUntil+2.0f) {
                    nav.launchFrom=from+1; nav.launchTo=nodeIndex+1; nav.launchUntil=bot.now+1.5f;
                }
                if (off>0.04f && off<0.65f && fabsf(back.z)<0.22f && bot.now<nav.launchUntil) {
                    bot.moveRun=1; bot.moveBoost=0;
                    Bot_Move(self,back,0);
                    return;
                }
                if (bot.now>=nav.launchUntil || off<=0.04f) {
                    int failsNow=Bot_RecordRegJumpFail(from,nodeIndex);
                    flex_t uDur=0, uHold=0;
                    int canUp=Bot_PlanUpgradedForceJump(self,node,&uDur,&uHold);
                    if (canUp && failsNow>=2) {
                        nav.launchFrom=nav.launchTo=0;
                        return;
                    }
                    if (canUp && failsNow<2) {
                        nav.launchFrom=nav.launchTo=0;
                        bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
                        return;
                    }
                    Bot_StrikeJump(from,nodeIndex);
                    Bot_ClearRegJumpFail(from,nodeIndex);
                    nav.launchFrom=nav.launchTo=0;
                    bot.goal=-1; bot.routeCount=bot.routePos=0; bot.nextPlan=0;
                    return;
                }
            }
        }
    }
    if (mode==BOT_ROUTE_JUMP && !self->attach_flags && d.z < -0.18f) {
        bot.routeAim=1; Bot_Aim(self,node->pos,0);
        Bot_NavDirectMove(self,node->pos,0);
        return;
    }
    flex_t routeDropDz=(from>=0 ? bot.nodes[from].pos.z : self->position.z)-node->pos.z;
    if ((mode==BOT_ROUTE_WALK || mode==BOT_ROUTE_GATE || mode==BOT_ROUTE_WATER_ENTRY ||
         mode==BOT_ROUTE_JUMP || (mode==BOT_ROUTE_DROP && Bot_DropSafeForHealth(self,routeDropDz))) &&
        (BT_ON(RUN) || BT_ON(STRAFE_RUN))) {
        flex_t brake=Bot_Min(BT(RUN_BRAKE),0.26f), diagonal=Bot_Max(brake,BT(STRAFE_MIN_LEG));
        flex_t straight=Bot_StraightWalk(self,diagonal);
        /* always_run: keep continuous strafe-running on safe walking, gate,
           water-entry, and non-lethal step-down legs; Bot_RunAllowedDrop still
           enforces lethal-drop stopping checks so sprint yields before pits. */
        bot.moveRun=BT_ON(ALWAYS_RUN) ? !(bot.tele.braking=Bot_BrakeAhead(self,brake)) : straight>=brake;
        bot.moveBoost=BT_ON(ALWAYS_RUN) ? (bot.moveRun && (straight>=0.20f || Bot_Horizontal(d)>=0.18f)) : (straight>=diagonal);
    }
    if (BT_ON(LEG_AXIS) && mode==BOT_ROUTE_WALK && from>=0 && from!=nodeIndex && self->attach_flags) {
        /* leg_axis: from a few hundredths off a leg's line, the straight way
           to its node can clip the jamb of the narrow opening the leg goes
           through, and the move is refused: on Bespin a bot stood three
           minutes at the mouth of a door alcove 0.2 wide, 0.05 off its
           axis. Get back onto the line the graph checked first. */
        rdVector3 a=bot.nodes[from].pos, leg=Bot_Sub(node->pos,a), blocked;
        flex_t length=Bot_Horizontal(leg), wanted=Bot_Horizontal(d);
        if (length>0.05f && wanted>0.001f) {
            flex_t ux=leg.x/length, uy=leg.y/length;
            flex_t along=(self->position.x-a.x)*ux+(self->position.y-a.y)*uy;
            flex_t off=(self->position.y-a.y)*ux-(self->position.x-a.x)*uy;
            rdVector3 direct={d.x/wanted,d.y/wanted,0};
            /* leg_square: once squaring onto this leg's line, the straight
               way and the slant must suit the whole body as well. */
            int squaring=BT_ON(LEG_SQUARE) && nav.squareNode==nodeIndex+1 && bot.now<nav.squareUntil;
            if (fabsf(off)>0.015f && fabsf(off)<0.3f && along>-0.3f && along<length &&
                (!Bot_SafeDirection(self,direct,0,wanted,&blocked) || (BT_ON(LEG_SQUARE) && !Bot_BodyClear(self,direct)))) {
                /* Smooth forward merge onto the checked leg axis first (keeps
                   full Always-Run speed through doorways instead of downshifting
                   to walk whenever |off| <= 0.091u); fall back to tight +0.04u
                   merge or perpendicular jamb clear only if needed. */
                flex_t mergeAhead=Bot_Min(length,Bot_Max(along,0.0f)+Bot_Max(0.18f,fabsf(off)*1.5f));
                flex_t tightAhead=Bot_Clamp(along,0,length)+0.04f;
                rdVector3 onto={a.x+ux*mergeAhead-self->position.x,a.y+uy*mergeAhead-self->position.y,0};
                flex_t step=Bot_Horizontal(onto);
                rdVector3 toward=step>0.001f ? (rdVector3){onto.x/step,onto.y/step,0} : (rdVector3){0,0,0};
                int ontoOk=(step>0.001f && Bot_SafeDirection(self,toward,0,step,&blocked) &&
                            (!(squaring || BT_ON(LEG_SQUARE)) || Bot_BodyClear(self,toward)));
                if (!ontoOk && fabsf(mergeAhead-tightAhead)>0.01f) {
                    onto=(rdVector3){a.x+ux*tightAhead-self->position.x,a.y+uy*tightAhead-self->position.y,0};
                    step=Bot_Horizontal(onto);
                    toward=step>0.001f ? (rdVector3){onto.x/step,onto.y/step,0} : (rdVector3){0,0,0};
                    ontoOk=(step>0.001f && Bot_SafeDirection(self,toward,0,step,&blocked) &&
                            (!(squaring || BT_ON(LEG_SQUARE)) || Bot_BodyClear(self,toward)));
                }
                /* leg_square: against the wall beside the opening that slant
                   meets the jamb too; step square onto the line, and keep
                   at it until the body is clear of the jamb. */
                rdVector3 square={off*uy,-off*ux,0}, across={square.x/fabsf(off),square.y/fabsf(off),0};
                if (ontoOk) {
                    d=onto;
                    if (!BT_ON(ALWAYS_RUN) && (squaring || step<=0.10f)) bot.moveRun=bot.moveBoost=0;
                    else bot.moveBoost=0;
                    bot.tele.legAxis+=bot.frameDt;
                } else if (BT_ON(LEG_SQUARE) && Bot_SafeDirection(self,across,0,fabsf(off),&blocked)) {
                    d=square;
                    if (!BT_ON(ALWAYS_RUN) || fabsf(off)<=0.025f) bot.moveRun=bot.moveBoost=0;
                    else bot.moveBoost=0;
                    bot.tele.legAxis+=bot.frameDt; bot.tele.legSquare+=bot.frameDt;
                    nav.squareNode=nodeIndex+1; nav.squareUntil=bot.now+0.25f;
                }
            }
        }
    }
    /* Step-up climb assist (e.g. Bespin central pit ring sec 15 -> sec 4..7/3,
       dz=0.195..0.34): Bot_NavDirectMove / Bot_SafeDirection gets blocked by the
       vertical riser face, so jump directly onto the upper step even while running
       instead of pacing sideways in lip_escape! */
    flex_t maxStepClimb=0.34f;
    if (mode==BOT_ROUTE_WALK && d.z>0.065f && d.z<=maxStepClimb && Bot_Horizontal(d)<0.75f &&
        !Bot_LowCeilingAt(self,self->position,self->sector)) {
        rdVector3 blocked;
        flex_t dh=Bot_Horizontal(d);
        int riserBlocked=!Bot_SafeDirection(self,d,0,dh,&blocked) && !botGroundFailDrop;
        if (self->attach_flags && bot.now>=bot.nextJump &&
            ((d.z<=BOT_STEP_UP && dh<0.48f && Bot_Horizontal(self->physicsParams.vel)<0.55f) ||
             (riserBlocked && dh<0.55f))) {
            bot.keys[INPUT_FUNC_JUMP]=1; bot.nextJump=bot.now+0.65f;
            nav.stepJumpUntil=bot.now+0.45f;
            bot.tele.moved=1;
            if (BT_ON(ALWAYS_RUN)) { bot.keys[INPUT_FUNC_FAST]=1; bot.tele.asked=1; }
            Bot_ThrustAxes(self,d,0); return;
        }
    }
    if (mode==BOT_ROUTE_WALK && !self->attach_flags && nav.stepJumpUntil>bot.now &&
        d.z>0.02f && d.z<=maxStepClimb+0.10f && Bot_Horizontal(d)<0.75f) {
        rdVector3 hiFrom={self->position.x,self->position.y,Bot_Max(self->position.z,node->pos.z)+0.02f};
        rdVector3 hiTo={node->pos.x,node->pos.y,hiFrom.z};
        if (Bot_Clear(self,self->sector,hiFrom,hiTo,self->collideSize*0.8f,0)) {
            bot.tele.moved=1;
            if (BT_ON(ALWAYS_RUN)) { bot.keys[INPUT_FUNC_FAST]=1; bot.tele.asked=1; }
            Bot_ThrustAxes(self,d,0); return;
        }
    }
    if (Main_bMotsCompat && mode==BOT_ROUTE_DROP) {
        bot.moveRun=0; bot.moveBoost=0;
    }
#ifdef JKBOT_MOTS_ACTIVE
    /* Proactive ACTIVATE on closed 00_door.cog / br_00_door.cog path doors directly
       ahead within <= 0.44u (SITH_ACTIVATE reach), including tall clamshell blast
       doors (10x10door leaves at dz = -0.56u / +1.28u): slew aim onto eye-level door
       center and press ACTIVATE once aligned (< 22 deg)! */
    if (Main_bMotsCompat && Bot_Horizontal(d)>0.02f && bot.world && bot.world->aThings) {
        flex_t dhDoor=Bot_Horizontal(d);
        int nTh=Bot_ThingCount();
        for (int ti=0;ti<nTh;ti++) {
            SithThing *dt=&bot.world->aThings[ti];
            if (dt->type!=SITH_THING_COG || (dt->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED)) ||
                dt->moveType!=SITH_MT_PATH || !(dt->flags&SITH_TF_CAPTURED) ||
                !dt->trackParams.aFrames || dt->trackParams.loadedFrames<2 || Bot_IsLiftThing(dt))
                continue;
            const char *dName=Bot_ItemName(dt);
            const char *mName=dt->renderData.model3 ? dt->renderData.model3->filename : "";
            if ((!dName || (!strstr(dName,"door") && !strstr(dName,"gate"))) &&
                (!mName || (!strstr(mName,"door") && !strstr(mName,"dr"))))
                continue;
            if (Bot_Distance(dt->position,dt->trackParams.aFrames[0].pos)>0.12f) continue;
            rdVector3 toDoor=Bot_Sub(dt->position,self->position);
            flex_t hdDoor=Bot_Horizontal(toDoor);
            if (hdDoor>0.44f || fabsf(toDoor.z)>1.45f || hdDoor<0.02f) continue;
            if ((toDoor.x*d.x+toDoor.y*d.y)/(hdDoor*dhDoor)<0.50f) continue;
            if (Bot_TrapThing(dt)) continue;
            rdVector3 doorAim={dt->position.x,dt->position.y,self->position.z+self->actorParams.eyeOffset.z*0.5f};
            flex_t doorErr=Bot_Aim(self,doorAim,0);
            if (doorErr<22.0f && bot.now>=bot.nextUse && !bot.previous[INPUT_FUNC_ACTIVATE]) {
                bot.keys[INPUT_FUNC_ACTIVATE]=1;
                bot.nextUse=bot.now+0.45f;
                bot.tele.uses++;
            }
            break;
        }
    }
#endif
    int nextIsChute=(bot.routePos+1<bot.routeCount &&
                     Bot_IsChuteMouthNode(bot.route[bot.routePos+1]) &&
                     Bot_Horizontal(d)<0.55f);
    if (isChuteMouth || nextIsChute ||
        (from>=0 && Bot_IsChuteMouthNode(from) && self->position.z>node->pos.z+0.30f)) {
        rdVector3 aimPos=nextIsChute ? bot.nodes[bot.route[bot.routePos+1]].pos : node->pos;
        if (nextIsChute && !Bot_Clear(self,self->sector,self->position,aimPos,0.045f,1))
            aimPos=node->pos;
        if (isChuteMouth && from>=0 && Bot_Horizontal(Bot_Sub(aimPos,self->position))<0.06f) {
            rdVector3 push=Bot_Sub(node->pos,bot.nodes[from].pos);
            flex_t ph=Bot_Horizontal(push);
            if (ph>0.02f) { aimPos.x+=push.x/ph*0.09f; aimPos.y+=push.y/ph*0.09f; }
        }
        rdVector3 stepDir=Bot_Sub(aimPos,self->position);
        bot.routeAim=1;
        Bot_Aim(self,aimPos,0);
        if (!Bot_NavDirectMove(self,aimPos,0) || Bot_Horizontal(stepDir)>0.02f)
            Bot_ThrustAxes(self,stepDir,0);
        return;
    }
    Bot_Move(self,d,mode==BOT_ROUTE_DROP && Bot_DropSafeForHealth(self,routeDropDz));
}

/* Steer cleanly out of shared JK1/MotS/SBX upward SITH_SECTOR_USETHRUST airlifts
   (m5 M5_ANTIGRAV Sec 235/243/248/256; MotS mdm02_freezer/mdm17_bespin/etc.)
   radially through open walkable lateral portals and NEVER into sealed sky-cap chimneys. */
static void Bot_ThrustColumnMove(SithThing *self, int inCombat)
{
    SithSector *thrustSec=NULL;
    if (!self || !Bot_InUpwardThrustColumn(self,&thrustSec) || !thrustSec) return;
    bot.keys[INPUT_FUNC_JUMP]=0;

    /* Walk down to base upward-thrust sector, then collect the full vertical stack. */
    SithSector *baseTs=thrustSec;
    for (int step=0;step<5 && baseTs && baseTs->surfaces;step++) {
        SithSector *below=NULL;
        for (unsigned int k=0;k<baseTs->numSurfaces;k++) {
            const SithSurface *s=&baseTs->surfaces[k];
            if (s->pAdjoin && (s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) &&
                !(s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) && s->pAdjoin->sector &&
                s->surfaceInfo.face.normal.z>0.65f &&
                (s->pAdjoin->sector->flags&SITH_SECTOR_USETHRUST) && s->pAdjoin->sector->thrust.z>0.5f) {
                below=s->pAdjoin->sector; break;
            }
        }
        if (!below || below==baseTs) break;
        baseTs=below;
    }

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

    flex_t colMinZ=baseTs->center.z;
    if (bot.world && bot.world->aVertices && baseTs->surfaces) {
        flex_t minVz=1e20f;
        for (unsigned int k=0;k<baseTs->numSurfaces;k++) {
            const rdFace *f=&baseTs->surfaces[k].surfaceInfo.face;
            for (unsigned int v=0;v<f->numVertices && f->vertexPosIdx;v++) {
                int vi=f->vertexPosIdx[v];
                if (vi>=0 && vi<bot.world->numVertices && bot.world->aVertices[vi].z<minVz)
                    minVz=bot.world->aVertices[vi].z;
            }
        }
        if (minVz<1e19f) colMinZ=minVz;
    }

    int hasRouteDir=0;
    rdVector3 routeDir={0,0,0};
    flex_t routeZ=self->position.z;
    if (bot.followingRoute && bot.routePos<bot.routeCount) {
        for (int r=bot.routePos;r<bot.routeCount;r++) {
            int ni=bot.route[r];
            if (ni<0 || ni>=bot.nNodes) continue;
            BotNode *n=&bot.nodes[ni];
            if (!n->sector || (n->sector->flags&SITH_SECTOR_UNDERWATER) ||
                ((n->sector->flags&SITH_SECTOR_USETHRUST) && n->sector->thrust.z>0.5f) ||
                Bot_SectorIsSealedThrustCap(n->sector,NULL))
                continue;
            rdVector3 d=Bot_Sub(n->pos,thrustSec->center); d.z=0;
            flex_t dh=Bot_Horizontal(d);
            if (dh>0.05f) {
                routeDir=(rdVector3){d.x/dh,d.y/dh,0};
                routeZ=n->pos.z;
                hasRouteDir=1;
            }
            break;
        }
    }

    int havePortal=0, hasUpperPortal=0;
    if (bot.world && bot.world->aVertices) {
        for (int ci=0;ci<nCol;ci++) {
            SithSector *cs=colSecs[ci];
            if (!cs || !cs->surfaces) continue;
            for (unsigned int k=0;k<cs->numSurfaces;k++) {
                const SithSurface *s=&cs->surfaces[k];
                const rdFace *f=&s->surfaceInfo.face;
                if (!s->pAdjoin || !(s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) ||
                    (s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) || !s->pAdjoin->sector ||
                    !f->numVertices || !f->vertexPosIdx)
                    continue;
                SithSector *nb=s->pAdjoin->sector;
                if (!Bot_SectorSafe(nb) || (nb->flags&SITH_SECTOR_UNDERWATER) ||
                    ((nb->flags&SITH_SECTOR_USETHRUST) && nb->thrust.z>0.5f) ||
                    Bot_SectorIsSealedThrustCap(nb,NULL))
                    continue;
                if (Bot_Horizontal(f->normal)<0.45f) continue;
                flex_t pMinZ=1e20f;
                for (unsigned int v=0;v<f->numVertices;v++) {
                    int vi=f->vertexPosIdx[v];
                    if (vi>=0 && vi<bot.world->numVertices && bot.world->aVertices[vi].z<pMinZ)
                        pMinZ=bot.world->aVertices[vi].z;
                }
                if (pMinZ<1e19f && pMinZ>colMinZ+0.40f) hasUpperPortal=1;
            }
        }
    }

    rdVector3 bestDir={0,0,0};
    flex_t bestMinZ=self->position.z-0.20f, bestMaxZ=self->position.z+0.50f, bestScore=1e20f;
    if (bot.world && bot.world->aVertices) {
        for (int ci=0;ci<nCol;ci++) {
            SithSector *cs=colSecs[ci];
            if (!cs || !cs->surfaces) continue;
            for (unsigned int k=0;k<cs->numSurfaces;k++) {
                const SithSurface *s=&cs->surfaces[k];
                const rdFace *f=&s->surfaceInfo.face;
                if (!s->pAdjoin || !(s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) ||
                    (s->pAdjoin->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) || !s->pAdjoin->sector ||
                    !f->numVertices || !f->vertexPosIdx)
                    continue;
                SithSector *nb=s->pAdjoin->sector;
                if (!Bot_SectorSafe(nb) || (nb->flags&SITH_SECTOR_UNDERWATER) ||
                    ((nb->flags&SITH_SECTOR_USETHRUST) && nb->thrust.z>0.5f) ||
                    Bot_SectorIsSealedThrustCap(nb,NULL))
                    continue;
                flex_t nh=Bot_Horizontal(f->normal);
                if (nh<0.45f) continue;
                flex_t pMinZ=1e20f, pMaxZ=-1e20f;
                rdVector3 pc={0,0,0};
                unsigned int validV=0;
                for (unsigned int v=0;v<f->numVertices;v++) {
                    int vi=f->vertexPosIdx[v];
                    if (vi<0 || vi>=bot.world->numVertices) continue;
                    rdVector3 vt=bot.world->aVertices[vi];
                    if (vt.z<pMinZ) pMinZ=vt.z;
                    if (vt.z>pMaxZ) pMaxZ=vt.z;
                    pc.x+=vt.x; pc.y+=vt.y; pc.z+=vt.z;
                    validV++;
                }
                if (!validV || pMaxZ-pMinZ<0.18f) continue;
                pc.x/=(flex_t)validV; pc.y/=(flex_t)validV; pc.z/=(flex_t)validV;
                rdVector3 outDir={-f->normal.x/nh,-f->normal.y/nh,0};
                flex_t pz=Bot_Clamp(self->position.z,pMinZ+0.08f,pMaxZ-0.06f);
                rdVector3 probe={pc.x+outDir.x*0.24f,pc.y+outDir.y*0.24f,pz};
                if (!Bot_SectorHasActiveThrust(nb)) {
                    rdVector3 flr; SithSector *fsec=NULL;
                    if (!Bot_Floor(probe,nb,1.65f,&flr,&fsec) || Bot_DropIsLethal(probe,nb))
                        continue;
                }
                flex_t score=0.0f;
                if (hasUpperPortal && pMinZ<=colMinZ+0.40f &&
                    !(hasRouteDir && routeZ<=colMinZ+0.40f))
                    score+=6.0f;
                if (self->position.z<pMinZ-0.05f)
                    score+=(pMinZ-self->position.z)*0.8f;
                else if (self->position.z>pMaxZ)
                    score+=(self->position.z-pMaxZ)*1.5f;
                if (hasRouteDir) {
                    score+=(1.0f-Bot_Dot(outDir,routeDir))*0.9f+0.35f*fabsf(routeZ-pMinZ);
                } else {
                    rdVector3 rel=Bot_Sub(self->position,cs->center); rel.z=0;
                    flex_t rh=Bot_Horizontal(rel);
                    if (rh>0.03f) score-=0.35f*(rel.x/rh*outDir.x+rel.y/rh*outDir.y);
                }
                if (score<bestScore) {
                    bestScore=score;
                    bestDir=outDir;
                    bestMinZ=pMinZ;
                    bestMaxZ=pMaxZ;
                    havePortal=1;
                }
            }
        }
    }

    if (!havePortal) {
        int exitNode=-1;
        flex_t bestNode=1e20f;
        for (int i=0;i<bot.nNodes;i++) {
            BotNode *n=&bot.nodes[i];
            if (nav.liftForNode[i] || !n->sector ||
                (n->sector->flags&SITH_SECTOR_UNDERWATER) || Bot_SectorHasActiveThrust(n->sector) ||
                Bot_SectorIsSealedThrustCap(n->sector,NULL))
                continue;
            flex_t hd=Bot_Horizontal(Bot_Sub(n->pos,self->position));
            if (hd<0.12f || hd>2.35f) continue;
            flex_t score=hd+0.35f*fabsf(self->position.z-n->pos.z);
            if (score<bestNode) { bestNode=score; exitNode=i; }
        }
        if (exitNode<0) return;
        rdVector3 d=Bot_Sub(bot.nodes[exitNode].pos,self->position); d.z=0;
        flex_t dh=Bot_Horizontal(d);
        if (dh<0.02f) return;
        bestDir=(rdVector3){d.x/dh,d.y/dh,0};
        bestMinZ=bot.nodes[exitNode].pos.z-0.12f;
        bestMaxZ=bot.nodes[exitNode].pos.z+0.85f;
    }

    int wantDuck=0, overrideAim=0;
    jkBotMots_ThrustExitDecision(self->position.z,bestMinZ,bestMaxZ,self->moveSize,&wantDuck,&overrideAim);
    if (Bot_SectorIsSealedThrustCap(self->sector,NULL)) { wantDuck=1; overrideAim=1; }
    if (wantDuck) bot.keys[INPUT_FUNC_DUCK]=1;

    /* Wait to push outward only while rising from the bottom intake toward an
       upper portal, holding centered in narrow shafts (e.g. m5 0.223u tubes);
       once near/at/above bestMinZ, drive 100% radially outward! */
    if (hasUpperPortal && bestMinZ>colMinZ+0.40f && self->position.z<bestMinZ-0.18f) {
        rdVector3 toCtr={baseTs->center.x-self->position.x,baseTs->center.y-self->position.y,0};
        if (Bot_Horizontal(toCtr)>0.04f) {
            Bot_ThrustAxes(self,toCtr,0);
            bot.axes[INPUT_FUNC_FORWARD]*=0.45f;
            bot.axes[INPUT_FUNC_SLIDE]*=0.45f;
        } else {
            bot.axes[INPUT_FUNC_FORWARD]=0;
            bot.axes[INPUT_FUNC_SLIDE]=0;
        }
        if (!inCombat) {
            bot.routeAim=1;
            Bot_Aim(self,(rdVector3){self->position.x+bestDir.x,self->position.y+bestDir.y,self->position.z},0);
        }
        return;
    }

    if (!inCombat || overrideAim || self->position.z>bestMinZ+0.45f) {
        bot.routeAim=1;
        Bot_Aim(self,(rdVector3){self->position.x+bestDir.x,self->position.y+bestDir.y,self->position.z},0);
    }
    bot.tele.moved=1;
    Bot_ThrustAxes(self,bestDir,1);
}

#ifdef JKBOT_MOTS_ACTIVE
/* Crouch-glide out of recessed <= 0.45u-tall diagonal rib side pockets
   (mdm02_freezer 54..63, 72..83, 148..149; mdm17_bespin 117..128) back onto
   the central open adjoin channel without jumping or sprinting into the slant. */
static void Bot_RibPocketEscapeMove(SithThing *self, int inCombat)
{
    rdVector3 chanPt={0,0,0};
    if (!self || !self->sector || !Bot_InRecessedRibPocket(self->position,self->sector,&chanPt))
        return;
    bot.keys[INPUT_FUNC_DUCK]=1;
    bot.keys[INPUT_FUNC_JUMP]=0;
    bot.keys[INPUT_FUNC_FAST]=0;
    nav.crouchEscapeUntil=Bot_Max(nav.crouchEscapeUntil,bot.now+0.45f);
    rdVector3 dir=Bot_Sub(chanPt,self->position); dir.z=0;
    flex_t dh=Bot_Horizontal(dir);
    if (dh<0.04f && bot.followingRoute && bot.routePos<bot.routeCount) {
        int ni=bot.route[bot.routePos];
        if (ni>=0 && ni<bot.nNodes) {
            dir=Bot_Sub(bot.nodes[ni].pos,self->position); dir.z=0;
            dh=Bot_Horizontal(dir);
        }
    }
    if (dh<0.02f) return;
    dir.x/=dh; dir.y/=dh;
    if (!inCombat) {
        bot.routeAim=1;
        Bot_Aim(self,(rdVector3){self->position.x+dir.x,self->position.y+dir.y,self->position.z},0);
    }
    bot.tele.moved=1;
    Bot_ThrustAxes(self,dir,0);
    bot.keys[INPUT_FUNC_DUCK]=1;
    bot.keys[INPUT_FUNC_FAST]=0;
    bot.keys[INPUT_FUNC_JUMP]=0;
}
#endif
