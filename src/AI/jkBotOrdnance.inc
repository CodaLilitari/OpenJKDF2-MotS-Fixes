/* Ordnance on the ground and the bot's own: sequencer charges and resting
   grenades to keep clear of, and proximity mines to lay. */

#define BOT_HAZARDS 24
#define BOT_OWN_MINES 4

/* A weapon thing at rest with an explosion of its own: a laid sequencer
   charge (a proximity mine once armed, 60 s), a bouncing thermal on its
   fuse, a stuck rail charge. Shots in flight are the dodge's business. */
static int Bot_HazardOf(SithThing *t, BotHazard *out)
{
    if (t->type!=SITH_THING_WEAPON || (t->flags&(SITH_TF_DESTROYED|SITH_TF_DISABLED|SITH_TF_DEAD)) || !t->sector) return 0;
    SithThing *blast=t->weaponParams.pExplosionTemplate;
    if (!blast || blast->type!=SITH_THING_EXPLOSION || !(blast->explosionParams.range>0) ||
        !isfinite(blast->explosionParams.range)) return 0;
    if (!t->attach_flags && Bot_Len(t->physicsParams.vel)>0.6f) return 0;
    int proximity=(t->weaponParams.flags&SITH_WF_PROXIMITY) || t->msecLifeLeft>10000;
    out->pos=t->position; out->sector=t->sector;
    out->blast=blast->explosionParams.range;
    out->trigger=proximity ? Bot_Max(t->collideSize,0.30f) : 0;
    out->fuse=proximity ? 0 : t->msecLifeLeft/1000.0f;
    out->mine=proximity; out->own=t->pParent==sithPlayer_g_pLocalPlayerThing;
    return 1;
}

/* How close the bot may come: inside a mine's trigger sphere it goes off,
   inside a fused grenade's blast it hurts when the fuse runs out. */
static flex_t Bot_HazardReach(const BotHazard *h)
{
    return h->mine ? h->trigger+0.35f : h->blast+0.20f;
}

static void Bot_ScanHazards(SithThing *self)
{
    if (bot.now<nav.nextHazardScan) return;
    nav.nextHazardScan=bot.now+0.2f; nav.nHazards=0;
    if (!BT_ON(HAZARD_AVOID)) return;
    int count=Bot_ThingCount();
    for (int i=0;i<count && nav.nHazards<BOT_HAZARDS;i++) {
        BotHazard h;
        if (!Bot_HazardOf(&bot.world->aThings[i],&h)) continue;
        nav.hazards[nav.nHazards++]=h;
        flex_t reach=Bot_HazardReach(&h);
        for (int n=0;n<bot.nNodes;n++)
            if (Bot_Distance(bot.nodes[n].pos,h.pos)<reach) {
                if (bot.nodes[n].avoidUntil<bot.now+0.5f) bot.tele.hazardNodes++;
                Bot_AvoidNode(&bot.nodes[n],h.mine ? 1.0f : Bot_Max(0.5f,h.fuse+0.3f));
            }
    }
    /* Keep a freshly laid sequencer charge in hazards across replication lag
       so there is never a blind window before the server weapon thing arrives. */
    if (bot.now<nav.mineClearUntil && nav.nHazards<BOT_HAZARDS && self && self->sector) {
        int seen=0;
        for (int i=0;i<nav.nHazards;i++) {
            if (nav.hazards[i].mine && Bot_Distance(nav.hazards[i].pos,nav.minePos)<0.28f) {
                seen=1; break;
            }
        }
        if (!seen) {
            BotHazard h={0};
            h.pos=nav.minePos; h.sector=self->sector;
            h.blast=0.75f; h.trigger=0.30f; h.mine=1; h.own=1;
            nav.hazards[nav.nHazards++]=h;
        }
    }
}

/* Planned legs that pass a hazard cost as much as an avoided node. */
static int Bot_EdgeHazard(rdVector3 from, rdVector3 to)
{
    for (int i=0;i<nav.nHazards;i++) {
        const BotHazard *h=&nav.hazards[i];
        rdVector3 d=Bot_Sub(to,from);
        flex_t len2=Bot_Dot(d,d), t=len2>1e-6f ? Bot_Dot(Bot_Sub(h->pos,from),d)/len2 : 0;
        t=Bot_Clamp(t,0,1);
        rdVector3 p={from.x+d.x*t,from.y+d.y*t,from.z+d.z*t};
        if (Bot_Distance(p,h->pos)<Bot_HazardReach(h)) return 1;
    }
    return 0;
}

/* Probe 16 radial headings for a continuous >= 0.85u unobstructed dry escape
   corridor clear of cliffs, water, walls, and other hazards. Used both before
   planting a sequencer mine (so cramped alcoves are never mined) and right
   after planting to sprint cleanly outside the 0.30u trigger + blast radius. */
