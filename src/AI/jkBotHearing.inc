/* Perception of spatial playback requests. Anchors are estimates in world units.
   Only an active, attached weapon loop may sample a moving source again. */
enum { BOT_HEARD_MOVE=1, BOT_HEARD_WEAPON, BOT_HEARD_PROJECTILE, BOT_HEARD_ARRIVAL };
enum { BOT_HEARD_CAP=24, BOT_SOUND_LOOPS=12, BOT_ACOUSTIC_PORTALS=40 };

typedef struct BotHeard {
    jkBotHearing cue;
    flex_t first, last;
    int slot;
    uint32_t netId, guid, signature;
} BotHeard;

typedef struct BotSoundLoop {
    const sithSound *sound;
    uint32_t idx, signature;
    flex_t volume, nearRadius, farRadius, next;
    flex_t targetVolume, fadeStart, fadeEnd;
} BotSoundLoop;

static struct {
    BotHeard records[BOT_HEARD_CAP];
    BotSoundLoop loops[BOT_SOUND_LOOPS];
    const SithThing *listener;
    uint32_t guid, signature, netId;
} ears;

static void Bot_ResetHearing(void) { memset(&ears,0,sizeof(ears)); }

static SithThing *Bot_HearingListener(void)
{
    SithThing *self=sithPlayer_g_pLocalPlayerThing;
    if (!bot.enabled || !bot.joined || !bot.world || bot.world!=sithWorld_g_pCurrentWorld ||
        !self || !self->sector || !self->actorParams.pPlayer || self->type!=SITH_THING_PLAYER ||
        self->actorParams.health<=0 || self->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED)) {
        if (ears.listener) Bot_ResetHearing();
        return NULL;
    }
    uint32_t net=self->actorParams.pPlayer->playerNetId;
    if (ears.listener!=self || ears.guid!=self->guid || ears.signature!=self->signature || ears.netId!=net) {
        Bot_ResetHearing();
        ears.listener=self; ears.guid=self->guid; ears.signature=self->signature; ears.netId=net;
    }
    return self;
}

static int Bot_SoundKind(const SithThing *emitter, const sithSound *sound, int mode)
{
    if (mode==JKBOT_SOUND_MUZZLE) return BOT_HEARD_WEAPON;
    if (emitter && (emitter->type==SITH_THING_WEAPON || emitter->type==SITH_THING_EXPLOSION))
        return BOT_HEARD_PROJECTILE;
    if (emitter && emitter->type==SITH_THING_PLAYER) {
        if (mode>=SITH_SC_LWALKHARD && mode<=SITH_SC_LANDHURT) return BOT_HEARD_MOVE;
        if (mode>=SITH_SC_FIRE1 && mode<=SITH_SC_FIRE4) return BOT_HEARD_WEAPON;
    }
    if (emitter && emitter->type==SITH_THING_COG && emitter->moveType==SITH_MT_PATH)
        return BOT_HEARD_MOVE;
    if (Bot_NameEquals(sound->sound_fname,"ForceThrow01.wav")) return BOT_HEARD_ARRIVAL;
    return 0;
}

static int Bot_OwnAudio(const SithThing *emitter,const SithThing *self)
{
    for (int i=0;emitter && i<5;i++) {
        if (emitter==self) return 1;
        if (!emitter->pParent || emitter->parentSignature!=emitter->pParent->signature) break;
        emitter=emitter->pParent;
    }
    return 0;
}

static int Bot_AllyAudio(const SithThing *emitter,SithThing *self)
{
    if (!(sithNet_MultiModeFlags&MULTIMODEFLAG_TEAMS) || !emitter || !self) return 0;
    for (int i=0;emitter && i<5;i++) {
        if (emitter->type==SITH_THING_PLAYER && emitter!=self) {
            int slot=Bot_PlayerSlot((SithThing *)emitter);
            if (slot>=0 && !Bot_EnemyBase(self,slot)) return 1;
            return 0;
        }
        if (!emitter->pParent || emitter->parentSignature!=emitter->pParent->signature) break;
        emitter=emitter->pParent;
    }
    return 0;
}

typedef struct BotAcousticStep {
    SithSector *sector;
    SithSurfaceAdjoin *entry;
    rdVector3 point, firstPortal;
    flex_t length;
    int indirect, done;
} BotAcousticStep;

/* Prefer the straight line across an aperture. When the ray misses its convex
   polygon, use the doorway center as a coarse diffracted path. */
