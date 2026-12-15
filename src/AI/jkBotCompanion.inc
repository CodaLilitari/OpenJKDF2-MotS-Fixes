/* Copyright (c) 2026 Coda Lilitari. SPDX-License-Identifier: MIT
   Private local companion transport. The ordinary game protocol is unchanged. */
#include "Dss/sithMulti.h"
#include <errno.h>
#include <limits.h>
#include <time.h>
#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#elif !defined(PLATFORM_POSIX) && defined(SDL2_RENDER)
#include <SDL_timer.h>
#endif
#ifdef PLATFORM_POSIX
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

/* 19 and 20 are held by the adaptive-player branch's COMMIT and MOTOR. */
enum { CP_STATE=1, CP_ACK, CP_CHAT, CP_SOUND, CP_STRATEGY=16, CP_SAY, CP_RELEASE, CP_TACTICS=21 };
enum { CP_APPLIED, CP_REJECTED, CP_EXPIRED, CP_STALE, CP_RATE };
enum { CP_OK, CP_INVALID, CP_UNAVAILABLE, CP_OBSOLETE, CP_RESERVED, CP_TOO_FAST, CP_TOO_LATE };
enum { CP_AUTO, CP_PRESSURE, CP_RESOURCE, CP_RECOVER };

typedef struct CompanionPolicy {
    double until;
    int mode, weapon, resource;
    float range, risk;
    uint32_t net, guid, signature;
} CompanionPolicy;

typedef struct CompanionReply {
    uint32_t sequence;
    unsigned char kind, status, reason, length;
    unsigned char request[118]; /* largest well-formed command: SAY */
} CompanionReply;

static struct {
    int fd, identified, dead;
    uint32_t world, life, eventSeq, highest, net, guid, signature, thing;
    int slot;
    double nextState, nextChat;
    uint32_t drops;
    flex_t heardAt;
    rdVector3 heardPosition;
    int heardKind, hasPursuit;
    rdVector3 pursuitAt;
    flex_t pursuitTime;
    int (*emit)(const uint8_t *,size_t);
    unsigned queueRead, queueCount;
    struct { unsigned short length; unsigned char data[512]; } queue[16];
    double now;
    CompanionPolicy policy;
    CompanionReply replies[64];
} companion = {.fd=-1};

static int Companion_Connected(void) { return companion.fd>=0 || companion.emit!=NULL; }
static double Companion_Clock(void)
{
#if defined(__EMSCRIPTEN__)
    return emscripten_get_now()/1000.0;
#elif defined(PLATFORM_POSIX)
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)==0) return t.tv_sec+t.tv_nsec/1e9;
#elif defined(SDL2_RENDER)
    uint64_t frequency=SDL_GetPerformanceFrequency();
    if (frequency) return (double)SDL_GetPerformanceCounter()/frequency;
#endif
    return -1;
}
static int Bot_EnemyAllowed(SithThing *self, int slot);
static int Bot_PlayerSlot(SithThing *thing);

static void Companion_ResetPlan(void)
{
    if (companion.policy.mode) {
        bot.goal=-1;
        bot.nextPlan=bot.nextScan=bot.nextSelect=0;
    }
    companion.policy=(CompanionPolicy){0};
}
static uint32_t Companion_Next(uint32_t n) { return n==UINT32_MAX ? 1 : n+1; }

static void Companion_NewWorld(void)
{
    if (!Companion_Connected()) return;
    Companion_ResetPlan();
    companion.world=Companion_Next(companion.world);
    companion.life=1; companion.nextState=0;
    companion.identified=companion.heardKind=companion.hasPursuit=0;
    companion.highest=0;
    memset(companion.replies,0,sizeof(companion.replies));
}

