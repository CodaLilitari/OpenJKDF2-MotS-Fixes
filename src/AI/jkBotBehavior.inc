/* Copyright (c) 2026 Coda Lilitari. SPDX-License-Identifier: MIT
   Read-only observations of ordinary local game state. No game-rule writes. */
static int Bot_EnemyBase(SithThing *self, int slot)
{
    if (slot<0 || slot>=(int)jkPlayer_maxPlayers || slot>=JKPLAYER_NUM_INFOS) return 0;
    SithPlayer *p=&jkPlayer_playerInfos[slot]; SithThing *t=p->pLocalPlayer;
    if (!(p->flags&1) || !p->playerNetId || !t || t==self ||
        t->type!=SITH_THING_PLAYER || !t->sector ||
        (t->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED))) return 0;
    if (!Bot_CtfOpponent(self,slot)) return 0;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat && Bot_MotsKtfyActive()) {
        SithThing *carrier=Bot_MotsKtfyCarrier();
        /* Retail kfy_main.cog sets SetMultiModeFlags(0x7) [0x2 NO_FF ON, team=2]
           for Friendly KTFY and SetMultiModeFlags(0x5) + ClearMultiModeFlags(0x2)
           [0x1 TEAMS STILL ON, 0x2 OFF, team=0] for Unfriendly KTFY! Distinguish
           Friendly vs Unfriendly strictly by 0x2 (NO_FRIENDLY_FIRE), not 0x1! */
        int friendly=(sithNet_MultiModeFlags&0x2)!=0;
        return jkBotMots_KtfyMayAttack(friendly,
            self->actorParams.pPlayer ? (int)self->actorParams.pPlayer->teamNum : 0,
            (int)p->teamNum,carrier==self,carrier==t);
    }
#endif
    if (sithNet_MultiModeFlags&MULTIMODEFLAG_TEAMS) {
        if (!self->actorParams.pPlayer || self->actorParams.pPlayer->teamNum<=0 || p->teamNum<=0) return 0;
        return p->teamNum!=self->actorParams.pPlayer->teamNum;
    }
    return 1;
}
static int Bot_PlayerSlot(SithThing *thing)
{
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++)
        if ((jkPlayer_playerInfos[i].flags&1) && jkPlayer_playerInfos[i].playerNetId &&
            jkPlayer_playerInfos[i].pLocalPlayer==thing) return (int)i;
    return -1;
}
static BotPeer *Bot_Peer(int slot)
{
    if (slot<0 || slot>=JKPLAYER_NUM_INFOS) return NULL;
    SithPlayer *p=&jkPlayer_playerInfos[slot]; SithThing *t=p->pLocalPlayer;
    BotPeer *peer=&bot.peers[slot];
    if (!t || !p->playerNetId || !(p->flags&1)) { memset(peer,0,sizeof(*peer)); return NULL; }
    if (peer->netId!=p->playerNetId || peer->guid!=t->guid || peer->signature!=t->signature) {
        int keepBlinder=(peer->netId==p->playerNetId) ? peer->knownBlinder : 0;
        int keepDark=(peer->netId==p->playerNetId) ? peer->knownDark : 0;
        memset(peer,0,sizeof(*peer)); peer->netId=p->playerNetId;
        peer->guid=t->guid; peer->signature=t->signature; peer->weapon=-1;
        peer->knownBlinder=keepBlinder;
        peer->knownDark=keepDark;
    }
    return peer;
}
static int Bot_NameEquals(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b && tolower((unsigned char)*a)==tolower((unsigned char)*b)) { a++; b++; }
    return !*a && !*b;
}
/* curWeaponID is local inventory state. Only the normal synchronized weapon
   mesh identifies a remote weapon. Armed mode 0 also includes explosives. */
static int Bot_WeaponFromModel(const rdModel3 *model)
{
    static const char *models[]={"", "fistg.3do", "bryg.3do", "strg.3do", "detg.3do",
        "bowg.3do", "rptg.3do", "rldg.3do", "seqg.3do", "cong.3do", "sabg.3do"};
    if (!model) return -1;
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) return Bot_MotsWeaponFromModel(model->filename);
#endif
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) {
        int sbxWep=jkBotSbx_WeaponFromModel(model->filename);
        if (sbxWep>0) return sbxWep;
    }