static int Bot_MineEscapeDir(SithThing *self, rdVector3 minePos, rdVector3 *dirOut)
{
    if (!self || !self->sector || (self->sector->flags&SITH_SECTOR_UNDERWATER)) return 0;
    if (Main_bMotsCompat && Bot_NearLethalDrop(self,self->position,self->sector,1.35f)) return 0;
    rdVector3 bestDir={0,0,0};
    flex_t bestScore=-1e9f;
    rdVector3 pref={self->position.x-minePos.x,self->position.y-minePos.y,0};
    flex_t ph=Bot_Horizontal(pref);
    if (ph>0.02f) { pref.x/=ph; pref.y/=ph; }
    else { pref=(rdVector3){-self->orient.lvec.x,-self->orient.lvec.y,0}; }
    flex_t vh=Bot_Horizontal(self->physicsParams.vel);
    rdVector3 velDir=vh>0.12f ? (rdVector3){self->physicsParams.vel.x/vh,self->physicsParams.vel.y/vh,0}
                              : (rdVector3){0,0,0};
    flex_t radius=Bot_Max(self->moveSize,0.045f);
    for (int i=0;i<16;i++) {
        flex_t a=(flex_t)i*(flex_t)(M_PI/8.0);
        rdVector3 dir={cosf(a),sinf(a),0}, blocked;
        if (Bot_NearLethalDropDir(self,self->position,self->sector,dir,0.95f) ||
            Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,dir,0.90f,0,0.38f) ||
            !Bot_SafeDirection(self,dir,0,0.45f,&blocked)) continue;
        rdVector3 p=self->position, flr; SithSector *sec=self->sector, *fsec=NULL;
        int ok=1;
        flex_t clearLen=0.0f;
        for (flex_t d=0.28f;d<=1.15f;d+=0.28f) {
            rdVector3 nxt={self->position.x+dir.x*d,self->position.y+dir.y*d,p.z};
            if (!Bot_Clear(self,sec,p,nxt,radius*0.85f,0)) {
                if (d<=0.86f) ok=0;
                break;
            }
            SithSector *nsec=Bot_SectorAt(&nxt,sec);
            if (!Bot_SectorSafe(nsec) || (nsec->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY))) {
                if (d<=0.86f) ok=0;
                break;
            }
            rdVector3 fprobe={nxt.x,nxt.y,nxt.z+0.08f};
            if (!Bot_Floor(fprobe,nsec,BOT_FOOT_HEIGHT+0.42f,&flr,&fsec) || !Bot_SectorSafe(fsec) ||
                (fsec->flags&SITH_SECTOR_UNDERWATER) || fabsf(flr.z-p.z)>0.32f) {
                if (d<=0.86f) ok=0;
                break;
            }
            p=flr; sec=fsec; clearLen=d;
        }
        if (!ok || clearLen<0.84f) continue;
        rdVector3 endPt={self->position.x+dir.x*0.85f,self->position.y+dir.y*0.85f,self->position.z};
        flex_t endDist=Bot_Distance(endPt,minePos);
        if (endDist<0.80f) continue;
        int hitsOther=0;
        for (int hi=0;hi<nav.nHazards;hi++) {
            const BotHazard *oh=&nav.hazards[hi];
            if (Bot_Distance(oh->pos,minePos)<0.10f) continue;
            flex_t lim=oh->mine ? oh->trigger+self->collideSize+0.28f : oh->blast+self->collideSize+0.15f;
            if (Bot_Distance(endPt,oh->pos)<lim) { hitsOther=1; break; }
        }
        if (hitsOther) continue;
        flex_t score=endDist+0.40f*clearLen+0.35f*(dir.x*pref.x+dir.y*pref.y)+0.25f*(dir.x*velDir.x+dir.y*velDir.y);
        if (score>bestScore) { bestScore=score; bestDir=dir; }
    }
    if (bestScore<-1e8f) return 0;
    if (dirOut) *dirOut=bestDir;
    return 1;
}

static void Bot_RegisterLaidMine(SithThing *self, rdVector3 pos)
{
    if (!self || !self->sector) return;
    BotHazard h={0};
    h.pos=pos; h.sector=self->sector;
    h.blast=0.75f; h.trigger=0.30f; h.fuse=0.0f; h.mine=1; h.own=1;
    int exists=0;
    for (int i=0;i<nav.nHazards;i++) {
        if (nav.hazards[i].mine && Bot_Distance(nav.hazards[i].pos,pos)<0.12f) {
            nav.hazards[i]=h; exists=1; break;
        }
    }
    if (!exists) {
        int slot=nav.nHazards<BOT_HAZARDS ? nav.nHazards++ : BOT_HAZARDS-1;
        nav.hazards[slot]=h;
    }
    flex_t reach=Bot_HazardReach(&h);
    for (int n=0;n<bot.nNodes;n++) {
        if (Bot_Distance(bot.nodes[n].pos,pos)<reach)
            Bot_AvoidNode(&bot.nodes[n],2.5f);
    }
    nav.nextHazardScan=0;
    bot.nextPlan=0;
}

/* Inside a fused grenade's blast, or about to brush a mine: sprint cleanly
   out along the best unobstructed 16-direction escape corridor, overriding
   combat movement so walls/corners never pin the bot into a mine trigger. */