static void Companion_Configure(void)
{
#ifdef PLATFORM_POSIX
    const char *arg=getenv("JK_BOT_COMPANION_FD");
    int fd=-1;
    if (arg && *arg>='0' && *arg<='9') {
        char *end;
        long value=strtol(arg,&end,10);
        if (!*end && value>=3 && value<=INT_MAX) fd=(int)value;
    }
    if (companion.fd>=0 && companion.fd!=fd) close(companion.fd);
    int (*emit)(const uint8_t *,size_t)=companion.emit;
    memset(&companion,0,sizeof(companion)); companion.fd=-1; companion.emit=emit;
    struct sockaddr_storage peer;
    socklen_t length=sizeof(peer), size=sizeof(int);
    int type=0;
    if (fd<0 || getsockopt(fd,SOL_SOCKET,SO_TYPE,&type,&size)<0 || type!=SOCK_DGRAM ||
        getpeername(fd,(struct sockaddr *)&peer,&length)<0 || peer.ss_family!=AF_UNIX) return;
    int fl=fcntl(fd,F_GETFL), fdFlags=fcntl(fd,F_GETFD);
    if (fl<0 || fdFlags<0 || fcntl(fd,F_SETFL,fl|O_NONBLOCK)<0 ||
        fcntl(fd,F_SETFD,fdFlags|FD_CLOEXEC)<0) return;
    companion.fd=fd;
#endif
}

void jkBotCompanion_SetTransport(int (*emit)(const uint8_t *,size_t))
{
    if (companion.emit==emit) return;
    Companion_ResetPlan();
    companion.identified=0;
    companion.queueRead=companion.queueCount=0;
    companion.emit=emit;
    if (Companion_Connected() && bot.joined && bot.world) Companion_NewWorld();
}

int jkBotCompanion_Receive(const uint8_t *data,size_t size)
{
    if (!companion.emit || !data || size<20 || size>512 || companion.queueCount>=16) return 0;
    unsigned at=(companion.queueRead+companion.queueCount)%16;
    companion.queue[at].length=(unsigned short)size;
    memcpy(companion.queue[at].data,data,size);
    companion.queueCount++;
    return 1;
}

