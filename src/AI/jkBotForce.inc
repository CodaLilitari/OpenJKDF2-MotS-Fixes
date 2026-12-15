/* Copyright (c) 2026 Coda Lilitari. SPDX-License-Identifier: MIT
   Use ordinary inventory hotkeys: stock COGs own eligibility, cost and effects. */
static int Bot_PowerKey(int bin)
{
    int count=(SITHINVENTORY_NUM_POWERKEYBINDS-1);
#if defined(JKBOT_MOTS_ACTIVE) && defined(SITHINVENTORY_POWERKEYBIND_COUNT_JK)
    if (!Main_bMotsCompat
#ifdef JKBOT_SBX_ACTIVE
        && !Bot_SbxActive()
#endif
        && count>SITHINVENTORY_POWERKEYBIND_COUNT_JK)
        count=SITHINVENTORY_POWERKEYBIND_COUNT_JK;
#endif
    for (int i=0;i<count;i++)
        if (sithInventory_GetPowerKeybind(i)==bin) return INPUT_FUNC_ACTIVATE0+i;
    return -1;
}
static flex_t Bot_ForceCost(SithThing *self, int bin)
{
    static const int costs[]={20,20,30,20,200,250,100,200,300,30,50,40,200,300};
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat && bin>=SITHBIN_F_FARSIGHT && bin<=SITHBIN_F_CHAINLIGHT)
        return jkBotMots_ForceCost(bin,(int)sithInventory_GetInventory(self,bin));
#endif
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) {
        int jRank=(int)sithInventory_GetInventory(self,SITHBIN_JEDI_RANK);
        if (jRank<=0) jRank=(int)sithInventory_GetInventory(self,SITHBIN_F_JUMP);
        if (bin==JKBSBX_F_SABERTHROW) return jkBotSbx_SaberThrowCost(jRank);
        if (bin==JKBSBX_F_PUSH) return jkBotSbx_PushCost(jRank);
        if (bin==SITHBIN_F_DESTRUCTION) return 250.0f;
        /* SBX toggleable mana drains (22, 23, 26, 28, 34): enforce healthy ON floors
           above our Bot_SbxForceCombat OFF thresholds to eliminate toggle-spam & mana starvation! */
        if (bin==SITHBIN_F_ABSORB) return bot.now<bot.grippedUntil ? 35.0f : 110.0f;
        if (bin==SITHBIN_F_SEEING) return 100.0f;
        if (bin==SITHBIN_F_PERSUASION) return 110.0f;
        if (bin==SITHBIN_F_DEADLYSIGHT) return 200.0f;
        if (bin==SITHBIN_F_SPEED) return (bot.targetSlot>=0) ? 45.0f : 60.0f;
    }
#endif
    if (bin<SITHBIN_F_JUMP || bin>SITHBIN_F_DEADLYSIGHT) return 0;
    /* Nominal cost. Protection omits the minimum-mana check on activation. */
    if (bin==SITHBIN_F_LIGHTNING)
        return 45.0f-5.0f*Bot_Clamp(sithInventory_GetInventory(self,bin),1,4);
    return (flex_t)costs[bin-SITHBIN_F_JUMP];
}
/* Read local inventory COG target without changing it. */
static int Bot_ForceVictim(int bin, int *victim)
{
#ifndef COG_CRC32_SYMBOL_NAMES
    SithInventoryType *type=sithInventory_GetType(bin);
    sithCog *cog=type ? type->cog : NULL;
    if (!cog || !cog->pSymbolTable || !cog->pSymbolTable->aSymbols) return 0;
    SithCogSymbolTable *table=cog->pSymbolTable;
    for (uint32_t i=0;i<table->numUsedSymbols && i<table->tableSize;i++) {
        SithCogSymbol *sym=&table->aSymbols[i];
        if (sym->pName && Bot_NameEquals(sym->pName,"victim")) {
            /* OpenJKDF2's COG_OPCODE_NEG (used for `victim = -1;`) stores
               SITHCOG_VALUE_FLOAT (-1.0f), while FirstThingInView stores
               COG_TYPE_INT. Match sithCogExec_PopInt and accept both! */
            if (sym->val.type==COG_TYPE_INT) { *victim=(int)sym->val.data[0]; return 1; }
            if (sym->val.type==SITHCOG_VALUE_FLOAT) { *victim=(int)sym->val.dataAsFloat[0]; return 1; }
        }
    }
#else
    (void)bin; (void)victim;
#endif
    return 0;
}
static void Bot_ForceLookAway(SithThing *self)
{
    bot.forceAvoid=1;
    bot.keys[INPUT_FUNC_FIRE1]=bot.keys[INPUT_FUNC_FIRE2]=0;
    bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
    bot.axes[INPUT_FUNC_PITCH]=self->actorParams.headPYR.x<75 ? 0.9f : 0;
    bot.axes[INPUT_FUNC_TURN]=0.5f;
}
static int Bot_HostileForce(int bin);
static int Bot_ForceThrowCheck(SithThing *self, SithThing *target, int *clearCountOut, flex_t *totalMassOut);
/* Absorb could be raised but is not up: the case the Absorb reserve is for. */
static int Bot_AbsorbDown(SithThing *self)
{
    int lightSurge=sithInventory_GetInventory(self,SITHBIN_S_LIGHT)==1;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) lightSurge=0;
#endif
    return sithInventory_IsInventoryAvailable(self,SITHBIN_F_ABSORB) && sithInventory_GetInventory(self,SITHBIN_F_ABSORB)>0 &&
        !sithInventory_IsInventoryActivated(self,SITHBIN_F_ABSORB) &&
        !lightSurge && sithInventory_GetInventory(self,SITHBIN_S_DARK)!=1;
}
static int Bot_EnemyWithin(SithThing *self,flex_t range)
{
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++)
        if (Bot_EnemyAllowed(self,(int)i) &&
            Bot_Distance(self->position,jkPlayer_playerInfos[i].pLocalPlayer->position)<range) return 1;
    return 0;
}
static int Bot_ForceReady(SithThing *self, int bin, flex_t cost)
{
    int victim=-1;
    int maxFp=SITHBIN_F_DEADLYSIGHT;
    int freeSurge=0;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) {
        maxFp=SITHBIN_F_CHAINLIGHT;
        if (bin==SITHBIN_F_THROW || bin==SITHBIN_F_LIGHTNING || bin==SITHBIN_F_FARSIGHT) return 0;
        if (bin==SITHBIN_F_SEEING && !Bot_MotsSeeingAllowed(self)) return 0;
        if (Bot_MotsInForceBubble(self)) return 0;
        if (bin==SITHBIN_F_SABERTHROW &&
            (sithInventory_GetCurrentWeapon(self)!=JKBM_SABER ||
             sithInventory_GetInventory(self,JKBM_DRAWINGSABER)>0)) return 0;
        freeSurge=(sithInventory_GetInventory(self,SITHBIN_S_DARK)==1);
    }
#endif
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) {
        maxFp=JKBSBX_F_PUSH;
        if (jkBotSbx_ForceReplacedBySaberThrow(bin,1,bot.forceEnabled,Bot_SbxHasSaberThrow(self)))
            return 0;
        if (bin==JKBSBX_F_SABERTHROW &&
            (!jkBotSbx_IsSaberWeapon(sithInventory_GetCurrentWeapon(self)) ||
             sithInventory_GetInventory(self,JKBSBX_BIN_DRAWINGSABER)>0))
            return 0;
        freeSurge=0; /* SBX surges refill mana once (no infinite mana) */
    }
#endif
    if ((bin==SITHBIN_F_DEADLYSIGHT && (bot.fistsPeace || (sithNet_MultiModeFlags&MULTIMODEFLAG_TEAMS))) ||
        (bin==SITHBIN_F_THROW && bot.fistsPeace)) return 0;
    if (bin==SITHBIN_F_THROW && !Bot_ForceVictim(bin,&victim)) return 0;
    if (!bot.forceEnabled || !self->actorParams.pPlayer ||
        bin<SITHBIN_F_JUMP || bin>maxFp ||
        ((self->actorParams.flags&SITH_AF_CONTROLSDISABLED) ||
         ((self->actorParams.flags&SITH_AF_BLIND) && Bot_HostileForce(bin))) ||
        !sithInventory_IsInventoryAvailable(self,bin) || sithInventory_GetInventory(self,bin)<=0 ||
        sithInventory_IsInventoryActivated(self,bin) || Bot_PowerKey(bin)<0) return 0;
    /* absorb_reserve: Absorb costs 200 and, at rank four, turns all Force
       damage (Grip, Lightning, Destruction) into mana. While it is down,
       optional casts leave enough mana to raise it. */
    if (BT_ON(ABSORB_RESERVE) && bin!=SITHBIN_F_ABSORB && bin!=SITHBIN_F_PROTECTION &&
        bin!=SITHBIN_F_HEALING && bin!=SITHBIN_F_JUMP && !(bin==SITHBIN_F_SPEED && BT_ON(SPEED_UPKEEP)) &&
        !(bin==SITHBIN_F_BLINDING && bot.now<bot.grippedUntil) &&
#ifdef JKBOT_SBX_ACTIVE
        !(Bot_SbxActive() && (bin==JKBSBX_F_PUSH || bin==SITHBIN_F_SPEED)) &&
#endif
        Bot_AbsorbDown(self))
        cost+=Bot_ForceCost(self,SITHBIN_F_ABSORB);
    int protFree=(bin==SITHBIN_F_PROTECTION);
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) protFree=0;
#endif
    return self->actorParams.pPlayer->aItems[bin].binWait<=sithTime_g_secGameTime &&
        (freeSurge || protFree ||
         sithInventory_GetInventory(self,SITHBIN_FORCEMANA)>=cost);
}
static int Bot_HostileForce(int bin)
{
    return bin==SITHBIN_F_PULL || bin==SITHBIN_F_BLINDING ||
        (bin>=SITHBIN_F_THROW && bin<=SITHBIN_F_DEADLYSIGHT) ||
        (bin>=SITHBIN_F_SABERTHROW && bin<=SITHBIN_F_CHAINLIGHT);
}
static flex_t Bot_ForceRange(SithThing *self, int bin)
{
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat && (bin>=SITHBIN_F_FARSIGHT || bin==SITHBIN_F_PULL ||
        bin==SITHBIN_F_BLINDING || bin==SITHBIN_F_GRIP || bin==SITHBIN_F_DEADLYSIGHT))
        return jkBotMots_ForceRange(bin,(int)sithInventory_GetInventory(self,bin));
#endif
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) {
        if (bin==JKBSBX_F_SABERTHROW)
            return jkBotSbx_SaberThrowMaxRange(sithInventory_GetCurrentWeapon(self));
        if (bin==JKBSBX_F_PUSH) {
            flex_t r=sithInventory_GetInventory(self,JKBSBX_F_PUSH);
            if (r>4.0f) r=4.0f;
            return r>0.0f ? r*0.25f : 1.0f;
        }
    }
#endif
    if (bin==SITHBIN_F_GRIP) return 1.0f;
    if (bin==SITHBIN_F_PULL) return 0.5f+sithInventory_GetInventory(self,bin)*0.5f;
    if (bin==SITHBIN_F_BLINDING) return 1.0f+sithInventory_GetInventory(self,bin);
    if (bin==SITHBIN_F_LIGHTNING) return 1.50f;
    if (bin==SITHBIN_F_THROW) return 4.0f;
    if (bin==SITHBIN_F_DEADLYSIGHT) return 2.0f+sithInventory_GetInventory(self,bin);
    return 20.0f;
}
/* Slot and thing index can both be recycled between the request and release. */
static int Bot_GripIdentityMatches(int slot)
{
    if (slot<0 || slot>=(int)jkPlayer_maxPlayers || slot>=JKPLAYER_NUM_INFOS) return 0;
    SithPlayer *player=&jkPlayer_playerInfos[slot];
    SithThing *thing=player->pLocalPlayer;
    return thing && player->playerNetId==bot.gripTarget.netId && thing->idx==bot.gripTarget.idx &&
        thing->guid==bot.gripTarget.guid && thing->signature==bot.gripTarget.signature;
}
static int Bot_GripMarkerMatches(void)
{
    int victim=-1;
    return Bot_ForceVictim(SITHBIN_F_GRIP,&victim) && victim>=0 && (uint32_t)victim==bot.gripTarget.idx;
}
static int Bot_ActiveCompetitiveGrip(SithThing *self)
{
    return bot.competitiveForce && bot.forceEffectBin==SITHBIN_F_GRIP &&
        sithInventory_IsInventoryActivated(self,SITHBIN_F_GRIP);
}
/* True when enemy has Force Protection active: stock force_protection.cog sets
   SITH_TF_MAGSEALED (0x4), attaches +force_shield, and plays ForceProtect*.wav. */
static int Bot_EnemyProtected(const SithThing *target)
{
    if (!target) return 0;
    if (target->flags&4u) return 1;
    int slot=Bot_PlayerSlot((SithThing *)target);
    BotPeer *peer=slot>=0 ? Bot_Peer(slot) : NULL;
    if (peer && peer->protectUntil>bot.now) return 1;
    if (bot.world && bot.world->aThings) {
        SithThing *shieldTpl=sithTemplate_GetTemplate("+force_shield");
        int count=Bot_ThingCount();
        for (int i=0;i<count;i++) {
            const SithThing *t=&bot.world->aThings[i];
            if ((t->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED)) ||
                !(t->attach_flags&SITH_ATTACH_THING) || t->attachedThing!=target) continue;
            if (shieldTpl && t->pTemplate==shieldTpl) return 1;
        }
    }
    return 0;
}
/* True when enemy is observed to have Force Absorb active (heard ForceAbsorb02.wav,
   attached +force_heal sphere spawned by force_absorb.cog, or absorbed zero-damage Force casts). */
