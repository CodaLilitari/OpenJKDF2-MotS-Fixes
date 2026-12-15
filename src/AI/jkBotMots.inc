/* Copyright (c) 2026 Coda Lilitari. SPDX-License-Identifier: MIT
 *
 * Runtime Mysteries of the Sith (Main_bMotsCompat) combat, Force, Personality
 * specialist, dual-slot weapon selection, ordnance, and KTFY objective logic.
 * Included by src/AI/jkBot.c; 100% inert when Main_bMotsCompat == 0.
 */

#define BOT_MOTS_MAX_REMOTE_MINES 10

static struct {
    int wantWeapon;
    flex_t wantWeaponUntil, reTapAfter;
    int blastechCharging;
    flex_t blastechStart, blastechReleaseAt;
    int crossbowCharging;
    flex_t crossbowStart, crossbowReleaseAt;
    int flashPhase, flashReturnWep;
    flex_t flashAt, nextFlashAt, flashLookAwayUntil;
    rdVector3 flashThreatPos;
    int manseqPhase, manseqDetonate, manseqReturnWep;
    flex_t manseqAt, nextManseqAt;
    rdVector3 remoteMines[BOT_MOTS_MAX_REMOTE_MINES];
    int numRemoteMines;
    flex_t saberThrownUntil, nextProjectAt, nextPersuasionAt, nextPushAt, nextEmergPushAt;
    flex_t nextPullAt, nextGripAt, nextChainAt, nextSeeingAt;
    flex_t unarmedSince;
    int scopeTargetSlot;
    uint32_t scopeTargetGuid;
    flex_t scopeAcquireAt, scopeCooldownUntil, scopeLastLosAt;
    flex_t scopeJitterX, scopeJitterY, scopeJitterZ, scopeJitterUntil;
} mots;

static void Bot_MotsResetState(void)
{
    memset(&mots,0,sizeof(mots));
    mots.unarmedSince=-1.0f;
    mots.scopeTargetSlot=-1;
}

/* Weapons whose projectiles carry SITH_WF_IMPACTSOUND (0x400) and therefore
   ricochet harmlessly off SITH_TF_MAGSEALED (0x4) targets — including players
   frozen in carbonite (kyle_m.cog / mara_m.cog SetThingFlags(player, 0x14)). */
static int Bot_MotsIsMagsealDeflectedWeapon(int weapon)
{
    switch (weapon) {
        case JKBM_BRYAR:
        case JKBM_BLASTECH:
        case JKBM_STRIFLE:
        case JKBM_SCOPE:
        case JKBM_CROSSBOW:
        case JKBM_REPEATER:
        case JKBM_EWEB:
            return 1;
        default:
            return 0;
    }
}

static int Bot_MotsTargetFrozen(const SithThing *target);

/* True while Scout is lining up a scoped sniper shot so movement steadies briefly. */
static int Bot_MotsScopeSettling(const SithThing *self, const SithThing *target, flex_t distance)
{
    if (!Main_bMotsCompat || !self || !target) return 0;
    if (sithInventory_GetCurrentWeapon((SithThing *)self)!=JKBM_SCOPE) return 0;
    if (distance<1.60f || Bot_MotsTargetFrozen(target)) return 0;
    return bot.now>=mots.scopeCooldownUntil && mots.scopeAcquireAt>0.0f &&
           bot.now+0.35f>=mots.scopeAcquireAt && bot.now<=mots.scopeAcquireAt+0.35f;
}

static int Bot_MotsSelfPersonality(const SithThing *self)
{
    if (!Main_bMotsCompat) return JKBM_PERS_JEDI;
    if (self && self->playerInfo &&
        self->playerInfo->personality>=JKBM_PERS_JEDI &&
        self->playerInfo->personality<=JKBM_PERS_SOLDIER)
        return self->playerInfo->personality;
    if (jkPlayer_personality>=JKBM_PERS_JEDI && jkPlayer_personality<=JKBM_PERS_SOLDIER)
        return jkPlayer_personality;
    return JKBM_PERS_JEDI;
}

static int Bot_MotsSeeingAllowed(const SithThing *self)
{
    return Bot_MotsSelfPersonality(self)!=JKBM_PERS_SCOUT && bot.now>=mots.nextSeeingAt;
}

static int Bot_MotsPeerPersonality(const SithThing *peer)
{
    if (!Main_bMotsCompat || !peer) return JKBM_PERS_JEDI;
    if (peer->playerInfo &&
        peer->playerInfo->personality>=JKBM_PERS_JEDI &&
        peer->playerInfo->personality<=JKBM_PERS_SOLDIER)
        return peer->playerInfo->personality;
    if (peer->renderData.model3) {
        int idx=jkBotMots_ModelIndex(peer->renderData.model3->filename);
        int n=0;
        const jkBotMotsModel *models=jkBotMots_Models(&n);
        if (idx>=0 && idx<n && models[idx].cls>=1 && models[idx].cls<=4)
            return models[idx].cls;
    }
    return JKBM_PERS_JEDI;
}

static int Bot_MotsHasAttachedModel(const SithThing *target, const char *name)
{
    if (!target || !name || !bot.world || !bot.world->aThings) return 0;
    int count=Bot_ThingCount();
    for (int i=0;i<count;i++) {
        const SithThing *t=&bot.world->aThings[i];
        if (t->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED|SITH_TF_DEAD)) continue;
        if (!(t->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE|SITH_ATTACH_NOMOVE)) ||
            t->attachedThing!=target) continue;
        if (t->renderData.model3 && jkBotMots_NameEq(t->renderData.model3->filename,name)) return 1;
#ifdef SITH_DEBUG_STRUCT_NAMES
        if (t->pTemplate && jkBotMots_NameEq(t->pTemplate->aName,name)) return 1;
        if (jkBotMots_NameEq(t->aName,name)) return 1;
#endif
    }
    return 0;
}

/* Carbonite freeze sets 0x200000 (SITH_AF_CONTROLSDISABLED) | 0x40000 (IMMOBILE)
   and attaches crbn.3do. Any >0 hit shatters the victim for 10 * HP instakill! */
static int Bot_MotsTargetFrozen(const SithThing *target)
{
    if (!Main_bMotsCompat || !target || (target->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED)))
        return 0;
    if (target->actorParams.flags&SITH_AF_CONTROLSDISABLED) return 1;
    return Bot_MotsHasAttachedModel(target,"crbn.3do");
}

static int Bot_MotsOnEweb(const SithThing *t)
{
    if (!Main_bMotsCompat || !t || (t->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED)))
        return 0;
    if (t==sithPlayer_g_pLocalPlayerThing && sithInventory_GetCurrentWeapon((SithThing *)t)==JKBM_EWEB)
        return 1;
    if (t->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE|SITH_ATTACH_NOMOVE)) {
        const SithThing *a=t->attachedThing;
        if (a && a->renderData.model3 && jkBotMots_NameEq(a->renderData.model3->filename,"eweb.3do"))
            return 1;
    }
    return ((t->flags&0x10u) || (t->actorParams.flags&0x8000000u)) && Bot_MotsHasAttachedModel(t,"eweb.3do");
}

static int Bot_MotsCarboniteImmune(const SithThing *target)
{
    if (!target) return 1;
    if (Bot_MotsOnEweb(target)) return 1;
    if (sithInventory_IsInventoryActivated((SithThing *)target,SITHBIN_SUPERSHIELDS)) return 1;
    if (target->actorParams.flags&0x8u) return 1; /* SITH_AF_INVULNERABLE */
    return Bot_MotsHasAttachedModel(target,"vestl.3do");
}

/* Memory-safe weapon selection for JK1 (1..10) and MotS (121..140).
   Uses sithInventory_SelectWeaponPrior(chosenBin) -> SELECT1..SELECT0 and
   arms a 0.30s re-tap whenever a dual-slot sibling weapon mounts first. */
static int Bot_RequestWeaponSelect(SithThing *self, int chosenBin)
{
    if (!self || !Bot_IsValidCombatWeapon(chosenBin,Main_bMotsCompat)) return 0;
    if (Main_bMotsCompat && chosenBin==JKBM_SCOPE &&
        sithInventory_GetInventory(self,JKBM_STRIFLE)<=0) return 0;
    int fistsBin=Main_bMotsCompat ? JKBM_FISTS : SITHBIN_FISTS;
    int maxOrd=Main_bMotsCompat ? 20 : 10;
    int basePrior=sithInventory_SelectWeaponPrior(fistsBin);
    int prior=sithInventory_SelectWeaponPrior(chosenBin);
    int ord=(prior>=0 && basePrior>=0) ? (prior-basePrior+1)
                                       : (Main_bMotsCompat ? (chosenBin-120) : chosenBin);
    if (ord<1 || ord>maxOrd) ord=Main_bMotsCompat ? (chosenBin-120) : chosenBin;
    int off=jkBotMots_SelectKeyOffset(ord);
    if (off<0) return 0;
    int key=INPUT_FUNC_SELECT1+off;
    if (key<0 || key>=INPUT_FUNC_MAX) return 0;
    if (!Main_bMotsCompat) {
        if (!bot.previous[key]) { bot.keys[key]=1; return 1; }
        return 0;
    }
    int cur=sithInventory_GetCurrentWeapon(self);
    if (cur==chosenBin) { mots.wantWeapon=0; return 0; }
    mots.wantWeapon=chosenBin;
    mots.wantWeaponUntil=bot.now+2.50f;
    if (bot.previous[key]) return 0;
    bot.keys[key]=1;
    mots.reTapAfter=bot.now+JKBM_RETAP_DELAY;
    return 1;
}

static int Bot_MotsPendingHeavySelect(void)
{
    if (!Main_bMotsCompat)
        return bot.keys[INPUT_FUNC_SELECT1+SITHBIN_CONCUSSION_RIFLE-1] ||
               bot.keys[INPUT_FUNC_SELECT1+SITHBIN_RAIL_DETONATOR-1];
    return bot.keys[INPUT_FUNC_SELECT1+8] || bot.keys[INPUT_FUNC_SELECT1+6];
}