static int Bot_EscapeHazard(SithThing *self)
{
    const BotHazard *worst=NULL; flex_t margin=0;
    for (int i=0;i<nav.nHazards;i++) {
        const BotHazard *h=&nav.hazards[i];
        flex_t limit=h->mine ? h->trigger+self->collideSize+0.28f : h->blast+self->collideSize+0.15f;
        flex_t inside=limit-Bot_Distance(self->position,h->pos);
        if (inside>margin) { margin=inside; worst=h; }
    }
    if (bot.now<nav.mineClearUntil) {
        if (Bot_Distance(self->position,nav.minePos)>=0.85f) {
            nav.mineClearUntil=0;
        } else if (!worst || worst->mine) {
            rdVector3 escDir=nav.mineClearDir, blk;
            flex_t dropLook=Main_bMotsCompat ? 1.15f : 0.38f;
            if (Bot_Horizontal(escDir)<0.1f ||
                Bot_NearLethalDropDir(self,self->position,self->sector,escDir,dropLook) ||
                !Bot_SafeDirection(self,escDir,0,0.30f,&blk)) {
                if (Bot_MineEscapeDir(self,nav.minePos,&escDir)) {
                    nav.mineClearDir=escDir;
                } else {
                    escDir=Bot_Sub(self->position,nav.minePos); escDir.z=0;
                    if (Bot_Horizontal(escDir)<0.02f) escDir=(rdVector3){-self->orient.lvec.x,-self->orient.lvec.y,0};
                }
            }
            bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
            bot.moveRun=1; bot.moveBoost=!Main_bMotsCompat;
            Bot_Move(self,escDir,0);
            if (!Main_bMotsCompat &&
                fabsf(bot.axes[INPUT_FUNC_FORWARD])+fabsf(bot.axes[INPUT_FUNC_SLIDE])<0.05f &&
                Bot_Horizontal(escDir)>0.05f && Bot_SafeDirection(self,escDir,0,0.28f,&blk)) {
                Bot_ThrustAxes(self,escDir,0);
                bot.keys[INPUT_FUNC_FAST]=1;
            }
            return 1;
        }
    }
    if (!worst) return 0;
    rdVector3 away=Bot_Sub(self->position,worst->pos); away.z=0;
    if (Bot_Horizontal(away)<0.01f) away=(rdVector3){-self->orient.lvec.x,-self->orient.lvec.y,0};
    flex_t curD=Bot_Distance(self->position,worst->pos);
    rdVector3 bestDir={0,0,0}; flex_t bestScore=-1e9f;
    flex_t radius=Bot_Max(self->moveSize,0.045f);
    flex_t escDropLook=Main_bMotsCompat ? 1.15f : 0.38f;
    flex_t escCliffLook=Main_bMotsCompat ? 0.90f : 0.40f;
    for (int i=0;i<16;i++) {
        flex_t a=(flex_t)i*(flex_t)(M_PI/8.0);
        rdVector3 cand={cosf(a),sinf(a),0}, blk;
        if (Bot_NearLethalDropDir(self,self->position,self->sector,cand,escDropLook) ||
            Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,cand,escCliffLook,0,0.38f) ||
            !Bot_SafeDirection(self,cand,0,0.30f,&blk)) continue;
        rdVector3 p1={self->position.x+cand.x*0.35f,self->position.y+cand.y*0.35f,self->position.z};
        flex_t d1=Bot_Distance(p1,worst->pos);
        if (d1<=curD+0.02f) continue;
        flex_t openLen=0.30f;
        rdVector3 p2={self->position.x+cand.x*0.65f,self->position.y+cand.y*0.65f,self->position.z};
        if (Bot_SafeDirection(self,cand,0,0.60f,&blk) &&
            Bot_Clear(self,self->sector,self->position,p2,radius*0.8f,0)) openLen=0.65f;
        flex_t score=(d1-curD)*2.5f+openLen*0.8f;
        for (int j=0;j<nav.nHazards;j++) {
            const BotHazard *oh=&nav.hazards[j];
            if (oh==worst) continue;
            flex_t oLim=oh->mine ? oh->trigger+self->collideSize+0.28f : oh->blast+self->collideSize+0.15f;
            flex_t od=Bot_Distance(p1,oh->pos);
            if (od<oLim) score-=(oLim-od)*4.0f;
        }
        if (score>bestScore) { bestScore=score; bestDir=cand; }
    }
    int foundRadial=(bestScore>-1e8f);
    if (foundRadial) away=bestDir;
    if (bot.now>=nav.nextHazardLog) {
        nav.nextHazardLog=bot.now+1.0f;
        fprintf(stderr,"BOT_HAZARD name=%s kind=%s own=%d dist=%.2f fuse=%.1f event=escape\n",bot.name,
            worst->mine ? "mine" : "fused",worst->own,(double)curD,(double)worst->fuse);
        fflush(stderr);
    }
    bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
    bot.moveRun=1; bot.moveBoost=!Main_bMotsCompat;
    Bot_Move(self,away,0);
    if (!Main_bMotsCompat && foundRadial &&
        fabsf(bot.axes[INPUT_FUNC_FORWARD])+fabsf(bot.axes[INPUT_FUNC_SLIDE])<0.05f) {
        Bot_ThrustAxes(self,away,0);
        bot.keys[INPUT_FUNC_FAST]=1;
    }
    return 1;
}

/* Laying a proximity mine (the stock secondary of the sequencer charge,
   armed two seconds after it lands) on an item spot just taken, so the
   next player who comes for that item's respawn finds it. */