static int Bot_EnemyAbsorbing(const SithThing *target)
{
    if (!target) return 0;
    int slot=Bot_PlayerSlot((SithThing *)target);
    BotPeer *peer=slot>=0 ? Bot_Peer(slot) : NULL;
    if (target->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED)) {
        if (peer) peer->absorbUntil=0;
        return 0;
    }
    if (peer && peer->absorbUntil>bot.now) return 1;
    if (bot.world && bot.world->aThings) {
        SithThing *healTpl=sithTemplate_GetTemplate("+force_heal");
        int count=Bot_ThingCount();
        for (int i=0;i<count;i++) {
            const SithThing *t=&bot.world->aThings[i];
            if ((t->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED)) ||
                !(t->attach_flags&SITH_ATTACH_THING) || t->attachedThing!=target) continue;
            if (healTpl && t->pTemplate==healTpl) {
                if (peer) peer->absorbUntil=Bot_Max(peer->absorbUntil,bot.now+12.0f);
                return 1;
            }
        }
    }
    return 0;
}
/* True when enemy is already blind or recently immune (active Force Seeing). */
static int Bot_EnemyBlindImmune(const SithThing *target)
{
    if (!target || (target->actorParams.flags&SITH_AF_BLIND)) return 1;
    int slot=Bot_PlayerSlot((SithThing *)target);
    BotPeer *peer=slot>=0 ? Bot_Peer(slot) : NULL;
    return peer && peer->blindImmuneUntil>bot.now;
}
static int Bot_PullWeapon(SithThing *target)
{
    int weapon=target->playerInfo ? Bot_WeaponFromModel(target->playerInfo->rd_thing.model3) : -1;
    if (target->actorParams.flags&SITH_AF_DROID) return 0;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) {
        if (!jkBotMots_IsWeaponBin(weapon) || Bot_IsFistsWeapon(weapon) ||
            Bot_IsSaberWeapon(weapon) || weapon==JKBM_BRYAR) return 0;
        int pers=Bot_MotsPeerPersonality(target);
        if (pers==JKBM_PERS_SOLDIER) return 0; /* Defense 4: 100% immune to Pull! */
        return weapon;
    }
#endif
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive() && jkBotSbx_IsSaberWeapon(weapon)) return 0;
#endif
    return weapon>SITHBIN_FISTS && weapon<SITHBIN_LIGHTSABER ? weapon : 0;
}
/* A failed acquisition needs a brief retry interval. Only ordinary releases
   accumulate a delay while the same opponent keeps the same visible gun. */
static void Bot_FinishPull(SithThing *self, int released)
{
    BotPeer *peer=Bot_Peer(bot.forceTarget);
    if (!peer || !peer->pullPendingWeapon) return;
    int weapon=peer->pullPendingWeapon;
    peer->pullPendingWeapon=0;
    if (!Bot_EnemyBase(self,bot.forceTarget)) return;
    SithThing *target=jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer;
    if (target->idx!=peer->pullThingIdx || Bot_PullWeapon(target)!=weapon) return;
    if (peer->pullWeapon!=weapon) peer->pullRetryDelay=0;
    peer->pullWeapon=weapon;
    if (released) peer->pullRetryDelay=Bot_Clamp(2*peer->pullRetryDelay,2.0f,20.0f);
    peer->pullRetryAt=bot.now+(released ? peer->pullRetryDelay : 1.0f);
}
#ifdef JKBOT_SBX_ACTIVE
static flex_t Bot_SbxDestructionTemplateInfo(int rank, int *shooterImmuneOut)
{
    static const char *const kDestNames[4]={
        "+force_dest1", "+force_dest2", "+force_dest3", "+force_dest4"
    };
    int r=rank<1 ? 1 : (rank>4 ? 4 : rank);
    SithThing *tpl=sithTemplate_GetTemplate(kDestNames[r-1]);
    flex_t liveRange=(tpl && isfinite(tpl->explosionParams.range) &&
                      tpl->explosionParams.range>0.05f)
                   ? tpl->explosionParams.range : 0.0f;
    if (shooterImmuneOut)
        *shooterImmuneOut=(tpl && (tpl->explosionParams.flags&0x40u)!=0) ? 1 : 0;
    return jkBotSbx_DestructionBlastRange(r,liveRange);
}
#endif
static int Bot_HostileForceSafe(SithThing *self, SithThing *target, int bin)
{
    if (!target || Bot_PeacefulNear(self,self->position,8.0f)) return 0;
    if (bin==SITHBIN_F_DESTRUCTION) {
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat) return Bot_MotsDestructionSafe(self,target,0.0f);
#endif
#ifdef JKBOT_SBX_ACTIVE
        if (Bot_SbxActive()) {
            int rank=(int)sithInventory_GetInventory(self,SITHBIN_F_DESTRUCTION);
            int shooterImmune=0;
            flex_t effBlast=Bot_SbxDestructionTemplateInfo(rank,&shooterImmune);
            flex_t dist=Bot_Distance(self->position,target->position);
            if (Bot_ProtectedNear(self,target->position,effBlast+0.35f)) return 0;
            if (!shooterImmune) {
                flex_t selfLim=effBlast+self->collideSize+0.25f;
                rdVector3 selfPred=Bot_PredictedPosition(self,Bot_Max(dist/7.0f,0.08f));
                if (dist<Bot_Max(2.15f,effBlast+0.55f) ||
                    Bot_Distance(selfPred,target->position)<=selfLim) return 0;
            } else if (dist<1.65f) {
                return 0;
            }
            rdVector3 line=Bot_Sub(target->position,self->position);
            flex_t len=Bot_Len(line);
            if (len<0.01f) return 0;
            for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
                if (!Bot_ProtectedPlayer(self,(int)i)) continue;
                SithThing *peer=jkPlayer_playerInfos[i].pLocalPlayer;
                if (!peer) continue;
                rdVector3 delta=Bot_Sub(peer->position,self->position);
                flex_t along=Bot_Dot(delta,line)/len;
                flex_t width=peer->collideSize+0.20f+along*0.06f;
                if (along>0.0f && along<len+0.45f &&
                    Bot_Dot(delta,delta)-along*along<width*width) return 0;
            }
            return 1;
        }
#endif
        return Bot_SafeShot(self,target,target->position,2.8f,0.06f);
    }
    rdVector3 toT=Bot_Sub(target->position,self->position);
    flex_t tDist=Bot_Len(toT);
    if (tDist<0.001f) return 0;
    rdVector3 dir={toT.x/tDist,toT.y/tDist,toT.z/tDist};
    flex_t pRange=Bot_ForceRange(self,bin);
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        if (!Bot_ProtectedPlayer(self,(int)i)) continue;
        SithThing *peer=jkPlayer_playerInfos[i].pLocalPlayer;
        rdVector3 delta=Bot_Sub(peer->position,self->position);
        flex_t pDist=Bot_Len(delta);
        if (pDist<0.001f) return 0;
        flex_t cosAng=Bot_Dot(delta,dir)/pDist;
        if (bin==SITHBIN_F_BLINDING || bin==SITHBIN_F_LIGHTNING) {
            if (pDist<=pRange+0.4f && cosAng>0.35f && sithCollision_HasLOS(self,peer,0)) return 0;
        } else {
            if (pDist<=pRange+0.35f && cosAng>0.90f && pDist<tDist+0.35f) return 0;
            if (pDist<tDist && pDist<=pRange+0.25f && cosAng>0.80f &&
                sithCollision_HasLOS(self,peer,0)) return 0;
        }
    }
    return 1;
}
static int Bot_RequestForce(SithThing *self, int bin, flex_t holdSeconds, int targetSlot)
{
    if (bot.forceBin>=0 || bot.now<bot.nextForce || Bot_ActiveCompetitiveGrip(self) ||
        !Bot_ForceReady(self,bin,Bot_ForceCost(self,bin))) return 0;
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive() && Bot_SbxVoidReserveBlocks(self,bin)) return 0;
#endif
    int throwCrates=0; flex_t throwMass=0.0f;
    if (Bot_HostileForce(bin)) {
        if (!Bot_EnemyAllowed(self,targetSlot)) return 0;
        SithThing *target=jkPlayer_playerInfos[targetSlot].pLocalPlayer;
        if (Bot_Distance(self->position,target->position)>Bot_ForceRange(self,bin) ||
            !sithCollision_HasLOS(self,target,0) || !Bot_HostileForceSafe(self,target,bin)) return 0;
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat) {
            if (jkBotMots_TargetedPower(bin) && Bot_MotsInForceBubble(target)) return 0;
            if ((bin==SITHBIN_F_PUSH || bin==SITHBIN_F_CHAINLIGHT) && Bot_EnemyAbsorbing(target)) return 0;
            if (bin==SITHBIN_F_PULL && !Bot_MotsPullAllowedNow(0,target)) return 0;
            if (bin==SITHBIN_F_GRIP && !Bot_MotsGripAllowedNow()) return 0;
            if (jkBotMots_HoldPower(bin))
                holdSeconds=Bot_Clamp(holdSeconds,JKBM_HOLD_MIN,JKBM_HOLD_MAX);
        }
#endif
        if (bin==SITHBIN_F_THROW && (bot.now<bot.nextThrowAt || !Bot_ForceThrowCheck(self,target,&throwCrates,&throwMass))) return 0;
        if (bin==SITHBIN_F_GRIP && (Bot_EnemyProtected(target) || Bot_EnemyAbsorbing(target))) return 0;
        if ((bin==SITHBIN_F_LIGHTNING || bin==SITHBIN_F_DESTRUCTION) && Bot_EnemyAbsorbing(target)) return 0;
#ifdef JKBOT_SBX_ACTIVE
        if (Bot_SbxActive() && bin==JKBSBX_F_PUSH && Bot_EnemyAbsorbing(target)) return 0;
#endif
        if (bin==SITHBIN_F_BLINDING && (Bot_EnemyBlindImmune(target) || Bot_EnemyAbsorbing(target))) return 0;
        if (bin==SITHBIN_F_PULL) {
            if (Bot_EnemyAbsorbing(target)) return 0;
            int weapon=Bot_PullWeapon(target);
            if (!weapon) return 0;
            if (bot.competitiveForce) {
                BotPeer *peer=Bot_Peer(targetSlot);
                if (!peer) return 0;
                if (peer->pullThingIdx!=target->idx) peer->pullWeapon=0;
                if (peer->pullWeapon==weapon && bot.now<peer->pullRetryAt) return 0;
                peer->pullThingIdx=target->idx;
                peer->pullPendingWeapon=weapon;
            }
        }
        if (bot.competitiveForce && bin==SITHBIN_F_GRIP) {
            bot.gripTarget.idx=target->idx;
            bot.gripTarget.guid=target->guid;
            bot.gripTarget.signature=target->signature;
            bot.gripTarget.netId=jkPlayer_playerInfos[targetSlot].playerNetId;
            bot.gripHoldStart=bot.now;
            bot.gripSuperHold=0; bot.gripSuperNext=0;
            BotPeer *peer=Bot_Peer(targetSlot);
            if (peer) { peer->gripNoDmgHits=0; peer->gripLastHp=target->actorParams.health; }
        }
    }
    int key=Bot_PowerKey(bin);
    bot.forceBin=bin; bot.forceTarget=targetSlot; bot.forceCancel=0;
    bot.forceStart=bot.now;
    bot.forceJumpTap=(bin==SITHBIN_F_JUMP && holdSeconds<0.15f);
    bot.forceJumpTrade=0;
    bot.throwPlannedCrates=(bin==SITHBIN_F_THROW) ? throwCrates : 0;
    bot.throwPlannedMass=(bin==SITHBIN_F_THROW) ? throwMass : 0.0f;
    bot.forceUntil=bot.now+Bot_Clamp(holdSeconds,bin==SITHBIN_F_JUMP ? 0.06f : 0.08f,bin==SITHBIN_F_JUMP ? 1.40f : 1.0f);
    bot.nextForce=bot.now+(bot.competitiveForce ? 0.15f : 2.4f); bot.keys[key]=1;
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) Bot_SbxOnForceRequested(bin);
#endif
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) {
        if (bin==SITHBIN_F_PULL) Bot_MotsNotePullAttempt();
        else if (bin==SITHBIN_F_GRIP) Bot_MotsNoteGripAttempt();
    }
#endif
    if (bin==SITHBIN_F_LIGHTNING) bot.tele.lightningCasts++;
    else if (bin==SITHBIN_F_BLINDING) bot.tele.blindCasts++;
    else if (bin==SITHBIN_F_PROTECTION) bot.tele.protectCasts++;
    if (Bot_HostileForce(bin)) { bot.forceEffectBin=bin; bot.forceEffectTarget=targetSlot; }
    fprintf(stderr,"BOT_FORCE_INPUT name=%s bin=%d level=%.0f mana=%.1f hold=%.2f\n",
        bot.name,bin,(double)sithInventory_GetInventory(self,bin),
        (double)sithInventory_GetInventory(self,SITHBIN_FORCEMANA),(double)holdSeconds);
    Bot_BrainForce(self,bin,holdSeconds,targetSlot);
    fflush(stderr); return 1;
}
/* Count live throwable SITH_THING_DEBRIS objects in the active world. */
static int Bot_WorldThrowableDebrisCount(void)
{
    int count=Bot_ThingCount(), found=0;
    for (int i=0;i<count;i++) {
        const SithThing *t=&bot.world->aThings[i];
        if (t->type==SITH_THING_DEBRIS &&
            !(t->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED|SITH_TF_DEAD)) &&
            t->moveType==SITH_MT_PHYSICS && t->physicsParams.mass>0.0f &&
            isfinite(t->physicsParams.mass)) found++;
    }
    return found;
}
/* Strict zero-waste Force Throw pre-check matching stock force_throw.cog:
 * force_throw.cog deducts 30 mana on deactivated: BEFORE checking debris!
 * Require:
 *  - Bot not blinded, rank >= 1, victim <= 3.92 JKU, in (50+10*rank) deg cone,
 *    HasLOS(bot, victim), alive, not 0x100, not Persuaded without Seeing.
 *  - >= 1 live SITH_THING_DEBRIS (moveType==SITH_MT_PHYSICS, mass>0) inside
 *    (40+20*rank) deg cone & <= (3+rank) JKU with HasLOS(bot, debris),
 *    unobstructed debris->victim raycast, and interceptable victim velocity. */