static int Bot_MotsTickWeaponToggle(SithThing *self)
{
    if (!Main_bMotsCompat || mots.wantWeapon<=0) return 0;
    int cur=sithInventory_GetCurrentWeapon(self);
    if (cur==mots.wantWeapon || bot.now>=mots.wantWeaponUntil) {
        mots.wantWeapon=0;
        return 0;
    }
    int sib=jkBotMots_SiblingBin(mots.wantWeapon);
    if (sib>0 && cur==sib && bot.now>=mots.reTapAfter && Bot_HasWeapon(self,mots.wantWeapon)) {
        if (Bot_RequestWeaponSelect(self,mots.wantWeapon)) {
            bot.nextSelect=bot.now+0.35f;
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* KTFY ("Kill the Fool with the Ysalamiri" — JKM_KFY.GOO) & Force Bubbles   */
/* ------------------------------------------------------------------------- */

static void Bot_MotsBindKtfy(void)
{
    nav.ktfy=0; nav.ktfyThing=-1;
    nav.ktfyHomePos=(rdVector3){0,0,0}; nav.ktfyHomeSector=NULL;
    if (!Main_bMotsCompat || nav.ctf || !bot.world || !bot.world->aThings) return;
    int count=Bot_ThingCount();
    for (int i=0;i<count;i++) {
        SithThing *t=&bot.world->aThings[i];
        if (t->type!=SITH_THING_ITEM || (t->flags&SITH_TF_DESTROYED)) continue;
        const char *nm=Bot_ItemName(t);
        const char *mdl=t->renderData.model3 ? t->renderData.model3->filename : "";
        if (jkBotMots_NameEq(mdl,"ys.3do") || jkBotMots_NameEq(nm,"ctf_redflag") ||
            jkBotMots_NameEq(nm,"ysalamiri")) {
            nav.ktfy=1; nav.ktfyThing=i;
            nav.ktfyHomePos=t->position; nav.ktfyHomeSector=t->sector;
            fprintf(stderr,"BOT_KTFY_BINDINGS map=%s ysalamiri=%d sector=%d\n",
                    bot.world->map_jkl_fname,i,t->sector ? (int)t->sector->id : -1);
            fflush(stderr);
            return;
        }
    }
}

static SithThing *Bot_MotsKtfyCarrier(void)
{
    if (!Main_bMotsCompat || !nav.ktfy) return NULL;
    SithThing *self=sithPlayer_g_pLocalPlayerThing;
    if (self && !(self->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED)) &&
        sithInventory_GetInventory(self,SITHBIN_YSALIMARI)>0)
        return self;
    SithThing *ys=Bot_NavThing(nav.ktfyThing);
    if (ys && (ys->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE|SITH_ATTACH_NOMOVE)) &&
        ys->attachedThing) {
        SithThing *c=ys->attachedThing;
        for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
            SithPlayer *p=&jkPlayer_playerInfos[i];
            if ((p->flags&1) && p->playerNetId && p->pLocalPlayer==c &&
                c->type==SITH_THING_PLAYER && !(c->flags&(SITH_TF_DEAD|SITH_TF_DESTROYED|SITH_TF_DISABLED)))
                return c;
        }
    }
    /* kfy_main.cog places the Fool alone on Team 1 while non-carriers are Team 0 or 2. */
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        SithPlayer *p=&jkPlayer_playerInfos[i];
        SithThing *t=p->pLocalPlayer;
        if ((p->flags&1) && p->playerNetId && p->teamNum==1 && t &&
            t->type==SITH_THING_PLAYER && !(t->flags&(SITH_TF_DEAD|SITH_TF_DESTROYED|SITH_TF_DISABLED)))
            return t;
    }
    return NULL;
}

/* True if `thing` is inside <= 1.02 JKU of any active Force-nullifying bubble
   (jkPlayer_aBubbleInfo or the KTFY Ysalamiri / Fool). */
static int Bot_MotsInForceBubble(const SithThing *thing)
{
    if (!Main_bMotsCompat || !thing) return 0;
    if (thing==sithPlayer_g_pLocalPlayerThing &&
        ((nav.ktfy && sithInventory_GetInventory((SithThing *)thing,SITHBIN_YSALIMARI)>0) ||
         sithInventory_GetInventory((SithThing *)thing,SITHBIN_STAT_YSALIMARI)>0))
        return 1;
    for (int i=0;i<64;i++) {
        const jkBubbleInfo *b=&jkPlayer_aBubbleInfo[i];
        const SithThing *bt=b->pThing;
        if (!bt || bt->type==0 || !(bt->jkFlags&JKFLAG_100) ||
            (bt->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED))) continue;
        flex_t r=(b->radiusSquared>0.0f && isfinite(b->radiusSquared)) ?
            (sqrtf(b->radiusSquared)+0.02f) : JKBM_BUBBLE_RADIUS;
        if (Bot_Distance(thing->position,bt->position)<=r) return 1;
    }
    if (nav.ktfy) {
        SithThing *carrier=Bot_MotsKtfyCarrier();
        if (carrier && (carrier==thing || Bot_Distance(thing->position,carrier->position)<=JKBM_BUBBLE_RADIUS))
            return 1;
        SithThing *ys=Bot_NavThing(nav.ktfyThing);
        if (!carrier && ys && !(ys->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED)) &&
            Bot_Distance(thing->position,ys->position)<=JKBM_BUBBLE_RADIUS)
            return 1;
    }
    return 0;
}

static int Bot_MotsKtfyNodeSafeForFool(int nodeIdx)
{
    if (nodeIdx<0 || nodeIdx>=bot.nNodes) return 0;
    SithSector *sec=bot.nodes[nodeIdx].sector;
    if (!Bot_SectorSafe(sec) || (sec->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_FALLDEATH))) return 0;
    return 1;
}