static int Bot_OwnMines(void)
{
    int live=0;
    for (int i=0;i<BOT_OWN_MINES;i++) if (nav.ownMines[i]>bot.now) live++;
    return live;
}
static int Bot_OrdnanceBusy(SithThing *self)
{
    return !(self->attach_flags&SITH_ATTACH_SURFACE) || (self->sector->flags&SITH_SECTOR_UNDERWATER) ||
        bot.routeAim || bot.routeMode==BOT_ROUTE_LIFT || nav.liftWaitAt>0 || nav.liftStep ||
        bot.now<nav.mineClearUntil || nav.runPhase || nav.combatJumpUntil>bot.now || nav.forceJumpPending ||
        nav.jumpUntil>bot.now || nav.waterExitUntil>0 || nav.seekingSurface || bot.nextRecovery>0 ||
        bot.pullPhase>0 || bot.forceBin>=0;
}
static int Bot_MinePeaceful(SithThing *self)
{
    if (sithNet_MultiModeFlags&MULTIMODEFLAG_TEAMS) return 1;
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        SithThing *t=jkPlayer_playerInfos[i].pLocalPlayer;
        if (t && t!=self && (jkPlayer_playerInfos[i].flags&1) && Bot_IsPeaceful(self,(int)i)) return 1;
    }
    return 0;
}
/* Items worth guarding for anyone: the heavy guns, armour and health. */
static int Bot_GuardedItem(SithThing *item)
{
    BotPickupKind kind=Bot_PickupType(item);
    switch (kind.kind) {
        case BOT_ITEM_WEAPON:
            return kind.bin==SITHBIN_CONCUSSION_RIFLE || kind.bin==SITHBIN_RAIL_DETONATOR ||
                   kind.bin==SITHBIN_REPEATER ||
                   (Main_bMotsCompat && (kind.bin==JKBM_CONC || kind.bin==JKBM_RAIL ||
                    kind.bin==JKBM_SEEKER || kind.bin==JKBM_REPEATER || kind.bin==JKBM_CARBONITE));
        case BOT_ITEM_SHIELD: case BOT_ITEM_SUPERSHIELD: case BOT_ITEM_HEALTH: case BOT_ITEM_REVIVE:
        case BOT_ITEM_DAMAGE: return 1;
        default: return 0;
    }
}
static void Bot_WatchPickup(SithThing *self)
{
    if (nav.watchItem>0 && nav.watchItem<=Bot_ThingCount()) {
        SithThing *item=&bot.world->aThings[nav.watchItem-1];
        if (item->guid==nav.watchGuid && (item->flags&SITH_TF_DISABLED) &&
            Bot_Distance(self->position,nav.watchPos)<0.6f) {
            nav.mineSpot=nav.watchPos; nav.mineSpotUntil=bot.now+1.5f;
            nav.watchItem=0; return;
        }
        if (item->guid!=nav.watchGuid || (item->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED)) ||
            Bot_Distance(self->position,item->position)>0.8f) nav.watchItem=0;
    }
    if (nav.watchItem) return;
    int count=Bot_ThingCount();
    for (int i=0;i<count;i++) {
        SithThing *item=&bot.world->aThings[i];
        if (item->type!=SITH_THING_ITEM || (item->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED)) ||
            item->itemParams.secRespawnInterval<=0 || Bot_Distance(self->position,item->position)>0.5f ||
            !Bot_GuardedItem(item)) continue;
        nav.watchItem=i+1; nav.watchGuid=item->guid; nav.watchPos=item->position;
        return;
    }
}
/* High-traffic out-of-LOS choke spots worth mining when carrying sequencer
   charges: right outside a lift landing, doorway frames, or active powerups. */