static int Bot_ForceThrowCheck(SithThing *self, SithThing *target, int *clearCountOut, flex_t *totalMassOut)
{
    if (clearCountOut) *clearCountOut=0;
    if (totalMassOut) *totalMassOut=0.0f;
    if (!self || !target || !self->sector || !target->sector || !bot.world || !bot.world->aThings) return 0;
    if (self->actorParams.flags&SITH_AF_BLIND) return 0;
    int rank=(int)sithInventory_GetInventory(self,SITHBIN_F_THROW);
    if (rank<1) return 0;
    if (rank>4) rank=4;
    if ((target->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED)) ||
        (target->actorParams.flags&0x100u)) return 0;
    if ((target->jkFlags&0x20u) && !sithInventory_IsInventoryActivated(self,SITHBIN_F_SEEING)) return 0;
    rdVector3 toVic=Bot_Sub(target->position,self->position);
    flex_t vDist=Bot_Len(toVic);
    if (!isfinite(vDist) || vDist<0.10f || vDist>3.30f) return 0;
    if (!sithCollision_HasLOS(self,target,0)) return 0;

    /* Team-play safety (TDM/CTF): in FF-ON team modes, reject cast immediately if
       any live teammate stands within 0.45 JKU of the target (0 crate TKs!). */
    int teamMode=(sithNet_MultiModeFlags&MULTIMODEFLAG_TEAMS)!=0;
    int teamFfOn=teamMode && !(sithNet_MultiModeFlags&0x2);
    if (teamFfOn) {
        for (unsigned pi=0;pi<jkPlayer_maxPlayers && pi<JKPLAYER_NUM_INFOS;pi++) {
            if (!Bot_ProtectedPlayer(self,(int)pi)) continue;
            SithThing *peer=jkPlayer_playerInfos[pi].pLocalPlayer;
            if (Bot_Distance(peer->position,target->position)<=0.45f) return 0;
        }
    }

    /* Compute bot 3D view forward vector matching sithCogFunctionAI_FirstThingInView. */
    rdMatrix34 viewMat=self->orient;
    rdMatrix_PreRotate34(&viewMat,&self->actorParams.headPYR);
    rdVector3 viewFwd=viewMat.lvec;
    flex_t vfLen=Bot_Len(viewFwd);
    if (vfLen<0.001f) return 0;
    viewFwd.x/=vfLen; viewFwd.y/=vfLen; viewFwd.z/=vfLen;

    /* Stock victim cone: 50 + 10*rank deg full angle (conservative -4 deg margin). */
    flex_t vicHalfRad=((50.0f+10.0f*rank)*0.5f-4.0f)/BOT_DEG;
    flex_t vicMinCos=cosf(Bot_Max(vicHalfRad,0.10f));
    if (Bot_Dot(toVic,viewFwd)/vDist < vicMinCos) return 0;

    /* Stock debris cone: 40 + 20*rank deg full angle, range 3 + rank JKU. */
    flex_t debHalfRad=((40.0f+20.0f*rank)*0.5f-4.0f)/BOT_DEG;
    flex_t debMinCos=cosf(Bot_Max(debHalfRad,0.10f));
    flex_t debMaxDist=(3.0f+(flex_t)rank)-0.12f;

    int count=Bot_ThingCount(), clearCount=0;
    flex_t totalMass=0.0f;
    for (int i=0;i<count;i++) {
        SithThing *t=&bot.world->aThings[i];
        if (t->type!=SITH_THING_DEBRIS || !t->sector ||
            (t->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED|SITH_TF_DEAD)) ||
            t->moveType!=SITH_MT_PHYSICS || !(t->physicsParams.mass>0.0f) ||
            !isfinite(t->physicsParams.mass)) continue;
        rdVector3 toDeb=Bot_Sub(t->position,self->position);
        flex_t dSelf=Bot_Len(toDeb);
        if (!isfinite(dSelf) || dSelf<0.05f || dSelf>debMaxDist) continue;
        if (Bot_Dot(toDeb,viewFwd)/dSelf < debMinCos) continue;
        if (!sithCollision_HasLOS(self,t,0)) continue;

        rdVector3 debToVic=Bot_Sub(target->position,t->position);
        flex_t dVic=Bot_Len(debToVic);
        if (!isfinite(dVic) || dVic<0.05f) continue;
        rdVector3 trajDir={debToVic.x/dVic,debToVic.y/dVic,debToVic.z/dVic};

        /* Teammate-corridor safety: stock force_throw.cog hurls ALL visible in-cone
           debris simultaneously! Reject the ENTIRE cast if ANY live teammate/protected
           player lies within 0.45 JKU of ANY in-cone debris -> victim flight segment! */
        for (unsigned pi=0;pi<jkPlayer_maxPlayers && pi<JKPLAYER_NUM_INFOS;pi++) {
            if (!Bot_ProtectedPlayer(self,(int)pi)) continue;
            SithThing *peer=jkPlayer_playerInfos[pi].pLocalPlayer;
            rdVector3 dp=Bot_Sub(peer->position,t->position);
            flex_t al=Bot_Dot(dp,trajDir);
            flex_t segAl=Bot_Clamp(al,0.0f,dVic);
            rdVector3 closest={t->position.x+trajDir.x*segAl,
                               t->position.y+trajDir.y*segAl,
                               t->position.z+trajDir.z*segAl};
            flex_t safeCorridor=teamMode ? 0.45f : (peer->collideSize+t->collideSize+0.20f);
            if (Bot_Distance(peer->position,closest)<=safeCorridor) return 0;
        }

        /* Unobstructed debris -> victim trajectory raycast & tight velocity intercept.
           Require dVic >= 0.35 JKU so the crate accelerates before impact. */
        if (dVic<0.35f || dVic>5.5f) continue;
        flex_t launchSpeed=300.0f/t->physicsParams.mass;
        if (!(launchSpeed>1.0f)) continue;
        flex_t flightT=dVic/launchSpeed;
        if (flightT>0.65f) continue;
        flex_t alongVel=Bot_Dot(target->physicsParams.vel,trajDir);
        rdVector3 perpVel={target->physicsParams.vel.x-trajDir.x*alongVel,
                           target->physicsParams.vel.y-trajDir.y*alongVel,
                           target->physicsParams.vel.z-trajDir.z*alongVel};
        flex_t latShift=Bot_Len(perpVel)*flightT;
        flex_t hitBand=Bot_Max(target->collideSize,0.065f)+Bot_Max(t->collideSize,0.030f)+0.20f;
        if (latShift>hitBand) continue;

        /* Start slightly above floor contact so flat floor lip never falsely snags ray. */
        rdVector3 start=t->position;
        start.z+=0.015f;
        SithSector *startSec=Bot_SectorAt(&start,t->sector);
        if (!startSec) { start=t->position; startSec=t->sector; }
        flex_t rayRad=Bot_Clamp(t->moveSize>0.0f ? t->moveSize*0.65f : 0.02f,0.01f,0.035f);
        if (!Bot_Clear(NULL,startSec,start,target->position,rayRad,1)) continue;

        clearCount++;
        totalMass+=t->physicsParams.mass;
    }
    /* High-hit-rate distance gate: prefer <= 2.60 JKU for single-crate throws so
       12 JKU/s crates arrive in < 0.22s before Force-Speed strafing dodges; allow
       up to 3.30 JKU when >= 2 crates align or target is slowed/immobile/Absorbing. */
    if (clearCount>0 && vDist>2.60f) {
        int slowed=(target->actorParams.flags&SITH_AF_IMMOBILE)!=0 ||
            Bot_Horizontal(target->physicsParams.vel)<0.45f;
        if (clearCount<2 && !slowed && !Bot_EnemyAbsorbing(target) && !Bot_EnemyProtected(target))
            clearCount=0;
    }
    if (clearCountOut) *clearCountOut=clearCount;
    if (totalMassOut) *totalMassOut=totalMass;
    return clearCount>0;
}
/* Stock Seeing prevents subsequent Blind hits and reveals a persuaded opponent.
   v145: reactive Seeing only (reverts proactive Force Sight upkeep). */
static int Bot_NeedsSeeing(SithThing *self)
{
    if (self->actorParams.flags&SITH_AF_BLIND) return 1;
    for (unsigned slot=0;slot<jkPlayer_maxPlayers && slot<JKPLAYER_NUM_INFOS;slot++) {
        SithThing *peer=jkPlayer_playerInfos[slot].pLocalPlayer;
        if (peer && Bot_Persuaded(peer) && Bot_EnemyBase(self,(int)slot) &&
            !Bot_IsPeaceful(self,(int)slot) && Bot_VisibleTarget(self,peer)) return 1;
    }
    return 0;
}
/* Run after movement and Force arbitration. A visible enemy can call for
   chasing, backing away or strafing; check the direction actually selected. */
static int Bot_SupplySwimRunway(SithThing *self)
{
    if (bot.frameDt>0.070f || nav.diveEscape || Bot_NeedsAir(self) || !Bot_StockWaterMotion(self) || self->attach_flags ||
        self->sector!=bot.armContact.sector || bot.axes[INPUT_FUNC_FORWARD]<0.75f ||
        fabsf(bot.axes[INPUT_FUNC_SLIDE])>0.45f || self->actorParams.health<40) return 0;
    rdVector3 delta=Bot_Sub(bot.armContact.pos,self->position);
    flex_t len=Bot_Len(delta);
    if (len<0.50f || len>2 || Bot_Dot(delta,self->orient.lvec)<0.75f*len) return 0;
    /* Check the actual target segment and extra side margin before accelerating
       an already directed swimmer. Water exits and precision jumps own their
       existing inputs. No breath deadline is extended by this request. */
    return Bot_WaterClear(self->sector,self->position,bot.armContact.pos,self->moveSize) &&
        Bot_WaterClear(self->sector,self->position,Bot_Mix(self->position,bot.armContact.pos,0.4f/len),
                       self->moveSize+0.015f);
}

/* Why Speed was not raised while it was down, in seconds, for BOT_MOVE:
   0 another power or probe in progress, 1 navigation, water or sector state,
   2 movement input or footing, 3 a leg that keeps its own pace, 4 mana,
   5 the ground ahead. */
#define BOT_SPEED_NO(reason) do { \
        int why_=(reason); if (why_>0) bot.speedWhy=why_; \
        if (!sithInventory_IsInventoryActivated(self,SITHBIN_F_SPEED) && sithInventory_GetInventory(self,SITHBIN_F_SPEED)>0) \
            bot.tele.speedNo[why_]+=bot.frameDt; \
        return; } while (0)
static void Bot_TryMovementSpeed(SithThing *self)
{
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) { Bot_SbxTryMovementSpeed(self); return; }
#endif
    if (!bot.competitiveForce || !bot.forceEnabled) return;
    /* Between probes, the time goes to the reason the last probe failed. */
    if (bot.now<bot.nextSpeedProbe) BOT_SPEED_NO(bot.speedWhy);
    if (bot.forceBin>=0 || bot.forceAvoid || bot.forceCancel || bot.keys[INPUT_FUNC_NEXTSKILL] ||
        bot.now<bot.nextForce) BOT_SPEED_NO(0);
    if (Bot_NavigationWaiting(self) ||
        nav.waterExitUntil>0 || nav.seekingSurface || nav.crossingEntry ||
        bot.keys[INPUT_FUNC_ACTIVATE] || !Bot_SectorSafe(self->sector) ||
        (self->sector->flags&(SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY)) ||
        (self->physicsParams.flags&SITH_PF_CROUCHING) ||
        Bot_ActuallyOnWaterSurface(self) ||
        (self->actorParams.flags&SITH_AF_IMMOBILE) ||
        ((self->attach_flags&SITH_ATTACH_SURFACE) && self->attachedSurface &&
         (self->attachedSurface->flags&(SITH_SURFACE_WATER|SITH_SURFACE_VERYDEEPWATER))) ||
        sithInventory_IsInventoryActivated(self,SITHBIN_F_GRIP)) BOT_SPEED_NO(1);
    flex_t forward=bot.axes[INPUT_FUNC_FORWARD], slide=bot.axes[INPUT_FUNC_SLIDE];
    if (forward*forward+slide*slide<0.22f) BOT_SPEED_NO(2); /* Includes slow pickup contact. */
    int swim=(self->sector->flags&SITH_SECTOR_UNDERWATER)!=0;
    if (swim && (!bot.followingRoute || bot.routeMode!=BOT_ROUTE_SWIM)) BOT_SPEED_NO(3);
    if (!swim && (!(self->attach_flags&(SITH_ATTACH_SURFACE|SITH_ATTACH_THINGFACE)) ||
                  bot.keys[INPUT_FUNC_JUMP] || bot.keys[INPUT_FUNC_DUCK])) {
        /* Preserve Force Speed activation across brief slope/step-down skims
           where solid ground sits immediately below and we are not jumping/ducking. */
        rdVector3 p=self->position, flr; SithSector *fsec=NULL;
        p.z+=0.03f;
        int skimOk=!bot.keys[INPUT_FUNC_JUMP] && !bot.keys[INPUT_FUNC_DUCK] &&
            self->physicsParams.vel.z<=0.35f && self->physicsParams.vel.z>=-2.20f &&
            Bot_Floor(p,self->sector,BOT_FOOT_HEIGHT+0.42f,&flr,&fsec) &&
            !Bot_SectorLethalTrap(self,flr,fsec) &&
            !(fsec->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY));
        if (!skimOk) BOT_SPEED_NO(2);
    }
    if (!swim && Main_bMotsCompat && Bot_NearLethalDrop(self,self->position,self->sector,1.25f))
        BOT_SPEED_NO(5);
    const flex_t runway=0.60f;
    int node=bot.armNode-1;
    int allowDropLeg=(bot.followingRoute && (bot.routeMode==BOT_ROUTE_DROP || bot.routeMode==BOT_ROUTE_JUMP) &&
                      self->actorParams.health>=30.0f);
    if (BT_ON(SPEED_UPKEEP) && !swim) {
        /* speed_upkeep: Speed lasts 5+2.5*rank seconds for 20 mana. Keep it up
           continuously on walking, jump, drop, gate, water-entry, pre-runway
           Force-Speed RunJumps and combat movement unless a true lethal fall
           hazard sits straight ahead; only lifts and active RunJumps/Force Jumps wait. */
        int allowRunJumpSpeed=0;
        if (bot.followingRoute && bot.routePos<bot.routeCount &&
            bot.routeMode==BOT_ROUTE_RUNJUMP && nav.runPhase==0) {
            int rFrom=(nav.runFrom>0 && nav.runTo==bot.route[bot.routePos]+1) ? (nav.runFrom-1) :
                      (bot.routePos>0 ? bot.route[bot.routePos-1] : -1);
            int rTo=bot.route[bot.routePos];
            if (rFrom>=0 && rFrom<bot.nNodes && rTo>=0 && rTo<bot.nNodes) {
                BotRunJump *rp=Bot_RunJumpPlan(self,rFrom,rTo);
                if (rp && rp->sped) allowRunJumpSpeed=1;
            }
        }
        if ((bot.followingRoute && bot.routePos<bot.routeCount &&
             bot.routeMode!=BOT_ROUTE_WALK && bot.routeMode!=BOT_ROUTE_JUMP &&
             bot.routeMode!=BOT_ROUTE_DROP && bot.routeMode!=BOT_ROUTE_GATE &&
             bot.routeMode!=BOT_ROUTE_WATER_ENTRY && !allowRunJumpSpeed) ||
            (nav.runPhase>0 && bot.now-nav.runSeen<0.6f)) BOT_SPEED_NO(3);
        if (bot.followingRoute && bot.routePos<bot.routeCount &&
            (bot.routeMode==BOT_ROUTE_JUMP || bot.routeMode==BOT_ROUTE_DROP)) {
            int nextN=bot.route[bot.routePos];
            rdVector3 legDir=(nextN>=0 && nextN<bot.nNodes) ? Bot_Sub(bot.nodes[nextN].pos,self->position) : self->orient.lvec;
            if (Bot_NearLethalDropDir(self,self->position,self->sector,legDir,0.40f)
                || (nextN>=0 && nextN<bot.nNodes && Bot_NearLethalDrop(self,bot.nodes[nextN].pos,bot.nodes[nextN].sector,0.30f)))
                BOT_SPEED_NO(5);
        }
        node=-1;
    } else if (bot.armItem && bot.armDirect) {
        if (Bot_Horizontal(Bot_Sub(bot.armContact.pos,self->position))<runway) BOT_SPEED_NO(3);
        node=-1;
    } else if (bot.followingRoute) {
        if ((bot.routeMode!=BOT_ROUTE_WALK && bot.routeMode!=BOT_ROUTE_SWIM) || bot.routePos>=bot.routeCount) BOT_SPEED_NO(3);
        node= swim ? -1 : bot.route[bot.routePos];
    }
    if (node>=0 && (node>=bot.nNodes || Bot_Horizontal(Bot_Sub(bot.nodes[node].pos,self->position))<runway)) BOT_SPEED_NO(3);

    /* Keep Force Speed budget lean: Speed costs 20 mana for 15s at rank 4.
       Reserve Jump only when an enemy is close (<2.2u), and Absorb only when
       Light Absorb is down inside Grip range (<1.5u). */
    flex_t budget=Bot_ForceCost(self,SITHBIN_F_SPEED);
    int anySurge=sithInventory_GetInventory(self,SITHBIN_S_DARK)==1 ||
        sithInventory_GetInventory(self,SITHBIN_S_LIGHT)==1;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) anySurge=(sithInventory_GetInventory(self,SITHBIN_S_DARK)==1);