static int Bot_AcousticOpening(SithSurface *surface, rdVector3 from, rdVector3 source,
                               rdVector3 *opening, int *indirect)
{
    if (!surface || !bot.world->aVertices || !Bot_FaceCenter(surface,opening)) return 0;
    rdFace *face=&surface->surfaceInfo.face;
    rdVector3 direction=Bot_Sub(source,from);
    flex_t denominator=Bot_Dot(direction,face->normal);
    if (fabsf(denominator)>0.00001f) {
        flex_t t=Bot_Dot(Bot_Sub(*opening,from),face->normal)/denominator;
        if (t>=0 && t<=1) {
            rdVector3 point=Bot_Mix(from,source,t);
            int inside=1;
            for (unsigned i=0;i<face->numVertices;i++) {
                rdVector3 a=bot.world->aVertices[face->vertexPosIdx[i]];
                rdVector3 b=bot.world->aVertices[face->vertexPosIdx[(i+1)%face->numVertices]];
                rdVector3 edge=Bot_Sub(b,a), n=face->normal;
                rdVector3 side={edge.y*n.z-edge.z*n.y,edge.z*n.x-edge.x*n.z,edge.x*n.y-edge.y*n.x};
                if (Bot_Dot(Bot_Sub(point,a),side)*Bot_Dot(Bot_Sub(*opening,a),side)<-0.0000001f) { inside=0; break; }
            }
            if (inside) { *opening=point; return 1; }
        }
    }
    *indirect=1;
    return 1;
}

static int Bot_AcousticPath(SithThing *self,SithSector *sourceSector,rdVector3 source,
                            flex_t radius,rdVector3 *anchor,flex_t *length,int *indirect)
{
    flex_t direct=Bot_Distance(self->position,source);
    if (!isfinite(direct) || direct>radius || !sourceSector) return 0;
    *anchor=source; *length=direct; *indirect=0;
    if (sourceSector==self->sector) return 1;
    BotAcousticStep path[BOT_ACOUSTIC_PORTALS]={{0}};
    path[0].sector=self->sector; path[0].point=self->position;
    int count=1, edges=0, found=0;
    flex_t best=radius;
    for (;;) {
        int index=-1;
        for (int i=0;i<count;i++)
            if (!path[i].done && path[i].length<=best && (index<0 || path[i].length<path[index].length)) index=i;
        if (index<0) break;
        BotAcousticStep *step=&path[index]; step->done=1;
        if (step->sector==sourceSector) {
            flex_t distance=step->length+Bot_Distance(step->point,source);
            if (distance<=best) {
                best=distance; found=1; *indirect=step->indirect;
                *anchor=step->indirect ? step->firstPortal : source;
            }
            continue;
        }
        for (SithSurfaceAdjoin *a=step->sector->adjoins;a && ++edges<=192;a=a->next) {
            if (!a->sector || !a->mirror || !(a->flags&SITHSURF_ADJOIN_ALLOW_SOUND) ||
                !(a->mirror->flags&SITHSURF_ADJOIN_ALLOW_SOUND) || a->sector==self->sector) continue;
            rdVector3 point;
            int bent=step->indirect;
            if (!Bot_AcousticOpening(a->surface,step->point,source,&point,&bent)) continue;
            flex_t lengthToPortal=step->length+Bot_Distance(step->point,point);
            if (lengthToPortal+Bot_Distance(point,source)>best) continue;
            int next=1;
            while (next<count && path[next].entry!=a) next++;
            if (next==count) {
                if (count==BOT_ACOUSTIC_PORTALS) continue;
                count++;
            } else if (path[next].done || path[next].length<=lengthToPortal) continue;
            path[next]=(BotAcousticStep){a->sector,a,point,index ? step->firstPortal : point,lengthToPortal,bent,0};
        }
    }
    *length=best;
    return found;
}

static flex_t Bot_HearingLifetime(int kind)
{
    return kind==BOT_HEARD_MOVE ? 1.15f : kind==BOT_HEARD_PROJECTILE ? 0.85f : 1.65f;
}

static int Bot_HearingCurrent(BotHeard *r)
{
    if (!r->cue.kind || bot.now-r->last>Bot_HearingLifetime(r->cue.kind)) return 0;
    if (r->slot<0) return 1;
    if (sithNet_MultiModeFlags&MULTIMODEFLAG_TEAMS) {
        SithThing *self=sithPlayer_g_pLocalPlayerThing;
        if (!self || !Bot_EnemyBase(self,r->slot)) return 0;
    }
    BotPeer *p=Bot_Peer(r->slot);
    return p && p->netId==r->netId && p->guid==r->guid && p->signature==r->signature &&
        !(jkPlayer_playerInfos[r->slot].pLocalPlayer->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED));
}