static int Bot_ChokeMineSpot(SithThing *self)
{
    if (bot.sabersOnly) return 0;
    if (!self || !self->sector || !(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) ||
        (self->sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY)) ||
        bot.routeMode==BOT_ROUTE_LIFT || nav.liftWaitAt>0 || nav.liftStep ||
        bot.now<nav.mineClearUntil || nav.jumpUntil>bot.now || nav.forceJumpPending) return 0;
    /* Do not place a mine on top of a moving lift deck itself. */
    if ((self->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE)) && self->attachedThing) {
        int ti=(int)(self->attachedThing-bot.world->aThings);
        for (int li=0;li<nav.liftCount;li++) if (nav.lifts[li].thing==ti) return 0;
    }
    /* 1) Well clear of a lift shaft doorway (0.45..0.85u horizontally, same level). */
    for (int li=0;li<nav.liftCount;li++) {
        for (int k=0;k<2;k++) {
            int ni=nav.lifts[li].node[k];
            if (ni<0 || ni>=bot.nNodes) continue;
            rdVector3 d=Bot_Sub(self->position,bot.nodes[ni].pos);
            flex_t h=Bot_Horizontal(d);
            if (h>=0.45f && h<=0.85f && fabsf(d.z)<0.16f) return 1;
        }
    }
    /* 2) Doorway choke clear of tight alcoves (0.35..0.68u). */
    int count=Bot_ThingCount();
    for (int i=0;i<count;i++) {
        SithThing *t=&bot.world->aThings[i];
        if (t->type!=SITH_THING_COG || (t->flags&SITH_TF_DESTROYED) ||
            t->moveType!=SITH_MT_PATH || !(t->flags&SITH_TF_CAPTURED) ||
            !t->trackParams.aFrames || t->trackParams.loadedFrames<2) continue;
        int isLift=0;
        for (int li=0;li<nav.liftCount && !isLift;li++) isLift=(nav.lifts[li].thing==i);
        if (isLift) continue;
        rdVector3 d=Bot_Sub(self->position,t->position);
        flex_t h=Bot_Horizontal(d);
        if (h>=0.35f && h<=0.68f && fabsf(d.z)<0.35f) return 1;
    }
    /* 3) Passing right beside an active guarded powerup (even when already full). */
    for (int i=0;i<count;i++) {
        SithThing *item=&bot.world->aThings[i];
        if (item->type!=SITH_THING_ITEM || (item->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED)) ||
            item->itemParams.secRespawnInterval<=0 || !Bot_GuardedItem(item)) continue;
        if (Bot_Distance(self->position,item->position)<0.45f) return 1;
    }
    /* 4) Spawn-to-gear exit choke (Guns FFA ONLY): place out-of-LOS mine 0.85..2.40u
       from a walkplayer spawn along the exit corridor toward a nearby weapon/shield
       so freshly spawned enemies step onto it right after 1.5s kyle.cog invuln! */
    if (!nav.ctf && nav.spawnCount>0) {
        for (int si=0;si<nav.spawnCount;si++) {
            rdVector3 sp=nav.spawns[si].pos;
            rdVector3 ds=Bot_Sub(self->position,sp);
            flex_t dSp=Bot_Horizontal(ds);
            if (dSp<0.85f || dSp>2.40f || fabsf(ds.z)>0.40f) continue;
            for (int i=0;i<count;i++) {
                SithThing *item=&bot.world->aThings[i];
                if (item->type!=SITH_THING_ITEM || (item->flags&SITH_TF_DESTROYED) ||
                    item->itemParams.secRespawnInterval<=0 || !Bot_GuardedItem(item)) continue;
                rdVector3 spToItem=Bot_Sub(item->position,sp);
                flex_t dSI=Bot_Horizontal(spToItem);
                if (dSI<1.1f || dSI>4.2f || fabsf(spToItem.z)>0.65f) continue;
                flex_t align=(ds.x*spToItem.x+ds.y*spToItem.y)/(dSp*dSI);
                if (align>0.72f && dSp<dSI+0.25f) {
                    nav.mineChokeIsSpawn=1;
                    return 1;
                }
            }
        }
    }
    return 0;
}
static void Bot_EndMine(const char *event)
{
    fprintf(stderr,"BOT_MINE name=%s phase=%d event=%s live=%d\n",bot.name,nav.minePhase,event,Bot_OwnMines());
    fflush(stderr);
    nav.minePhase=0; nav.mineSpotUntil=0;
}
/* Returns 1 while laying owns the weapon keys this tick. */
static int Bot_MineTick(SithThing *self, SithThing *target)
{
    int seq=SITHBIN_SEQUENCER_CHARGE, current=sithInventory_GetCurrentWeapon(self);
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) seq=JKBM_SEQCHARGE;
#endif
    if (!BT_ON(MINES) || bot.sabersOnly) { nav.minePhase=0; return 0; }
    if (!nav.minePhase && Main_bMotsCompat &&
        (target!=NULL || (bot.lastSawAnyEnemyAt>0.0f && bot.now-bot.lastSawAnyEnemyAt<6.0f)))
        return 0;
    if (!nav.minePhase) {
        Bot_WatchPickup(self);
        int wantSpot=(bot.now<nav.mineSpotUntil);
        nav.mineChokeIsSpawn=0;
        if (!wantSpot && bot.now>=nav.mineChokeNext &&
            sithInventory_IsInventoryAvailable(self,seq) && sithInventory_GetInventory(self,seq)>=1 &&
            Bot_OwnMines()<3 && !(target && sithCollision_HasLOS(self,target,0)) && !Bot_OrdnanceBusy(self) &&
            !Bot_MinePeaceful(self) && !Bot_ProtectedNear(self,self->position,1.5f) && Bot_ChokeMineSpot(self)) {
            wantSpot=1;
            nav.mineChokeNext=bot.now+10.0f;
        }
        if (!wantSpot || (target && sithCollision_HasLOS(self,target,0)) || Bot_OrdnanceBusy(self) ||
            !sithInventory_IsInventoryAvailable(self,seq) || sithInventory_GetInventory(self,seq)<1 ||
            Bot_OwnMines()>=3 || Bot_MinePeaceful(self) || Bot_ProtectedNear(self,self->position,1.5f)) return 0;
        for (int i=0;i<nav.nHazards;i++) if (Bot_Distance(nav.hazards[i].pos,self->position)<1.0f) return 0;
        rdVector3 escDir={0,0,0};
        if (!Bot_MineEscapeDir(self,self->position,&escDir)) return 0;
        nav.mineClearDir=escDir;
        nav.minePhase=1; nav.minePhaseAt=bot.now; nav.mineCount=sithInventory_GetInventory(self,seq);
    }
    if (target && sithCollision_HasLOS(self,target,0) && nav.minePhase<3) { Bot_EndMine("fight"); return 0; }
    if (nav.minePhase==1) {              /* select the charge */
        if (current==seq) { nav.minePhase=2; nav.minePhaseAt=bot.now; }
        else if (bot.now-nav.minePhaseAt>1.5f || Bot_OrdnanceBusy(self)) { Bot_EndMine("select"); return 0; }
        else {
#ifdef JKBOT_MOTS_ACTIVE
            Bot_RequestWeaponSelect(self,seq);
#else
            if (!bot.previous[INPUT_FUNC_SELECT1+seq-1]) bot.keys[INPUT_FUNC_SELECT1+seq-1]=1;
#endif
            return 1;
        }
    }
    if (nav.minePhase==2) {              /* raise it, then drop the mine at the feet */
        if (current!=seq) { Bot_EndMine("lost"); return 0; }
        if (bot.now-nav.minePhaseAt<0.45f) return 1;
        rdVector3 escDir={0,0,0};
        if (Bot_OrdnanceBusy(self) || !Bot_MineEscapeDir(self,self->position,&escDir)) {
            Bot_EndMine("cramped"); return 0;
        }
        nav.mineClearDir=escDir;
        nav.minePos=self->position;
        nav.mineClearUntil=bot.now+1.6f;
        Bot_RegisterLaidMine(self,self->position);
        bot.keys[INPUT_FUNC_FIRE1]=0; bot.keys[INPUT_FUNC_FIRE2]=1;
        nav.minePhase=3; nav.minePhaseAt=bot.now;
        return 1;
    }
    if (nav.minePhase==3) {              /* the cog spends one charge per mine */
        bot.keys[INPUT_FUNC_FIRE1]=bot.keys[INPUT_FUNC_FIRE2]=0;
        if (sithInventory_GetInventory(self,seq)<nav.mineCount) {
            for (int i=0;i<BOT_OWN_MINES;i++) if (nav.ownMines[i]<=bot.now) { nav.ownMines[i]=bot.now+60.0f; break; }
            bot.tele.mines++;
            if (nav.mineChokeIsSpawn) { bot.tele.spawnMines++; nav.mineChokeIsSpawn=0; }
            rdVector3 escDir=nav.mineClearDir;
            if (!Bot_MineEscapeDir(self,nav.minePos,&escDir) && Bot_Horizontal(escDir)<0.1f)
                escDir=(rdVector3){-self->orient.lvec.x,-self->orient.lvec.y,0};
            nav.mineClearDir=escDir;
            nav.mineClearUntil=bot.now+1.6f;
            Bot_RegisterLaidMine(self,nav.minePos);
            Bot_EndMine("laid"); bot.nextSelect=0;
            Bot_EscapeHazard(self);
            return 0;
        }
        if (bot.now-nav.minePhaseAt>0.8f) { nav.mineClearUntil=0; Bot_EndMine("misfire"); return 0; }
        return 1;
    }
    return 0;
}