#endif
    if (!anySurge && Bot_EnemyWithin(self,2.2f)) {
        budget+=Bot_ForceCost(self,SITHBIN_F_JUMP);
    }
    /* Grip takes hold within about a unit. Near an opponent, Speed leaves the
       mana to raise Absorb, the way any other optional cast does. */
    if (BT_ON(SPEED_UPKEEP) && BT_ON(ABSORB_RESERVE) && Bot_AbsorbDown(self) && Bot_EnemyWithin(self,1.5f))
        budget+=Bot_ForceCost(self,SITHBIN_F_ABSORB);
    if (!Bot_ForceReady(self,SITHBIN_F_SPEED,budget)) BOT_SPEED_NO(4);
    if (forward<0) forward*=0.5f;
    slide*=0.7f;
    rdVector3 direction={self->orient.lvec.x*forward+self->orient.rvec.x*slide,
                         self->orient.lvec.y*forward+self->orient.rvec.y*slide,0}, blocked;
    /* Only veto Force Speed if moving straight ahead risks falling into an
       imminent lethal pit/cliff — normal walkways, ramps, and safe step-downs
       keep Force Speed up continuously! */
    int clear=swim ? Bot_SupplySwimRunway(self) :
        (!Bot_NearLethalDropDir(self,self->position,self->sector,direction,0.38f) &&
         (Bot_RunSafe(self,direction,0) ||
          Bot_GroundCorridor(self,direction,allowDropLeg,0.34f,0,&blocked) ||
          !Bot_UnplannedCliffOrWaterDropEx(self,self->position,self->sector,direction,0.34f,allowDropLeg,0.48f)));
    if (clear) {
        bot.nextSpeedProbe=bot.now+0.40f;
        Bot_RequestForce(self,SITHBIN_F_SPEED,0.10f,-1);
    } else {
        bot.nextSpeedProbe=bot.now+0.18f;
        BOT_SPEED_NO(5);
    }
}
#undef BOT_SPEED_NO

/* Ground drag can slow a charging player. Once the stock COG releases, zero
   movement axes keep the player's existing horizontal momentum independent
   of where the gun points. Bound the longest flight and highest apex for the
   rank: a short tap receives the maximum impulse, while a delayed release
   past 150 ms can receive a smaller one. Both stay inside the checked prism. */
static int Bot_CombatJumpSpace(SithThing *self,rdVector3 waypoint,int rank,flex_t *flight)
{
    flex_t dt=bot.physicsStep, control=bot.frameDt, speed=Bot_Horizontal(self->physicsParams.vel);
    flex_t drag=self->physicsParams.airDrag, groundDrag=self->physicsParams.surfDrag;
    flex_t gravity=bot.world->gravity, radius=self->moveSize;
    if (!(dt>=0.002f && dt<=0.067f && control>0 && control<=0.10f &&
          gravity>=1 && gravity<=25 && drag>=0 && drag<=5 && groundDrag>=0 && groundDrag<=8 &&
          speed>=0.45f && speed<=3 && radius>=0.02f && radius<=0.2f && rank>=1 && rank<=4) ||
        fabsf(self->physicsParams.vel.z)>0.02f || fabsf(self->physicsParams.angularVelocity.y)>12) return 0;
    rdVector3 dir={self->physicsParams.vel.x/speed,self->physicsParams.vel.y/speed,0};
    rdVector3 delta=Bot_Sub(waypoint,self->position);
    flex_t ahead=Bot_Dot(delta,dir), length=Bot_Horizontal(delta);
    if (ahead<0.5f || ahead<0.90f*length) return 0;
    /* If ground friction would stop this particular slow runner before the
       next control-time release, leave movement with the supply route. */
    flex_t charge=0.08f+control+dt;
    flex_t slow=speed*powf(1-groundDrag*dt,ceilf(charge/dt));
    if (slow<Bot_Max(0.25f,self->physicsParams.staticDrag)) return 0;
    flex_t vz=2.5f+0.35f*rank+0.02f,z=0,top=0,travel=speed*charge,v=speed,time=0;
    do {
        v*=1-drag*dt; vz=vz*(1-drag*dt)-gravity*dt;
        z+=vz*dt; top=Bot_Max(top,z); travel+=v*dt; time+=dt;
    } while (z>0 && time<2.5f);
    if (z>0 || top<0.25f || travel>=ahead-0.06f) return 0;
    /* Restrict this tactical shortcut to one flat, convex sector and a single
       floor polygon. Its four corners enclose the whole range of dry landing
       points. The sector-plane tests include the player radius at the apex;
       the extra lateral allowance covers small residual turn during the tap. */
    flex_t side=radius+0.03f+travel*0.08f;
    int remainingThings=Bot_ThingCount();
    for (SithThing *t=self->sector->pFirstThingInSector;t;t=t->pNextThingInSector) {
        if (remainingThings--<=0) return 0;
        if (t==self || t->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED) ||
            t->collide==SITH_COLLIDE_NONE || t->type==SITH_THING_ITEM || t->type==SITH_THING_WEAPON ||
            t->type==SITH_THING_PARTICLE || t->type==SITH_THING_EXPLOSION) continue;
        if (t->collide==SITH_COLLIDE_FACE) return 0;
        rdVector3 offset=Bot_Sub(t->position,self->position);
        flex_t along=Bot_Clamp(Bot_Dot(offset,dir),0,travel);
        offset.x-=along*dir.x; offset.y-=along*dir.y;
        if (Bot_Horizontal(offset)<=t->collideSize+side) return 0;
    }
    for (int end=0;end<2;end++) for (int flank=-1;flank<=1;flank+=2) {
        flex_t along=end ? travel+radius : -radius;
        rdVector3 at={self->position.x+along*dir.x-flank*side*dir.y,
                      self->position.y+along*dir.y+flank*side*dir.x,self->position.z};
        if (!sithIntersect_IsSphereInSector(&at,radius,self->sector)) return 0;
        rdVector3 down={0,0,-1};
        sithCollision_SearchForCollisions(self->sector,NULL,&at,&down,BOT_FOOT_HEIGHT+0.04f,0,
                                         RAYCAST_200|RAYCAST_800|RAYCAST_2000);
        SithCollision *hit=sithCollision_PopStack();
        int supported=hit && (hit->type&SITHCOLLISION_WORLD) && hit->surface==self->attachedSurface &&
                      fabsf(hit->distance-BOT_FOOT_HEIGHT)<0.025f;
        sithCollision_DecreaseStackLevel();
        if (!supported) return 0;
        at.z+=top+0.04f;
        if (!sithIntersect_IsSphereInSector(&at,radius,self->sector)) return 0;
    }
    *flight=time;
    return 1;
}

/* A short Force Jump over an explosive shot: 0.2 s of hold lifts the body
   0.7 units for a little over a second and lands slower than hurts. The
   ground speed the bot had is kept through the air, and its aim stays free. */
static int Bot_TryDodgeJump(SithThing *self)
{
    if (!BT_ON(DODGE_JUMP) || bot.dodgeBy<=bot.now) return 0;
    if (bot.now<bot.dodgeBy-0.75f) return 0;
    flex_t due=bot.dodgeBy-bot.now;
    bot.dodgeBy=0;
    if (!bot.forceEnabled ||
#ifdef JKBOT_SBX_ACTIVE
        (bot.sabersOnly && !Bot_SbxActive()) ||
#else
        bot.sabersOnly ||
#endif
        nav.combatJumpUntil>bot.now || bot.now<bot.nextJump || bot.now<bot.nextForce ||
        bot.forceBin>=0 || bot.forceAvoid || bot.forceCancel || (nav.runPhase>0 && bot.now-nav.runSeen<0.6f) ||
        nav.forceJumpPending || nav.waterExitUntil>0 || Bot_ObjectiveUrgent(self) ||
        !(self->attach_flags&SITH_ATTACH_SURFACE) || !self->attachedSurface ||
        self->attachedSurface->surfaceInfo.face.normal.z<0.95f || !Bot_SectorSafe(self->sector) ||
        (self->sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY)) ||
        (self->physicsParams.flags&SITH_PF_CROUCHING) ||
        Bot_ActuallyOnWaterSurface(self) ||
        (Main_bMotsCompat && Bot_NearLethalDrop(self,self->position,self->sector,1.35f)) ||
        sithInventory_GetInventory(self,SITHBIN_F_JUMP)<1 ||
        !Bot_ForceReady(self,SITHBIN_F_JUMP,Bot_ForceCost(self,SITHBIN_F_JUMP))) return 0;
    rdVector3 ceilNorm={0,0,-1};
    flex_t H=Bot_MeasureCeilingClearance(self,self->physicsParams.vel,&ceilNorm);
    flex_t minHold=Bot_SafeForceJumpMinHold();
    flex_t safeHold=Bot_SafeMaxForceJumpHold(self,H,ceilNorm,0);
    if (H<=0.32f || safeHold<minHold) { nav.nextCombatJump=bot.now+0.5f; bot.tele.fjCeilCapped++; return 0; }
    flex_t useHold=Bot_Min(Bot_Max(0.20f,minHold),safeHold);
    if (!Bot_RequestForce(self,SITHBIN_F_JUMP,useHold,-1)) return 0;
    nav.combatJumpUntil=bot.now+useHold+1.25f+0.20f; nav.combatJumpAirborne=0;
    nav.dodgeHop=1; nav.dodgeFrom=self->position; nav.dodgeSector=self->sector;
    nav.nextCombatJump=nav.combatJumpUntil+1.0f; bot.nextJump=nav.combatJumpUntil;
    bot.dodges++;
    fprintf(stderr,"BOT_DODGE name=%s t=%.2f due=%.2f health=%.0f pos=%.2f,%.2f,%.2f\n",bot.name,(double)bot.now,(double)due,
        (double)self->actorParams.health,(double)self->position.x,(double)self->position.y,(double)self->position.z);
    return 1;
}

static void Bot_TryCombatJump(SithThing *self,SithThing *target)
{
    if (Main_bMotsCompat && self && self->sector &&
        Bot_NearLethalDrop(self,self->position,self->sector,1.30f))
        return;
    if (Bot_TryDodgeJump(self)) return;
    if (nav.combatJumpUntil>bot.now) {
        if (!nav.dodgeHop || !self->attach_flags) {
            bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
            if (self->attach_flags) bot.axes[INPUT_FUNC_TURN]=bot.rawTurn=0;
        }
        return;
    }
    if (!bot.competitiveForce || !bot.elite || bot.sabersOnly || !bot.armItem ||
        !bot.followingRoute || bot.routeMode!=BOT_ROUTE_WALK || !target || !target->playerInfo ||
        bot.now<nav.nextCombatJump || bot.now<bot.nextJump || Bot_NavigationWaiting(self) ||
        Bot_ObjectiveUrgent(self) || nav.crossingEntry || nav.seekingSurface || bot.nextRecovery>0 ||
        bot.forceAvoid || bot.forceCancel || bot.forceBin>=0 ||
        !(self->attach_flags&SITH_ATTACH_SURFACE) || !self->attachedSurface ||
        self->attachedSurface->surfaceInfo.face.normal.z<0.9999f ||
        self->attachedSurface->flags&(SITH_SURFACE_WATER|SITH_SURFACE_VERYDEEPWATER|SITH_SURFACE_ICY|SITH_SURFACE_VERYICY) ||
        !Bot_SectorSafe(self->sector) || self->sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY) ||
        (self->physicsParams.flags&(SITH_PF_CROUCHING|SITH_PF_FLY|SITH_PF_PARTIALGRAVITY)) ||
        Bot_ActuallyOnWaterSurface(self) ||
        !(self->physicsParams.flags&SITH_PF_USEGRAVITY) || self->actorParams.flags&(SITH_AF_IMMOBILE|SITH_AF_CONTROLSDISABLED) ||
        bot.keys[INPUT_FUNC_JUMP] || bot.keys[INPUT_FUNC_DUCK] || bot.keys[INPUT_FUNC_ACTIVATE] ||
        !Bot_EnemyAllowed(self,Bot_PlayerSlot(target)) || !Bot_VisibleTarget(self,target) ||
        !Bot_IsConcussionWeapon(Bot_WeaponFromModel(target->playerInfo->rd_thing.model3)) ||
        !Bot_ForceReady(self,SITHBIN_F_JUMP,Bot_ForceCost(self,SITHBIN_F_JUMP))) return;
    int gun=sithInventory_GetCurrentWeapon(self);
    /* Both stock heavy guns kick the shooter on discharge. A pending heavy
       selection on the launch frame also takes precedence over the hop. */
    if (Bot_CombatJumpRecoilGun(gun) || Bot_MotsPendingHeavySelect()) return;
    if (!Bot_IsValidCombatWeapon(gun,Main_bMotsCompat) || Bot_IsFistsWeapon(gun) ||
        Bot_IsSaberWeapon(gun) || Bot_IsOrdnanceWeapon(gun) || !Bot_HasWeapon(self,gun)) return;
    rdVector3 attack=Bot_Sub(self->position,target->position);
    flex_t distance=Bot_Len(attack);
    if (distance<1.0f || distance>8.0f || Bot_Dot(attack,target->orient.lvec)<0.85f*distance ||
        fabsf(bot.axes[INPUT_FUNC_FORWARD])+fabsf(bot.axes[INPUT_FUNC_SLIDE])<0.25f) return;
    BotNode *toward=&bot.armContact;
    if (!bot.armDirect) {
        if (bot.routePos>=bot.routeCount) return;
        int next=bot.route[bot.routePos];
        if (next<0 || next>=bot.nNodes) return;
        toward=&bot.nodes[next];
    }
    nav.nextCombatJump=bot.now+0.35f;
    /* Never launch a combat Force Jump from a narrow unrailed catwalk where
       drops lie right beside both lateral shoulders (e.g. Bespin sec 35/37). */
    {
        rdVector3 vel=self->physicsParams.vel;
        flex_t sp=Bot_Horizontal(vel);
        rdVector3 fwd=sp>0.1f ? (rdVector3){vel.x/sp,vel.y/sp,0} : (rdVector3){self->orient.lvec.x,self->orient.lvec.y,0};
        flex_t fl=Bot_Horizontal(fwd);
        if (fl>0.1f) {
            rdVector3 perp={-fwd.y/fl,fwd.x/fl,0}, p0=self->position, flr;
            SithSector *fsec=NULL;
            p0.z+=0.03f;
            int drops=0, lethal=0;
            for (int side=-1;side<=1;side+=2) {
                rdVector3 sh={p0.x+perp.x*side*0.24f,p0.y+perp.y*side*0.24f,p0.z};
                if (Bot_Clear(self,self->sector,p0,sh,self->moveSize*0.65f,0) &&
                    !Bot_Floor(sh,self->sector,BOT_FOOT_HEIGHT+0.55f,&flr,&fsec)) {
                    drops++;
                    if (Bot_DropIsLethal(sh,self->sector)) lethal=1;
                }
            }
            if (drops>=2 || lethal) return;
        }
    }
    flex_t flight;
    if (!Bot_CombatJumpSpace(self,toward->pos,(int)sithInventory_GetInventory(self,SITHBIN_F_JUMP),&flight) ||
        !Bot_RequestForce(self,SITHBIN_F_JUMP,0.08f,-1)) return;
    nav.combatJumpUntil=bot.now+flight+0.40f; nav.dodgeHop=0;
    nav.combatJumpAirborne=0;
    nav.nextCombatJump=nav.combatJumpUntil+2.0f;
    bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=bot.axes[INPUT_FUNC_TURN]=0; bot.rawTurn=0;
}