static flex_t Bot_AttentionScore(BotHeard *r)
{
    flex_t age=bot.now-r->last;
    flex_t weight=r->cue.kind==BOT_HEARD_PROJECTILE ? 1.4f : r->cue.kind==BOT_HEARD_WEAPON ? 1.2f : 1;
    return weight*r->cue.strength*(1-age/Bot_HearingLifetime(r->cue.kind));
}

static void Bot_Hear(SithThing *self,SithThing *emitter,SithSector *sector,rdVector3 source,
                     flex_t volume,flex_t nearRadius,flex_t farRadius,int kind)
{
    if (Bot_AllyAudio(emitter,self)) return;
    rdVector3 anchor;
    flex_t distance;
    int indirect;
    if (!Bot_AcousticPath(self,sector,source,farRadius,&anchor,&distance,&indirect)) return;
    flex_t gain=Bot_Clamp(volume,0,1.5f);
    if (farRadius>nearRadius) gain*=1-Bot_Clamp((distance-nearRadius)/(farRadius-nearRadius),0,1);
    if (indirect) gain*=0.62f;
    if (gain<0.055f) return;
    gain=Bot_Min(gain,1);
    /* A fixed grid avoids recovering precise coordinates by averaging jitter
       across identical events. Never keep the true source position in memory. */
    flex_t grid=indirect ? 0.4f : gain>=0.55f ? 0.16f : 0.32f;
    anchor.x=(floorf(anchor.x/grid)+0.5f)*grid;
    anchor.y=(floorf(anchor.y/grid)+0.5f)*grid;
    anchor.z=(floorf(anchor.z/grid)+0.5f)*grid;
    int slot=emitter && emitter->type==SITH_THING_PLAYER ? Bot_PlayerSlot(emitter) : -1;
    BotPeer *peer=slot>=0 ? Bot_Peer(slot) : NULL;
    uint32_t signature=emitter ? emitter->signature : 0;
    int replace=0;
    flex_t lowest=1e20f, first=bot.now;
    for (int i=0;i<BOT_HEARD_CAP;i++) {
        BotHeard *r=&ears.records[i];
        int valid=Bot_HearingCurrent(r);
        if (valid && r->cue.kind==kind && r->slot==slot && r->signature==signature &&
            Bot_Distance(r->cue.position,anchor)<grid*2.2f && bot.now-r->last<0.32f) {
            replace=i; first=r->first; break;
        }
        flex_t score=valid ? Bot_AttentionScore(r) : -1;
        if (score<lowest) { replace=i; lowest=score; }
    }
    ears.records[replace]=(BotHeard){{kind,anchor,0,gain,indirect ? distance+grid : grid},first,bot.now,
        slot,peer ? peer->netId : 0,peer ? peer->guid : 0,signature};
    if (slot>=0 && Bot_EnemyBase(self,slot) && gain>=0.15f) Bot_NoteEnemySeen(slot,anchor,0);
    if (gain>=0.22f) bot.nextScan=bot.now;
}

static void Bot_RegisterAudioLoop(SithThing *thing,const sithSound *sound,flex_t volume,
                                  flex_t nearRadius,flex_t farRadius)
{
    int dest=-1;
    for (int i=0;i<BOT_SOUND_LOOPS;i++) {
        BotSoundLoop *loop=&ears.loops[i];
        if (loop->sound==sound && loop->idx==thing->idx && loop->signature==thing->signature) { dest=i; break; }
        if (!loop->sound && dest<0) dest=i;
    }
    if (dest>=0) ears.loops[dest]=(BotSoundLoop){sound,thing->idx,thing->signature,volume,nearRadius,farRadius,bot.now+0.09f,volume,bot.now,bot.now};
}