#endif
    for (int i=1;i<=10;i++) if (Bot_NameEquals(model->filename,models[i])) return i;
    return -1;
}
static int Bot_IsPeaceful(SithThing *self, int slot)
{
    (void)self;
    if (!bot.fistsPeace) return 0;
    BotPeer *peer=Bot_Peer(slot);
    if (!peer || peer->hostileUntil>bot.now) return 0;
    SithThing *t=jkPlayer_playerInfos[slot].pLocalPlayer;
    int weapon=t->playerInfo ? Bot_WeaponFromModel(t->playerInfo->rd_thing.model3) : -1;
    return Bot_IsFistsWeapon(weapon) || (weapon<0 && peer->seenWeapon && Bot_IsFistsWeapon(peer->weapon));
}
static void Bot_Provoke(SithThing *self, SithThing *source, const char *reason)
{
    int slot=Bot_PlayerSlot(source);
    if (!bot.enabled || !bot.joined || !self || !Bot_EnemyBase(self,slot)) return;
    BotPeer *p=Bot_Peer(slot); if (!p) return;
    if (p->hostileUntil<=bot.now) {
        fprintf(stderr,"BOT_PROVOKED name=%s net=%u reason=%s seconds=15\n",bot.name,p->netId,reason);
        fflush(stderr);
    }
    p->hostileUntil=bot.now+15.0f; bot.nextScan=0; bot.hurtUntil=bot.now+2.5f;
    if (source) Bot_NoteEnemySeen(slot,source->position,0);
}
void jkBot_ObserveDamage(SithThing *victim, SithThing *source, flex_t damage)
{
    if (!bot.enabled || !bot.joined || victim!=sithPlayer_g_pLocalPlayerThing ||
        !isfinite(damage) || damage<=0) return;
    /* Never blame the nearest player for a fall, self-hit, or recycled parent. */
    for (int n=0;source && source->type!=SITH_THING_PLAYER && n<4;n++) {
        if (!source->pParent || source->pParent==source ||
            source->parentSignature!=source->pParent->signature) return;
        source=source->pParent;
    }
    if (source && source->type==SITH_THING_PLAYER) Bot_Provoke(victim,source,"damage");
}
void jkBot_ObserveSkill(SithThing *victim, SithThing *source, int bin)
{
    if (!bot.enabled || !bot.joined || victim!=sithPlayer_g_pLocalPlayerThing) return;
    if (bin==SITHBIN_F_PULL || bin==SITHBIN_F_BLINDING ||
        (bin>=SITHBIN_F_THROW && bin<=SITHBIN_F_DEADLYSIGHT) ||
        (bin>=SITHBIN_F_SABERTHROW && bin<=SITHBIN_F_CHAINLIGHT)) {
        Bot_Provoke(victim,source,"force_target"); bot.forceThreatUntil=bot.now+5.0f;
        if (!Main_bMotsCompat && bin>=SITHBIN_F_THROW && bin<=SITHBIN_F_DEADLYSIGHT && source) {
            int sslot=Bot_PlayerSlot(source);
            BotPeer *sp=sslot>=0 ? Bot_Peer(sslot) : NULL;
            if (sp) sp->knownDark=1;
        }
    }
    /* The stock Grip pulses every half second while it holds. */
    if (bin==SITHBIN_F_GRIP) {
        if (bot.grippedUntil<=bot.now) bot.tele.grips++;
        bot.grippedUntil=bot.now+0.8f;
    }
}
void jkBot_ObserveProjectile(SithThing *shooter, const SithThing *projectile, const rdVector3 *direction)
{
    SithThing *self=sithPlayer_g_pLocalPlayerThing;
    if (!bot.enabled || !bot.joined || !self || !shooter || !projectile || !direction ||
        projectile->type!=SITH_THING_WEAPON || projectile->weaponParams.damage<=0 ||
        !Bot_EnemyBase(self,Bot_PlayerSlot(shooter))) return;
    rdVector3 delta=Bot_Sub(self->position,shooter->position);
    flex_t distance=Bot_Len(delta), len=Bot_Len(*direction);
    if (len<0.001f || distance>20.0f || !sithCollision_HasLOS(shooter,self,0)) return;
    flex_t along=Bot_Dot(delta,*direction)/len;
    flex_t miss2=Bot_Dot(delta,delta)-along*along;
    flex_t margin=Bot_Max(0.16f,self->collideSize+0.08f);
    /* An explosive shot that will arrive in a moment and burst close by is
       worth a hop: note when it is due. */
    flex_t pace=Bot_Len(projectile->physicsParams.vel);
    /* Hostile Force projectile (+force_dest_p*, +force_lightning: damageType 0x8):
       flag forceThreatUntil immediately so Absorb/Protection flashes before impact. */
    if (along>0 && miss2<=1.8f*1.8f &&
        ((projectile->weaponParams.damageType&8u) ||
         (projectile->weaponParams.pExplosionTemplate &&
          (projectile->weaponParams.pExplosionTemplate->explosionParams.damageType&8u)))) {
        bot.forceThreatUntil=Bot_Max(bot.forceThreatUntil,bot.now+5.0f);
    }
    if (BT_ON(DODGE_JUMP) && along>0 && pace>0.5f && Bot_IsSplashWeaponThing(projectile) && miss2<=0.45f*0.45f) {
        flex_t due=along/pace;
        if (due>=0.30f && due<=1.6f) bot.dodgeBy=bot.now+due;
    }
    if (along>0 && miss2<=margin*margin) {
        int fist=0;
#ifdef SITH_DEBUG_STRUCT_NAMES
        fist=Bot_NameEquals(projectile->aName,"+punch");
#else
        /* The ordinary-client build retains template names. */
        fist=projectile->weaponParams.damage>0 && Bot_Len(projectile->physicsParams.vel)<0.01f;
#endif
        if (!fist || distance<0.70f) Bot_Provoke(self,shooter,fist ? "punch_attempt" : "incoming_fire");
    }
}
void jkBot_ObserveWeapon(SithThing *player, const rdModel3 *model)
{
    SithThing *self=sithPlayer_g_pLocalPlayerThing;
    if (!bot.enabled || !bot.joined || !self || !player) return;
    int slot=Bot_PlayerSlot(player), weapon=Bot_WeaponFromModel(model);
    BotPeer *p=Bot_Peer(slot); if (!p || weapon<0) return;
    if (p->pullPendingWeapon && weapon!=p->pullPendingWeapon) p->pullPendingWeapon=0;
    if (p->pullWeapon && weapon!=p->pullWeapon) {
        p->pullWeapon=0; p->pullRetryAt=p->pullRetryDelay=0;
    }
    if (p->seenWeapon && weapon!=p->weapon && Bot_EnemyBase(self,slot) &&
        Bot_Distance(player->position,self->position)<3.0f && sithCollision_HasLOS(self,player,0)) {
        if (bot.now-p->swapWindow>3.0f) { p->swapWindow=bot.now; p->swaps=0; }
        if (++p->swaps>=4) Bot_Provoke(self,player,"rapid_weapon_swaps");
    }
    p->weapon=weapon; p->seenWeapon=1;
}
static void Bot_ObservePeers(SithThing *self)
{
    int curKills=(self && self->actorParams.pPlayer) ? self->actorParams.pPlayer->numKills : 0;
    if (curKills>bot.lastKillCount) {
        bot.lastKillCount=curKills;
        bot.fragOverwatchUntil=bot.now+7.5f;
        bot.nextPlan=0;
    } else if (curKills<bot.lastKillCount) {
        bot.lastKillCount=curKills;
    }
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        BotPeer *p=Bot_Peer((int)i); if (!p) continue;
        SithThing *t=jkPlayer_playerInfos[i].pLocalPlayer;
        int isEnemy=(t && t!=self && t->type==SITH_THING_PLAYER &&
            (!(sithNet_MultiModeFlags&MULTIMODEFLAG_TEAMS) ||
             (self && self->actorParams.pPlayer && self->actorParams.pPlayer->teamNum>0 &&
              jkPlayer_playerInfos[i].teamNum>0 &&
              jkPlayer_playerInfos[i].teamNum!=self->actorParams.pPlayer->teamNum)));
        if (t->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED)) {
            if (isEnemy && bot.enemyWasAlive[i]) {
                bot.enemyDeadAt[i]=bot.now;
                bot.fragOverwatchUntil=Bot_Max(bot.fragOverwatchUntil,bot.now+7.5f);
            }
            bot.enemyWasAlive[i]=0;
            memset(p,0,sizeof(*p)); bot.seenSlotAt[i]=0; continue;
        }
        if (isEnemy && t->actorParams.health>0.0f) {
            if (!bot.enemyWasAlive[i]) bot.enemySpawnedAt[i]=bot.now;
            bot.enemyWasAlive[i]=1;
        }
        if (t->playerInfo) jkBot_ObserveWeapon(t,t->playerInfo->rd_thing.model3);
        int guardingNow=(t->actorParams.flags&0x2000u)!=0;
        if (p->saberLastGuard && !guardingNow) p->saberGuardDropAt=bot.now;
        p->saberLastGuard=guardingNow;
        if (t->flags&4u) p->protectUntil=Bot_Max(p->protectUntil,bot.now+0.5f);
        if (bot.now-p->lastBlock>0.25f) p->blockSince=0;
    }
}
static void Bot_ObserveBlock(SithThing *self, rdVector3 wanted)
{
    if (!bot.fistsPeace || Bot_Horizontal(self->physicsParams.vel)>0.15f) return;
    for (unsigned i=0;i<jkPlayer_maxPlayers && i<JKPLAYER_NUM_INFOS;i++) {
        if (!Bot_EnemyBase(self,(int)i) || !Bot_IsPeaceful(self,(int)i)) continue;
        SithThing *t=jkPlayer_playerInfos[i].pLocalPlayer;
        rdVector3 delta=Bot_Sub(t->position,self->position);
        flex_t d=Bot_Horizontal(delta), limit=self->collideSize+t->collideSize+0.12f;
        if (d<0.01f || d>limit || fabsf(delta.z)>0.20f ||
            Bot_Dot(delta,wanted)/d<0.70f || !sithCollision_HasLOS(self,t,0)) continue;
        BotPeer *p=Bot_Peer((int)i); if (!p) continue;
        if (!p->blockSince || bot.now-p->lastBlock>0.25f) p->blockSince=bot.now;
        p->lastBlock=bot.now;
        if (bot.now-p->blockSince>=3.0f) Bot_Provoke(self,t,"persistent_body_block");
    }
}
/* The manager atomically replaces this complete file. Bad edits keep old values. */
static int Bot_ReadBehavior(FILE *file, int *sabers, int *peace, int *force)
{
    char row[128]; unsigned seen=0; int values[4]={0}, rows=0;
    while (fgets(row,sizeof(row),file)) {
        if (++rows>16) return 0;
        size_t n=strlen(row); if (!n || (row[n-1]!='\n' && !feof(file))) return 0;
        while (n && (row[n-1]=='\n' || row[n-1]=='\r')) row[--n]=0;
        if (!n) continue;
        char *eq=strchr(row,'='); if (!eq) return 0; *eq++=0;
        int k=Bot_NameEquals(row,"version") ? 0 : Bot_NameEquals(row,"sabers_only") ? 1 :
            Bot_NameEquals(row,"fists_peace") ? 2 : Bot_NameEquals(row,"force_enabled") ? 3 : -1;
        if (k<0 || (seen&(1u<<k)) || (strcmp(eq,"0") && strcmp(eq,"1"))) return 0;
        values[k]=*eq-'0'; seen|=1u<<k;
    }
    if (ferror(file) || seen!=15 || values[0]!=1) return 0;
    *sabers=values[1]; *peace=values[2]; *force=values[3]; return 1;
}
static void Bot_ReloadBehavior(void)
{
    bot.nextBehavior=bot.now+1.0f;
    if (!*bot.behaviorFile) return;
    FILE *f=fopen(bot.behaviorFile,"r"); if (!f) return;
    int saber,peace,force; int ok=Bot_ReadBehavior(f,&saber,&peace,&force); fclose(f);
    if (!ok) return;
    /* Fists as a sign of peace is taken out for now: a disarmed opponent is
       still an opponent. The field is still read so existing files stay valid. */
    peace=0;
#ifdef JKBOT_SBX_ACTIVE
    if (Bot_SbxActive()) saber=1;
#endif
    if (saber!=bot.sabersOnly || peace!=bot.fistsPeace || force!=bot.forceEnabled) {
        bot.sabersOnly=saber; bot.fistsPeace=peace; bot.forceEnabled=force;
        bot.nextSelect=bot.nextScan=bot.nextPlan=0; bot.goal=-1;
        fprintf(stderr,"BOT_BEHAVIOR name=%s sabers_only=%d fists_peace=%d force_enabled=%d\n",bot.name,saber,peace,force);
        fflush(stderr);
    }
}