/* Force Pull also draws items. The stock COG takes whatever player, actor or
   item lies nearest the view center, in sight and within 0.5+rank/2, and
   throws an item at the puller with gravity off; keys, wrenches and CTF
   flags refuse. A pulled item the puller misses is withdrawn until its
   respawn, so pull aimed, with the item in sight, and catch it: standing
   still (legacy), or running at it (pull_on_move, below). */
static int Bot_ItemPullable(SithThing *self, SithThing *item, flex_t range, flex_t margin)
{
    if (!item || item->type!=SITH_THING_ITEM || !item->sector ||
        (item->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED)) || (item->itemParams.flags&SITH_ITEM_8)) return 0;
    int kind=Bot_PickupType(item).kind;
    if (kind==BOT_ITEM_UNKNOWN || kind==BOT_ITEM_KEY || kind==BOT_ITEM_FLAG || kind==BOT_ITEM_TOOL) return 0;
    if (kind==BOT_ITEM_HEALTH && self->actorParams.health>=99.5f) return 0;
    int isLoose=Bot_LooseWeapon(item);
    flex_t distance=Bot_Distance(self->position,item->position);
    /* A choice keeps a margin for the slide to a stop and the turn.
       pull_on_move: a pull under way may close right in, running onto the
       item; the stock power has no least distance. */
    flex_t nearest=BT_ON(PULL_ON_MOVE) && bot.pullItem ? 0 : (isLoose ? 0.35f : 0.45f+margin);
    flex_t maxVel=isLoose ? 0.26f : 0.2f;
    return distance>=nearest && distance<=range-0.05f-margin && Bot_Len(item->physicsParams.vel)<maxVel &&
        sithCollision_HasLOS(self,item,0);
}
static SithThing *Bot_PulledItem(void)
{
    if (bot.pullItem<=0 || bot.pullItem>Bot_ThingCount()) return NULL;
    SithThing *item=&bot.world->aThings[bot.pullItem-1];
    return item->type==SITH_THING_ITEM && item->guid==bot.pullItemGuid &&
        !(item->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED)) ? item : NULL;
}
static void Bot_PullStill(SithThing *self)
{
    (void)self;
    bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
    bot.keys[INPUT_FUNC_JUMP]=bot.keys[INPUT_FUNC_DUCK]=0;
    bot.moveRun=bot.moveBoost=0;
}
/* pull_on_move: the stock pull needs the item in view and in reach at the
   last pulse and in sight at release; it then throws the item at wherever
   the puller stands at that moment, gravity off for 1.5 s. Nothing needs
   the puller to stand still. Before the throw, run at the item where that
   way is safe: it stays in view and in reach and comes in sooner. Elsewhere
   keep the route's own movement. After the throw, run onto the item as it
   flies in; where that way is not safe, wait for it, since it is coming to
   the spot of the release. */
static int Bot_PullRunAt(SithThing *self,SithThing *item)
{
    rdVector3 toward=Bot_Sub(item->position,self->position), blocked;
    flex_t horizontal=Bot_Horizontal(toward);
    bot.keys[INPUT_FUNC_JUMP]=bot.keys[INPUT_FUNC_DUCK]=0;
    if (horizontal<0.03f || !Bot_SafeDirection(self,toward,0,horizontal,&blocked)) return 0;
    bot.moveRun=bot.moveBoost=1;
    Bot_Move(self,toward,0);
    return 1;
}
static void Bot_PullMove(SithThing *self,SithThing *item,int thrown)
{
    if (!BT_ON(PULL_ON_MOVE)) { Bot_PullStill(self); return; }
    if (!Bot_PullRunAt(self,item) && thrown && bot.targetSlot<0) {
        bot.axes[INPUT_FUNC_FORWARD]=bot.axes[INPUT_FUNC_SLIDE]=0;
        bot.moveRun=bot.moveBoost=0;
    }
}
static void Bot_EndItemPull(SithThing *self, const char *event)
{
    SithThing *item=bot.pullItem>0 && bot.pullItem<=Bot_ThingCount() ? &bot.world->aThings[bot.pullItem-1] : NULL;
    fprintf(stderr,"BOT_PULL name=%s item=%s dist=%.2f phase=%d event=%s\n",bot.name,item ? Bot_ItemName(item) : "",
        (double)Bot_Distance(self->position,bot.pullItemPos),bot.pullPhase,event);
    fflush(stderr);
    if (strcmp(event,"caught")) { bot.pullItemLast=bot.pullItem; bot.pullItemLastUntil=bot.now+10.0f; }
    bot.pullItem=bot.pullPhase=0; bot.nextItemPull=bot.now+1.5f;
}
static int Bot_ItemPullBusy(SithThing *self)
{
    /* pull_on_move: once under way, a pull runs on through the bounce of a
       run over uneven ground; the stock power does not need footing. */
    int footing=(self->attach_flags&SITH_ATTACH_SURFACE) || (BT_ON(PULL_ON_MOVE) && bot.pullItem);
    return !footing || (self->sector->flags&SITH_SECTOR_UNDERWATER) ||
        bot.routeAim || nav.runPhase || nav.combatJumpUntil>bot.now || nav.forceJumpPending ||
        nav.jumpUntil>bot.now || nav.waterExitUntil>0 || nav.seekingSurface || bot.nextRecovery>0;
}
static void Bot_TryItemPull(SithThing *self, int looseOnly)
{
    int urgentDisarm=looseOnly && bot.now<bot.disarmedUntil;
    flex_t least=looseOnly ? 10.0f : BT(ITEM_PULL);
    flex_t cost=urgentDisarm ? Bot_ForceCost(self,SITHBIN_F_PULL)
                             : Bot_ForceCost(self,SITHBIN_F_PULL)+Bot_ForceCost(self,SITHBIN_F_JUMP);
    int lightSurge=(sithInventory_GetInventory(self,SITHBIN_S_LIGHT)==1);
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) {
        lightSurge=0;
        /* Never Force-Pull static floor pickups in MotS (yanks items off high
           catwalks over FALLDEATH chasms and causes Bot_PullMove cliff dives!),
           and never pull loose weapons while under Force Speed or near abysses! */
        if (!looseOnly || self->actorParams.extraSpeed>0.01f ||
            Bot_NearLethalDrop(self,self->position,self->sector,2.20f))
            return;
        SithThing *eng=(bot.targetSlot>=0 && bot.targetSlot<(int)jkPlayer_maxPlayers &&
                        bot.targetSlot<JKPLAYER_NUM_INFOS) ?
            jkPlayer_playerInfos[bot.targetSlot].pLocalPlayer : NULL;
        if (!Bot_MotsPullAllowedNow(1,eng)) return;
    }
#endif
    if (!urgentDisarm && bot.elite && Bot_AbsorbDown(self) &&
        !lightSurge &&
        sithInventory_GetInventory(self,SITHBIN_FORCEMANA)<240.0f) return;
    if (!(least>0) || bot.pullItem || bot.now<bot.nextItemPull || bot.forceBin>=0 || bot.now<bot.nextForce ||
        bot.forceCancel || Bot_ActiveCompetitiveGrip(self) || Bot_ItemPullBusy(self) ||
        !Bot_ForceReady(self,SITHBIN_F_PULL,cost)) return;
    bot.nextItemPull=bot.now+0.25f;
    flex_t range=Bot_ForceRange(self,SITHBIN_F_PULL);
    int count=Bot_ThingCount(), found=0;
    for (int i=0;i<count;i++) {
        SithThing *item=&bot.world->aThings[i];
        if (item->type!=SITH_THING_ITEM || (item->flags&(SITH_TF_DISABLED|SITH_TF_DESTROYED)) ||
            (i+1==bot.pullItemLast && bot.now<bot.pullItemLastUntil)) continue;
        int isLoose=Bot_LooseWeapon(item);
        if (looseOnly && !isLoose) continue;
        if (bot.sabersOnly && isLoose) continue;
        flex_t distance=Bot_Distance(self->position,item->position);
        if (distance<(isLoose ? 0.35f : 0.75f) || distance>range-(isLoose ? 0.15f : 0.30f)) continue;
        flex_t value=isLoose ? Bot_LooseValue(self,item) : Bot_ItemValue(self,i);
        if (isLoose && (bot.now<bot.disarmStealUntil || bot.now<bot.disarmedUntil)) value+=15.0f;
        if (value<least || !Bot_ItemPullable(self,item,range,isLoose ? 0.10f : 0.3f)) continue;
        least=value; found=i+1;
    }
    if (!found) return;
    SithThing *item=&bot.world->aThings[found-1];
    bot.pullItem=found; bot.pullItemGuid=item->guid; bot.pullItemPos=item->position;
    bot.pullPhase=1; bot.pullPhaseUntil=bot.now+1.2f;
}
/* Returns 1 when the item pull owns this tick's view and movement. */
static int Bot_ItemPullTick(SithThing *self, SithThing *target)
{
    int bin=SITHBIN_F_PULL, key=Bot_PowerKey(bin);
    SithThing *item=Bot_PulledItem();
    flex_t range=Bot_ForceRange(self,bin);
    int combatLoose=item && Bot_LooseWeapon(item) && Bot_LooseValue(self,item)>=10.0f;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) {
        if (Bot_NearLethalDrop(self,self->position,self->sector,1.80f)) {
            Bot_EndItemPull(self,"cliff");
            return 0;
        }
        if (target && Bot_Distance(self->position,target->position)<=12.0f)
            combatLoose=0;
    }
#endif
    if (bot.pullPhase==1) {
        const char *why=!item ? "aim-gone" : (target && !combatLoose) ? "aim-fight" : key<0 || bot.forceBin>=0 ? "aim-force" :
            bot.now>=bot.pullPhaseUntil ? "aim-slow" : Bot_ItemPullBusy(self) ? "aim-busy" :
            !Bot_ItemPullable(self,item,range,0) ? "aim-reach" : NULL;
        if (why) { Bot_EndItemPull(self,why); return 0; }
        Bot_PullMove(self,item,0);
        bot.keys[INPUT_FUNC_FIRE1]=bot.keys[INPUT_FUNC_FIRE2]=0;
        /* Pull's view cone is wide; the marker check at release is the real gate. */
        flex_t error=Bot_Aim(self,item->position,0);
        flex_t needCost=(combatLoose && bot.now<bot.disarmedUntil)
            ? Bot_ForceCost(self,bin)
            : Bot_ForceCost(self,bin)+Bot_ForceCost(self,SITHBIN_F_JUMP);
        if (error>20.0f || bot.now<bot.nextForce || !Bot_ForceReady(self,bin,needCost)) return 1;
        bot.forceBin=bin; bot.forceTarget=-1; bot.forceCancel=0;
        bot.forceUntil=bot.now+0.46f; bot.nextForce=bot.now+(bot.competitiveForce ? 0.15f : 2.4f);
        bot.keys[key]=1; bot.pullPhase=2;
        fprintf(stderr,"BOT_FORCE_INPUT name=%s bin=%d level=%.0f mana=%.1f hold=%.2f item=1\n",
            bot.name,bin,(double)sithInventory_GetInventory(self,bin),
            (double)sithInventory_GetInventory(self,SITHBIN_FORCEMANA),0.46);
        fflush(stderr); return 1;
    }
    if (bot.pullPhase==2) {
        if (bot.forceBin!=bin || key<0) { Bot_EndItemPull(self,"lost"); return 0; }
        int victim=-1, matched=Bot_ForceVictim(bin,&victim) && victim==bot.pullItem-1;
        if (BT_ON(PULL_ON_MOVE) && target && matched && item && !bot.forceCancel && bot.forceEnabled &&
            sithCollision_HasLOS(self,item,0)) {
            /* A fight is active with the item already marked: let go now. The
               key up throws it; the fight keeps the view, the chase the legs. */
            bot.forceBin=bot.forceTarget=-1;
            bot.pullItemPos=item->position; bot.pullPhase=3; bot.pullPhaseUntil=bot.now+1.5f;
            bot.tele.itemPulls++;
            Bot_PullMove(self,item,1);
            return 0;
        }
        if (item && (!target || combatLoose) && !bot.forceCancel && bot.forceEnabled && !Bot_ItemPullBusy(self) &&
            Bot_ItemPullable(self,item,range,0)) {
            Bot_PullMove(self,item,0); Bot_Aim(self,item->position,0);
            bot.keys[INPUT_FUNC_FIRE1]=bot.keys[INPUT_FUNC_FIRE2]=0;
            flex_t extraWait=target ? 0.25f : 0.5f;
            if (bot.now<bot.forceUntil || (!matched && bot.now<bot.forceUntil+extraWait)) { bot.keys[key]=1; return 1; }
            if (matched) { /* Release: the COG throws the item at the puller. */
                bot.forceBin=bot.forceTarget=-1;
                bot.pullItemPos=item->position; bot.pullPhase=3; bot.pullPhaseUntil=bot.now+1.5f;
                bot.tele.itemPulls++;
                return 1;
            }
        }
        /* The stock deselected handler stops the power without a cast. */
        if (self->actorParams.pPlayer->curPower==bin) {
            if (!bot.forceCancel) bot.tele.pullCancels++;
            bot.keys[key]=1;
            bot.keys[INPUT_FUNC_NEXTSKILL]=!bot.previous[INPUT_FUNC_NEXTSKILL];
            bot.forceCancel=1; return 1;
        }
        bot.forceBin=bot.forceTarget=-1; bot.forceCancel=0;
        Bot_EndItemPull(self,"cancel"); return 0;
    }
    if (bot.pullPhase==3) {
        if (!item) {
            /* Gone: a flying item covers ground fast between frames, so the
               catcher is whoever was nearest its last position. */
            flex_t mine=Bot_Distance(self->position,bot.pullItemPos);
            int caught=mine<1.5f;
            for (unsigned i=0;caught && i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
                SithThing *peer=jkPlayer_playerInfos[i].pLocalPlayer;
                if (peer && peer!=self && peer->type==SITH_THING_PLAYER &&
                    Bot_Distance(peer->position,bot.pullItemPos)<mine) caught=0;
            }
            bot.tele.itemCaught+=caught;
            Bot_EndItemPull(self,caught ? "caught" : "gone"); return 0;
        }
        bot.pullItemPos=item->position;
        if ((target && !BT_ON(PULL_ON_MOVE)) || bot.now>=bot.pullPhaseUntil || Bot_ItemPullBusy(self)) {
            Bot_EndItemPull(self,target && !BT_ON(PULL_ON_MOVE) ? "fight" : "missed"); return 0;
        }
        Bot_PullMove(self,item,1);
        if (target) return 0; /* the fight keeps the view and the Force */
        Bot_Aim(self,item->position,0);
        return 1;
    }
    bot.pullItem=bot.pullPhase=0;
    return 0;
}