static void Bot_MotsKtfyUpdateObjective(SithThing *self, const flex_t *distance)
{
    if (!Main_bMotsCompat || !nav.ktfy || !self || !self->actorParams.pPlayer) return;
    SithThing *ys=Bot_NavThing(nav.ktfyThing);
    SithThing *carrier=Bot_MotsKtfyCarrier();
    flex_t levelTime=sithTime_g_secGameTime>0.0f ? sithTime_g_secGameTime : bot.now;
    int ysVisible=ys && !(ys->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED)) &&
                  !(ys->attach_flags&(SITH_ATTACH_THING|SITH_ATTACH_THINGFACE|SITH_ATTACH_NOMOVE));
    int ysAtHome=ysVisible && nav.ktfyHomeSector &&
                 Bot_Distance(ys->position,nav.ktfyHomePos)<=0.45f;
    int selfFool=(carrier==self);
    int otherFool=(carrier!=NULL && carrier!=self);
    int phase=jkBotMots_KtfyPhase(levelTime,ysAtHome,carrier!=NULL,selfFool,otherFool);
    nav.ktfyPhase=phase;
    if (phase==JKBM_KTFY_FARM) {
        /* 0..27.5s startup lockout: farm heavy guns, shields, vest & ammo first! */
        return;
    }
    if (phase==JKBM_KTFY_HUNT && carrier && Bot_SectorSafe(carrier->sector)) {
        Bot_ObjectiveSet(BOT_OBJECTIVE_INTERCEPT,carrier,carrier->position,carrier->sector);
        return;
    }
    if ((phase==JKBM_KTFY_CONVERGE_HOME || phase==JKBM_KTFY_CAPTURE || phase==JKBM_KTFY_RECOVER) &&
        ys && Bot_SectorSafe(ys->sector)) {
        Bot_ObjectiveSet(BOT_OBJECTIVE_CAPTURE,ys,ys->position,ys->sector);
        return;
    }
    if (phase==JKBM_KTFY_FOOL) {
        /* Self IS the Fool (+1 pt / 3s, 0.80x maxVel, Force suppressed, -2 suicide):
           run dry elevated shield/vest/bacta/supershield/heavy-gun survival circuit
           away from pursuing hunters, never diving into water or fall-death pits! */
        int bestNode=-1;
        flex_t bestScore=-1e9f;
        for (int i=0;i<bot.nNodes;i++) {
            if (!Bot_MotsKtfyNodeSafeForFool(i) || bot.nodes[i].avoidUntil>bot.now) continue;
            if (distance && distance[i]>=1e19f) continue;
            flex_t d=distance ? distance[i] : Bot_Distance(self->position,bot.nodes[i].pos);
            if (d<0.55f) continue;
            flex_t itemVal=bot.nodes[i].item>=0 ? Bot_ItemValue(self,bot.nodes[i].item) : 0.0f;
            flex_t minEnemy=12.0f;
            for (unsigned p=0;p<jkPlayer_maxPlayers && p<JKPLAYER_NUM_INFOS;p++) {
                if (!Bot_EnemyBase(self,(int)p)) continue;
                SithThing *et=jkPlayer_playerInfos[p].pLocalPlayer;
                if (et) minEnemy=Bot_Min(minEnemy,Bot_Distance(bot.nodes[i].pos,et->position));
            }
            flex_t elev=Bot_Clamp(bot.nodes[i].pos.z-self->position.z,-0.5f,1.2f)*2.2f;
            flex_t score=itemVal*2.4f + Bot_Min(minEnemy,5.0f)*1.8f + elev - d*0.35f;
            if (score>bestScore) { bestScore=score; bestNode=i; }
        }
        if (bestNode>=0) {
            Bot_ObjectiveSet(BOT_OBJECTIVE_RETURN,self,bot.nodes[bestNode].pos,bot.nodes[bestNode].sector);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* MotS Weapon Ownership, Kinematics, Tactical Selection & Alt-Fire          */
/* ------------------------------------------------------------------------- */

static int Bot_MotsHasWeapon(SithThing *self, int weapon)
{
    if (!self || !Bot_IsValidCombatWeapon(weapon,1)) return 0;
    if (!sithInventory_IsInventoryAvailable(self,weapon) || sithInventory_GetInventory(self,weapon)<=0) return 0;
    switch (weapon) {
        case JKBM_FISTS: case JKBM_SABER: return 1;
        case JKBM_BRYAR: case JKBM_BLASTECH:
            return sithInventory_GetInventory(self,JKBM_ENERGY)>=1;
        case JKBM_STRIFLE:
            return sithInventory_GetInventory(self,JKBM_ENERGY)>=2;
        case JKBM_SCOPE:
            /* Scope Rifle requires owning 123 ST Rifle AND >=4 energy! */
            return sithInventory_GetInventory(self,JKBM_STRIFLE)>0 &&
                   sithInventory_GetInventory(self,JKBM_ENERGY)>=4;
        case JKBM_CROSSBOW:
            return sithInventory_GetInventory(self,JKBM_POWER)>=2;
        case JKBM_REPEATER:
            return sithInventory_GetInventory(self,JKBM_POWER)>=1;
        case JKBM_CONC:
            return sithInventory_GetInventory(self,JKBM_POWER)>=8;
        case JKBM_RAIL:
            return sithInventory_GetInventory(self,JKBM_RAILCHARGES)>=1;
        case JKBM_SEEKER:
            return sithInventory_GetInventory(self,JKBM_SEEKRAILS)>=1;
        case JKBM_EWEB:
            return sithInventory_GetInventory(self,JKBM_EWEBROUNDS)>=1;
        case JKBM_CARBONITE:
            return sithInventory_GetInventory(self,JKBM_CARBPELLETS)>=1.0f;
        case JKBM_THERMAL: case JKBM_FLASH: case JKBM_SEQCHARGE:
            return sithInventory_GetInventory(self,weapon)>=1;
        case JKBM_MANSEQ:
            return sithInventory_GetInventory(self,JKBM_SEQCHARGE)>=1 || mots.numRemoteMines>0;
        default: return 0;
    }
}

static int Bot_MotsHasHeavierGun(SithThing *self)
{
    return Bot_MotsHasWeapon(self,JKBM_CONC) ||
           Bot_MotsHasWeapon(self,JKBM_SEEKER) ||
           Bot_MotsHasWeapon(self,JKBM_RAIL) ||
           Bot_MotsHasWeapon(self,JKBM_SCOPE) ||
           Bot_MotsHasWeapon(self,JKBM_CROSSBOW) ||
           Bot_MotsHasWeapon(self,JKBM_REPEATER) ||
           Bot_MotsHasWeapon(self,JKBM_STRIFLE) ||
           Bot_MotsHasWeapon(self,JKBM_BLASTECH) ||
           Bot_MotsHasWeapon(self,JKBM_CARBONITE) ||
           Bot_MotsHasWeapon(self,JKBM_EWEB);
}

static int Bot_MotsHasAnyRangedGun(SithThing *self)
{
    return Bot_MotsHasHeavierGun(self) || Bot_MotsHasWeapon(self,JKBM_BRYAR);
}

static int Bot_MotsPullAllowedNow(int isItemPull, const SithThing *target)
{
    if (!Main_bMotsCompat) return 1;
    flex_t dist=target && sithPlayer_g_pLocalPlayerThing
        ? Bot_Distance(sithPlayer_g_pLocalPlayerThing->position,target->position) : 99.0f;
    return jkBotMots_PullAllowed(bot.now,mots.nextPullAt,isItemPull,target!=NULL,dist);
}

static void Bot_MotsNotePullAttempt(void)
{
    if (Main_bMotsCompat) mots.nextPullAt=bot.now+JKBM_CD_PULL_COMBAT;
}

static int Bot_MotsGripAllowedNow(void)
{
    return !Main_bMotsCompat || bot.now>=mots.nextGripAt;
}

static void Bot_MotsNoteGripAttempt(void)
{
    if (Main_bMotsCompat) mots.nextGripAt=bot.now+JKBM_CD_GRIP_COMBAT;
}

static void Bot_MotsUpdateUnarmedTimer(SithThing *self, int dead)
{
    if (!Main_bMotsCompat || dead || bot.sabersOnly || !self || Bot_MotsHasHeavierGun(self)) {
        mots.unarmedSince=bot.now;
        return;
    }
    if (mots.unarmedSince<0.0f || bot.now<mots.unarmedSince)
        mots.unarmedSince=bot.now;
}

static int Bot_MotsNeedFlatGunBreakout(SithThing *self, const SithThing *target)
{
    if (!Main_bMotsCompat || bot.sabersOnly || !self || !target || Bot_MotsHasHeavierGun(self))
        return 0;
    if (target->actorParams.health>0.0f && target->actorParams.health<35.0f) return 0;
    if (mots.unarmedSince<0.0f || bot.now-mots.unarmedSince<=5.0f) return 0;
    for (int n=0;n<bot.nNodes;n++) {
        int idx=bot.nodes[n].item;
        if (idx<0 || bot.nodes[n].avoidUntil>bot.now) continue;
        SithThing *it=Bot_NavThing(idx);
        if (!it || (it->flags&SITH_TF_DESTROYED)) continue;
        jkBotMotsPickup pk=Bot_MotsClassifyPickup(Bot_ItemName(it));
        if (!pk.kind && it->renderData.model3)
            pk=Bot_MotsClassifyPickup(it->renderData.model3->filename);
        if (pk.kind==JKBM_PK_WEAPON && pk.bin!=JKBM_SABER && pk.bin!=JKBM_BRYAR)
            return 1;
    }
    return 0;
}

static const char *Bot_MotsProjectileTemplate(int weapon, flex_t *fallbackSpeed)
{
    if (fallbackSpeed) *fallbackSpeed=0.0f;
    switch (weapon) {
        case JKBM_BRYAR: case JKBM_BLASTECH: if (fallbackSpeed) *fallbackSpeed=4.0f; return "+bryarbolt";
        case JKBM_STRIFLE: if (fallbackSpeed) *fallbackSpeed=6.0f; return "+stlaser";
        case JKBM_SCOPE: if (fallbackSpeed) *fallbackSpeed=36.0f; return "+sclaser";
        case JKBM_CROSSBOW: if (fallbackSpeed) *fallbackSpeed=5.0f; return "+crossbowbolt3";
        case JKBM_REPEATER: if (fallbackSpeed) *fallbackSpeed=6.0f; return "+repeaterball";
        case JKBM_RAIL: if (fallbackSpeed) *fallbackSpeed=2.5f; return "+raildet";
        case JKBM_SEEKER: if (fallbackSpeed) *fallbackSpeed=2.5f; return "+lhraildet";
        case JKBM_CONC: if (fallbackSpeed) *fallbackSpeed=7.0f; return "+concbullet";
        case JKBM_EWEB: if (fallbackSpeed) *fallbackSpeed=10.0f; return "+EWEBRound";
        default: return NULL;
    }
}

static BotGunShot Bot_MotsPlanGunShot(SithThing *self, SithThing *target, int weapon)
{
    BotGunShot shot={.aim=target->position,.radius=0.015f};
    if (weapon==JKBM_CARBONITE || Bot_IsMeleeWeapon(weapon)) return shot;
    flex_t fbSpeed=0.0f;
    const char *tplName=Bot_MotsProjectileTemplate(weapon,&fbSpeed);
    if (!tplName) return shot;
    SithThing *projectile=sithTemplate_GetTemplate(tplName);
    int explosive=Bot_IsExplosiveWeapon(weapon);
    if (explosive) {
        if (projectile) {
            SithThing *wall=projectile->weaponParams.pExplosionTemplate;
            SithThing *body=projectile->weaponParams.fleshHitTemplate;
            if (wall && body && wall->type==SITH_THING_EXPLOSION && body->type==SITH_THING_EXPLOSION &&
                isfinite(wall->explosionParams.range) && isfinite(body->explosionParams.range))
                shot.blast=Bot_Max(wall->explosionParams.range,body->explosionParams.range);
            shot.radius=projectile->moveSize>0 ? projectile->moveSize : 0.015f;
        }
        if (!(shot.blast>0.0f)) shot.blast=(weapon==JKBM_CONC) ? 0.80f : 0.50f;
        shot.muzzleRight=(weapon==JKBM_CONC) ? 0.0200f : 0.0214f;
    }
    flex_t speed=(projectile && Bot_Len(projectile->physicsParams.vel)>0.1f) ?
        Bot_Len(projectile->physicsParams.vel) : fbSpeed;
    if (!(speed>0.1f)) return shot;
    flex_t dist=Bot_Distance(self->position,target->position);
    /* Seeker Rail homes at 450 deg/s after 0.3s: aim directly at short-horizon lead! */
    flex_t horizon=(weapon==JKBM_SCOPE) ? 0.12f : (weapon==JKBM_SEEKER) ? 0.25f : (explosive ? 0.65f : 0.35f);
    shot.flight=Bot_Min(horizon,dist/speed);
    rdVector3 lead=Bot_PredictedPosition(target,shot.flight);
    if (explosive && !Bot_Clear(NULL,target->sector,target->position,lead,target->moveSize,1))
        lead=target->position;
    int directClear=Bot_Clear(self,self->sector,self->position,lead,shot.radius,1);
    if (directClear)
        shot.aim=lead;
    /* Humanize Scoped Rifle (vel=36, 200 dmg Scout instakill): apply realistic
       scope sway & tracking imperfection scaled by target lateral movement and
       distance so dodging/strafing/jumping players are not aimbot-sniped. */
    if (weapon==JKBM_SCOPE && directClear) {
        if (bot.now>=mots.scopeJitterUntil) {
            mots.scopeJitterX=(Bot_Unit()*2.0f-1.0f);
            mots.scopeJitterY=(Bot_Unit()*2.0f-1.0f);
            mots.scopeJitterZ=(Bot_Unit()*2.0f-1.0f)*0.55f;
            mots.scopeJitterUntil=bot.now+0.42f+Bot_Unit()*0.25f;
        }
        flex_t tSpeed=Bot_Horizontal(target->physicsParams.vel);
        int tAir=!target->attach_flags;
        flex_t distScale=Bot_Clamp(dist,1.2f,7.0f)*0.011f;
        flex_t moveScale=Bot_Min(tSpeed,1.6f)*0.052f+(tAir ? 0.045f : 0.0f);
        flex_t sway=0.022f+distScale+moveScale;
        rdVector3 jittered={shot.aim.x+mots.scopeJitterX*sway,
                            shot.aim.y+mots.scopeJitterY*sway,
                            shot.aim.z+mots.scopeJitterZ*sway};
        if (Bot_Clear(self,self->sector,self->position,jittered,shot.radius,1))
            shot.aim=jittered;
    }
    /* Grazing-rim anti-saber aim against frontal 0x2000 saber autoblock.
       Excludes JKBM_SCOPE so Jedi saber defense stays fair against sniper shots. */
    if (bot.elite && !explosive && projectile && directClear &&
        (weapon==JKBM_REPEATER || weapon==JKBM_STRIFLE ||
         weapon==JKBM_BLASTECH || weapon==JKBM_BRYAR) &&
        (target->actorParams.flags&BOT_AF_SABER_AUTOBLOCK) &&
        !(self->actorParams.flags&SITH_AF_INVISIBLE) &&
        isfinite(target->collideSize) && target->collideSize>0.01f) {
        rdVector3 toLead=Bot_Sub(lead,self->position);
        flex_t distToLead=Bot_Len(toLead);
        flex_t R=target->collideSize+shot.radius;
        if (distToLead>R+0.10f && distToLead<=3.20f && R>=0.02f) {
            rdVector3 shotDir={toLead.x/distToLead,toLead.y/distToLead,toLead.z/distToLead};
            flex_t fov=(target->actorParams.fov>0.05f && target->actorParams.fov<=1.0f) ?
                target->actorParams.fov : 0.71f;
            rdVector3 frontPt={target->position.x-shotDir.x*R,
                               target->position.y-shotDir.y*R,
                               target->position.z-shotDir.z*R};
            if (Bot_SaberBlockConeDot(target,frontPt)>=fov-0.02f) {
                rdVector3 uRight={shotDir.y,-shotDir.x,0.0f};
                flex_t rh=Bot_Len(uRight);
                if (rh>=0.001f) {
                    uRight.x/=rh; uRight.y/=rh;
                    flex_t b=0.78f*R;
                    rdVector3 candAim={lead.x+uRight.x*b,lead.y+uRight.y*b,lead.z};
                    if (!Bot_Clear(self,self->sector,self->position,candAim,shot.radius,1))
                        candAim=(rdVector3){lead.x-uRight.x*b,lead.y-uRight.y*b,lead.z};
                    if (Bot_Clear(self,self->sector,self->position,candAim,shot.radius,1)) {
                        shot.aim=candAim;
                        shot.antiSaberRim=1;
                    }
                }
            }
        }
    }
    /* Floor/wall splash solve:
       - Concussion (129): prefer floor/wall splash when elevated above floor.
       - Rail Detonator (127): +raildet is SITH_WF_STICKY on world surfaces (3s delayed
         beep!) vs instant 100+ dmg detonation on direct player contact, so ALWAYS aim
         directly at lead when directClear & target grounded, and use floor/wall splash
         ONLY when !directClear or target is airborne! */
    if (explosive && weapon!=JKBM_SEEKER && shot.blast>0.0f) {
        int airTarget=(!target->attach_flags && target->physicsParams.vel.z<0.45f);
        int wantFloorSplash=(weapon==JKBM_CONC) || !directClear || airTarget;
        if (wantFloorSplash) {
            rdVector3 probe=lead, floor;
            probe.z+=0.05f;
            SithSector *fsec=NULL;
            if (Bot_Floor(probe,target->sector,shot.blast*0.60f+0.05f,&floor,&fsec)) {
                floor.z+=2.0f*shot.radius+0.001f-BOT_FOOT_HEIGHT;
                if (floor.z<self->position.z-0.03f &&
                    Bot_Distance(floor,lead)<=shot.blast*0.72f &&
                    Bot_SplashPointSafe(self,floor,shot.blast,shot.radius,shot.flight,shot.muzzleRight)) {
                    shot.aim=floor; shot.floorAim=1;
                    return shot;
                }
            }
        }
        if (!shot.floorAim) {
            rdVector3 surfPt; flex_t surfDist=1e9f;
            if (Bot_FindSurfaceSplash(self,lead,target->sector,shot.blast,shot.radius,
                                      shot.flight,shot.muzzleRight,&surfPt,&surfDist)) {
                int allowSurf=!directClear ||
                    (weapon==JKBM_CONC && (!target->attach_flags || surfDist<=shot.blast*0.30f)) ||
                    (weapon==JKBM_RAIL && !target->attach_flags && surfDist<=shot.blast*0.30f);
                if (allowSurf) {
                    shot.aim=surfPt; shot.surfaceSplash=1;
                }
            }
        }
    }
    return shot;
}

static BotGunShot Bot_MotsChooseGunShot(SithThing *self, SithThing *target, int weapon)
{
    BotGunShot primary=Bot_MotsPlanGunShot(self,target,weapon);
    if (weapon==JKBM_SABER && botSaberTrack) primary.aim=Bot_SaberAimPoint(self,target);
    if (bot.elite && (weapon==JKBM_CONC || weapon==JKBM_RAIL || weapon==JKBM_SEEKER) &&
        primary.blast>0.0f && !Bot_GunSafe(self,target,&primary,0.02f) &&
        !strcmp(bot_unsafeWhy,"muzzle")) {
        rdVector3 toT=Bot_Sub(primary.aim,self->position);
        flex_t th=Bot_Horizontal(toT);
        if (th>0.1f) {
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
    if (weapon!=JKBM_CONC) return primary;
    SithThing *beam=Bot_ConcBeam();
    flex_t dist=Bot_Distance(self->position,target->position);
    flex_t maxBeamRange=beam ? beam->weaponParams.range : 5.0f;
    if (dist>maxBeamRange) return primary;
    /* MotS Concussion Rifle (129): ALWAYS use mode 1 hitscan +concblast2 (80 energy
       dmg, 0 self-splash!) inside 1.15 JKU or whenever primary splash is unsafe! */
    static SithThing fallbackBeam;
    SithThing *useBeam=beam;
    if (!useBeam) {
        memset(&fallbackBeam,0,sizeof(fallbackBeam));
        fallbackBeam.type=SITH_THING_WEAPON;
        fallbackBeam.weaponParams.flags=SITH_WF_INSTANT_IMPACT;
        fallbackBeam.weaponParams.damage=80.0f;
        fallbackBeam.weaponParams.range=5.0f;
        fallbackBeam.moveSize=0.01f;
        useBeam=&fallbackBeam;
    }
    BotGunShot direct={.aim=target->position,.radius=useBeam->moveSize,.beam=useBeam};
    if (dist<1.15f) {
        if (Bot_SafeLine(self,target,target->position,0.02f,0.015f)) return direct;
        primary.blast=-1.0f;
        return primary;
    }
    if (!Bot_GunSafe(self,target,&primary,0.02f) || Bot_HeavyGrounded(self,weapon)) {
        if (Bot_SafeLine(self,target,target->position,0.02f,0.015f)) return direct;
        if (dist<1.65f) primary.blast=-1.0f;
    }
    return primary;
}

static int Bot_MotsSelectWeapon(SithThing *self, flex_t distance)
{
    int current=sithInventory_GetCurrentWeapon(self);
    if (nav.minePhase || nav.thermalPhase || nav.breakPhase ||
        mots.flashPhase || mots.manseqPhase) return current;
    if (Bot_MotsTickWeaponToggle(self)) return current;
    SithThing *target=Bot_KineticEnemyAllowed(self,bot.targetSlot) ?
        jkPlayer_playerInfos[bot.targetSlot].pLocalPlayer : NULL;
    int pers=Bot_MotsSelfPersonality(self);
    jkBotMotsProfile prof=Bot_MotsPersonalityProfile(pers);
    int frozen=target ? Bot_MotsTargetFrozen(target) : 0;

    /* 1. E-Web mount handling: stay on turret when shredding LOS enemies in arc;
          dismount immediately if flanked, low HP, or out of targets/ammo. */
    if (current==JKBM_EWEB) {
        int keepEweb=0;
        if (sithInventory_GetInventory(self,JKBM_EWEBROUNDS)>=1 && self->actorParams.health>=38.0f) {
            if (target && sithCollision_HasLOS(self,target,0)) {
                rdVector3 d=Bot_Sub(target->position,self->position);
                flex_t len=Bot_Len(d);
                if (len>0.05f && Bot_Dot(self->orient.lvec,d)/len>=0.15f) keepEweb=1;
            } else if (bot.lastSawAnyEnemyAt>0.0f && bot.now-bot.lastSawAnyEnemyAt<4.5f) {
                keepEweb=1;
            }
        }
        if (keepEweb) return current;
    }

    /* 2. Instant Carbonite Freeze -> Shatter execution (10 * HP instakill!):
          kyle_m.cog / mara_m.cog set SITH_TF_MAGSEALED (0x04) on frozen targets,
          so ALL SITH_WF_IMPACTSOUND (0x400) blasters (Bryar, BlasTech, ST Rifle,
          Scope, Crossbow, Repeater, E-Web) ricochet off with ZERO damage!
          ONLY select non-magsealed shatter weapons:
          - Safe ranged: Concussion Rifle (mode 1 hitscan inside 5u or safe shell),
            Rail Detonator / Seeker (at safe splash distance)
          - Melee close-in (always penetrates 0x04): Saber, Carbonite rifle-butt
            (mode 1 +bigpunch, 0 ammo), or Fists (+punch). */
    if (frozen && target) {
        if (current==JKBM_CARBONITE && distance<=0.55f &&
            sithInventory_GetInventory(self,JKBM_CARBONITE)>0)
            return current;
        static const int rangedShatter[]={JKBM_CONC,JKBM_RAIL,JKBM_SEEKER};
        for (unsigned i=0;i<sizeof(rangedShatter)/sizeof(rangedShatter[0]);i++) {
            int w=rangedShatter[i];
            if (bot.sabersOnly || !Bot_MotsHasWeapon(self,w)) continue;
            if ((w==JKBM_RAIL || w==JKBM_SEEKER) && distance<1.10f) continue;
            BotGunShot s=Bot_MotsChooseGunShot(self,target,w);
            int safe=(s.blast>=0.0f) && (s.beam!=NULL || Bot_GunSafe(self,target,&s,0.02f));
            if (!safe) continue;
            if (w!=current && bot.now>=bot.nextSelect && Bot_RequestWeaponSelect(self,w))
                bot.nextSelect=bot.now+0.35f;
            return current;
        }
        static const int meleeShatter[]={JKBM_SABER,JKBM_CARBONITE,JKBM_FISTS};
        for (unsigned i=0;i<sizeof(meleeShatter)/sizeof(meleeShatter[0]);i++) {
            int w=meleeShatter[i];
            if (bot.sabersOnly && w!=JKBM_SABER && w!=JKBM_FISTS) continue;
            if (w==JKBM_CARBONITE) {
                if (sithInventory_GetInventory(self,JKBM_CARBONITE)<=0) continue;
            } else if (!Bot_MotsHasWeapon(self,w)) continue;
            if (w==JKBM_SABER && (self->sector->flags&SITH_SECTOR_UNDERWATER)) continue;
            if (w!=current && bot.now>=bot.nextSelect && Bot_RequestWeaponSelect(self,w))
                bot.nextSelect=bot.now+0.35f;
            return current;
        }
    }

    /* 3. Defensive saber autoblock only when allowed by gun-lethality rules
          (never swap off a working gun into mutual saber staring in ff-guns!). */
    int carryingObj=((nav.ctf || nav.ktfy) && nav.objective==BOT_OBJECTIVE_RETURN);
    int targetWep=target && target->playerInfo ?
        Bot_WeaponFromModel(target->playerInfo->rd_thing.model3) : -1;
    int targetMeleeOnly=target ? Bot_IsMeleeWeapon(targetWep) : 0;
    if (bot.now<bot.saberGuardUntil &&
        jkBotMots_SaberGuardAllowed(bot.sabersOnly,carryingObj,Bot_MotsHasHeavierGun(self),
                                    Bot_MotsHasAnyRangedGun(self),targetMeleeOnly,
                                    self->actorParams.health,distance) &&
        Bot_MotsHasWeapon(self,JKBM_SABER) && !(self->sector->flags&SITH_SECTOR_UNDERWATER) &&
        !Bot_EnemySplashThreat(self,target)) {
        if (current!=JKBM_SABER && bot.now>=bot.nextSelect && Bot_RequestWeaponSelect(self,JKBM_SABER))
            bot.nextSelect=bot.now+0.35f;
        return current;
    }

    static const int candidates[]={
        JKBM_FISTS,JKBM_BRYAR,JKBM_BLASTECH,JKBM_STRIFLE,JKBM_SCOPE,
        JKBM_CROSSBOW,JKBM_REPEATER,JKBM_RAIL,JKBM_SEEKER,JKBM_CONC,
        JKBM_SABER,JKBM_CARBONITE
    };
    int chosen=0;
    flex_t best=-1e9f;
    flex_t dz=target ? (self->position.z-target->position.z) : 0.0f;
    int selfFool=(nav.ktfy && Bot_MotsKtfyCarrier()==self);
    int targetOnEweb=target ? Bot_MotsOnEweb(target) : 0;
    int hasNonExplosive=Bot_MotsHasWeapon(self,JKBM_SCOPE) ||
                        Bot_MotsHasWeapon(self,JKBM_REPEATER) ||
                        Bot_MotsHasWeapon(self,JKBM_CROSSBOW) ||
                        Bot_MotsHasWeapon(self,JKBM_STRIFLE) ||
                        Bot_MotsHasWeapon(self,JKBM_BLASTECH) ||
                        Bot_MotsHasWeapon(self,JKBM_BRYAR) ||
                        Bot_MotsHasWeapon(self,JKBM_SABER) ||
                        (Bot_MotsHasWeapon(self,JKBM_CARBONITE) && (!target || distance<=1.85f));

    for (unsigned ci=0;ci<sizeof(candidates)/sizeof(candidates[0]);ci++) {
        int w=candidates[ci];
        if (!Bot_MotsHasWeapon(self,w)) continue;
        if (bot.sabersOnly && w!=JKBM_SABER && w!=JKBM_FISTS) continue;
        flex_t score=-50.0f;
        switch (w) {
            case JKBM_FISTS:
                score=distance<0.25f ? 12.0f : -20.0f;
                break;
            case JKBM_SABER:
                if (bot.sabersOnly) score=98.0f;
                else if (target && Bot_CloseSaberOpportunity(self,target,distance)) score=94.0f;
                else if (!Bot_MotsHasAnyRangedGun(self) && !(self->sector->flags&SITH_SECTOR_UNDERWATER))
                    score=!target ? 44.0f : ((distance<0.68f && fabsf(dz)<=0.34f) ? 58.0f : 22.0f);
                else if (!Bot_MotsHasHeavierGun(self) && !(self->sector->flags&SITH_SECTOR_UNDERWATER)) {
                    int finishWindow=target && (target->actorParams.health<=50.0f ||
                                                (target->actorParams.flags&SITH_AF_IMMOBILE)) &&
                                     distance<0.66f && fabsf(dz)<=0.30f;
                    score=finishWindow ? 89.0f :
                        ((target && distance<0.46f && fabsf(dz)<=0.28f) ? 60.0f : 24.0f);
                } else score=20.0f;
                break;
            case JKBM_BRYAR:
                score=(!target) ? 38.0f : 52.0f;
                break;
            case JKBM_BLASTECH:
                score=!target ? 44.0f : ((distance>=0.60f && distance<=5.2f) ? 58.0f : 50.0f);
                break;
            case JKBM_STRIFLE:
                score=distance<3.8f ? 72.0f : 50.0f;
                break;
            case JKBM_SCOPE:
                /* Near-hitscan vel=36, 100 dmg (200 silent dmg on Scout!).
                   Reserve for genuine mid/long-range sniping (>= 1.85u on Scout,
                   >= 2.40u otherwise) so close duels use ST Rifle fairly instead of
                   point-blank 200-dmg quick-scoping. */
                if (prof.sniper) {
                    score=(distance>=1.85f || (distance>=1.35f && dz>=0.35f)) ? 88.0f : 42.0f;
                } else {
                    score=(distance>=2.40f || (distance>=1.70f && dz>=0.40f)) ? 84.0f : 46.0f;
                }
                break;
            case JKBM_CROSSBOW:
                score=(distance>=0.95f && distance<=4.5f) ? 74.0f : 52.0f;
                if (target && !Bot_BowSafe(self,target,target->position)) score=22.0f;
                break;
            case JKBM_REPEATER:
                score=distance<2.6f ? 86.0f : (distance<4.8f ? 76.0f : 52.0f);
                break;
            case JKBM_RAIL:
                score=(distance>=1.35f && distance<=6.5f) ? 82.0f : 68.0f;
                if (targetOnEweb) score+=8.0f;
                break;
            case JKBM_SEEKER:
                /* 450 deg/s homing lock-on missile! */
                score=distance>=1.45f ? 92.0f : 74.0f;
                if (prof.anchor || prof.ambusher) score+=3.0f;
                if (targetOnEweb) score+=8.0f;
                break;
            case JKBM_CONC:
                /* Primary 100 splash at range + mode 1 80 hitscan inside 1.15..5.0u! */
                score=distance<5.0f ? 90.0f : 88.0f;
                if (selfFool || prof.anchor || targetOnEweb) score+=4.0f;
                break;
            case JKBM_CARBONITE:
                if (target && distance<=1.45f && !Bot_MotsCarboniteImmune(target) &&
                    !(self->sector->flags&SITH_SECTOR_UNDERWATER)) {
                    score=prof.ambusher ? 97.0f : (selfFool ? 93.0f : 91.0f);
                } else if (current==JKBM_CARBONITE && target && distance<=1.85f &&
                           !Bot_MotsCarboniteImmune(target) &&
                           !(self->sector->flags&SITH_SECTOR_UNDERWATER)) {
                    score=88.0f;
                } else if (!target && prof.ambusher && !(self->sector->flags&SITH_SECTOR_UNDERWATER)) {
                    score=62.0f;
                } else if (!(self->sector->flags&SITH_SECTOR_UNDERWATER) &&
                           (!target || !Bot_MotsCarboniteImmune(target))) {
                    score=28.0f;
                } else {
                    score=-15.0f;
                }
                break;
        }
        if (w==JKBM_CONC || w==JKBM_RAIL || w==JKBM_SEEKER) {
            if (target) {
                BotGunShot shot=Bot_MotsChooseGunShot(self,target,w);
                int safe=(shot.blast>=0.0f) && (shot.beam!=NULL || Bot_GunSafe(self,target,&shot,0.02f));
                if (!safe) {
                    /* Never hold an unfireable explosive in LOS when a working blaster/saber is owned! */
                    if (hasNonExplosive && sithCollision_HasLOS(self,target,0)) continue;
                    int splashSelf=(shot.blast<0.0f) ||
                        (shot.blast>0.0f && Bot_Distance(self->position,shot.aim)<=shot.blast+0.18f) ||
                        Bot_ProtectedNear(self,shot.aim,Bot_Max(shot.blast,0.65f));
                    int keep=BT_ON(HEAVY_HOLD) &&
                        ((!splashSelf && (!sithCollision_HasLOS(self,target,0) || w==current)) ||
                         (!hasNonExplosive && distance>0.35f));
                    if (!keep) continue;
                    if (splashSelf) score=35.0f;
                }
            }
        }
        if (w==current && w!=JKBM_BRYAR && w!=JKBM_FISTS && w!=JKBM_SABER) score+=11.0f;
        else if (w==current && w!=JKBM_FISTS) score+=4.0f;
        if (score>best) { best=score; chosen=w; }
    }

    if (chosen && chosen!=current && bot.now>=bot.nextSelect) {
        if (Bot_RequestWeaponSelect(self,chosen))
            bot.nextSelect=bot.now+1.05f;
    }
    return current;
}

static int Bot_MotsFireWeapon(SithThing *self, SithThing *target, int weapon,
                              const BotGunShot *shot, flex_t error, flex_t distance)
{
    if (!Main_bMotsCompat) return 0;
    /* 1. Frozen target shatter: carbonite sets SITH_TF_MAGSEALED (0x04), so
          NEVER fire 0x400 blasters at a frozen statue (they bounce for 0 damage
          and can ricochet back into the shooter!). With Carbonite Gun within
          <= 0.28u, tap mode 1 rifle-butt (+bigpunch, 0 ammo) for 10 * HP shatter. */
    if (target && Bot_MotsTargetFrozen(target)) {
        if (weapon==JKBM_CARBONITE) {
            if (distance<=0.28f && error<18.0f) {
                if (!bot.previous[INPUT_FUNC_FIRE1] && !bot.previous[INPUT_FUNC_FIRE2])
                    bot.keys[INPUT_FUNC_FIRE2]=1;
            }
            return 1;
        }
        if (Bot_MotsIsMagsealDeflectedWeapon(weapon)) {
            mots.blastechCharging=0;
            mots.crossbowCharging=0;
            return 1;
        }
    }

    /* 2. Carbonite Gun (140): primary continuous freeze spray inside <= 1.45 JKU! */
    if (weapon==JKBM_CARBONITE) {
        if (!target || Bot_MotsCarboniteImmune(target) ||
            sithInventory_GetInventory(self,JKBM_CARBPELLETS)<1.0f ||
            distance>1.48f || error>=18.0f || Bot_ProtectedNear(self,target->position,0.65f))
            return 1;
        if (!bot.previous[INPUT_FUNC_FIRE2])
            bot.keys[INPUT_FUNC_FIRE1]=1;
        return 1;
    }

    /* 3. Scope Rifle (133): near-hitscan vel=36, 100/200 dmg. NEVER press FIRE2 (mode 1)!
          Fair human sniping: require grounded footing, realistic target scope-settle
          delay (0.58..0.85s), and deliberate shot cadence (1.50..1.95s) so Scout
          plays like a skilled human sniper rather than an instant flick-aimbot. */
    if (weapon==JKBM_SCOPE) {
        if (!Bot_MotsHasWeapon(self,JKBM_SCOPE) || !target) return 1;
        int tSlot=Bot_PlayerSlot(target);
        int newLock=(tSlot!=mots.scopeTargetSlot || target->guid!=mots.scopeTargetGuid ||
                     bot.now-mots.scopeLastLosAt>0.35f || mots.scopeAcquireAt<=0.0f);
        mots.scopeLastLosAt=bot.now;
        if (newLock) {
            mots.scopeTargetSlot=tSlot;
            mots.scopeTargetGuid=target->guid;
            flex_t tSpeed=Bot_Horizontal(target->physicsParams.vel);
            flex_t settle=0.58f+Bot_Unit()*0.16f+((tSpeed>0.65f || !target->attach_flags) ? 0.22f : 0.0f);
            mots.scopeAcquireAt=bot.now+settle;
        }
        if (!self->attach_flags) return 1; /* No mid-air jump-sniping! */
        if (bot.now<mots.scopeCooldownUntil || bot.now<mots.scopeAcquireAt) return 1;
        if (Bot_Horizontal(self->physicsParams.vel)>1.15f) return 1;
        flex_t tol=distance>6.0f ? 2.4f : 3.8f;
        if (error<tol && Bot_SafeLine(self,target,shot->aim,0.01f,0.015f)) {
            bot.keys[INPUT_FUNC_FIRE2]=0;
            if (!bot.previous[INPUT_FUNC_FIRE2]) {
                bot.keys[INPUT_FUNC_FIRE1]=1;
                mots.scopeCooldownUntil=bot.now+1.50f+Bot_Unit()*0.45f;
                mots.scopeAcquireAt=0.0f;
                mots.scopeJitterUntil=0.0f;
            }
        }
        return 1;
    }

    /* 4. BlasTech DL-44 (132): hold FIRE2 (0.78s..1.25s) to charge multi-bolt volley
          at >= 1.65u, and fire rapid FIRE1 blaster bolts continuously inside < 1.65u! */
    if (weapon==JKBM_BLASTECH) {
        if (!Bot_MotsHasWeapon(self,JKBM_BLASTECH)) { mots.blastechCharging=0; return 1; }
        flex_t energy=sithInventory_GetInventory(self,JKBM_ENERGY);
        if (distance>=1.65f && distance<=5.2f && energy>=3.0f) {
            if (!mots.blastechCharging) {
                mots.blastechCharging=1;
                mots.blastechStart=bot.now;
                mots.blastechReleaseAt=bot.now+(distance>=3.1f && energy>=4.0f ? 1.10f : 0.78f);
            }
            flex_t held=bot.now-mots.blastechStart;
            int canRelease=(bot.now>=mots.blastechReleaseAt && error<5.5f &&
                            Bot_SafeLine(self,target,shot->aim,0.04f,0.015f)) || held>=1.35f;
            if (!canRelease) {
                if (!bot.previous[INPUT_FUNC_FIRE1]) bot.keys[INPUT_FUNC_FIRE2]=1;
            } else {
                bot.keys[INPUT_FUNC_FIRE2]=0;
                mots.blastechCharging=0;
            }
            return 1;
        }
        mots.blastechCharging=0;
        if (error<6.5f && Bot_SafeLine(self,target,shot->aim,0.04f,0.015f) &&
            !bot.previous[INPUT_FUNC_FIRE2])
            bot.keys[INPUT_FUNC_FIRE1]=1;
        return 1;
    }
    mots.blastechCharging=0;

    /* 5. MotS Crossbow (135): hold FIRE1 0.65s for 140-dmg 3-bolt spread at 1.85..3.8u
          when power >= 4 & BowSafe; inside < 1.85u fire immediate FIRE2 bolts! */
    if (weapon==JKBM_CROSSBOW) {
        if (!Bot_MotsHasWeapon(self,JKBM_CROSSBOW) || !Bot_BowSafe(self,target,shot->aim)) {
            mots.crossbowCharging=0;
            return 1;
        }
        if (distance>=1.85f && distance<=3.8f && sithInventory_GetInventory(self,JKBM_POWER)>=4.0f) {
            if (!mots.crossbowCharging) {
                mots.crossbowCharging=1;
                mots.crossbowStart=bot.now;
                mots.crossbowReleaseAt=bot.now+0.65f;
            }
            if (bot.now<mots.crossbowReleaseAt || (error>=6.0f && bot.now<mots.crossbowStart+0.90f)) {
                if (!bot.previous[INPUT_FUNC_FIRE2]) bot.keys[INPUT_FUNC_FIRE1]=1;
            } else {
                bot.keys[INPUT_FUNC_FIRE1]=0;
                mots.crossbowCharging=0;
            }
            return 1;
        }
        mots.crossbowCharging=0;
        if (error<6.0f && !bot.previous[INPUT_FUNC_FIRE1])
            bot.keys[INPUT_FUNC_FIRE2]=1;
        return 1;
    }
    mots.crossbowCharging=0;

    /* 6. E-Web Turret (130): mode 0 quad burst (400 dmg) inside 2.1u, mode 1 rapid
          stream (1000 DPS, 0 spread) at >= 2.1u! */
    if (weapon==JKBM_EWEB) {
        if (!Bot_MotsHasWeapon(self,JKBM_EWEB) || error>=6.5f ||
            !Bot_SafeLine(self,target,shot->aim,0.03f,0.02f)) return 1;
        int alt=(distance>=2.1f || sithInventory_GetInventory(self,JKBM_EWEBROUNDS)<4.0f);
        if (!bot.previous[alt ? INPUT_FUNC_FIRE1 : INPUT_FUNC_FIRE2])
            bot.keys[alt ? INPUT_FUNC_FIRE2 : INPUT_FUNC_FIRE1]=1;
        return 1;
    }

    return 0; /* Delegate Saber (131), Fists (121), ST Rifle (123), Repeater (126), Rail (127/137), Conc (129) to Bot_FireGunShot. */
}

/* ------------------------------------------------------------------------- */
/* Flash Bomb (134) & Manual Sequencer (138) Tactical Ordnance               */
/* ------------------------------------------------------------------------- */

static void Bot_MotsRecordRemoteMine(rdVector3 pos)
{
    if (mots.numRemoteMines<BOT_MOTS_MAX_REMOTE_MINES) {
        mots.remoteMines[mots.numRemoteMines++]=pos;
    } else {
        memmove(&mots.remoteMines[0],&mots.remoteMines[1],
                (BOT_MOTS_MAX_REMOTE_MINES-1)*sizeof(rdVector3));
        mots.remoteMines[BOT_MOTS_MAX_REMOTE_MINES-1]=pos;
    }
}

/* Scan world +seqchrg3 (owned by self) and tracked remote mine positions:
   return 1 iff >=1 enemy is within <= 0.60 JKU AND self is > 0.75 JKU from
   every active remote charge (and no protected teammate is within <= 0.65 JKU). */
static int Bot_MotsShouldDetonateRemote(SithThing *self)
{
    int enemyTrig=0, anyMine=0;
    if (bot.world && bot.world->aThings) {
        SithThing *tpl3=sithTemplate_GetTemplate("+seqchrg3");
        int count=Bot_ThingCount();
        for (int i=0;i<count;i++) {
            const SithThing *t=&bot.world->aThings[i];
            if (t->type!=SITH_THING_WEAPON || (t->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED|SITH_TF_DEAD)))
                continue;
            int isMine=(tpl3 && t->pTemplate==tpl3);
#ifdef SITH_DEBUG_STRUCT_NAMES
            if (!isMine && jkBotMots_NameEq(t->aName,"+seqchrg3")) isMine=1;
#endif
            if (!isMine || (t->pParent && t->pParent!=self)) continue;
            anyMine=1;
            if (Bot_Distance(self->position,t->position)<=0.75f) return 0;
            if (Bot_ProtectedNear(self,t->position,0.65f)) return 0;
            for (unsigned p=0;p<jkPlayer_maxPlayers && p<JKPLAYER_NUM_INFOS;p++) {
                if (!Bot_EnemyBase(self,(int)p)) continue;
                SithThing *et=jkPlayer_playerInfos[p].pLocalPlayer;
                if (et && Bot_Distance(et->position,t->position)<=0.60f) enemyTrig=1;
            }
        }
    }
    for (int m=0;m<mots.numRemoteMines;m++) {
        anyMine=1;
        if (Bot_Distance(self->position,mots.remoteMines[m])<=0.75f) return 0;
        if (Bot_ProtectedNear(self,mots.remoteMines[m],0.65f)) return 0;
        for (unsigned p=0;p<jkPlayer_maxPlayers && p<JKPLAYER_NUM_INFOS;p++) {
            if (!Bot_EnemyBase(self,(int)p)) continue;
            SithThing *et=jkPlayer_playerInfos[p].pLocalPlayer;
            if (et && Bot_Distance(et->position,mots.remoteMines[m])<=0.60f) enemyTrig=1;
        }
    }
    if (!anyMine) mots.numRemoteMines=0;
    return enemyTrig;
}

static int Bot_MotsDetectIncomingFlash(SithThing *self, rdVector3 *outPos)
{
    if (!Main_bMotsCompat || !bot.world || !bot.world->aThings) return 0;
    SithThing *fb1=sithTemplate_GetTemplate("+flashbomb1");
    SithThing *fb2=sithTemplate_GetTemplate("+flashbomb2");
    int count=Bot_ThingCount();
    for (int i=0;i<count;i++) {
        SithThing *t=&bot.world->aThings[i];
        if (t->type!=SITH_THING_WEAPON || (t->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED|SITH_TF_DEAD)))
            continue;
        int isFlash=(fb1 && t->pTemplate==fb1) || (fb2 && t->pTemplate==fb2);
#ifdef SITH_DEBUG_STRUCT_NAMES
        if (!isFlash && (jkBotMots_NameEq(t->aName,"+flashbomb2") || jkBotMots_NameEq(t->aName,"+flashbomb1")))
            isFlash=1;
#endif
        if (!isFlash && t->renderData.model3 && jkBotMots_NameEq(t->renderData.model3->filename,"flsh.3do"))
            isFlash=1;
        if (!isFlash) continue;
        if (Bot_Distance(self->position,t->position)<=3.1f && sithCollision_HasLOS(self,t,0)) {
            if (outPos) *outPos=t->position;
            return 1;
        }
    }
    return 0;
}

static int Bot_MotsOrdnanceTick(SithThing *self, SithThing *target)
{
    if (!Main_bMotsCompat || bot.sabersOnly || !self || !self->sector ||
        (self->sector->flags&SITH_SECTOR_UNDERWATER)) return 0;
    int current=sithInventory_GetCurrentWeapon(self);
    int pers=Bot_MotsSelfPersonality(self);

    /* 1. Incoming +flashbomb2 defense: non-Scout Jedi with Seeing may pop Seeing (23)
          with backoff; Scout (and everyone else) turns head >60 deg away (dot < 0.55)! */
    rdVector3 flashPos={0,0,0};
    if (!sithInventory_IsInventoryActivated(self,SITHBIN_F_SEEING) &&
        Bot_MotsDetectIncomingFlash(self,&flashPos)) {
        if (pers!=JKBM_PERS_SCOUT && bot.now>=mots.nextSeeingAt &&
            Bot_RequestForce(self,SITHBIN_F_SEEING,0.08f,-1)) {
            mots.nextSeeingAt=bot.now+8.5f;
        } else {
            rdVector3 away=Bot_Sub(self->position,flashPos);
            if (Bot_Horizontal(away)>0.05f) {
                rdVector3 look={self->position.x+away.x*2.0f,self->position.y+away.y*2.0f,self->position.z};
                Bot_Aim(self,look,1);
                mots.flashLookAwayUntil=bot.now+0.25f;
                return 1;
            }
        }
    }

    /* 2. Manual Sequencer (138) remote detonation when enemy enters <= 0.60 JKU! */
    if (mots.manseqDetonate) {
        if (current!=JKBM_MANSEQ) {
            if (bot.now-mots.manseqAt>1.1f || !Bot_MotsShouldDetonateRemote(self)) {
                mots.manseqDetonate=0;
            } else {
                Bot_RequestWeaponSelect(self,JKBM_MANSEQ);
                return 1;
            }
        } else {
            if (Bot_MotsShouldDetonateRemote(self) && !bot.previous[INPUT_FUNC_FIRE1]) {
                bot.keys[INPUT_FUNC_FIRE2]=1;
                mots.numRemoteMines=0;
            }
            mots.manseqDetonate=0;
            if (mots.manseqReturnWep>0 && mots.manseqReturnWep!=JKBM_MANSEQ)
                Bot_RequestWeaponSelect(self,mots.manseqReturnWep);
            return 1;
        }
    } else if (sithInventory_IsInventoryAvailable(self,JKBM_MANSEQ) &&
               sithInventory_GetInventory(self,JKBM_MANSEQ)>0 &&
               Bot_MotsShouldDetonateRemote(self)) {
        mots.manseqDetonate=1;
        mots.manseqAt=bot.now;
        mots.manseqReturnWep=current;
        if (current==JKBM_MANSEQ) {
            if (!bot.previous[INPUT_FUNC_FIRE1]) bot.keys[INPUT_FUNC_FIRE2]=1;
            mots.numRemoteMines=0;
            mots.manseqDetonate=0;
        } else {
            Bot_RequestWeaponSelect(self,JKBM_MANSEQ);
        }
        return 1;
    }

    /* 3. Manual Sequencer (138) remote trap planting (mode 0) on KTFY pedestal,
          chokes, high-value pickups, or behind KTFY Fool while retreating! */
    if (mots.manseqPhase) {
        if (target && sithCollision_HasLOS(self,target,0) && Bot_Distance(self->position,target->position)<2.2f) {
            mots.manseqPhase=0;
            if (mots.manseqReturnWep>0) Bot_RequestWeaponSelect(self,mots.manseqReturnWep);
            return 0;
        }
        if (current!=JKBM_MANSEQ) {
            if (bot.now-mots.manseqAt>1.2f) { mots.manseqPhase=0; return 0; }
            Bot_RequestWeaponSelect(self,JKBM_MANSEQ);
            return 1;
        }
        if (bot.now-mots.manseqAt>=0.38f && !bot.previous[INPUT_FUNC_FIRE2]) {
            bot.keys[INPUT_FUNC_FIRE1]=1;
            Bot_MotsRecordRemoteMine(self->position);
            mots.manseqPhase=0;
            mots.nextManseqAt=bot.now+(pers==JKBM_PERS_SCOUT ? 4.5f : 7.5f);
            if (mots.manseqReturnWep>0 && mots.manseqReturnWep!=JKBM_MANSEQ)
                Bot_RequestWeaponSelect(self,mots.manseqReturnWep);
        }
        return 1;
    }
    if (!target && bot.now>=mots.nextManseqAt && mots.numRemoteMines<8 &&
        sithInventory_IsInventoryAvailable(self,JKBM_MANSEQ) &&
        sithInventory_GetInventory(self,JKBM_MANSEQ)>0 &&
        sithInventory_GetInventory(self,JKBM_SEQCHARGE)>=1 &&
        (self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) &&
        !Bot_OrdnanceBusy(self)) {
        int wantTrap=0;
        if (nav.ktfy && nav.ktfyHomeSector &&
            Bot_Distance(self->position,nav.ktfyHomePos)<=0.75f) wantTrap=1;
        else if (nav.ktfy && Bot_MotsKtfyCarrier()==self && Bot_ChokeMineSpot(self)) wantTrap=1;
        else if (pers==JKBM_PERS_SCOUT && Bot_ChokeMineSpot(self)) wantTrap=1;
        if (wantTrap) {
            int tooClose=0;
            for (int m=0;m<mots.numRemoteMines;m++)
                if (Bot_Distance(self->position,mots.remoteMines[m])<0.85f) tooClose=1;
            if (!tooClose) {
                mots.manseqPhase=1;
                mots.manseqAt=bot.now;
                mots.manseqReturnWep=current;
                Bot_RequestWeaponSelect(self,JKBM_MANSEQ);
                return 1;
            }
        }
    }

    /* 4. Flash Bomb (134) throw at LOS un-Seeing enemies within 1.0..2.8 JKU! */
    if (mots.flashPhase) {
        if (!target || !sithCollision_HasLOS(self,target,0) || bot.now-mots.flashAt>1.3f) {
            mots.flashPhase=0;
            if (mots.flashReturnWep>0) Bot_RequestWeaponSelect(self,mots.flashReturnWep);
            return 0;
        }
        if (current!=JKBM_FLASH) {
            Bot_RequestWeaponSelect(self,JKBM_FLASH);
            return 1;
        }
        flex_t err=Bot_Aim(self,target->position,1);
        if (bot.now-mots.flashAt>=0.32f && err<9.0f) {
            bot.keys[INPUT_FUNC_FIRE1]=1;
            mots.flashPhase=0;
            mots.nextFlashAt=bot.now+(pers==JKBM_PERS_BOUNTY ? 4.5f : 7.0f);
            int nextWep=(pers==JKBM_PERS_BOUNTY && Bot_MotsHasWeapon(self,JKBM_CARBONITE)) ?
                JKBM_CARBONITE : mots.flashReturnWep;
            if (nextWep>0 && nextWep!=JKBM_FLASH)
                Bot_RequestWeaponSelect(self,nextWep);
        }
        return 1;
    }
    if (target && bot.now>=mots.nextFlashAt && Bot_MotsHasWeapon(self,JKBM_FLASH) &&
        !Bot_EnemyBlindImmune(target) && !Bot_MotsTargetFrozen(target) &&
        sithCollision_HasLOS(self,target,0)) {
        flex_t dist=Bot_Distance(self->position,target->position);
        int selfSafe=sithInventory_IsInventoryActivated(self,SITHBIN_F_SEEING) || dist>=1.35f;
        if (dist>=1.0f && dist<=2.8f && selfSafe && !Bot_ProtectedNear(self,target->position,2.8f)) {
            mots.flashPhase=1;
            mots.flashAt=bot.now;
            mots.flashReturnWep=current;
            Bot_RequestWeaponSelect(self,JKBM_FLASH);
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* MotS Neutral Force Combat & Specialist Movement Adjustments               */
/* ------------------------------------------------------------------------- */

static flex_t Bot_MotsRayClearDistance(SithThing *self, rdVector3 dir, flex_t maxDist, flex_t radius)
{
    if (!self || !self->sector) return 0.0f;
    flex_t len=Bot_Len(dir);
    if (len<0.001f) return 0.0f;
    dir.x/=len; dir.y/=len; dir.z/=len;
    rdVector3 endPt={self->position.x+dir.x*maxDist,
                     self->position.y+dir.y*maxDist,
                     self->position.z+dir.z*maxDist};
    if (Bot_Clear(self,self->sector,self->position,endPt,radius,1)) return maxDist;
    flex_t lo=0.0f, hi=maxDist;
    for (int i=0;i<6;i++) {
        flex_t mid=0.5f*(lo+hi);
        rdVector3 mp={self->position.x+dir.x*mid,
                      self->position.y+dir.y*mid,
                      self->position.z+dir.z*mid};
        if (Bot_Clear(self,self->sector,self->position,mp,radius,1)) lo=mid;
        else hi=mid;
    }
    return lo;
}

static int Bot_MotsDestructionSafe(SithThing *self, SithThing *target, flex_t aimError)
{
    if (!self || !self->sector || !target) return 0;
    int rank=(int)sithInventory_GetInventory(self,SITHBIN_F_DESTRUCTION);
    if (rank<1) return 0;
    int grounded=(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE))!=0;
    int jumping=(nav.runPhase>0 || nav.runHeld || nav.forceJumpPending ||
                 nav.jumpUntil>bot.now || nav.combatJumpUntil>bot.now ||
                 bot.keys[INPUT_FUNC_JUMP]);
    flex_t dist=Bot_Distance(self->position,target->position);
    flex_t blast=jkBotMots_DestructionBlastRange(rank);
    flex_t pitch=self->actorParams.headPYR.x/BOT_DEG;
    flex_t cp=cosf(pitch), sp=sinf(pitch);
    rdVector3 vFwd={self->orient.lvec.x*cp+self->orient.uvec.x*sp,
                    self->orient.lvec.y*cp+self->orient.uvec.y*sp,
                    self->orient.lvec.z*cp+self->orient.uvec.z*sp};
    rdVector3 vRight=self->orient.rvec;
    rdVector3 vUp={-self->orient.lvec.x*sp+self->orient.uvec.x*cp,
                   -self->orient.lvec.y*sp+self->orient.uvec.y*cp,
                   -self->orient.lvec.z*sp+self->orient.uvec.z*cp};
    rdVector3 toT=Bot_Sub(target->position,self->position);
    flex_t fwdLook=Bot_MotsRayClearDistance(self,vFwd,3.50f,0.09f);
    flex_t fwdLine=Bot_MotsRayClearDistance(self,toT,Bot_Max(dist,3.30f),0.09f);
    flex_t forwardClear=Bot_Min(fwdLook,fwdLine);
    /* Probe +-10 deg autoAimFOV cone around vFwd so walls/doorframes/railings
       within 2.30 JKU can never snag force_destruction.cog's FireProjectile! */
    const flex_t s10=0.173648f, c10=0.984808f;
    rdVector3 coneDirs[4]={
        {vFwd.x*c10+vRight.x*s10,vFwd.y*c10+vRight.y*s10,vFwd.z*c10+vRight.z*s10},
        {vFwd.x*c10-vRight.x*s10,vFwd.y*c10-vRight.y*s10,vFwd.z*c10-vRight.z*s10},
        {vFwd.x*c10+vUp.x*s10,vFwd.y*c10+vUp.y*s10,vFwd.z*c10+vUp.z*s10},
        {vFwd.x*c10-vUp.x*s10,vFwd.y*c10-vUp.y*s10,vFwd.z*c10-vUp.z*s10}
    };
    flex_t coneMin=fwdLook;
    for (int i=0;i<4;i++) {
        flex_t cd=Bot_MotsRayClearDistance(self,coneDirs[i],2.50f,0.08f);
        if (cd<coneMin) coneMin=cd;
    }
    int splashOk=Bot_SafeShot(self,target,target->position,blast+0.35f,0.06f) &&
                 Bot_SplashPointSafe(self,target->position,blast+0.30f,0.08f,dist/7.0f,0.0f);
    return jkBotMots_DestructionAllowed(rank,self->actorParams.health,grounded,jumping,
                                        dist,aimError,forwardClear,coneMin,splashOk);
}

static int Bot_MotsChainLightningSafe(SithThing *self, SithThing *target)
{
    if (!target || !Bot_HostileForceSafe(self,target,JKBM_F_CHAINLIGHT)) return 0;
    int teamFfOn=(sithNet_MultiModeFlags&MULTIMODEFLAG_TEAMS) && !(sithNet_MultiModeFlags&0x2);
    if (!teamFfOn) return 1;
    /* Chain Lightning arcs up to 1.25 JKU across 179 deg from target: guard allies! */
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        if (!Bot_ProtectedPlayer(self,(int)i)) continue;
        SithThing *ally=jkPlayer_playerInfos[i].pLocalPlayer;
        if (ally && Bot_Distance(ally->position,target->position)<=1.30f) return 0;
    }
    return 1;
}

static int Bot_MotsForceCombat(SithThing *self, SithThing *target, flex_t aimError)
{
    if (!Main_bMotsCompat || !bot.forceEnabled) return 0;
    /* Never keep Far Sight (35) active — leaves body 100% stationary & defenseless! */
    if (sithInventory_IsInventoryActivated(self,JKBM_F_FARSIGHT)) {
        if (self->actorParams.pPlayer && self->actorParams.pPlayer->curPower==JKBM_F_FARSIGHT)
            bot.keys[INPUT_FUNC_NEXTSKILL]=!bot.previous[INPUT_FUNC_NEXTSKILL];
        return 1;
    }
    if (Bot_MotsInForceBubble(self)) return 0;

    int pers=Bot_MotsSelfPersonality(self);
    flex_t hp=self->actorParams.health;
    flex_t mana=sithInventory_GetInventory(self,SITHBIN_FORCEMANA);
    int surge=(sithInventory_GetInventory(self,SITHBIN_S_DARK)==1);

    /* 1. Reactive-only Seeing (23) — NEVER on Scout (personality == 3), NEVER passive!
          Only cast when non-Scout is blinded (SITH_AF_BLIND) or a live enemy within
          4.5 JKU has JKFLAG_PERSUASION (0x20) cloak active, with an 8.5s backoff! */
    if (pers!=JKBM_PERS_SCOUT && !sithInventory_IsInventoryActivated(self,SITHBIN_F_SEEING) &&
        bot.now>=mots.nextSeeingAt && (surge || mana>=80.0f)) {
        int needSeeing=(self->actorParams.flags&SITH_AF_BLIND)!=0;
        if (!needSeeing) {
            for (unsigned p=0;p<jkPlayer_maxPlayers && p<JKPLAYER_NUM_INFOS;p++) {
                if (!Bot_EnemyBase(self,(int)p)) continue;
                SithThing *et=jkPlayer_playerInfos[p].pLocalPlayer;
                if (et && (et->jkFlags&JKFLAG_PERSUASION) &&
                    Bot_Distance(self->position,et->position)<=4.5f) {
                    needSeeing=1;
                    break;
                }
            }
        }
        if (needSeeing && Bot_RequestForce(self,SITHBIN_F_SEEING,0.08f,-1)) {
            mots.nextSeeingAt=bot.now+8.5f;
            return 1;
        }
    }

    /* 2. Low-HP Projection (36) decoy or proactive Scout Persuasion (26) stealth cloak! */
    if (hp<45.0f && (self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) &&
        !(self->physicsParams.flags&SITH_PF_CROUCHING) &&
        !(self->sector->flags&SITH_SECTOR_UNDERWATER) && bot.now>=mots.nextProjectAt &&
        Bot_RequestForce(self,JKBM_F_PROJECT,0.08f,-1)) {
        mots.nextProjectAt=bot.now+12.0f;
        return 1;
    }
    if (pers==JKBM_PERS_SCOUT && !sithInventory_IsInventoryActivated(self,SITHBIN_F_PERSUASION) &&
        bot.now>=mots.nextPersuasionAt && (surge || mana>=270.0f) &&
        (!target || Bot_Distance(self->position,target->position)>=1.35f || !sithCollision_HasLOS(self,target,0)) &&
        Bot_RequestForce(self,SITHBIN_F_PERSUASION,0.08f,-1)) {
        mots.nextPersuasionAt=bot.now+10.0f;
        return 1;
    }

    if (!target) return 0;
    int tSlot=Bot_PlayerSlot(target);
    if (tSlot<0 || !sithCollision_HasLOS(self,target,0)) return 0;
    flex_t dist=Bot_Distance(self->position,target->position);
    int targetInBubble=Bot_MotsInForceBubble(target);
    int targetAbsorb=Bot_EnemyAbsorbing(target);
    int enemyWep=target->playerInfo ? Bot_WeaponFromModel(target->playerInfo->rd_thing.model3) : -1;

    /* 3. Clickable Protection (29) & Absorb (28) on engagement entry in MotS! */
    if ((bot.grippedUntil>bot.now || (dist<4.2f && (surge || mana>=305.0f))) &&
        !sithInventory_IsInventoryActivated(self,SITHBIN_F_PROTECTION) &&
        Bot_RequestForce(self,SITHBIN_F_PROTECTION,0.08f,-1))
        return 1;
    int targetPers=Bot_MotsPeerPersonality(target);
    if ((bot.forceThreatUntil>bot.now || ((targetPers==JKBM_PERS_JEDI || targetPers==JKBM_PERS_BOUNTY) && dist<3.5f)) &&
        !sithInventory_IsInventoryActivated(self,SITHBIN_F_ABSORB) &&
        (surge || mana>=220.0f) &&
        Bot_RequestForce(self,SITHBIN_F_ABSORB,0.08f,-1))
        return 1;

    /* 4. Saber Throw (37): instant projectile (80 + 60 splash) at 0.78..2.85 JKU
          when holding 131 Lightsaber and bin 89 (drawingsaber) == 0. Never throw
          inside <0.78 JKU against a closing opponent (drops 0x2000 saber guard!). */
    if (dist>=0.78f && dist<=2.85f && aimError<8.0f &&
        !(enemyWep==JKBM_SABER && dist<0.95f) &&
        sithInventory_GetCurrentWeapon(self)==JKBM_SABER &&
        sithInventory_GetInventory(self,JKBM_DRAWINGSABER)<=0.0f &&
        Bot_SafeShot(self,target,target->position,0.35f,0.05f) &&
        Bot_RequestForce(self,JKBM_F_SABERTHROW,0.08f,tSlot)) {
        mots.saberThrownUntil=bot.now+5.1f;
        return 1;
    }

    /* 5. Destruction (33) AoE splash (20 energy + 60 Force in 2.0 JKU) vs non-Absorb!
          Strictly gated by >= 3.2 JKU forward ray clearance, 2.30 JKU autoAim cone
          clearance, grounded footing, health >= 65, and SplashPointSafe! */
    if (!targetAbsorb && (surge || mana>=220.0f) &&
        Bot_MotsDestructionSafe(self,target,aimError) &&
        Bot_RequestForce(self,SITHBIN_F_DESTRUCTION,0.08f,tSlot))
        return 1;

    /* 6. Chain Lightning (39): evaluate BEFORE Push so we burst 25..55 raw
          shield-piercing HP inside <= 1.25 JKU instead of shoving wounded foes
          out of range around corners! */
    if (!targetInBubble && !targetAbsorb && bot.now>=mots.nextChainAt &&
        dist<=1.23f && aimError<12.0f && Bot_MotsChainLightningSafe(self,target) &&
        Bot_RequestForce(self,JKBM_F_CHAINLIGHT,0.40f,tSlot)) {
        mots.nextChainAt=bot.now+JKBM_CD_CHAIN_COMBAT;
        return 1;
    }

    /* 7. Force Push (38): 0.40s hold-to-target -> release!
          In gun modes, reserve Push strictly for ledge ringouts, point-blank
          Carbonite/explosive emergencies, Bounty Hunter spacing, or low-HP
          anti-saber defense (never shove wounded gun targets to safety!). */
    int pushRank=(int)sithInventory_GetInventory(self,JKBM_F_PUSH);
    if (pushRank>=1 && !targetInBubble && !targetAbsorb &&
        dist<=jkBotMots_ForceRange(JKBM_F_PUSH,pushRank)-0.05f && aimError<13.0f) {
        rdVector3 pushDir=Bot_Sub(target->position,self->position);
        flex_t ph=Bot_Horizontal(pushDir);
        int ringout=0;
        if (ph>0.05f) {
            rdVector3 unit={pushDir.x/ph,pushDir.y/ph,0.0f};
            ringout=Bot_NearLethalDropDir(target,target->position,target->sector,unit,0.80f);
        }
        int curWep=sithInventory_GetCurrentWeapon(self);
        int pbEmergency=(enemyWep==JKBM_CARBONITE || Bot_IsExplosiveWeapon(enemyWep) ||
                         enemyWep==JKBM_THERMAL) && dist<=1.30f;
        int antiSaber=(enemyWep==JKBM_SABER && dist<=0.78f && curWep!=JKBM_SABER &&
                       curWep!=JKBM_CARBONITE && (bot.sabersOnly || hp<60.0f));
        int sabersSpacing=(bot.sabersOnly && dist>=0.90f && dist<=1.55f && hp<45.0f);
        int bhPin=(pers==JKBM_PERS_BOUNTY && dist<=1.25f && curWep!=JKBM_CARBONITE &&
                   target->actorParams.health>45.0f);
        if ((ringout || pbEmergency || antiSaber || sabersSpacing || bhPin) &&
            jkBotMots_PushCooldownOk(bot.now,mots.nextPushAt,mots.nextEmergPushAt,
                                     ringout,pbEmergency) &&
            Bot_RequestForce(self,JKBM_F_PUSH,0.40f,tSlot)) {
            mots.nextPushAt=bot.now+JKBM_CD_PUSH_COMBAT;
            mots.nextEmergPushAt=bot.now+JKBM_CD_PUSH_EMERGENCY;
            return 1;
        }
    }

    return 0;
}
