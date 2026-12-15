/* Original Jedi High School arrival walk + generalized static-fixture recovery
   over fall-death sectors. Live collision and standing fixtures qualify every step.
   No map bytes or artwork are distributed here. */
#ifdef _WIN32
#include <process.h>
#define HINT_PID() ((long)_getpid())
#else
#include <unistd.h>
#define HINT_PID() ((long)getpid())
#endif
#define ENTRY_MAP_SHA "90e2641a58e0ec0102355dca9d3ec5eb55c4cbc9945a427227dcc8244885619d"
#define ENTRY_ROUTE_SHA "c9a86f5b438146d8f7c27d76f90af1d253ead33e1e0d47b748a310aad2b1f92c"
typedef struct { int sector, fixture; rdVector3 pos; } HintPoint;
static const HintPoint entryPoints[] = {
    {5, 184, {-0.605f, -12.300f, 0.120f}},
    {5, 184, {-0.605f, -12.055f, 0.120f}},
    {5, 183, {-0.605f, -11.795f, 0.137f}},
    {5, 183, {-0.605f, -11.480f, 0.137f}},
    {5, 182, {-0.605f, -10.830f, 0.132f}},
    {5, 182, {-0.605f, -10.535f, 0.132f}},
    {5, 181, {-0.605f, -9.900f, 0.132f}},
    {5, 181, {-0.605f, -9.495f, 0.132f}},
    {5, 181, {-0.605f, -9.230f, 0.132f}},
    {7, -1, {-0.605f, -8.855f, 0.120f}},
};
enum { ENTRY_POINTS=sizeof(entryPoints)/sizeof(entryPoints[0]) };
static struct {
    int ready, announced, life, active, seq, done, trace;
    flex_t nextLog;
    rdVector3 last;
} hint;

static void Hint_NewWorld(void)
{
    memset(&hint,0,sizeof(hint));
    hint.trace=getenv("ADJOIN_RED_TRACE") || getenv("JK_BOT_NAV_OBSERVE");
    if (!bot.world || !Bot_NameIs(bot.world->map_jkl_fname,"jhs.jkl") || !std_g_pHS) return;
    char path[72],digest[65]={0};
    snprintf(path,sizeof(path),"jkl%c%s",LEC_PATH_SEPARATOR_CHR,bot.world->map_jkl_fname);
    stdFile_t file=std_g_pHS->fileOpen(path,"rb");
    if (!file) return;
    if (std_g_pHS->fileSize(file)==597187) {
        unsigned char *bytes=malloc(597187);
        if (bytes && std_g_pHS->fileRead(file,bytes,597187)==597187) jkBotBrain_Sha256Hex(bytes,597187,digest);
        free(bytes);
    }
    std_g_pHS->fileClose(file);
    if (strcmp(digest,ENTRY_MAP_SHA)) return;
    for (int i=0;i<ENTRY_POINTS;i++) {
        const HintPoint *p=&entryPoints[i];
        if (p->sector<0 || p->sector>=(int)bot.world->numSectors) return;
        if (p->fixture<0) continue;
        SithThing *fixture=Bot_NavThing(p->fixture);
        if (!Bot_StaticFixture(fixture) || !(fixture->flags&SITH_TF_STANDABLE) ||
            !fixture->sector || (int)fixture->sector->id!=p->sector) return;
    }
    hint.ready=1;
}

static void Hint_Log(SithThing *self,const char *phase,const char *status,int fixture)
{
    if (!hint.trace) return;
    rdVector3 goal=entryPoints[hint.seq].pos;
    fprintf(stderr,"BOT_ROUTE_HINT phase=%s status=%s name=%s pid=%ld t=%.3f life=%d map_sha=%s hint_sha=%s seq=%d sector=%u fixture=%d pos=%.5f,%.5f,%.5f goal=%.5f,%.5f,%.5f fwd=%.5f slide=%.5f\n",
        phase,status,bot.name,HINT_PID(),(double)bot.now,hint.life,ENTRY_MAP_SHA,ENTRY_ROUTE_SHA,hint.seq,(unsigned)self->sector->id,fixture,
        (double)self->position.x,(double)self->position.y,(double)self->position.z,
        (double)goal.x,(double)goal.y,(double)goal.z,(double)bot.axes[INPUT_FUNC_FORWARD],(double)bot.axes[INPUT_FUNC_SLIDE]);
}