static void Bot_ForceTick(SithThing *self, SithThing *target, flex_t aimError)
{
    bot.forceAvoid=0;
    /* Deadly Sight has no cancellation handler. New casts are forbidden in
       peace/team play; a preexisting effect keeps its ordinary lifetime. */
    if (sithInventory_IsInventoryActivated(self,SITHBIN_F_DEADLYSIGHT) &&
        (!bot.forceEnabled || bot.fistsPeace || (sithNet_MultiModeFlags&MULTIMODEFLAG_TEAMS))) {
        Bot_ForceLookAway(self); return;
    }
    if (bot.pullItem && Bot_ItemPullTick(self,target)) return;
    if (bot.forceBin>=0) {
        int bin=bot.forceBin, key=Bot_PowerKey(bin);
        int hostile=Bot_HostileForce(bin);
        int allowed=bot.forceEnabled && (!hostile ||
            (Bot_EnemyAllowed(self,bot.forceTarget) &&
             sithCollision_HasLOS(self,jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer,0) &&
             Bot_HostileForceSafe(self,jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer,bin)));
        if (allowed && Main_bMotsCompat) {
            if (Bot_MotsInForceBubble(self)) allowed=0;
            else if (hostile && jkBotMots_TargetedPower(bin)) {
                SithThing *intended=jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer;
                if (!intended || Bot_MotsInForceBubble(intended) ||
                    Bot_Distance(self->position,intended->position)>Bot_ForceRange(self,bin))
                    allowed=0;
                else if ((bin==SITHBIN_F_PUSH || bin==SITHBIN_F_CHAINLIGHT || bin==SITHBIN_F_PULL) &&
                         Bot_EnemyAbsorbing(intended))
                    allowed=0;
                else if (jkBotMots_HoldPower(bin) && !bot.routeAim)
                    Bot_Aim(self,intended->position,1);
            }
        }
        if (allowed && bot.competitiveForce && bin==SITHBIN_F_PULL) {
            SithThing *intended=jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer;
            int victim=-1;
            int hasVic=Bot_ForceVictim(bin,&victim);
            if (hasVic && victim>=0 && (uint32_t)victim!=intended->idx) {
                SithThing *vt=Bot_NavThing(victim);
                int vslot=vt ? Bot_PlayerSlot(vt) : -1;
                if (vslot>=0 && Bot_ProtectedPlayer(self,vslot)) allowed=0;
            }
            BotPeer *peer=Bot_Peer(bot.forceTarget);
            if (allowed) allowed=peer && !Bot_EnemyAbsorbing(intended) &&
                peer->pullThingIdx==intended->idx && peer->pullPendingWeapon &&
                peer->pullPendingWeapon==Bot_PullWeapon(intended) &&
                Bot_Distance(self->position,intended->position)<=Bot_ForceRange(self,bin) &&
                (bot.now<bot.forceUntil || (hasVic && victim>=0 && (uint32_t)victim==intended->idx));
        }
        if (allowed && bot.competitiveForce && bin==SITHBIN_F_GRIP) {
            SithThing *intended=jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer;
            int victim=-1;
            if (Bot_ForceVictim(bin,&victim) && victim>=0 && (uint32_t)victim!=intended->idx) {
                SithThing *vt=Bot_NavThing(victim);
                int vslot=vt ? Bot_PlayerSlot(vt) : -1;
                if (vslot>=0 && Bot_ProtectedPlayer(self,vslot)) allowed=0;
            }
            if (allowed) allowed=!(self->actorParams.flags&SITH_AF_CONTROLSDISABLED) &&
                !Bot_EnemyProtected(intended) && !Bot_EnemyAbsorbing(intended) &&
                Bot_GripIdentityMatches(bot.forceTarget) &&
                Bot_Distance(self->position,intended->position)<=Bot_ForceRange(self,bin)+(bot.now<bot.forceUntil ? 0.20f : 0.0f) &&
                (bot.now<bot.forceUntil || Bot_GripMarkerMatches());
        }
        if (allowed && bot.competitiveForce && bin==SITHBIN_F_BLINDING) {
            SithThing *intended=jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer;
            int victim=-1;
            if (Bot_ForceVictim(bin,&victim) && victim>=0 && (uint32_t)victim!=intended->idx) {
                SithThing *vt=Bot_NavThing(victim);
                int vslot=vt ? Bot_PlayerSlot(vt) : -1;
                if (vslot>=0 && Bot_ProtectedPlayer(self,vslot)) allowed=0;
            }
            if (allowed) allowed=!(self->actorParams.flags&SITH_AF_CONTROLSDISABLED) &&
                !Bot_EnemyBlindImmune(intended) && !Bot_EnemyAbsorbing(intended) &&
                Bot_Distance(self->position,intended->position)<=Bot_ForceRange(self,bin) &&
                (bot.now<bot.forceUntil || (Bot_ForceVictim(bin,&victim) && victim>=0 && (uint32_t)victim==intended->idx));
        }
        if (allowed && bin==SITHBIN_F_THROW) {
            SithThing *intended=jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer;
            int tv=-1;
            int hasVic=Bot_ForceVictim(bin,&tv);
            if (hasVic && tv>=0 && (uint32_t)tv!=intended->idx) {
                SithThing *vt=Bot_NavThing(tv);
                int vslot=vt ? Bot_PlayerSlot(vt) : -1;
                if (vslot>=0 && Bot_ProtectedPlayer(self,vslot)) allowed=0;
            }
            int liveCrates=0; flex_t liveMass=0.0f;
            int okNow=allowed && Bot_ForceThrowCheck(self,intended,&liveCrates,&liveMass);
            if (okNow) {
                bot.throwPlannedCrates=liveCrates;
                bot.throwPlannedMass=liveMass;
            }
            /* Only cancel once victim is locked (or wait expired) so brief mid-hold
               velocity/angle jitters never cause repeated look-away cancels. */
            if (allowed && hasVic && tv>=0 && (uint32_t)tv==intended->idx) {
                if (!okNow) allowed=0;
            } else if (allowed && bot.now>=bot.forceUntil) {
                allowed=0;
            }
        }
        if (allowed && bin==SITHBIN_F_LIGHTNING) {
            SithThing *intended=jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer;
            if (!intended || Bot_EnemyAbsorbing(intended) ||
                !sithCollision_HasLOS(self,intended,0) ||
                Bot_Distance(self->position,intended->position)>Bot_ForceRange(self,bin))
                allowed=0;
        }
        if (key<0) {
            if (bot.competitiveForce && bin==SITHBIN_F_PULL) Bot_FinishPull(self,0);
            bot.forceBin=-1; bot.forceTarget=-1; bot.forceCancel=0; return;
        }
        /* Throw's deselected only hides its marker. If victim is already -1,
           release immediately (0 mana, 0ms freeze, no look-away!). Only look
           away if a victim is currently locked so the 0.33s pulse clears it. */
        if ((!allowed || bot.forceCancel) && bin==SITHBIN_F_THROW) {
            int victim=-1;
            int hasVic=Bot_ForceVictim(bin,&victim);
            if (!bot.forceCancel) {
                bot.tele.throwCancels++;
                bot.nextThrowAt=bot.now+2.5f;
            }
            if (bot.now<bot.forceStart+1.25f && (!hasVic || victim>=0)) {
                bot.forceCancel=1;
                Bot_ForceLookAway(self);
                bot.keys[key]=1;
                return;
            }
            bot.forceBin=bot.forceTarget=bot.forceEffectBin=-1; bot.forceCancel=0; return;
        }
        /* Pull, grip, blind (and MotS Push / Chain Lightning) have deselected stop_power handlers. */
        int stopPower=(bin==SITHBIN_F_PULL || bin==SITHBIN_F_GRIP || bin==SITHBIN_F_BLINDING);
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat && (bin==SITHBIN_F_PUSH || bin==SITHBIN_F_CHAINLIGHT)) stopPower=1;
#endif
        if ((!allowed || bot.forceCancel) && hostile && stopPower) {
            if (self->actorParams.pPlayer->curPower==bin) {
                if (bin==SITHBIN_F_PULL && !bot.forceCancel) bot.tele.pullCancels++;
                bot.keys[key]=1;
                bot.keys[INPUT_FUNC_NEXTSKILL]=!bot.previous[INPUT_FUNC_NEXTSKILL];
                bot.forceCancel=1; return;
            }
            if (bot.competitiveForce && bin==SITHBIN_F_PULL) Bot_FinishPull(self,0);
            bot.forceBin=-1; bot.forceTarget=-1; bot.forceCancel=0; return;
        }
        /* Crisp early release for competitive Grip, Blinding & Throw the exact tick
           the stock 0.33s targetting pulse locks onto the intended victim.
           In MotS, 38 Push, 24 Pull, 31 Grip, 27 Blinding, and 39 Chain Lightning
           MUST hold at least JKBM_HOLD_MIN (0.38s) so SetPulse(0.33) fires first! */
        int earlyRelease=0;
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat && jkBotMots_HoldPower(bin)) {
            flex_t holdElapsed=bot.now-bot.forceStart;
            if (allowed && holdElapsed>=JKBM_HOLD_MIN) {
                int mv=-1;
                SithThing *intended=(bot.forceTarget>=0 && bot.forceTarget<JKPLAYER_NUM_INFOS) ?
                    jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer : NULL;
                int hasVic=Bot_ForceVictim(bin,&mv);
                if (!hasVic || (intended && mv>=0 && (uint32_t)mv==intended->idx))
                    earlyRelease=1;
                else if (holdElapsed<JKBM_HOLD_MAX+0.08f && bot.forceUntil<bot.now+0.04f)
                    bot.forceUntil=bot.now+0.04f;
            }
        } else