void jkBot_ObserveSound(SithThing *emitter,SithSector *sector,const rdVector3 *position,
    const sithSound *sound,flex_t volume,flex_t minRadius,flex_t maxRadius,int flags,int soundClass)
{
    if (!bot.enabled || !bot.joined || !sound || !position || !isfinite(volume) || volume<=0 ||
        !isfinite(minRadius) || !isfinite(maxRadius) || minRadius<0 || maxRadius<=0 ||
        maxRadius<minRadius || (flags&SITHSOUNDFLAG_AMBIENT_NOPAN)) return;
    SithThing *self=Bot_HearingListener();
    if (!self || Bot_OwnAudio(emitter,self) || Bot_AllyAudio(emitter,self)) return;
    /* Observe enemy defensive Force audio cues (stock Seeing/Absorb/Protection
       sounds played on the caster) so we never waste Blind/Grip/Lightning into
       an active counter. */
    if (emitter && emitter->type==SITH_THING_PLAYER) {
        int slot=Bot_PlayerSlot(emitter);
        BotPeer *peer=(slot>=0 && Bot_EnemyBase(self,slot)) ? Bot_Peer(slot) : NULL;
        if (peer) {
            if (Bot_NameEquals(sound->sound_fname,"ForceSee01.wav") ||
                Bot_NameEquals(sound->sound_fname,"ForceSee02.wav"))
                peer->blindImmuneUntil=Bot_Max(peer->blindImmuneUntil,bot.now+12.0f);
            else if (Bot_NameEquals(sound->sound_fname,"ForceBlind01.wav"))
                peer->knownBlinder=1;
            else if (Bot_NameEquals(sound->sound_fname,"ForceAbsorb02.wav"))
                peer->absorbUntil=Bot_Max(peer->absorbUntil,bot.now+12.0f);
            else if (Bot_NameEquals(sound->sound_fname,"ForceProtect01.wav") ||
                     Bot_NameEquals(sound->sound_fname,"ForceProtect02.wav"))
                peer->protectUntil=Bot_Max(peer->protectUntil,bot.now+15.0f);
            else if (!Main_bMotsCompat &&
                     (Bot_NameEquals(sound->sound_fname,"ForceGrip01.wav") ||
                      Bot_NameEquals(sound->sound_fname,"ForceLitning02.wav") ||
                      Bot_NameEquals(sound->sound_fname,"ForceDestruct01.wav") ||
                      Bot_NameEquals(sound->sound_fname,"ForceThrow01.wav") ||
                      Bot_NameEquals(sound->sound_fname,"ForceDSight01.wav") ||
                      Bot_NameEquals(sound->sound_fname,"ForceDSight02.wav")))
                peer->knownDark=1;
        }
    }
    int kind=Bot_SoundKind(emitter,sound,soundClass);
    if (!kind) return;
    const int followLoop=SITHSOUNDFLAG_FOLLOWSTHING|SITHSOUNDFLAG_LOOP;
    if ((flags&followLoop)==followLoop && soundClass>=0 && emitter && emitter->type==SITH_THING_WEAPON)
        Bot_RegisterAudioLoop(emitter,sound,volume,minRadius,maxRadius);
    if (!isfinite(position->x) || !isfinite(position->y) || !isfinite(position->z)) return;
    rdVector3 source=*position;
    if (!sector) {
        if (Bot_Distance(source,self->position)>maxRadius) return;
        sector=Bot_SectorAt(&source,self->sector);
    }
    Bot_Hear(self,emitter,sector,source,volume,minRadius,maxRadius,kind);
}

static flex_t Bot_LoopVolume(const BotSoundLoop *loop)
{
    if (bot.now>=loop->fadeEnd) return loop->targetVolume;
    flex_t t=(bot.now-loop->fadeStart)/(loop->fadeEnd-loop->fadeStart);
    return loop->volume+(loop->targetVolume-loop->volume)*Bot_Clamp(t,0,1);
}

void jkBot_AdjustSound(const sithPlayingSound *channel,flex_t volume,flex_t fadeSeconds)
{
    const int required=SITHSOUNDFLAG_LOOP|SITHSOUNDFLAG_FOLLOWSTHING;
    if (!bot.enabled || !channel || !channel->thing || (channel->flags&required)!=required ||
        !isfinite(volume) || !isfinite(fadeSeconds)) return;
    for (int i=0;i<BOT_SOUND_LOOPS;i++) {
        BotSoundLoop *loop=&ears.loops[i];
        if (loop->sound && loop->sound==channel->sound && loop->idx==channel->thing->idx &&
            loop->signature==channel->thing->signature) {
            loop->volume=Bot_LoopVolume(loop);
            loop->targetVolume=Bot_Clamp(volume,0,1.5f);
            loop->fadeStart=bot.now; loop->fadeEnd=bot.now+Bot_Max(0,fadeSeconds);
        }
    }
}