static uint32_t Companion_Word(const unsigned char *p)
{
    return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static void Companion_Put(unsigned char *p,uint32_t value)
{
    p[0]=(unsigned char)value; p[1]=(unsigned char)(value>>8);
    p[2]=(unsigned char)(value>>16); p[3]=(unsigned char)(value>>24);
}
static float Companion_Float(const unsigned char *p)
{
    uint32_t bits=Companion_Word(p); float value;
    memcpy(&value,&bits,4); return value;
}
static void Companion_PutFloat(unsigned char *p,float value)
{
    uint32_t bits; memcpy(&bits,&value,4); Companion_Put(p,bits);
}
static void Companion_Vector(unsigned char *p,rdVector3 pos)
{
    Companion_PutFloat(p,pos.x); Companion_PutFloat(p+4,pos.y); Companion_PutFloat(p+8,pos.z);
}
static void Companion_Send(int kind,uint32_t world,uint32_t life,uint32_t seq,
                           const unsigned char *payload,int length)
{
    if (!Companion_Connected()) return;
    unsigned char frame[512]={'J','K','C','P',1};
    frame[5]=kind; frame[6]=length; frame[7]=length>>8;
    Companion_Put(frame+8,world); Companion_Put(frame+12,life); Companion_Put(frame+16,seq);
    memcpy(frame+20,payload,length);
    if (companion.emit) {
        if (!companion.emit(frame,(size_t)(20+length))) companion.drops++;
        return;
    }
#ifdef PLATFORM_POSIX
    if (send(companion.fd,frame,20+length,MSG_DONTWAIT)<0) {
        companion.drops++;
        if (errno==ECONNREFUSED || errno==EPIPE || errno==ENOTCONN) {
            close(companion.fd); companion.fd=-1; Companion_ResetPlan();
        }
    }
#endif
}
static void Companion_Event(int kind,const unsigned char *p,int length)
{
    companion.eventSeq=Companion_Next(companion.eventSeq);
    Companion_Send(kind,companion.world,companion.life,companion.eventSeq,p,length);
}

static int Companion_Reserved(const unsigned char *p,int length)
{
    while (length && *p==' ') { p++; length--; }
    return length>=5 && tolower(p[0])=='a' && tolower(p[1])=='d' && tolower(p[2])=='m' &&
        tolower(p[3])=='i' && tolower(p[4])=='n' && (length==5 || p[5]==' ');
}
static int Companion_Printable(const unsigned char *p,int length)
{
    if (length<1 || length>110) return 0;
    for (int i=0;i<length;i++) if (p[i]<32 || p[i]>126) return 0;
    return 1;
}
/* Called only after ordinary game-message validation. Authoritative local
   transport sender must agree with the claimed player slot. */
void jkBot_ObserveChat(int destination,int slot,uint32_t sender,const char *text)
{
    if (!Companion_Connected() || !companion.identified || !bot.joined || !sithNet_isMulti ||
        (g_submodeFlags&8) || bot.world!=sithWorld_g_pCurrentWorld || destination!=-1 || slot<0 ||
        slot>=JKPLAYER_NUM_INFOS || (unsigned)slot>=jkPlayer_maxPlayers || !sender || !text) return;
    SithPlayer *speaker=&jkPlayer_playerInfos[slot];
    if (!(speaker->flags&1) || speaker->playerNetId!=sender) return;
    int length=(int)strlen(text);
    const unsigned char *data=(const unsigned char *)text;
    if (!Companion_Printable(data,length) || Companion_Reserved(data,length)) return;
    unsigned char payload[118];
    Companion_Put(payload,slot); Companion_Put(payload+4,sender);
    memcpy(payload+8,data,length); Companion_Event(CP_CHAT,payload,8+length);
}

static SithThing *Companion_Visible(SithThing *self,int slot)
{
    if (!Bot_EnemyAllowed(self,slot)) return NULL;
    SithThing *t=jkPlayer_playerInfos[slot].pLocalPlayer;
    rdVector3 delta=Bot_Sub(t->position,self->position);
    flex_t distance=Bot_Len(delta);
    if (distance<=0.0001f || distance>20 || Bot_Dot(delta,self->orient.lvec)<-0.12f*distance ||
        !sithCollision_HasLOS(self,t,0)) return NULL;
    return t;
}
static int Companion_ResourceAllowed(unsigned bin)
{
    switch (bin) {
        case 0: case 11: case 12: case 14: case 15: case 40: case 60:
        case 62: case 63: case 64: case 65: case 66: return 1;
        default: return 0;
    }
}
static int Companion_SetPolicy(SithThing *self,const unsigned char *p,double expiry)
{
    CompanionPolicy policy={.until=expiry,.mode=p[8],.weapon=p[9],.resource=p[10]|(p[11]<<8),
        .range=Companion_Float(p+12),.risk=Companion_Float(p+16),
        .net=Companion_Word(p+20),.guid=Companion_Word(p+24)};
    if (policy.mode>CP_RECOVER || policy.weapon>10 || !Companion_ResourceAllowed(policy.resource) ||
        !isfinite(policy.range) || (policy.range!=0 && (policy.range<0.2f || policy.range>12)) ||
        !isfinite(policy.risk) || policy.risk<0 || policy.risk>1 || (!policy.net)!=(!policy.guid)) return CP_INVALID;
    if (policy.net) {
        int slot=bot.targetSlot;
        SithThing *target=Companion_Visible(self,slot);
        if (!target || jkPlayer_playerInfos[slot].playerNetId!=policy.net ||
            target->guid!=policy.guid || (int)target->guid!=bot.targetGuid) return CP_OBSOLETE;
        policy.signature=target->signature;
    }
    Companion_ResetPlan();
    if (policy.mode!=CP_AUTO) {
        companion.policy=policy;
        bot.goal=-1; bot.nextPlan=bot.nextScan=bot.nextSelect=0;
    }
    return CP_OK;
}
static void Companion_Ack(uint32_t world,uint32_t life,uint32_t seq,int kind,int status,int reason)
{
    unsigned char p[4]={status,kind,reason,0};
    Companion_Send(CP_ACK,world,life,seq,p,4);
}
static void Companion_Command(SithThing *self,const unsigned char *frame,int n,double now)
{
    if (n<20 || n>512 || memcmp(frame,"JKCP",4) || frame[4]!=1) return;
    int kind=frame[5], size=frame[6]|(frame[7]<<8);
    uint32_t seq=Companion_Word(frame+16);
    if (size!=n-20 || !seq || (kind!=CP_STRATEGY && kind!=CP_SAY && kind!=CP_RELEASE && kind!=CP_TACTICS)) return;
    if ((kind==CP_STRATEGY && size!=28) || (kind==CP_SAY && (size<9 || size>118)) ||
        (kind==CP_RELEASE && size!=8) ||
        (kind==CP_TACTICS && (size<10 || size>10+5*BOT_TACTICS_WIRE_PAIRS))) return;
    uint32_t world=Companion_Word(frame+8), life=Companion_Word(frame+12);
    if (world!=companion.world || life!=companion.life) {
        Companion_Ack(world,life,seq,kind,CP_STALE,CP_OBSOLETE); return;
    }
    const unsigned char *p=frame+20;
    CompanionReply *r=&companion.replies[seq%64];
    if (r->sequence==seq) {
        if (r->kind==kind && r->length==size && !memcmp(r->request,p,size))
            Companion_Ack(world,life,seq,kind,r->status,r->reason);
        else Companion_Ack(world,life,seq,kind,CP_REJECTED,CP_INVALID);
        return;
    }
    if (companion.highest && (int32_t)(seq-companion.highest)<=0) {
        Companion_Ack(world,life,seq,kind,CP_STALE,CP_OBSOLETE); return;
    }
    companion.highest=seq;
    uint64_t bits=Companion_Word(p)|((uint64_t)Companion_Word(p+4)<<32);
    double expiry; memcpy(&expiry,&bits,sizeof(expiry));
    int status=CP_APPLIED, reason=CP_OK;
    if (!isfinite(expiry) || expiry>now+30) { status=CP_REJECTED; reason=CP_INVALID; }
    else if (expiry<=now) { status=CP_EXPIRED; reason=CP_TOO_LATE; }
    else if (kind==CP_RELEASE) Companion_ResetPlan();
    else if (kind==CP_TACTICS) {
        /* Standing values outlive a life and a controller lease, so a coach
           may set them between lives. RELEASE does not undo them. */
        int refused=Bot_WireTactics(p+8,size-8);
        if (refused==1) { status=CP_REJECTED; reason=CP_INVALID; }
        else if (refused) { status=CP_RATE; reason=CP_TOO_FAST; }
    }
    else if (!companion.identified || companion.dead) { status=CP_REJECTED; reason=CP_UNAVAILABLE; }
    else if (kind==CP_STRATEGY) {
        reason=Companion_SetPolicy(self,p,expiry);
        if (reason) status=reason==CP_OBSOLETE ? CP_STALE : CP_REJECTED;
    } else if (!Companion_Printable(p+8,size-8)) { status=CP_REJECTED; reason=CP_INVALID; }
    else if (Companion_Reserved(p+8,size-8)) { status=CP_REJECTED; reason=CP_RESERVED; }
    else if (now<companion.nextChat) { status=CP_RATE; reason=CP_TOO_FAST; }
    else {
        char text[111];
        memcpy(text,p+8,size-8); text[size-8]=0;
        sithMulti_SendChat(text,-1,playerThingIdx);
        companion.nextChat=now+5;
    }
    r->sequence=seq; r->kind=kind; r->status=status; r->reason=reason; r->length=size;
    memcpy(r->request,p,size);
    Companion_Ack(world,life,seq,kind,status,reason);
}
static void Companion_Tick(SithThing *self,int dead)
{
    if (!Companion_Connected()) return;
    double now=Companion_Clock();
    companion.now=now;
    if (now<0) { Companion_ResetPlan(); return; }
    SithPlayer *own=self->actorParams.pPlayer;
    if (!own->playerNetId || playerThingIdx<0 || playerThingIdx>=JKPLAYER_NUM_INFOS ||
        (unsigned)playerThingIdx>=jkPlayer_maxPlayers || &jkPlayer_playerInfos[playerThingIdx]!=own ||
        !(own->flags&1) || own->pLocalPlayer!=self) {
        if (companion.identified) Companion_NewWorld();
        return;
    }
    if (companion.identified && (dead!=companion.dead || self->idx!=companion.thing ||
        self->signature!=companion.signature || self->guid!=companion.guid ||
        own->playerNetId!=companion.net || playerThingIdx!=companion.slot)) {
        companion.life=Companion_Next(companion.life); companion.nextState=0;
        Companion_ResetPlan(); companion.heardKind=companion.hasPursuit=0;
        companion.highest=0; memset(companion.replies,0,sizeof(companion.replies));
    }
    companion.identified=1; companion.dead=dead; companion.thing=self->idx;
    companion.guid=self->guid; companion.signature=self->signature; companion.slot=playerThingIdx;
    companion.net=own->playerNetId;
    if (companion.policy.until && now>=companion.policy.until) Companion_ResetPlan();
    for (int i=0;i<8;i++) {
        if (companion.emit) {
            if (!companion.queueCount) break;
            unsigned at=companion.queueRead;
            unsigned char local[512];
            int length=companion.queue[at].length;
            memcpy(local,companion.queue[at].data,length);
            companion.queueRead=(at+1)%16; companion.queueCount--;
            Companion_Command(self,local,length,now);
            continue;
        }
#ifdef PLATFORM_POSIX
        if (companion.fd<0) break;
        unsigned char frame[513];
        ssize_t n=recv(companion.fd,frame,sizeof(frame),MSG_DONTWAIT);
        if (n<0) break;
        Companion_Command(self,frame,(int)n,now);
#else
        break;
#endif
    }
}
static void Companion_Publish(SithThing *self,int dead)
{
    if (!Companion_Connected() || !companion.identified) return;
    double now=companion.now;
    if (now<companion.nextState) return;
    companion.nextState=now+0.2;
    unsigned char p[144]={0};
    SithPlayer *own=self->actorParams.pPlayer;
    Companion_Put(p,playerThingIdx); Companion_Put(p+4,own->playerNetId);
    Companion_Put(p+8,self->guid); Companion_Put(p+12,self->signature);
    Companion_PutFloat(p+16,sithTime_g_secGameTime); Companion_Vector(p+20,self->position);
    Companion_PutFloat(p+32,self->actorParams.health);
    Companion_PutFloat(p+36,sithInventory_GetInventory(self,SITHBIN_SHIELDS));
    Companion_PutFloat(p+40,sithInventory_GetInventory(self,SITHBIN_FORCEMANA));
    Companion_Put(p+44,sithInventory_GetCurrentWeapon(self)); Companion_Put(p+48,own->numKills);
    Companion_Put(p+52,own->numKilled); Companion_Put(p+56,companion.policy.mode);
    Companion_Put(p+60,(uint32_t)bot.goal); Companion_Put(p+68,UINT32_MAX);
    uint32_t flags=(dead ? 1u:0u)|((self->actorParams.flags&SITH_AF_BLIND)?2u:0u)|4u|
        (companion.policy.mode ? 32u:0u);
    int slot=bot.targetSlot;
    SithThing *t=dead ? NULL : Companion_Visible(self,slot);
    if (t && (int)t->guid==bot.targetGuid) {
        companion.hasPursuit=1; companion.pursuitTime=bot.now; companion.pursuitAt=t->position;
        flags|=8; Companion_Put(p+68,slot); Companion_Put(p+72,jkPlayer_playerInfos[slot].playerNetId);
        Companion_Put(p+76,t->guid); Companion_Put(p+80,t->signature); Companion_Vector(p+84,t->position);
        /* LOS and view cone were just checked. This is a fresh observation. */
    }
    jkBotHearing cue;
    int newSound=0;
    if (!dead && jkBot_GetHearing(&cue) && cue.kind>=1 && cue.kind<=4) {
        flags|=16; Companion_Put(p+100,cue.kind); Companion_Vector(p+104,cue.position);
        Companion_PutFloat(p+116,cue.age); Companion_PutFloat(p+120,cue.strength);
        flex_t start=bot.now-cue.age;
        if (cue.kind!=companion.heardKind || fabsf(start-companion.heardAt)>0.025f ||
            Bot_Distance(cue.position,companion.heardPosition)>0.1f) {
            newSound=1;
            companion.heardKind=cue.kind; companion.heardAt=start; companion.heardPosition=cue.position;
        }
    } else companion.heardKind=0;
    Companion_Put(p+64,flags);
    const int ammo[]={SITHBIN_ENERGY,SITHBIN_POWER,
                      Main_bMotsCompat ? JKBM_THERMAL : SITHBIN_THERMAL_DETONATOR,
                      SITHBIN_RAILCHARGES};
    for (int i=0;i<4;i++) Companion_PutFloat(p+124+4*i,sithInventory_GetInventory(self,ammo[i]));
    uint32_t active=0;
    int maxFp=Main_bMotsCompat ? SITHBIN_F_CHAINLIGHT : 34;
    for (int bin=21;bin<=maxFp;bin++) if (sithInventory_IsInventoryActivated(self,bin)) active|=1u<<(bin-21);
    Companion_Put(p+140,active);
    /* STATE establishes the world/life fence for subsequent observations. */
    Companion_Event(CP_STATE,p,sizeof(p));
    if (newSound) {
        unsigned char sound[24];
        Companion_Put(sound,cue.kind); Companion_Vector(sound+4,cue.position);
        Companion_PutFloat(sound+16,cue.strength); Companion_PutFloat(sound+20,cue.uncertainty);
        Companion_Event(CP_SOUND,sound,sizeof(sound));
    }
}