#endif
        if (allowed && bot.competitiveForce && bin==SITHBIN_F_GRIP &&
            bot.now>=bot.gripHoldStart+0.06f && Bot_GripMarkerMatches()) {
            earlyRelease=1;
        } else if (allowed && bot.competitiveForce && bin==SITHBIN_F_PULL &&
            bot.now>=bot.forceStart+0.10f) {
            /* Guard past activated:'s victim=-1 reset (stock force_pull.cog
               deactivated: on players does not clear victim=-1) so earlyRelease
               only fires on the fresh 0.33s targetting pulse. */
            int pv=-1;
            SithThing *intended=jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer;
            if (intended && Bot_ForceVictim(bin,&pv) && pv>=0 && (uint32_t)pv==intended->idx)
                earlyRelease=1;
        } else if (allowed && bot.competitiveForce && bin==SITHBIN_F_BLINDING) {
            int bv=-1;
            SithThing *intended=jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer;
            if (intended && Bot_ForceVictim(bin,&bv) && bv>=0 && (uint32_t)bv==intended->idx)
                earlyRelease=1;
        } else if (allowed && bin==SITHBIN_F_THROW && bot.throwPlannedCrates>0) {
            int tv=-1;
            SithThing *intended=jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer;
            if (intended && Bot_ForceVictim(bin,&tv) && tv>=0 && (uint32_t)tv==intended->idx)
                earlyRelease=1;
        }
        /* Stock force_jump.cog tap-cliff & dynamic overhang safety:
           - Non-tap controlled Force Jumps never release before 0.165s (so frame
             jitter never triggers the <0.15s tap-to-max-rank ceiling slam).
           - While walking/strafing during a non-nav Force Jump charge, if we move
             under a lower ceiling, cap forceUntil immediately to safeHold. */
        if (bin==SITHBIN_F_JUMP && !bot.forceJumpTap) {
            flex_t elapsed=bot.now-bot.forceStart;
            if (elapsed<0.165f) {
                bot.keys[key]=1;
                return;
            }
            if (!nav.forceJumpPending && !nav.runPhase && !nav.runHeld && !bot.forceJumpTrade && bot.now<bot.forceUntil) {
                rdVector3 cn={0,0,-1};
                flex_t curH=Bot_MeasureCeilingClearance(self,self->physicsParams.vel,&cn);
                flex_t safeMax=Bot_SafeMaxForceJumpHold(self,curH,cn,0);
                if (elapsed>=safeMax) {
                    bot.forceUntil=bot.now;
                    bot.tele.fjCeilCapped++;
                }
            }
        }
        if (allowed && !earlyRelease && bot.now<bot.forceUntil) {
            bot.keys[key]=1;
            /* Stock Force power COGs run independently of weapon triggers; elite
               bots keep firing guns/saber while locking Pull/Grip/Blind/Lightning. */
            if (hostile && !bot.elite && bin!=SITHBIN_F_LIGHTNING)
                bot.keys[INPUT_FUNC_FIRE1]=bot.keys[INPUT_FUNC_FIRE2]=0;
            return;
        }
        if (bin==SITHBIN_F_PULL && bot.forceTarget>=0 && bot.forceTarget<JKPLAYER_NUM_INFOS &&
            jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer) {
            bot.tele.pulls++;
            bot.pullCheckSlot=bot.forceTarget; bot.pullCheckAt=bot.now+0.80f;
            bot.pullCheckWeapon=Bot_PullWeapon(jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer);
            bot.disarmStealUntil=bot.now+3.0f; bot.nextItemPull=0;
        }
        if (bin==SITHBIN_F_LIGHTNING &&
            bot.forceTarget>=0 && bot.forceTarget<JKPLAYER_NUM_INFOS) {
            SithThing *intended=jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer;
            if (intended && sithCollision_HasLOS(self,intended,0)) {
                bot.forceDmgCheckSlot=bot.forceTarget;
                bot.forceDmgCheckAt=bot.now+0.45f;
                bot.forceDmgCheckHp=intended->actorParams.health;
            }
            if (bot.nextForce>bot.now+0.25f)
                bot.nextForce=bot.now+0.25f;
        }
        if (bin==SITHBIN_F_GRIP && bot.competitiveForce) {
            int darkSurge=sithInventory_GetInventory(self,SITHBIN_S_DARK)==1;
            bot.gripSuperHold=0;
            bot.gripSuperNext=bot.now+(darkSurge ? 0.04f : 0.13f);
            BotPeer *peer=Bot_Peer(bot.forceTarget);
            SithThing *intended=(bot.forceTarget>=0 && bot.forceTarget<JKPLAYER_NUM_INFOS) ?
                jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer : NULL;
            if (peer && intended) { peer->lastForceHitAt=bot.now; peer->gripLastHp=intended->actorParams.health; }
        }
        if (bin==SITHBIN_F_BLINDING && bot.forceTarget>=0 && bot.forceTarget<JKPLAYER_NUM_INFOS) {
            bot.blindCheckSlot=bot.forceTarget; bot.blindCheckAt=bot.now+0.55f;
        }
        if (bin==SITHBIN_F_THROW && bot.forceTarget>=0 && bot.forceTarget<JKPLAYER_NUM_INFOS) {
            SithThing *intended=jkPlayer_playerInfos[bot.forceTarget].pLocalPlayer;
            bot.tele.throwCasts++;
            bot.tele.throwCrates+=bot.throwPlannedCrates;
            if (intended) {
                bot.throwCheckSlot=bot.forceTarget;
                bot.throwCheckAt=bot.now+0.50f;
                bot.throwCheckHp=intended->actorParams.health;
                bot.throwCheckKills=self->actorParams.pPlayer ? self->actorParams.pPlayer->numKills : 0;
                bot.throwCheckSuicides=jkPlayer_playerInfos[bot.forceTarget].numSuicides;
                bot.throwCheckMana=sithInventory_GetInventory(self,SITHBIN_FORCEMANA);
                bot.throwCheckCrates=bot.throwPlannedCrates;
                fprintf(stderr,"BOT_FORCE_THROW name=%s t=%.2f target=%d crates=%d mass=%.0f dist=%.2f target_hp=%.0f mana=%.0f\n",
                    bot.name,(double)bot.now,bot.forceTarget,bot.throwPlannedCrates,(double)bot.throwPlannedMass,
                    (double)Bot_Distance(self->position,intended->position),(double)intended->actorParams.health,
                    (double)bot.throwCheckMana);
                fflush(stderr);
            }
        }
        if (bot.competitiveForce && bin==SITHBIN_F_PULL) Bot_FinishPull(self,1);
        bot.forceBin=-1; bot.forceTarget=-1; return; /* Normal key release. */
    }
    int activeGrip=Bot_ActiveCompetitiveGrip(self);
    if (bot.forceEffectBin>=0 && bot.forceEffectBin!=SITHBIN_F_DEADLYSIGHT &&
        bot.forceEffectBin!=SITHBIN_F_THROW &&
        sithInventory_IsInventoryActivated(self,bot.forceEffectBin) &&
        (!bot.forceEnabled || !Bot_EnemyAllowed(self,bot.forceEffectTarget) ||
         (activeGrip && (!Bot_GripIdentityMatches(bot.forceEffectTarget) || !Bot_GripMarkerMatches())))) {
        if (self->actorParams.pPlayer->curPower==bot.forceEffectBin)
            bot.keys[INPUT_FUNC_NEXTSKILL]=!bot.previous[INPUT_FUNC_NEXTSKILL];
        else bot.forceEffectBin=-1;
        bot.gripSuperHold=0;
        return;
    }
    /* Stock Super-Grip via INPUT_FUNC_USESKILL: while force_grip.cog is active
       with a locked victim and curPower==31, pressing then releasing USESKILL
       bypasses binWait on deactivated: without sending deselected:, immediately
       re-firing SkillTarget(victim, player, 31, rank) and resetting count=0 +
       SetPulse(0.1). Keep weapons firing simultaneously and never touch NEXTSKILL! */
    if (activeGrip && bot.forceEnabled &&
        self->actorParams.pPlayer->curPower==SITHBIN_F_GRIP &&
        !(self->actorParams.flags&(SITH_AF_CONTROLSDISABLED|SITH_AF_BLIND)) &&
        Bot_GripIdentityMatches(bot.forceEffectTarget) && Bot_GripMarkerMatches()) {
        SithThing *gv=jkPlayer_playerInfos[bot.forceEffectTarget].pLocalPlayer;
        BotPeer *gp=Bot_Peer(bot.forceEffectTarget);
        int darkSurge=sithInventory_GetInventory(self,SITHBIN_S_DARK)==1;
        flex_t manaNow=sithInventory_GetInventory(self,SITHBIN_FORCEMANA);
        if (gv && sithCollision_HasLOS(self,gv,0) &&
            !Bot_EnemyProtected(gv) && !Bot_EnemyAbsorbing(gv) &&
            (darkSurge || manaNow>=50.0f)) {
            if (bot.gripSuperHold) {
                /* Release tick: sithInventory_HandleInvSkillKeys fires deactivated:! */
                bot.keys[INPUT_FUNC_USESKILL]=0;
                bot.gripSuperHold=0;
                bot.gripSuperNext=bot.now+(darkSurge ? 0.04f : 0.13f);
                bot.tele.superGrips++;
                if (gp) {
#ifdef TYPES_H
                    /* Stock JK multiplayer does not sync live remote HP changes
                       (remote actorParams.health is 0 or frozen at join HP); real
                       Absorb already broadcasts ForceAbsorb02.wav + +force_heal. */
                    if (!sithNet_isMulti &&
                        gv->actorParams.health>=gp->gripLastHp-0.5f && gp->gripLastHp>0.0f &&
                        !(gv->actorParams.flags&0x8u)) {
                        if (bot.now-bot.gripHoldStart>=0.70f && ++gp->gripNoDmgHits>=4)
                            gp->absorbUntil=Bot_Max(gp->absorbUntil,bot.now+8.0f);
                    } else {
                        gp->gripNoDmgHits=0;
                    }
#else
                    if (gv->actorParams.health>=gp->gripLastHp-0.5f && gp->gripLastHp>0.0f &&
                        !(gv->actorParams.flags&0x8u)) {
                        if (bot.now-bot.gripHoldStart>=0.70f && ++gp->gripNoDmgHits>=4)
                            gp->absorbUntil=Bot_Max(gp->absorbUntil,bot.now+8.0f);
                    } else {
                        gp->gripNoDmgHits=0;
                    }
#endif
                    gp->gripLastHp=gv->actorParams.health;
                    gp->lastForceHitAt=bot.now;
                }
            } else if (bot.now>=bot.gripSuperNext && !bot.previous[INPUT_FUNC_USESKILL]) {
                /* Press tick: sets sithInventory_bUnkPower=1 so next tick's release triggers deactivated:. */
                bot.keys[INPUT_FUNC_USESKILL]=1;
                bot.gripSuperHold=1;
            }
        } else {
            bot.gripSuperHold=0;
        }
    } else {
        bot.gripSuperHold=0;
    }
    if (bot.now<bot.nextForce) return;
    /* A grip or a wound is answered even while climbing out of water. */
    if (nav.waterExitUntil>0 && bot.now>=bot.grippedUntil && self->actorParams.health>65) return;
    if (bot.now<bot.grippedUntil) {
        /* Held by Grip: Protection refuses it outright; Absorb soaks its damage.
           Either comes before bacta, whose cooldown would delay them. */
        int absorbing=sithInventory_IsInventoryActivated(self,SITHBIN_F_ABSORB),
            protectedNow=sithInventory_IsInventoryActivated(self,SITHBIN_F_PROTECTION);
        if (bot.now>=bot.nextGripLog) {
            bot.nextGripLog=bot.now+1.0f;
            fprintf(stderr,"BOT_GRIPPED name=%s health=%.0f mana=%.0f absorb=%d/%d protection=%d/%d force=%d\n",bot.name,
                (double)self->actorParams.health,(double)sithInventory_GetInventory(self,SITHBIN_FORCEMANA),
                (int)sithInventory_GetInventory(self,SITHBIN_F_ABSORB),absorbing,
                (int)sithInventory_GetInventory(self,SITHBIN_F_PROTECTION),protectedNow,bot.forceEnabled);
            fflush(stderr);
        }
        if (bot.forceEnabled && BT_ON(ABSORB_RESERVE) && !absorbing && !protectedNow &&
            (Bot_RequestForce(self,SITHBIN_F_PROTECTION,0.1f,-1) || Bot_RequestForce(self,SITHBIN_F_ABSORB,0.1f,-1))) return;
    }
    /* Bacta is an inventory item, independent of the Force checkbox. */
    if (self->actorParams.health<=65 && sithInventory_IsInventoryAvailable(self,SITHBIN_BACTATANK) &&
        sithInventory_GetInventory(self,SITHBIN_BACTATANK)>0 &&
        self->actorParams.pPlayer->aItems[SITHBIN_BACTATANK].binWait<=sithTime_g_secGameTime) {
        int key=Bot_PowerKey(SITHBIN_BACTATANK);
        if (key>=0) { bot.keys[key]=1; bot.nextForce=bot.now+1.2f; return; }
    }
    if (nav.waterExitUntil>0) return; /* other powers wait for dry ground */
    if (BT_ON(ABSORB_RESERVE) && bot.now<bot.grippedUntil && bot.forceEnabled && !activeGrip) {
        /* Held by Grip: immediately break enemy Super-Grip + Heavy-Saber stunlock
           with Blinding whenever Absorb is active (or target has no Pullable gun)
           and mana >= 100, with NO health > 80 lockout! */
        int freeBlind=(sithInventory_GetInventory(self,SITHBIN_S_LIGHT)==1);
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat) freeBlind=(sithInventory_GetInventory(self,SITHBIN_S_DARK)==1);
#endif
        if (target && Bot_EnemyAllowed(self,Bot_PlayerSlot(target)) &&
            sithCollision_HasLOS(self,target,0) &&
            !Bot_EnemyBlindImmune(target) && !Bot_EnemyAbsorbing(target) &&
            Bot_Distance(self->position,target->position)<0.95f+sithInventory_GetInventory(self,SITHBIN_F_BLINDING) &&
            (sithInventory_IsInventoryActivated(self,SITHBIN_F_ABSORB) || !Bot_PullWeapon(target)) &&
            (freeBlind || sithInventory_GetInventory(self,SITHBIN_FORCEMANA)>=100.0f) &&
            Bot_RequestForce(self,SITHBIN_F_BLINDING,0.46f,Bot_PlayerSlot(target))) return;
        if (self->actorParams.health<=60.0f) Bot_RequestForce(self,SITHBIN_F_HEALING,0.1f,-1);
        return;
    }
    if (!bot.forceEnabled || activeGrip) return;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat && Bot_MotsForceCombat(self,target,aimError)) return;