/* Local recovery from verified static footing in fall-death sectors. */
static int Platform_Step(SithThing *self, rdVector3 dir, rdVector3 *ahead,
                         int *nextFixture, int *probes, int *unsupported)
{
    const flex_t step=0.04f;
    flex_t distance=0.22f+Bot_Min(0.24f,0.16f*Bot_Horizontal(self->physicsParams.vel));
    int count=(int)ceilf(distance/step);
    SithSector *hintSector=self->sector;
    rdVector3 previous=self->position;
    for (int n=1;n<=count;n++) {
        rdVector3 pos={self->position.x+dir.x*step*n,self->position.y+dir.y*step*n,previous.z+0.055f};
        rdVector3 floor; SithSector *sector; int fixture=-1;
        for (int lane=-1;lane<=1;lane++) {
            rdVector3 probe=pos,foot; SithSector *on=NULL;int id=-1;
            probe.x-=lane*dir.y*self->moveSize*0.65f;
            probe.y+=lane*dir.x*self->moveSize*0.65f;
            ++*probes;
            flex_t maxStepDz=0.065f;
#ifdef JKBOT_MOTS_ACTIVE
            if (Main_bMotsCompat) maxStepDz=0.15f;
#endif
            if (!Bot_StandingFloor(probe,hintSector,BOT_FOOT_HEIGHT+0.18f,&foot,&on,1,&id,0) ||
                fabsf(foot.z-previous.z)>maxStepDz) { ++*unsupported;return 0; }
            if (!lane) { floor=foot;sector=on;fixture=id; }
        }
        if (!Bot_Clear(self,hintSector,previous,floor,self->collideSize*0.85f,0)) return 0;
        hintSector=sector; previous=floor; *nextFixture=fixture;
    }
    *ahead=previous; return 1;
}

static int Platform_Heading(SithThing *self,rdVector3 *dir)
{
    flex_t best=1e20f; int sector=-1; rdVector3 goal={0};
    for (SithSurfaceAdjoin *a=self->sector->adjoins;a;a=a->next) {
        rdVector3 p;
        if (!(a->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) || (a->flags&SITHSURF_ADJOIN_ALLOW_AI_ONLY) ||
            !Bot_SectorSafe(a->sector) || !a->surface || !Bot_FaceCenter(a->surface,&p)) continue;
        flex_t d=Bot_Distance(p,self->position);
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat) {
            /* Prefer level safe doorways (e.g. k1 sec 141 pad 115 -> doorway at z~-0.13)
               over distant high balconies or deep chasm portals. */
            d=Bot_Horizontal(Bot_Sub(p,self->position))+4.0f*fabsf(p.z-self->position.z);
        }
#endif
        if (d<best) {best=d;goal=p;sector=(int)a->sector->id;}
    }
    if (sector<0) return -1;
    if (nav.ctf && nav.objectiveValid) goal=nav.objectivePos;
    rdVector3 toward=Bot_Sub(goal,self->position);
    flex_t length=Bot_Horizontal(toward);
    if (length<0.01f) return -1;
    *dir=(rdVector3){toward.x/length,toward.y/length,0};
    best=1e20f;
    rdVector3 exitDirection=*dir;
    for (SithThing *t=self->sector->pFirstThingInSector;t;t=t->pNextThingInSector) {
        if (t==self->attachedThing || !Bot_StaticFixture(t) || !(t->flags&SITH_TF_STANDABLE)) continue;
#ifdef JKBOT_MOTS_ACTIVE
        if (Main_bMotsCompat && t->position.z<self->position.z-0.12f) continue;
#endif
        rdVector3 v=Bot_Sub(t->position,self->position); flex_t d=Bot_Horizontal(v);
        if (d<0.08f || d>1.8f || d>=length || fabsf(v.z)>0.45f ||
            v.x*exitDirection.x+v.y*exitDirection.y<0.72f*d || d>=best) continue;
        best=d; *dir=(rdVector3){v.x/d,v.y/d,0};
    }
    return sector;
}