/* Thermal detonators. The stock COG throws on release, scaling the
   template's launch velocity (2 forward, 1.5 up in the view frame) by the
   seconds held: 0.7 to 2 for the primary, which bursts on whatever it
   touches. Range on flat ground runs from 0.7 units at the shortest hold
   to 3.2 at the longest, with a second or more of flight, so the bot
   throws at targets that guns serve badly: out of sight below or behind a
   lip, in the water, or standing still. */
static SithThing *Bot_ThermalTemplate(void)
{
    SithThing *g=sithTemplate_GetTemplate("+grenade1");
    if (!g || g->type!=SITH_THING_WEAPON || !(g->weaponParams.flags&SITH_WF_FACEHITEXPLODE) ||
        !g->weaponParams.pExplosionTemplate || g->weaponParams.pExplosionTemplate->type!=SITH_THING_EXPLOSION ||
        !(g->physicsParams.vel.y>0) || !isfinite(g->physicsParams.airDrag)) return NULL;
    return g;
}

/* Fly the grenade as the engine does, a little at a time, and report where
   it first touches level geometry. */
static int Bot_FlyGrenade(SithThing *self, SithThing *g, rdVector3 from, rdVector3 dir, flex_t pitch,
                          flex_t scale, flex_t horizon, BotArc *arc)
{
    flex_t c=cosf(pitch/BOT_DEG), s=sinf(pitch/BOT_DEG), k=g->physicsParams.airDrag;
    flex_t gravity=(g->physicsParams.flags&SITH_PF_USEGRAVITY) && bot.world ? bot.world->gravity : 0;
    flex_t fwd=g->physicsParams.vel.y*scale, up=g->physicsParams.vel.z*scale;
    rdVector3 v={dir.x*(fwd*c-up*s),dir.y*(fwd*c-up*s),fwd*s+up*c}, p=from;
    SithSector *sector=Bot_SectorAt(&p,self->sector);
    const flex_t dt=0.02f;
    for (flex_t t=0;t<horizon && sector;t+=dt) {
        flex_t drag=Bot_Min(1.0f,k*dt);
        v.x-=v.x*drag; v.y-=v.y*drag; v.z-=v.z*drag; v.z-=gravity*dt;
        rdVector3 next={p.x+v.x*dt,p.y+v.y*dt,p.z+v.z*dt};
        if (((int)(t/dt))%3==2 || t+dt>=horizon) {
            if (!Bot_Clear(NULL,sector,arc->impact,next,g->moveSize,1)) {
                /* Narrow the touch down to a couple of centimetres. */
                rdVector3 lo=arc->impact, hi=next;
                for (int i=0;i<4;i++) {
                    rdVector3 mid=Bot_Mix(lo,hi,0.5f);
                    if (Bot_Clear(NULL,sector,arc->impact,mid,g->moveSize,1)) lo=mid; else hi=mid;
                }
                arc->impact=lo; arc->flight=t; return 1;
            }
            arc->impact=next;
            sector=Bot_SectorAt(&next,sector);
        }
        p=next;
    }
    arc->flight=horizon; arc->impact=p;
    return 0;
}

/* The pitch whose grenade lands nearest the aim point; ok when its burst reaches. */
static BotArc Bot_ThermalArc(SithThing *self, rdVector3 at, flex_t scale)
{
    BotArc best={0};
    SithThing *g=Bot_ThermalTemplate();
    if (!g) return best;
    rdVector3 from=self->position, d=Bot_Sub(at,from); d.z=0;
    flex_t h=Bot_Horizontal(d);
    if (h<0.3f) return best;
    d.x/=h; d.y/=h;
    flex_t blast=g->weaponParams.pExplosionTemplate->explosionParams.range;
    best.miss=1e9f;
    for (int deg=-40;deg<=60;deg+=2) {
        BotArc arc={.pitch=(flex_t)deg,.impact=from};
        if (!Bot_FlyGrenade(self,g,from,d,(flex_t)deg,scale,3.0f,&arc)) continue;
        arc.miss=Bot_Distance(arc.impact,at);
        if (Bot_Distance(arc.impact,from)<blast+self->collideSize+0.5f ||
            Bot_ProtectedNear(self,arc.impact,blast+0.45f)) continue;
        if (arc.miss<best.miss) { best=arc; best.ok=arc.miss<=blast*0.6f; }
        if (best.ok && arc.miss<0.08f) break;
    }
    return best;
}