#endif
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive() && Bot_SbxForceCombat(self,target,aimError)) return;
#endif
    if (self->actorParams.health<=60.0f && Bot_RequestForce(self,SITHBIN_F_HEALING,0.1f,-1)) return;
    if (
#ifdef JKBOT_MOTS_ACTIVE
        !Main_bMotsCompat &&
#endif
        !sithInventory_IsInventoryActivated(self,SITHBIN_F_SEEING) && Bot_NeedsSeeing(self) &&
        Bot_RequestForce(self,SITHBIN_F_SEEING,0.1f,-1)) { bot.tele.sightCasts++; return; }
    if (bot.now<bot.forceThreatUntil &&
        (Bot_RequestForce(self,SITHBIN_F_ABSORB,0.1f,-1) || Bot_RequestForce(self,SITHBIN_F_PROTECTION,0.1f,-1))) return;
    int engaged=target && Bot_EnemyAllowed(self,Bot_PlayerSlot(target)) &&
        sithCollision_HasLOS(self,target,0);
    if (bot.competitiveForce && engaged
#ifdef JKBOT_SBX_ACTIVE
        && !Bot_SbxActive()
#endif
        && Bot_RequestForce(self,SITHBIN_F_ABSORB,0.1f,-1)) return;
    /* Proactive Force Protection whenever available (e.g. Light Master bin 29):
       300 HP Force Armor + Grip immunity with no activation mana gate! */
    if ((bot.elite && (engaged || bot.now<bot.hurtUntil || bot.dodgeBy>bot.now)) ||
        (bot.now<bot.hurtUntil && self->actorParams.health<75)) {
        if (Bot_RequestForce(self,SITHBIN_F_PROTECTION,0.1f,-1)) return;
    }
    if (self->actorParams.health<35 && Bot_RequestForce(self,SITHBIN_F_PERSUASION,0.1f,-1)) return;
    if (!target || !Bot_EnemyAllowed(self,Bot_PlayerSlot(target))) {
        Bot_TryItemPull(self,0);
        if (bot.pullItem) return;
        if (!bot.competitiveForce && bot.routePos<bot.routeCount && bot.route[bot.routePos]>=0 && bot.route[bot.routePos]<bot.nNodes) {
            BotNode here={0}; here.pos=self->position; here.sector=self->sector;
            BotNode *goal=&bot.nodes[bot.route[bot.routePos]]; int drop=0;
            /* Speed only for a verified straight supported walking segment. */
            if (Bot_Distance(here.pos,goal->pos)>2.0f && Bot_Walkable(&here,goal,&drop) && !drop
#ifdef JKBOT_SBX_ACTIVE
                && (!Bot_SbxActive() || sithInventory_GetInventory(self,SITHBIN_FORCEMANA)>=60.0f)
#endif
               )
                Bot_RequestForce(self,SITHBIN_F_SPEED,0.1f,-1);
        }
        return;
    }
    flex_t distance=Bot_Distance(self->position,target->position);
    /* Proactive Force Seeing ONLY when directly engaging an opponent we KNOW
       can use Blind (observed ForceBlind01.wav or blinded by them), avoiding
       wasted mana against Dark Side / non-Blind opponents. */
    {
        BotPeer *targetPeer=Bot_Peer(Bot_PlayerSlot(target));
        if (
#ifdef JKBOT_MOTS_ACTIVE
            !Main_bMotsCompat &&
#endif
#ifdef JKBOT_SBX_ACTIVE
            !Bot_SbxActive() &&
#endif
            distance<=5.5f && targetPeer && targetPeer->knownBlinder &&
            !sithInventory_IsInventoryActivated(self,SITHBIN_F_SEEING) &&
            sithCollision_HasLOS(self,target,0) &&
            (sithInventory_GetInventory(self,SITHBIN_S_DARK)==1 ||
             sithInventory_GetInventory(self,SITHBIN_FORCEMANA)>=140.0f) &&
            Bot_RequestForce(self,SITHBIN_F_SEEING,0.1f,-1)) {
            bot.tele.sightCasts++;
            return;
        }
    }
    /* Mid-combat Force-Pull recovery of high-value loose dropped weapons (our
       own just-disarmed gun or an enemy's dropped heavy gun) within Pull range!
       Do not let grabbing an enemy's dropped gun preempt an immediate Grip lock
       or Grip closing window when we are armed and the enemy is inside 1.85 JKU. */
    int gripWindowNow=distance<=1.85f && !Bot_EnemyProtected(target) && !Bot_EnemyAbsorbing(target) &&
        sithInventory_GetInventory(self,SITHBIN_F_GRIP)>0 &&
        Bot_ForceReady(self,SITHBIN_F_GRIP,Bot_ForceCost(self,SITHBIN_F_GRIP));
    if (!bot.pullItem && bot.now>=bot.nextItemPull &&
        (bot.now<bot.disarmedUntil || (!gripWindowNow && (bot.now<bot.disarmStealUntil || distance>0.65f)))) {
        Bot_TryItemPull(self,1);
        if (bot.pullItem) return;
    }
    /* Stock Grip/Pull/Blinding cones are 70-80 deg (+-35..40 deg): allow wide-cone
       close-quarters Force locks up to 22 deg (fast Force-Speed strafing & saber
       yaw-accel) while keeping narrow-cone powers strictly gated below. */
    if (aimError>22.0f || (!bot.elite && bot.now<bot.reactionUntil) ||
        !sithCollision_HasLOS(self,target,0) || Bot_PeacefulNear(self,self->position,8.0f)) return;
    /* RED_TACTICS_V2 Head 2 (force_offense_bias): when loaded and conservative
       (act==0), keep a 65-mana reserve for Heal/Absorb/Jump instead of spending
       on offensive casts. Dark Side has no Absorb/Heal: do not starve 50-mana
       Grip inside close range. */
    int darkGripNow=distance<=1.05f && sithInventory_GetInventory(self,SITHBIN_F_GRIP)>0 &&
        sithInventory_GetInventory(self,SITHBIN_F_ABSORB)<=0 &&
        !Bot_EnemyProtected(target) && !Bot_EnemyAbsorbing(target);
    if (botTacticsV2ForceConserve && !darkGripNow &&
        sithInventory_GetInventory(self,SITHBIN_FORCEMANA)<65.0f) return;
    int slot=Bot_PlayerSlot(target);
    int enemies=0;
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++)
        if (Bot_EnemyAllowed(self,(int)i) &&
            Bot_Distance(self->position,jkPlayer_playerInfos[i].pLocalPlayer->position)<4.0f) enemies++;
    if (enemies>=2 && distance<4 && aimError<=10.0f && Bot_RequestForce(self,SITHBIN_F_DEADLYSIGHT,0.1f,slot)) return;
    /* Debris-aware Force Throw priority: SITH_DAMAGE_IMPACT (~90 HP per mass=25
       crate) bypasses Absorb, Protection, and Shields!
       - Priority 1 (before Grip/Pull/Destruction): >= 2 clear-LOS crates aligned
         (instant ~180 raw HP delete!) OR enemy has Absorb/Protection/heavy shields
         or Sabers mode with >= 1 clear crate! */
    int throwCrates=0; flex_t throwMass=0.0f;
    int canThrow=distance<=3.30f && bot.now>=bot.nextThrowAt &&
        sithInventory_GetInventory(self,SITHBIN_F_THROW)>0 &&
        Bot_ForceThrowCheck(self,target,&throwCrates,&throwMass);
    if (canThrow && (throwCrates>=2 || Bot_EnemyAbsorbing(target) || Bot_EnemyProtected(target) ||
                     (target->actorParams.health>0.0f && target->actorParams.health<=92.0f) ||
                     (bot.sabersOnly && distance>=0.45f))) {
        if (Bot_RequestForce(self,SITHBIN_F_THROW,0.46f,slot)) return;
    }
    int motsTargetBubble=0, motsGripBlocked=0, motsPullBlocked=0;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) {
        int curSelfWep=sithInventory_GetCurrentWeapon(self);
        int selfArmedReal=!bot.sabersOnly && Bot_MotsHasAnyRangedGun(self) &&
            curSelfWep!=JKBM_BRYAR && !Bot_IsMeleeWeapon(curSelfWep);
        int pullW=Bot_PullWeapon(target);
        int targetHeavy=(pullW==JKBM_CONC || pullW==JKBM_RAIL || pullW==JKBM_SEEKER ||
                         pullW==JKBM_REPEATER || pullW==JKBM_CARBONITE || pullW==JKBM_SCOPE);
        motsTargetBubble=Bot_MotsInForceBubble(target);
        motsGripBlocked=motsTargetBubble || Bot_EnemyProtected(target) || Bot_EnemyAbsorbing(target) ||
            !Bot_MotsGripAllowedNow();
        /* In MotS Ranked Jedi ff-guns, all 4 bots have Pull: if armed bots pull
           each other's ST Rifles/Crossbows, every duel degenerates into Fists/Bryar!
           Only disarm-Pull when we lack a real gun and the enemy holds a heavy gun! */
        motsPullBlocked=motsTargetBubble || Bot_EnemyAbsorbing(target) ||
            selfArmedReal || !targetHeavy || !Bot_MotsPullAllowedNow(0,target);
    }
#endif
    /* Priority Pull disarm BEFORE Grip/Destruction when enemy holds a strong
       gun (Conc/Rail/Repeater), strictly skipping opponents with Absorb up. */
    int targetPullWep=Bot_PullWeapon(target);
#ifdef JKBOT_MOTS_ACTIVE
    int enemyStrongGun=Main_bMotsCompat
        ? (targetPullWep==JKBM_CONC || targetPullWep==JKBM_RAIL || targetPullWep==JKBM_SEEKER ||
           targetPullWep==JKBM_REPEATER || targetPullWep==JKBM_CARBONITE || targetPullWep==JKBM_SCOPE)
        : (targetPullWep==SITHBIN_CONCUSSION_RIFLE || targetPullWep==SITHBIN_RAIL_DETONATOR ||
           targetPullWep==SITHBIN_REPEATER);
#else
    int enemyStrongGun=(targetPullWep==SITHBIN_CONCUSSION_RIFLE ||
        targetPullWep==SITHBIN_RAIL_DETONATOR || targetPullWep==SITHBIN_REPEATER);
#endif
    int darkSurgeNow=sithInventory_GetInventory(self,SITHBIN_S_DARK)==1;
    int speedDownDry=BT_ON(SPEED_UPKEEP) && !darkSurgeNow &&
        sithInventory_GetInventory(self,SITHBIN_F_SPEED)>0 &&
        !sithInventory_IsInventoryActivated(self,SITHBIN_F_SPEED) &&
        self->sector && !(self->sector->flags&(SITH_SECTOR_UNDERWATER|SITH_SECTOR_USETHRUST|SITH_SECTOR_NOGRAVITY)) &&
        !Bot_ActuallyOnWaterSurface(self) &&
        !(self->physicsParams.flags&SITH_PF_CROUCHING) &&
        !(self->actorParams.flags&SITH_AF_IMMOBILE);
    flex_t pullRange=0.45f+sithInventory_GetInventory(self,SITHBIN_F_PULL)*0.5f;
    flex_t pullAimMax=(distance<=1.20f) ? 20.0f : 10.0f;
    if (enemyStrongGun && distance<pullRange && aimError<=pullAimMax && !motsPullBlocked && !Bot_EnemyAbsorbing(target) &&
        Bot_RequestForce(self,SITHBIN_F_PULL,0.46f,slot)) return;
    if (distance<=0.99f && !motsGripBlocked && !Bot_EnemyAbsorbing(target) &&
#ifdef JKBOT_SBX_ACTIVE
        (!Bot_SbxActive() || !Bot_SbxHasSaberThrow(self) || darkSurgeNow ||
         target->actorParams.health<=40.0f ||
         sithInventory_GetInventory(self,SITHBIN_FORCEMANA)>=150.0f) &&
#endif
        Bot_RequestForce(self,SITHBIN_F_GRIP,0.46f,slot)) return;
    if (!enemyStrongGun && distance<pullRange && aimError<=pullAimMax && !motsPullBlocked && !Bot_EnemyAbsorbing(target) &&
        Bot_RequestForce(self,SITHBIN_F_PULL,0.46f,slot)) return;
    /* Before spending 80-200 mana on Destruction/Lightning, keep Force Speed up
       on dry ground unless Dark Surge is active or we have a <=35 HP kill confirm! */
    if (speedDownDry && target->actorParams.health>35.0f &&
        Bot_ForceReady(self,SITHBIN_F_SPEED,Bot_ForceCost(self,SITHBIN_F_SPEED)) &&
        Bot_RequestForce(self,SITHBIN_F_SPEED,0.10f,-1)) return;
    /* Tightened Destruction: never cast into Absorb, require crisp aim (<=4 deg),
       and cap range by lateral target speed (<=5.0 JKU vs strafers, <=6.8 JKU vs
       slowed/grounded targets) so 7 JKU/s orbs connect instead of getting dodged. */
    if (distance>3.05f && !motsTargetBubble && !Bot_EnemyAbsorbing(target) &&
        aimError<=4.0f && Bot_SafeShot(self,target,target->position,2.8f,0) &&
#ifdef JKBOT_SBX_ACTIVE
        !Bot_SbxActive() &&
#endif
        (darkSurgeNow || !speedDownDry || sithInventory_GetInventory(self,SITHBIN_FORCEMANA)>=220.0f)) {
        rdVector3 toT=Bot_Sub(target->position,self->position);
        flex_t tLen=Bot_Horizontal(toT), latSpeed=0.0f;
        if (tLen>0.05f) {
            flex_t rx=-toT.y/tLen, ry=toT.x/tLen;
            latSpeed=fabsf(target->physicsParams.vel.x*rx + target->physicsParams.vel.y*ry);
        }
        int destSlow=(target->actorParams.flags&SITH_AF_IMMOBILE)!=0 ||
            (latSpeed<0.45f && (target->attach_flags!=0 || Bot_Horizontal(target->physicsParams.vel)<0.55f));
        flex_t destMaxDist=destSlow ? 6.80f : 5.00f;
        if (distance<=destMaxDist && Bot_RequestForce(self,SITHBIN_F_DESTRUCTION,0.1f,slot)) return;
    }
    if (canThrow && (darkSurgeNow ||
                     sithInventory_GetInventory(self,SITHBIN_FORCEMANA)>=55.0f)) {
        if (Bot_RequestForce(self,SITHBIN_F_THROW,0.46f,slot)) return;
    }
    /* Stock +force_lightning weaponParams.range is 1.50 JKU (sithWeapon.c);
       never cast vs Absorb, restrict to finishers (<=45 HP) when holding a
       strong gun, or when lacking a strong gun inside 1.45 JKU. */
    if (distance<=1.45f && aimError<=12.0f && !Bot_EnemyAbsorbing(target) && Bot_SafeShot(self,target,target->position,0,0.20f)) {
        flex_t manaNow=sithInventory_GetInventory(self,SITHBIN_FORCEMANA);
        int darkSurge=darkSurgeNow;
        int curW=sithInventory_GetCurrentWeapon(self);
#ifdef JKBOT_MOTS_ACTIVE
        int strongGun=!bot.sabersOnly && (Bot_IsConcussionWeapon(curW) || Bot_IsRailWeapon(curW) || Bot_IsRepeaterWeapon(curW));
        int allowJkLight=!Main_bMotsCompat;
#else
        int strongGun=!bot.sabersOnly &&
            (curW==SITHBIN_CONCUSSION_RIFLE || curW==SITHBIN_RAIL_DETONATOR || curW==SITHBIN_REPEATER);
        int allowJkLight=1;
#endif
        int isFinisher=(target->actorParams.health>0.0f && target->actorParams.health<=45.0f);
        int closeForGrip=distance<=0.98f && !motsGripBlocked && !Bot_EnemyProtected(target) &&
            !Bot_EnemyAbsorbing(target) && sithInventory_GetInventory(self,SITHBIN_F_GRIP)>0 &&
            (darkSurge || manaNow>=65.0f);
        int lightOk=strongGun
            ? (isFinisher && (darkSurge || manaNow>=110.0f))
            : (!closeForGrip && (darkSurge || manaNow>=(bot.sabersOnly ? 110.0f : 115.0f) ||
                                 (isFinisher && manaNow>=65.0f)));
        if (allowJkLight && lightOk) {
            flex_t holdDur=strongGun ? 0.36f : 0.40f;
            if (Bot_RequestForce(self,SITHBIN_F_LIGHTNING,holdDur,slot)) return;
        }
    }
    /* Prioritize Blinding when Absorb is active: in saber/fists fights where
       Pull has nothing to disarm, use a 160-mana reserve with no health > 80
       lockout; in gun fights keep the conservative 340-mana surplus gate. */
    if (distance<0.95f+sithInventory_GetInventory(self,SITHBIN_F_BLINDING) && aimError<=18.0f) {
        flex_t manaNow=sithInventory_GetInventory(self,SITHBIN_FORCEMANA);
        int lightSurge=(sithInventory_GetInventory(self,SITHBIN_S_LIGHT)==1);
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat) lightSurge=(sithInventory_GetInventory(self,SITHBIN_S_DARK)==1);
#endif
        int noPullTarget=!Bot_PullWeapon(target);
        if (lightSurge || (!Bot_AbsorbDown(self) &&
            ((noPullTarget && manaNow>=160.0f) ||
             (manaNow>=340.0f && self->actorParams.health>80.0f)))) {
            if (Bot_RequestForce(self,SITHBIN_F_BLINDING,0.46f,slot)) return;
        }
    }
    if (canThrow) Bot_RequestForce(self,SITHBIN_F_THROW,0.46f,slot);
}