static int Platform_Recover(SithThing *self)
{
    static flex_t nextLog; static SithWorld *world;
    int goalBlocks=(bot.goal>=0);
#ifdef JKBOT_MOTS_ACTIVE
    if (Main_bMotsCompat) goalBlocks=0;
#endif
    if (!self->sector || !(self->sector->flags&SITH_SECTOR_FALLDEATH) ||
        self->sector->flags&(SITH_SECTOR_NOACTORENTER|SITH_SECTOR_UNDERWATER) ||
        !(self->attach_flags&SITH_ATTACH_THINGFACE) || !Bot_StaticFixture(self->attachedThing) ||
        !(self->attachedThing->flags&SITH_TF_STANDABLE) || goalBlocks ||
        bot.axes[INPUT_FUNC_FORWARD] || bot.axes[INPUT_FUNC_SLIDE] || Bot_NavigationWaiting(self) ||
        nav.waterExitUntil>0 || nav.combatJumpUntil>bot.now) return 0;
    rdVector3 heading;
    int exit=Platform_Heading(self,&heading);
    if (exit<0) return 0;
    static const int angles[]={0,1,-1,2,-2,3,-3,4,-4,5,-5,6,-6};
    int probes=0,unsupported=0,next=-1;rdVector3 ahead={0};
    for (unsigned i=0;i<sizeof(angles)/sizeof(*angles);i++) {
        flex_t angle=angles[i]*(flex_t)(M_PI/12);
        rdVector3 dir={heading.x*cosf(angle)-heading.y*sinf(angle),
                       heading.x*sinf(angle)+heading.y*cosf(angle),0};
        if (!Platform_Step(self,dir,&ahead,&next,&probes,&unsupported)) continue;
        bot.keys[INPUT_FUNC_JUMP]=bot.keys[INPUT_FUNC_FAST]=0;
        if (bot.targetSlot<0) Bot_Aim(self,ahead,0);
        Bot_ThrustAxes(self,dir,0);
        bot.axes[INPUT_FUNC_FORWARD]*=0.65f;bot.axes[INPUT_FUNC_SLIDE]*=0.65f;
        bot.tele.moved=1;
        if (world!=bot.world) {world=bot.world;nextLog=0;}
        if (hint.trace && bot.now>=nextLog) {
            nextLog=bot.now+0.25f;
            fprintf(stderr,"BOT_PLATFORM_SUPPORT name=%s t=%.3f sector=%u fixture=%d next_fixture=%d pos=%.5f,%.5f,%.5f ahead=%.5f,%.5f,%.5f probes=%d void_rejects=%d exit_sector=%d fwd=%.5f slide=%.5f\n",
                    bot.name,(double)bot.now,(unsigned)self->sector->id,(int)(self->attachedThing-bot.world->aThings),next,
                    (double)self->position.x,(double)self->position.y,(double)self->position.z,
                    (double)ahead.x,(double)ahead.y,(double)ahead.z,probes,unsupported,exit,
                    (double)bot.axes[INPUT_FUNC_FORWARD],(double)bot.axes[INPUT_FUNC_SLIDE]);
        }
        return 1;
    }
    return 0;
}

static int Hint_LandingClear(SithThing *self, rdVector3 from, rdVector3 to, int fixture)
{
    rdVector3 dir=Bot_Sub(to,from);
    flex_t distance=Bot_Len(dir);
    if (distance<0.001f) return 1;
    dir.x/=distance; dir.y/=distance; dir.z/=distance;
    distance=Bot_Min(distance,0.055f);
    sithCollision_SearchForCollisions(self->sector,self,&from,&dir,distance,
                                      self->collideSize,RAYCAST_200);
    SithCollision *hit;
    int clear=1;
    while ((hit=sithCollision_PopStack())!=NULL) {
        if (hit->distance>distance) continue;
        SithThing *thing=(hit->type&SITHCOLLISION_THING) ? hit->pThingCollided : NULL;
        int wall=(hit->type&SITHCOLLISION_WORLD)!=0;
        int body=thing && thing!=self && thing!=self->attachedThing &&
                 thing->type!=SITH_THING_ITEM && thing->type!=SITH_THING_WEAPON &&
                 thing->type!=SITH_THING_PARTICLE;
        SithSurfaceAdjoin *portal=(hit->type&SITHCOLLISION_ADJOINCROSS) && hit->surface ?
                                  hit->surface->pAdjoin : NULL;
        int foreign=portal && (!(portal->flags&SITHSURF_ADJOIN_ALLOW_MOVEMENT) ||
                    !portal->sector || (portal->sector->id!=5 && portal->sector->id!=7));
        if (wall || body || foreign) {
            if (hint.trace && bot.now>=hint.nextLog)
                fprintf(stderr,"BOT_ENTRY_BLOCK t=%.3f type=%u distance=%.4f thing=%d fixture=%d\n",
                        (double)bot.now,(unsigned)hit->type,(double)hit->distance,
                        thing ? (int)(thing-bot.world->aThings) : -1,fixture);
            clear=0;break;
        }
    }
    sithCollision_DecreaseStackLevel();
    return clear;
}