void jkBot_StopSound(const SithThing *emitter,const sithSound *sound)
{
    if (!bot.enabled || !emitter) return;
    if (emitter->type==SITH_THING_PLAYER && sound) {
        int slot=Bot_PlayerSlot((SithThing *)emitter);
        BotPeer *peer=slot>=0 ? Bot_Peer(slot) : NULL;
        if (peer) {
            if (Bot_NameEquals(sound->sound_fname,"ForceSee02.wav")) peer->blindImmuneUntil=0;
            else if (Bot_NameEquals(sound->sound_fname,"ForceProtect02.wav")) peer->protectUntil=0;
        }
    }
    for (int i=0;i<BOT_SOUND_LOOPS;i++) {
        BotSoundLoop *loop=&ears.loops[i];
        if (loop->idx==emitter->idx && loop->signature==emitter->signature && (!sound || sound==loop->sound))
            loop->sound=NULL;
    }
}

static void Bot_UpdateAudioLoops(SithThing *self)
{
    if (!Bot_HearingListener()) return;
    for (int i=0;i<BOT_SOUND_LOOPS;i++) {
        BotSoundLoop *loop=&ears.loops[i];
        if (!loop->sound) continue;
        if (loop->idx>=(unsigned)Bot_ThingCount()) { loop->sound=NULL; continue; }
        SithThing *t=&bot.world->aThings[loop->idx];
        if (t->signature!=loop->signature || t->type!=SITH_THING_WEAPON ||
            !t->sector || t->flags&(SITH_TF_DEAD|SITH_TF_DISABLED|SITH_TF_DESTROYED)) { loop->sound=NULL; continue; }
        if (bot.now>=loop->next) {
            loop->next=bot.now+0.09f;
            flex_t volume=Bot_LoopVolume(loop);
            if (volume>0) Bot_Hear(self,t,t->sector,t->position,volume,loop->nearRadius,loop->farRadius,BOT_HEARD_PROJECTILE);
        }
    }
}

static BotHeard *Bot_Attention(void)
{
    BotHeard *best=NULL;
    flex_t bestScore=0;
    for (int i=0;i<BOT_HEARD_CAP;i++) {
        BotHeard *r=&ears.records[i];
        if (!Bot_HearingCurrent(r)) { r->cue.kind=0; continue; }
        flex_t score=Bot_AttentionScore(r);
        if (score>bestScore) { best=r; bestScore=score; }
    }
    return best;
}

int jkBot_GetHearing(jkBotHearing *out)
{
    if (!out) return 0;
    memset(out,0,sizeof(*out));
    if (!Bot_HearingListener()) return 0;
    BotHeard *r=Bot_Attention();
    if (!r) return 0;
    *out=r->cue;
    out->age=bot.now-r->last;
    return 1;
}

static int Bot_InvestigateSound(SithThing *self)
{
    if (Bot_ObjectiveUrgent(self) || Bot_NavigationWaiting(self)) return 0;
    BotHeard *r=Bot_Attention();
    if (!r || bot.now-r->first<(r->cue.strength>=0.35f ? 0.05f : 0.12f)) return 0;
    /* A projectile cue has no movement of its own. Keep making route
       progress after a costly supply dive while still attending to the cue. */
    if (r->cue.kind==BOT_HEARD_PROJECTILE && Bot_DeferSupplyApproaches(self) &&
        (!(self->sector->flags&SITH_SECTOR_UNDERWATER) || Bot_OnDeferredCrossing())) {
        Bot_Navigate(self);
        if (bot.routeMode==BOT_ROUTE_SWIM || bot.routeMode==BOT_ROUTE_WATER_ENTRY) bot.routeAim=1;
    }
    rdVector3 d=Bot_Sub(r->cue.position,self->position);
    flex_t error=Bot_Aim(self,r->cue.position,1);
    /* A CTF defender stationed near home base turns to pre-aim nearby raiders
       without walking off the flag tower to chase distant footsteps. */
    int holdBase=nav.ctf && nav.objective==BOT_OBJECTIVE_DEFEND && nav.objectiveValid &&
        Bot_Horizontal(Bot_Sub(self->position,nav.objectivePos))<3.5f;
    if (!holdBase && error<45 && Bot_Horizontal(d)>0.28f && r->cue.kind!=BOT_HEARD_PROJECTILE) {
        bot.moveRun=bot.moveBoost=BT_ON(ALWAYS_RUN);
        Bot_Move(self,d,0);
    }
    return 1;
}