/* Where the target will be: its velocity holds for a while, then fades. */
static rdVector3 Bot_ThermalAim(SithThing *target, flex_t after)
{
    rdVector3 p=Bot_PredictedPosition(target,Bot_Min(after,0.8f));
    p.z-=BOT_FOOT_HEIGHT-0.02f; /* its feet: a near miss on the floor still bursts by them */
    return p;
}

static int Bot_ThermalWorth(SithThing *self, SithThing *target)
{
    int slot=Bot_PlayerSlot(target);
    if (slot<0 || !Bot_KineticEnemyAllowed(self,slot) || Bot_ProtectedNear(self,target->position,1.2f)) return 0;
    flex_t d=Bot_Distance(self->position,target->position);
    if (d<1.4f || d>3.2f) return 0;
    int wet=(target->sector && (target->sector->flags&SITH_SECTOR_UNDERWATER)) ||
        (target->physicsParams.flags&SITH_PF_ONWATERSURFACE);
    flex_t speed=Bot_Horizontal(target->physicsParams.vel);
    return !sithCollision_HasLOS(self,target,0) || wet || speed<0.3f;
}

static int Bot_ThermalImpactUnsafe(SithThing *self, rdVector3 impact)
{
    SithThing *g=Bot_ThermalTemplate();
    flex_t blast=g ? g->weaponParams.pExplosionTemplate->explosionParams.range : 0.75f;
    return Bot_ProtectedNear(self,impact,blast+0.45f);
}

static void Bot_EndThermal(SithThing *self, const char *event)
{
    fprintf(stderr,"BOT_THERMAL name=%s phase=%d hold=%.2f pitch=%.0f miss=%.2f dist=%.2f event=%s\n",bot.name,
        nav.thermalPhase,(double)nav.thermalHold,(double)nav.thermalArc.pitch,(double)nav.thermalArc.miss,
        (double)Bot_Distance(self->position,nav.thermalArc.impact),event);
    fflush(stderr);
    nav.thermalPhase=0; nav.nextThermal=bot.now+5.0f; bot.nextSelect=0;
}