static int Hint_Landing(SithThing *self, rdVector3 *ahead, int fixture)
{
    const HintPoint *landing=&entryPoints[ENTRY_POINTS-1];
    const rdVector3 p=self->position;
    if (!hint.ready || !hint.active || hint.seq!=ENTRY_POINTS-1 ||
        self->sector->id!=5 || fixture!=181 || !Bot_StaticFixture(self->attachedThing) ||
        !(self->attachedThing->flags&SITH_TF_STANDABLE) ||
        p.y< -9.27f || p.y> -9.095f || fabsf(p.x-landing->pos.x)+self->moveSize>0.145f ||
        fabsf(p.z-0.132f)>0.035f) return 0;
    SithSector *dest=&bot.world->aSectors[landing->sector];
    if (!Bot_SectorSafe(dest)) return 0;
    rdVector3 landingPos=landing->pos;
    for (int lane=-1;lane<=1;lane++) {
        rdVector3 probe=landing->pos,standing; SithSector *on=NULL;
        probe.x+=lane*self->moveSize;
        probe.z=p.z+0.06f;
        if (!Bot_StandingFloor(probe,dest,BOT_FOOT_HEIGHT+0.16f,&standing,&on,0,NULL,0) ||
            on!=dest || fabsf(standing.z-p.z)>0.065f) {
            if (hint.trace && bot.now>=hint.nextLog) Hint_Log(self,"landing","floor",fixture);
            return 0;
        }
        if (!lane) landingPos=standing;
    }
    rdVector3 torso=p,goal=landingPos;
    torso.z+=0.04f; goal.z+=0.04f;
    if (!Hint_LandingClear(self,torso,goal,fixture)) {
        if (hint.trace && bot.now>=hint.nextLog) Hint_Log(self,"landing","obstacle",fixture);
        return 0;
    }
    *ahead=landingPos;
    if (hint.trace && bot.now>=hint.nextLog) Hint_Log(self,"landing","walk",fixture);
    return 1;
}

static int Hint_Walk(SithThing *self)
{
    int fixture=(self->attach_flags&SITH_ATTACH_THINGFACE) && self->attachedThing ?
        (int)(self->attachedThing-bot.world->aThings) : -1;
    if (bot.wasDead || !hint.life) {
        ++hint.life; hint.active=hint.done=hint.seq=0; hint.nextLog=0;
    }
    if (hint.ready && !hint.announced) { Hint_Log(self,"load","ready",fixture); hint.announced=1; }
    if (!hint.ready || nav.ctf || nav.seekingSurface || nav.waterExitUntil>0 ||
        self->sector->flags&(SITH_SECTOR_NOACTORENTER|SITH_SECTOR_UNDERWATER)) return 0;
    if (hint.done) return 0;
    const HintPoint *p=&entryPoints[hint.seq];
    if (!hint.active) {
        if ((int)self->sector->id!=p->sector || fixture!=p->fixture || Bot_Distance(p->pos,self->position)>0.70f) return 0;
        hint.active=1;hint.last=self->position;Hint_Log(self,"start","ready",fixture);
    }
    if (Bot_Distance(hint.last,self->position)>0.55f) {hint.active=0;hint.done=1;Hint_Log(self,"blocked","discontinuity",fixture);return 0;}
    hint.last=self->position;
    int sector=(int)self->sector->id;
    if (hint.seq==ENTRY_POINTS-1 && sector==p->sector && Bot_SectorSafe(self->sector) &&
        Bot_Distance(self->position,p->pos)<0.42f) {
        Hint_Log(self,"exit","reached",fixture);hint.active=0;hint.done=1;
        bot.goal=-1;bot.routeCount=0;bot.nextPlan=0;return 0;
    }
    if (hint.seq<ENTRY_POINTS-1 && sector==p->sector && fixture==p->fixture &&
        Bot_Horizontal(Bot_Sub(p->pos,self->position))<0.09f && fabsf(self->position.z-p->pos.z)<0.15f) {
        Hint_Log(self,"arrive","reached",fixture);p=&entryPoints[++hint.seq];
    }
    if (fixture<0 || !Bot_StaticFixture(self->attachedThing) || !(self->attachedThing->flags&SITH_TF_STANDABLE)) return 0;
    rdVector3 dir=Bot_Sub(p->pos,self->position);flex_t length=Bot_Horizontal(dir);
    if (length<0.001f || length>1.6f || fabsf(dir.z)>0.20f) return 0;
    dir.x/=length;dir.y/=length;dir.z=0;
    int probes=0,rejects=0,next=-1;rdVector3 ahead={0};
    if (!Platform_Step(self,dir,&ahead,&next,&probes,&rejects) && !Hint_Landing(self,&ahead,fixture)) {
        if (bot.now>=hint.nextLog) {Hint_Log(self,"blocked","footing",fixture);hint.nextLog=bot.now+0.5f;}
        return 0;
    }
    bot.keys[INPUT_FUNC_JUMP]=bot.keys[INPUT_FUNC_FAST]=0;
    if (bot.targetSlot<0) Bot_Aim(self,ahead,0);
    Bot_ThrustAxes(self,dir,0);
    bot.axes[INPUT_FUNC_FORWARD]*=0.65f;bot.axes[INPUT_FUNC_SLIDE]*=0.65f;bot.tele.moved=1;
    bot.progressPos=self->position;bot.stuckAt=bot.now;bot.routeStallTime=0;
    if (bot.now>=hint.nextLog) {Hint_Log(self,"step","applied",fixture);hint.nextLog=bot.now+0.25f;}
    return 1;
}