/* Returns 1 while the throw owns the weapon keys and the view. */
static int Bot_ThermalTick(SithThing *self, SithThing *target)
{
    int det=SITHBIN_THERMAL_DETONATOR, current=sithInventory_GetCurrentWeapon(self);
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) det=JKBM_THERMAL;
#endif
    if (!BT_ON(THERMALS)) { nav.thermalPhase=0; return 0; }
    if (Main_bMotsCompat && Bot_NearLethalDrop(self,self->position,self->sector,1.60f)) {
        if (nav.thermalPhase) Bot_EndThermal(self,"cliff");
        return 0;
    }
    if (!nav.thermalPhase) {
        if (!target || bot.now<nav.nextThermal || bot.sabersOnly || nav.minePhase ||
            !sithInventory_IsInventoryAvailable(self,det) || sithInventory_GetInventory(self,det)<1) return 0;
        bot.tele.thermalHeld+=bot.frameDt;
        if (Bot_OrdnanceBusy(self) || !Bot_ThermalWorth(self,target)) return 0;
        /* The shortest hold that reaches, so the target has least time to move. */
        flex_t d=Bot_Horizontal(Bot_Sub(target->position,self->position));
        flex_t hold=Bot_Clamp(0.7f+(d-0.6f)*0.52f,0.7f,2.0f);
        BotArc arc=Bot_ThermalArc(self,Bot_ThermalAim(target,hold+0.5f+1.0f),hold);
        if (!arc.ok) { nav.nextThermal=bot.now+0.5f; bot.tele.thermalNoArc++; return 0; }
        nav.thermalPhase=1; nav.thermalAt=bot.now; nav.thermalHold=hold; nav.thermalArc=arc;
        nav.thermalCount=sithInventory_GetInventory(self,det); nav.thermalSlot=Bot_PlayerSlot(target);
    }
    SithThing *mark=nav.thermalSlot>=0 && nav.thermalSlot<JKPLAYER_NUM_INFOS ? jkPlayer_playerInfos[nav.thermalSlot].pLocalPlayer : NULL;
    if (nav.thermalPhase==1) {           /* select and raise the detonator */
        if (!mark || !target || target!=mark || Bot_OrdnanceBusy(self)) { Bot_EndThermal(self,"select"); return 0; }
        if (current!=det) {
            if (bot.now-nav.thermalAt>1.5f) { Bot_EndThermal(self,"select"); return 0; }
#ifdef JKBOT_MOTS_ACTIVE
            Bot_RequestWeaponSelect(self,det);
#else
            if (!bot.previous[INPUT_FUNC_SELECT1+det-1]) bot.keys[INPUT_FUNC_SELECT1+det-1]=1;
#endif
            nav.thermalRaised=bot.now; return 1;
        }
        if (bot.now-nav.thermalRaised<0.5f) return 1;
        if (Bot_ProtectedNear(self,mark->position,1.2f) || Bot_ThermalImpactUnsafe(self,nav.thermalArc.impact)) {
            Bot_EndThermal(self,"ally"); return 0;
        }
        nav.thermalPhase=2; nav.thermalAt=bot.now;
    }
    if (nav.thermalPhase==2) {           /* hold, aim, release */
        if (current!=det) { Bot_EndThermal(self,"lost"); return 0; }
        flex_t held=bot.now-nav.thermalAt, scale=Bot_Clamp(held,0.7f,2.0f);
        flex_t release=Bot_Max(nav.thermalHold,0.7f);
        if (mark && !(mark->flags&(SITH_TF_DEAD|SITH_TF_DESTROYED))) {
            BotArc arc=Bot_ThermalArc(self,Bot_ThermalAim(mark,Bot_Max(0,release-held)+nav.thermalArc.flight),
                                      Bot_Max(scale,release));
            if (arc.ok) nav.thermalArc=arc;
        }
        if (Bot_ThermalImpactUnsafe(self,nav.thermalArc.impact)) {
            if (held<1.80f) { bot.keys[INPUT_FUNC_FIRE1]=1; bot.keys[INPUT_FUNC_FIRE2]=0; return 1; }
#ifdef JKBOT_MOTS_ACTIVE
            if (Main_bMotsCompat) {
                int safeWep=Bot_HasWeapon(self,JKBM_SABER) ? JKBM_SABER :
                    Bot_HasWeapon(self,JKBM_BLASTECH) ? JKBM_BLASTECH :
                    Bot_HasWeapon(self,JKBM_BRYAR) ? JKBM_BRYAR : JKBM_FISTS;
                Bot_RequestWeaponSelect(self,safeWep);
            } else {
                int safeWep=Bot_HasWeapon(self,SITHBIN_LIGHTSABER) ? SITHBIN_LIGHTSABER :
                    Bot_HasWeapon(self,SITHBIN_BRYARPISTOL) ? SITHBIN_BRYARPISTOL : SITHBIN_FISTS;
                Bot_RequestWeaponSelect(self,safeWep);
            }
#else
            int safeWep=Bot_HasWeapon(self,SITHBIN_LIGHTSABER) ? SITHBIN_LIGHTSABER :
                Bot_HasWeapon(self,SITHBIN_BRYARPISTOL) ? SITHBIN_BRYARPISTOL : SITHBIN_FISTS;
            bot.keys[INPUT_FUNC_SELECT1+safeWep-1]=1;
#endif
            bot.keys[INPUT_FUNC_FIRE1]=1; bot.keys[INPUT_FUNC_FIRE2]=0;
            Bot_EndThermal(self,"ally");
            return 1;
        }
        rdVector3 to=Bot_Sub(nav.thermalArc.impact,self->position); to.z=0;
        flex_t h=Bot_Horizontal(to);
        if (h>0.01f) {
            flex_t c=cosf(nav.thermalArc.pitch/BOT_DEG);
            rdVector3 look={self->position.x+to.x/h*c,self->position.y+to.y/h*c,
                            self->position.z+sinf(nav.thermalArc.pitch/BOT_DEG)};
            flex_t error=Bot_Aim(self,look,0);
            bot.keys[INPUT_FUNC_FIRE2]=0;
            if (held<release || (error>2.5f && held<2.0f)) { bot.keys[INPUT_FUNC_FIRE1]=1; return 1; }
        }
        bot.keys[INPUT_FUNC_FIRE1]=bot.keys[INPUT_FUNC_FIRE2]=0;   /* the COG throws on release */
        nav.thermalHold=Bot_Clamp(held,0.7f,2.0f); nav.thermalPhase=3; nav.thermalAt=bot.now;
        return 1;
    }
    if (nav.thermalPhase==3) {           /* the COG spends one detonator per throw */
        bot.keys[INPUT_FUNC_FIRE1]=bot.keys[INPUT_FUNC_FIRE2]=0;
        if (sithInventory_GetInventory(self,det)<nav.thermalCount) {
            bot.tele.thermals++; Bot_EndThermal(self,"thrown"); return 0;
        }
        if (bot.now-nav.thermalAt>0.8f) { Bot_EndThermal(self,"misfire"); return 0; }
        return 1;
    }
    return 0;
}

static void Bot_OrdnanceTick(SithThing *self, SithThing *target)
{
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat && Bot_MotsOrdnanceTick(self,target)) return;
#endif
    if (Bot_ThermalTick(self,target)) return;
    /* Let an in-flight mine drop confirm ("laid") before scanning/escaping
       so the drop tick completes cleanly and immediately sprints clear. */
    if (nav.minePhase==3) {
        if (Bot_MineTick(self,target)) {
            if (BT_ON(HAZARD_AVOID) && (self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) &&
                !(self->sector->flags&SITH_SECTOR_UNDERWATER) && !nav.runPhase && !nav.forceJumpPending &&
                nav.waterExitUntil<=0 && nav.combatJumpUntil<=bot.now)
                Bot_EscapeHazard(self);
        }
        return;
    }
    /* Stepping clear yields only to flight, swimming and committed traversals. */
    if (BT_ON(HAZARD_AVOID) && (self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) &&
        !(self->sector->flags&SITH_SECTOR_UNDERWATER) && !nav.runPhase && !nav.forceJumpPending &&
        nav.waterExitUntil<=0 && nav.combatJumpUntil<=bot.now) {
        if (Bot_EscapeHazard(self)) return;
    }
    Bot_MineTick(self,target);
}
