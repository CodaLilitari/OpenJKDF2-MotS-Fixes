// What a joiner's game knows of the level once they're in it, against the
// host's. Two made-up games run the tree's own code: the host's sends the level
// a thing at a time (sithMulti_Update) while things go on changing in it, and
// the joiner's reads what comes (run_coop_world_test.py cuts the code out of src/).
//   1. What changes after its turn reaches the joiner before their welcome:
//      enemies killed, items taken and dropped, doors opened, surfaces changed.
//   2. Nothing is sent twice that stayed as it was.
//   3. What lies in the slot of a thing that's gone isn't taken for that thing.
//   4. The pace: a thing each 8 ms over a direct link, 30 ms otherwise.
//   5. In Co-op: one atomic snapshot of lifts, their route, and who
//      stands on them. How the enemies move goes with the enemies.
//   6. What the host tells everybody after the welcome reaches the joiner, too,
//      whose own game says a moment later that they're there.
#define PLATFORM_GNS

#include "Dss/sithMulti.h"
#include "Dss/sithDSS.h"
#include "Dss/sithDSSThing.h"
#include "Dss/jkDSS.h"
#include "Devices/sithSoundMixer.h"
#include "World/sithThing.h"
#include "World/sithSector.h"
#include "World/sithSurface.h"
#include "World/sithSoundClass.h"
#include "World/sithMaterial.h"
#include "Engine/sithPuppet.h"
#include "Engine/sithPhysics.h"
#include "Gameplay/jkCoop.h"
#include "Win95/stdComm.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks = 0, g_failures = 0;
#define CHECK(cond, ...) do { \
    g_checks++; \
    if (!(cond)) { \
        g_failures++; \
        fprintf(stderr, "FAIL line %d (%s): ", __LINE__, #cond); \
        fprintf(stderr, __VA_ARGS__); \
        fprintf(stderr, "\n"); \
    } \
} while (0)

// ---- Two games, and the engine's variables that each has its own of.

enum { THINGS = 32, SECTORS = 8, SURFACES = 8, TEMPLATES = 4, JOINER = 2 };

typedef struct Game
{
    SithWorld world;
    SithThing things[THINGS];
    SithSector sectors[SECTORS];
    SithSurface surfaces[SURFACES];
    SithThing templates[TEMPLATES];
    rdColormap colormaps[1];
} Game;
static Game g_host, g_joiner;

SithWorld* sithWorld_g_pCurrentWorld;
SithPlayer jkPlayer_playerInfos[JKPLAYER_NUM_INFOS];
SithMessage sithComm_netMsgTmp;
SithThing* sithPlayer_g_pLocalPlayerThing;
int sithNet_isMulti = 1, sithNet_isServer, sithComm_version = 6, Main_bMotsCompat, g_submodeFlags, playerThingIdx;
int Main_bVerboseNetworking, stdComm_bIsServer = 1, idx_13b4_related, sithNet_checksum;
uint32_t jkPlayer_maxPlayers = 4;

static void play(Game* g)
{
    sithWorld_g_pCurrentWorld = &g->world;
    sithNet_isServer = g == &g_host;
    g_submodeFlags = g == &g_host ? 0 : 8; // the joiner is still outside
}

// ---- The rest of sithMulti_Update's and the message readers' world.

int sithMulti_quitGameState, sithMulti_bTimelimitMet, sithNet_bSyncScores, sithNet_MultiModeFlags;
int sithNet_bNeedsFullThingSyncForLeaveJoin, sithMulti_newPlayerId, stdComm_currentBigSyncStage;
int stdComm_dword_832200, stdComm_dword_832208, stdComm_dword_832210, sithNet_dword_832620;
uint32_t sithTime_g_msecGameTime, sithMulti_msecQuitGameTime, sithNet_multiplayer_timelimit, sithMulti_msecWelcomeUpdateInterval;
uint32_t sithMulti_numRemovedStaticThings, sithMulti_curWelcomePlayerNum;
int sithMulti_aRemovedStaticThings[0x100];
#define SITHMULTI_MAX_REMOVED_STATIC (2048)
static int sithMulti_aRemovedStaticThingsExt[SITHMULTI_MAX_REMOVED_STATIC];
int DirectPlay_numPlayers = 1;
sithDplayPlayer DirectPlay_aPlayers[32];
char std_g_genBuffer[1024];
sithPlayingSound sithSoundMixer_aPlayingSounds[SITH_MIXER_NUMPLAYINGSOUNDS];
sithPlayingSound* sithSoundMixer_hCurAmbientChannel;

static int g_interval, g_welcomed;
int stdComm_GNS_JoinerIntervalMs(int id) { return id == JOINER ? g_interval : 0; }

static int g_campaign;
int sithMulti_IsCoop(void) { return g_campaign; }
static SithMessage g_mail[1024];
static int g_numMail, g_numLeftOut;
int sithMulti_JoinerHas(int idTo, const void* pData, uint32_t len);

// As sithComm passes one on. Whom it goes to is stdComm's own code.
static SithMessage* g_sending;
static int g_numToNobody;
int stdComm_dplayIdSelf = 1, stdComm_dword_8321F0, stdComm_dword_8321F4;
int stdComm_SendToPlayer(SithMessage* msg, int sendto_id);
int DirectPlay_Send(DPID from, DPID to, void* data, DWORD size)
{
    (void)data; (void)size;
    CHECK((int)from == stdComm_dplayIdSelf, "from %d", (int)from);
    g_numToNobody += !to;
    if ((int)to == JOINER && g_sending->netMsg.cogMsgId != DSS_JOINING && g_numMail < 1024)
    {
        g_mail[g_numMail] = *g_sending;
        g_mail[g_numMail++].netMsg.idx = 1;
    }
    return 1;
}
int sithComm_SendMsgToPlayer(SithMessage* pMsg, int idTo, int outstream, int dpFlags)
{
    const int before = g_numMail;
    (void)outstream; (void)dpFlags;
    pMsg->netMsg.msgId = (uint16_t)(g_numMail + 1); // a number of its own, which isn't part of what it says
    g_sending = pMsg;
    stdComm_SendToPlayer(pMsg, idTo);
    g_numLeftOut += idTo == JOINER && pMsg->netMsg.cogMsgId != DSS_JOINING && g_numMail == before;
    return 1;
}

void* _memcpy(void* to, const void* from, size_t n) { return memcpy(to, from, n); }
int __strcmpi(const char* a, const char* b) { return strcmp(a, b); }
char16_t* _wcsncpy(char16_t* d, const char16_t* s, size_t n)
{
    size_t i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
    return d;
}
char* _strncpy(char* d, const char* s, size_t n)
{
    size_t i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
    return d;
}
int sithThing_ValidateThingPointer(SithThing* p) { return p != NULL; }
void sithThing_SetSector(SithThing* p, SithSector* s, int b) { (void)b; p->sector = s; }
void sithThing_FreeThing(SithThing* p) { p->sector = NULL; p->type = SITH_THING_FREE; p->guid = -1; }
void sithThing_RemoveThing(SithThing* p) { sithThing_FreeThing(p); }
void sithThing_DestroyThing(SithThing* p) { sithThing_FreeThing(p); }
void sithPhysics_FindFloor(SithThing* p, int b) { (void)p; (void)b; } // coop_bodies_test
void sithCollision_FallHurt(SithThing* p, flex_t speed) { (void)p; (void)speed; CHECK(0, "somebody fell"); }
sithPlayingSound* sithSoundClass_PlayModeRandom(SithThing* p, uint32_t mode) { (void)p; (void)mode; CHECK(0, "a landing is heard"); return NULL; }
SithSurface* sithSurface_sub_4E63B0(int i) { return i >= 0 && i < SURFACES ? &sithWorld_g_pCurrentWorld->surfaces[i] : NULL; }
void sithThing_AttachThingToSurface(SithThing* p, SithSurface* s, int b) { (void)b; p->attach_flags = SITH_ATTACH_SURFACE; p->attachedSurface = s; }
void sithSurface_DetachThing(SithSurface* s, rdVector3* v) { (void)s; memset(v, 0, sizeof(*v)); }
void sithCog_SurfaceSendMessage(SithSurface* s, SithThing* p, int32_t m) { (void)s; (void)p; (void)m; CHECK(0, "a script hears of it"); }
void stdPlatform_Memzero32(void* p, uint32_t n) { memset(p, 0, n); }
void stdPlatform_Memcpy32(void* to, const void* from, uint32_t n) { memcpy(to, from, n); }
int jk_printf(const char* f, ...) { (void)f; return 0; }
static HostServices g_services;
HostServices* pSithHS = &g_services;
int sithThing_SetThingModel(SithThing* p, rdModel3* m) { (void)p; (void)m; return 1; }
void sithThing_Initialize(SithThing* p) { (void)p; }
int sithThing_Reset(SithThing* p)
{
    int idx = p->idx;
    memset(p, 0, sizeof(*p));
    p->idx = idx;
    return 1;
}
SithThing* sithThing_SetThingBasedOn(SithThing* p, SithThing* tpl)
{
    int idx = p->idx;
    *p = *tpl;
    p->idx = idx;
    p->pTemplate = tpl;
    return p;
}
SithThing* sithTemplate_GetTemplateByIndex(uint32_t i) { return i < TEMPLATES ? &sithWorld_g_pCurrentWorld->aThingTemplates[i] : NULL; }
sithCog* sithCog_GetCogByIndex(uint32_t i) { (void)i; return NULL; }
void sithCog_ThingSendMessage(SithThing* a, SithThing* b, int m) { (void)a; (void)b; (void)m; }
void sithSector_ShowSectorAdjoins(SithSector* s) { (void)s; }
void sithSector_HideSectorAdjoins(SithSector* s) { (void)s; }
rdMaterial* sithMaterial_GetMaterialByIndex(int i) { (void)i; return NULL; }
rdMaterial* sithMaterial_FindByName(const char* s) { (void)s; return NULL; }
rdModel3* sithModel_Load(const char* f, int a) { (void)f; (void)a; return NULL; }
static int g_puppets;
static void SendPuppet(SithThing* p, int to)
{
    // How far a key is by now is different each time.
    sithComm_netMsgTmp.netMsg.cogMsgId = DSS_SYNCPUPPET;
    sithComm_netMsgTmp.netMsg.msg_size = 12;
    sithComm_netMsgTmp.pktData[0] = -2;
    sithComm_netMsgTmp.pktData[1] = p->guid;
    sithComm_netMsgTmp.pktData[2] = ++g_puppets;
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, to, 1, 1);
}
void sithDSS_PuppetStatus(SithThing* p, int to, int out) { (void)out; if (sithMulti_IsCoop()) SendPuppet(p, to); }
int sithActor_SetHeadPYR(SithThing* p, const rdVector3* v) { (void)p; (void)v; return 1; }
void sithDSSThing_MoveToPos(SithThing* p, rdVector3* pos, SithSector* s) { p->position = *pos; p->sector = s; }
void sithMulti_SyncPlayers(int idTo, int dpFlags) { (void)idTo; (void)dpFlags; }
void sithMulti_SendWelcome(int id, int slot, int to) { g_welcomed = id == JOINER && slot == 1 && to == JOINER; }
int sithMulti_FindJoinSlot(void) { return 1; }
void stdComm_cogMsg_SendEnumPlayers(int to) { (void)to; }
void DirectPlay_EnumPlayers(int a) { (void)a; DirectPlay_aPlayers[0].dpId = JOINER; }
void sithPlayer_Reset(uint32_t slot) { (void)slot; }

#define stdPlatform_Printf(...) ((void)0)
#define sithMulti_verbosePrintf(...) ((void)0)
#define _memset memset
#undef SITH_ALLOC
#undef SITH_FREE
#define SITH_ALLOC malloc
#define SITH_FREE free
#define sithInterp_Snap(...) ((void)0)
#define sithPuppet_ResetTrack(...) ((void)0)
#define sithPuppet_SetArmedMode(...) ((void)0)
#define sithPuppet_SetMoveMode(...) ((void)0)
#define sithPuppet_SetNetVelocity(...) ((void)0)
#define sithPlayer_debug_loadauto(...) ((void)0)
#define sithThing_SyncThings(...) ((void)0)
#define sithSurface_SyncSurfaces(...) ((void)0)
#define sithSector_SyncSectors(...) ((void)0)
#define sithMain_SetEndLevel(...) ((void)0)
#define sithMain_set_sithmode_5(...) ((void)0)
#define stdString_WcharToChar(...) ((void)0)
#define sithConsole_PrintString(...) ((void)0)
#define sithConsole_AlertSound(...) ((void)0)
#define jkDSS_SendPlayerLooksTo(...) ((void)0)
#undef rdVector_Zero3
#undef rdMatrix_Copy34
#undef rdMatrix_Normalize34
#undef rdMatrix_ExtractAngles34
#undef rdMatrix_BuildRotate34
#define rdVector_Zero3(v) memset((v), 0, sizeof(*(v)))
#define rdMatrix_Copy34(d, s) (*(d) = *(s))
#define rdMatrix_Normalize34(m) ((void)(m))
#define rdMatrix_ExtractAngles34(m, v) rdVector_Zero3(v)
#define rdMatrix_BuildRotate34(m, v) ((void)(v))

#define jkCoop_Tick(...) ((void)0)
#define jkCoop_NotifyPlayerCountChanged(...) ((void)0)
#define jkCoop_SyncAllSharedStateTo(...) ((void)0)
#define jkDSS_SendSetSaberInfo2(...) ((void)0)
#define sithDSSCog_SyncCogState(...) ((void)0)
#define sithSurface_SyncFull(...) ((void)0)
#define sithSurface_SyncFullTo(...) ((void)0)
// The scene marker closes a campaign snapshot before the welcome.
static int g_sceneAfter;

SithSector* sithCollision_FindSectorInRadius(SithSector* s, const rdVector3* from, rdVector3* to, flex_t r) { return s; }
const char* jkCoopLook_GetModelToTell(const SithThing* t) { return t->renderData.model3 ? t->renderData.model3->filename : ""; }
rdModel3* jkCoopLook_LoadChange(SithThing* t, const char* m) { return sithModel_Load(m, 1); }
void sithCollision_sub_4E77A0(SithThing* t, rdMatrix34* m) { t->orient = *m; }
#include "Gameplay/jkCoopFoes.h"
#include "Main/jkEpisode.h"
jkEpisodeLoad jkEpisode_mLoad;
jkEpisodeEntry* jkEpisode_GetCurrentEpisodeEntry(jkEpisodeLoad* l) { return NULL; }
void jkCoop_HurryItem(SithThing* t) {}
void sithSurface_CoopSyncTo(int to) {}
void jkCoop_SendLaidBy(SithThing* t, int to) {}
void jkCoop_SendWeight(SithThing* t, int to, int changed) {}
void jkDSS_SendActorSaberTo(SithThing* t, int to) {}
void jkCoopShow_SyncTo(int to) {}
void jkCoopVerbs_SyncTo(int to) {}
void jkCoopStart_TellScene(int to) { g_sceneAfter = to == JOINER && !g_welcomed ? g_numMail : -1; }

int jkCoopStart_IsCatchingUp(void) { return 0; }
int jkCoopShow_IsHumming(const SithThing* t) { return 0; }
void sithThing_TakeThingIndex(int idx) {}

#include "join-sync.inc"

// ---- The level, the same in both games as it starts.

enum { PLAYER = 0, ENEMY = 2, ITEM = 8, BOX = 12, FIRST_FREE = 14 };

static void load_level(Game* g)
{
    memset(g, 0, sizeof(*g));
    g->world.aThings = g->things;
    strcpy(g->world.map_jkl_fname, "level.jkl");
    g->world.numThingsLoaded = THINGS;
    g->world.numThings = FIRST_FREE - 1;
    g->world.aSectors = g->sectors;
    g->world.numSectors = SECTORS;
    g->world.surfaces = g->surfaces;
    g->world.numSurfaces = SURFACES;
    g->world.aThingTemplates = g->templates;
    g->world.numThingTemplates = TEMPLATES;
    g->world.colormaps = g->colormaps;
    g->world.numColormaps = 1;
    for (int i = 0; i < SECTORS; i++)
    {
        g->sectors[i].id = i;
        g->sectors[i].colormap = g->colormaps;
        g->sectors[i].flags = i == 2 || i == 3 ? SITH_SECTOR_ADJOINSOFF : 0; // behind closed doors
    }
    for (int i = 0; i < SURFACES; i++)
        g->surfaces[i].index = i;
    for (int i = 0; i < TEMPLATES; i++)
    {
        g->templates[i].idx = i;
        g->templates[i].type = SITH_THING_ITEM;
        g->templates[i].moveType = SITH_MT_PHYSICS;
    }
    for (int i = 0; i < THINGS; i++)
    {
        SithThing* t = &g->things[i];
        t->idx = i;
        t->guid = -1;
        if (i >= FIRST_FREE)
            continue;
        t->guid = i;
        t->pTemplate = &g->templates[0];
        t->type = i < ENEMY ? SITH_THING_PLAYER : i < ITEM ? SITH_THING_ACTOR : i < BOX ? SITH_THING_ITEM : SITH_THING_COG;
        t->moveType = i < BOX ? SITH_MT_PHYSICS : SITH_MT_NONE;
        t->flags = i == 1 ? SITH_TF_DISABLED : 0; // the joiner's own, until they're in
        t->sector = &g->sectors[i % SECTORS];
        t->position.x = (flex_t)i;
        t->actorParams.health = 50;
    }
}

// ---- What goes on in the host's game.

static int g_nextGuid;
static void drop_gun(int slot, int sector)
{
    SithThing* t = &g_host.things[slot];
    sithThing_Reset(t);
    sithThing_SetThingBasedOn(t, &g_host.templates[1]);
    t->guid = 0x10000 | ++g_nextGuid;
    t->sector = &g_host.sectors[sector];
    t->position.y = (flex_t)slot;
    if (g_host.world.numThings < slot)
        g_host.world.numThings = slot;
}
static void remove_thing(int slot)
{
    if (!(g_host.things[slot].guid & 0xFFFF0000))
        sithMulti_RemoveStaticThing(g_host.things[slot].guid);
    sithThing_FreeThing(&g_host.things[slot]);
}
static void kill(int slot)
{
    g_host.things[slot].type = SITH_THING_CORPSE;
    g_host.things[slot].flags |= SITH_TF_DEAD;
    g_host.things[slot].actorParams.health = 0;
}

static void new_level(void)
{
    play(&g_host);
    sithMulti_numRemovedStaticThings = 0;
    g_nextGuid = 0;
    load_level(&g_host);
    load_level(&g_joiner);
    drop_gun(14, 0);
    drop_gun(15, 1);
    g_host.surfaces[1].flags |= SITH_SURFACE_CHANGED;
    g_host.surfaces[1].surfaceInfo.face.extraLight = 0.5;
    g_host.sectors[4].flags |= SITH_SECTOR_SYNC;
    g_host.sectors[4].ambientLight = 0.25;
}

// ---- A join, from the host's answer to the welcome.

static int g_puppetOf[THINGS]; // how often the joiner heard how each thing moves
static int g_numAttached;      // and what stands on what
static void read_mail(void)
{
    play(&g_joiner);
    for (int i = 0; i < g_numMail; i++)
    {
        SithMessage* m = &g_mail[i];
        switch (m->netMsg.cogMsgId)
        {
            case DSS_THINGPOS: sithDSSThing_ProcessPos(m); break;
            case DSS_SYNCTHING: sithDSSThing_ProcessStateUpdate(m); break;
            case DSS_THINGFULLDESC: sithDSSThing_ProcessFullDescription(m); break;
            case DSS_DESTROYTHING: sithDSSThing_ProcessDestroyThing(m); break;
            case DSS_SECTORSTATUS: sithDSS_ProcessSectorStatus(m); break;
            case DSS_SECTORFLAGS: sithDSS_ProcessSectorFlags(m); break;
            case DSS_SURFACESTATUS: sithDSS_ProcessSurfaceStatus(m); break;
            case DSS_SYNCPUPPET:
            {
                SithThing* p = sithThing_GetGuidThing(m->pktData[1]);
                CHECK(p && (uint32_t)p->idx < THINGS, "puppet of an absent thing %d", m->pktData[1]);
                if (p && (uint32_t)p->idx < THINGS) g_puppetOf[p->idx]++;
                break;
            }
            case DSS_SYNCTHINGATTACHMENT: g_numAttached++; sithDSSThing_ProcessAttachment(m); break;
            default: CHECK(0, "message %d", m->netMsg.cogMsgId);
        }
    }
    play(&g_host);
}

typedef struct Join { int frames, sent, leftOut, thingsSent; } Join;
// changes: called once, when the host has sent this many of the level's things.
static void (*g_afterWelcome)(void);
static Join join(int ms, int after, void (*changes)(void))
{
    Join r = {0};
    g_numMail = g_numLeftOut = g_welcomed = g_sceneAfter = 0;
    memset(g_puppetOf, 0, sizeof(g_puppetOf));
    play(&g_host);
    sithMulti_msecWelcomeUpdateInterval = 0;
    // It asks for this level, by its name and the last one's.
    static SithMessage request;
    memset(&request, 0, sizeof(request));
    request.netMsg.idx = JOINER;
    request.netMsg.msg_size = 32 + 32 + 64 + 4;
    memcpy(request.pktData, g_host.world.map_jkl_fname, sizeof(g_host.world.map_jkl_fname));
    CHECK(sithMulti_ProcessJoinRequest(&request) == 1 && sithNet_bNeedsFullThingSyncForLeaveJoin && sithMulti_curWelcomePlayerNum == 1, "no answer to the request");
    for (; !g_welcomed && r.frames < 1000; r.frames++)
    {
        // With an atomic snapshot there is no intermediate frame. Apply
        // any pending world change immediately before the snapshot.
        if (changes && (g_campaign || (stdComm_currentBigSyncStage >= 3 &&
            (stdComm_currentBigSyncStage > 3 || stdComm_dword_832208 >= after))))
        {
            changes();
            changes = NULL;
        }
        sithMulti_Update(ms);
    }
    CHECK(g_welcomed, "never welcomed");
    CHECK(!changes, "the changes never came");
    CHECK(!sithNet_bNeedsFullThingSyncForLeaveJoin, "still sending");
    CHECK(g_campaign ? g_sceneAfter == g_numMail && r.frames == 1 : !g_sceneAfter,
          "snapshot ended at message %d of %d in %d frames", g_sceneAfter, g_numMail, r.frames);
    if (g_afterWelcome) g_afterWelcome();
    jkPlayer_playerInfos[1].playerNetId = 0; // and gone again
    for (int i = 0; i < g_numMail; i++)
        r.thingsSent += g_mail[i].netMsg.cogMsgId == DSS_THINGPOS;
    r.sent = g_numMail;
    r.leftOut = g_numLeftOut;
    read_mail();
    return r;
}

// What the two games disagree on.
static int differences(const char* when)
{
    int n = 0;
#define DIFFERS(cond, ...) do { if (cond) { n++; if (when) { fprintf(stderr, "  %s: ", when); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } } while (0)
    for (int i = 0; i < THINGS; i++)
    {
        const SithThing *h = &g_host.things[i], *j = &g_joiner.things[i];
        DIFFERS(!h->type != !j->type, "thing %d is %s", i, h->type ? "missing" : "still there");
        if (!h->type || !j->type)
            continue;
        DIFFERS(h->guid != j->guid, "slot %d has %x, not %x", i, j->guid, h->guid);
        DIFFERS(h->flags != j->flags, "thing %d has flags %x, not %x", i, j->flags, h->flags);
        DIFFERS(memcmp(&h->position, &j->position, sizeof(h->position)), "thing %d is elsewhere", i);
        DIFFERS(h->sector - g_host.sectors != j->sector - g_joiner.sectors, "thing %d is in another sector", i);
    }
    for (int i = 0; i < SECTORS; i++)
    {
        const SithSector *h = &g_host.sectors[i], *j = &g_joiner.sectors[i];
        DIFFERS(h->flags != j->flags || h->ambientLight != j->ambientLight, "sector %d has flags %x, not %x", i, j->flags, h->flags);
    }
    for (int i = 0; i < SURFACES; i++)
    {
        const SithSurface *h = &g_host.surfaces[i], *j = &g_joiner.surfaces[i];
        DIFFERS(h->flags != j->flags || h->surfaceInfo.face.extraLight != j->surfaceInfo.face.extraLight, "surface %d isn't the same", i);
    }
    return n;
}

// ---- The tests.

static void everything_changes(void)
{
    kill(3);
    g_host.things[9].flags |= SITH_TF_DISABLED; // an item taken, back later
    g_host.things[12].position.z = 7;           // a box pushed
    remove_thing(14);                           // the gun on the floor taken
    drop_gun(16, 5);                            // the dead enemy's
    remove_thing(4);                            // a body gone, and a gun in its slot
    drop_gun(4, 6);
    g_host.sectors[2].flags &= ~SITH_SECTOR_ADJOINSOFF; // a door opened
    g_host.sectors[6].flags |= SITH_SECTOR_ADJOINSOFF;  // and one closed
    g_host.sectors[4].ambientLight = 0.75;
    g_host.surfaces[6].flags |= SITH_SURFACE_CHANGED;
    g_host.surfaces[1].surfaceInfo.face.extraLight = 1.0;
}

static void test_quiet_level(void)
{
    new_level();
    Join r = join(8, 0, NULL);
    CHECK(!differences("quiet"), "a quiet level isn't the same");
    // 16 things, two messages each; a surface; sectors 2, 3 and 4.
    CHECK(r.sent == 16 * 2 + 1 + 3, "%d messages", r.sent);
    CHECK(r.leftOut == r.sent, "%d looked at again, %d sent", r.leftOut, r.sent);

    // The next joiner gets it all again: what the last one had says nothing of them.
    load_level(&g_joiner);
    Join next = join(8, 0, NULL);
    CHECK(!differences("next"), "the next joiner's isn't the same");
    CHECK(next.sent == r.sent, "the next joiner got %d messages, not %d", next.sent, r.sent);
}

static void test_changes_meanwhile(void)
{
    // At each point of the sending, before, amid and after the things' turns.
    for (int after = 0; after <= 17; after++)
    {
        char when[32];
        snprintf(when, sizeof(when), "changed after %d", after);
        new_level();
        Join r = join(8, after, everything_changes);
        CHECK(!differences(when), "%s", when);
        // Not the whole level again: what changed, at most twice.
        CHECK(r.sent <= 16 * 2 + 1 + 3 + 24, "%s: %d messages", when, r.sent);
    }
}

static void test_slot_of_a_thing_gone(void)
{
    new_level();
    kill(5);
    remove_thing(5);
    drop_gun(5, 1);
    remove_thing(6);
    join(8, 0, NULL);
    CHECK(g_joiner.things[5].type == SITH_THING_ITEM, "the gun in a gone enemy's slot is missing");
    CHECK(!g_joiner.things[6].type, "the gone enemy is there");
    CHECK(!differences("slot"), "slots");

    play(&g_joiner);
    CHECK(!sithThing_GetGuidThing(5), "the gun is taken for the enemy");
    CHECK(sithThing_GetGuidThing(g_joiner.things[5].guid) == &g_joiner.things[5], "the gun isn't found");
    CHECK(sithThing_GetGuidThing(7) == &g_joiner.things[7], "a thing of the level's own isn't found");
}

static void lift_moves(void)
{
    SithThing* lift = &g_host.things[13];
    lift->position.z = 2;
    lift->curframe = 0;
    lift->goalframe = 1;
    lift->trackParams.flags = 3;
    lift->trackParams.vel.z = 0.5;
}

static void test_lift_in_a_campaign(void)
{
    // A move already under way, or started just before the v2 snapshot.
    for (int after = 1; after >= 0; after--)
    {
        new_level();
        g_host.things[13].moveType = g_joiner.things[13].moveType = SITH_MT_PATH;
        g_host.templates[0].moveType = g_joiner.templates[0].moveType = SITH_MT_PATH;
        g_campaign = 1;
        if (!after) lift_moves();
        join(8, after, after ? lift_moves : NULL);
        g_campaign = 0;
        const SithThing *h = &g_host.things[13], *j = &g_joiner.things[13];
        CHECK(h->position.z == j->position.z && h->sector - g_host.sectors == j->sector - g_joiner.sectors, "the lift is elsewhere");
        CHECK(j->goalframe == 1 && j->trackParams.flags == 3 && j->trackParams.vel.z == h->trackParams.vel.z,
              "the lift is on its way to %d, not 1 (after %d)", j->goalframe, after);
    }
}

// Who and what stands on a lift, or is held to it by a script, in the host's game does so in the joiner's, and the
// lift knows of them: it takes them along. There, what physics finds a floor for did so as the level was loaded.
static const SithThing* stands_on(const Game* g, int slot)
{
    const SithThing* t = &g->things[slot];
    if (!(t->attach_flags & (SITH_ATTACH_THING | SITH_ATTACH_THINGFACE))) return NULL;
    for (const SithThing* i = t->attachedThing->pAttachedThing; i; i = i->pNextAttachedThing)
        if (i == t) return t->attachedThing;
    CHECK(0, "thing %d is on %d, which doesn't know of it", slot, (int)(t->attachedThing - g->things));
    return NULL;
}
static rdFace g_faces[3];
static rdVector3 g_corners[3];
static void step_on(Game* g, int slot, int lift, int face)
{
    play(g);
    sithThing_AttachThingToThingFace(&g->things[slot], &g->things[lift], &g_faces[face], g_corners, 1);
}
static void meanwhile_on_the_lift(void)
{
    sithThing_DetachThing(&g_host.things[4]); // one gets off, and another on
    rdVector_Zero3(&g_host.things[4].physicsParams.vel);
    step_on(&g_host, 5, 13, 2);
    lift_moves();
    g_host.things[13].trackParams.moveVel = 1;
}
static void test_on_a_lift(void)
{
    static int corners[3];
    static rdMesh mesh;
    static rdModel3 model;
    for (int i = 0; i < 3; ++i) g_faces[i].vertexPosIdx = &corners[i];
    mesh.faces = g_faces;
    mesh.numFaces = 3;
    mesh.aVertices = g_corners;
    model.numGeos = 1;
    model.aGeos[0].numMeshes = 1;
    model.aGeos[0].aMeshes = &mesh;
    for (int after = 0; after <= 17; ++after)
    {
        for (g_campaign = 0; g_campaign < 2; ++g_campaign)
        {
            if (g_campaign && after) continue; // no intermediate frames in this mode
            new_level();
            for (int k = 0; k < 2; ++k)
            {
                Game* g = k ? &g_joiner : &g_host;
                g->things[13].moveType = g->templates[0].moveType = SITH_MT_PATH;
                g->things[13].renderData.type = g->templates[0].renderData.type = RD_THING_MODEL3;
                g->things[13].renderData.model3 = g->templates[0].renderData.model3 = &model;
                step_on(g, 3, 13, 0);
                step_on(g, 4, 13, 1);
                step_on(g, 9, 13, 1);
            }
            play(&g_host);
            sithThing_AttachThingToThing(&g_host.things[12], &g_host.things[13]); // by a script of the host's
            g_numAttached = 0;
            join(8, after, meanwhile_on_the_lift);
            CHECK(g_numAttached == 4 * g_campaign, "%d things on others", g_numAttached);
            for (int i = 0; i < THINGS; ++i)
            {
                if (!g_host.things[i].type) continue;
                const SithThing *h = stands_on(&g_host, i), *j = stands_on(&g_joiner, i);
                if (g_campaign || (i != 4 && i != 5 && i != 12)) // other games send no lifts whole, and find floors themselves
                    CHECK((h ? h - g_host.things : -1) == (j ? j - g_joiner.things : -1), "after %d, campaign %d: thing %d is on %d, not %d", after,
                          g_campaign, i, j ? (int)(j - g_joiner.things) : -1, h ? (int)(h - g_host.things) : -1);
                if (g_campaign && h && g_host.things[i].moveType == SITH_MT_PHYSICS)
                {
                    CHECK(g_host.things[i].attachedSufaceInfo == g_joiner.things[i].attachedSufaceInfo, "thing %d is on another side of it", i);
                    CHECK(!memcmp(&g_host.things[i].physicsParams.vel, &g_joiner.things[i].physicsParams.vel, sizeof(rdVector3)), "thing %d slides", i);
                }
            }
        }
    }
    g_campaign = 0;
}

// In v2 the running keys of scripted scenery and dropped items travel
// alongside their owners, as do those of enemies.
static void test_moves(void)
{
    static rdPuppet puppets[THINGS];
    for (g_campaign = 0; g_campaign < 2; ++g_campaign)
    {
        new_level();
        for (int i = 0; i < THINGS; ++i) g_host.things[i].renderData.puppet = &puppets[i];
        join(8, 0, NULL);
        for (int i = 0; i < THINGS; ++i)
            CHECK(g_puppetOf[i] == (g_campaign && i <= g_host.world.numThings), "thing %d: %d times", i, g_puppetOf[i]);
    }
    g_campaign = 0;
}

// Between the welcome and the joiner's own word that they're there, the host's game goes on, and tells
// everybody. The list of players waits until they are: it would say that they aren't.
static void tell_list(int count)
{
    const int before = g_numMail;
    sithComm_netMsgTmp.netMsg.cogMsgId = DSS_LEAVEJOIN;
    sithComm_netMsgTmp.netMsg.msg_size = 12;
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 0);
    CHECK(g_numMail == before + count, "%d lists of players, not %d", g_numMail - before, count);
    g_numMail = before;
}
static void tell_everybody(void)
{
    const int gone = g_host.things[15].guid;
    remove_thing(15);
    sithDSSThing_DestroyThing(gone, -1);
    drop_gun(16, 5);
    sithDSSThing_FullDescription(&g_host.things[16], -1, 1);
    g_host.surfaces[3].flags |= SITH_SURFACE_CHANGED;
    g_host.surfaces[3].surfaceInfo.face.extraLight = 0.5;
    sithDSS_SurfaceStatus(&g_host.surfaces[3], -1, 1);
}
static void on_the_way(void)
{
    tell_list(0);
    tell_everybody();
}
static void arrived(void)
{
    jkPlayer_playerInfos[1].flags |= 5;
    tell_list(1);
    tell_everybody();
    jkPlayer_playerInfos[1].flags &= ~5;
}
static void test_on_the_way(void)
{
    for (int i = 0; i < 2; ++i)
    {
        new_level();
        g_afterWelcome = i ? arrived : on_the_way;
        join(8, 0, NULL);
        CHECK(!differences(i ? "arrived" : "on the way"), "what everybody was told is missing");
    }
    // Nobody is in the slot by now (the first one hears it all), and another player's game doesn't decide who's there.
    g_afterWelcome = NULL;
    g_numMail = g_numToNobody = 0;
    tell_everybody();
    CHECK(!g_numMail && g_numToNobody == 3, "%d messages to who has left, %d to nobody", g_numMail, g_numToNobody);
    jkPlayer_playerInfos[1].playerNetId = JOINER;
    sithNet_isServer = 0;
    tell_everybody();
    CHECK(!g_numMail, "%d messages from another player", g_numMail);
    sithNet_isServer = 1;
    tell_everybody();
    CHECK(g_numMail == 3, "%d messages, not 3", g_numMail);
    jkPlayer_playerInfos[1].playerNetId = 0;
}

// What was on a player's own screen is their game's to know. In a campaign, the host's word on a thing leaves that as it is.
static void test_own_screen(void)
{
    for (g_campaign = 0; g_campaign < 2; ++g_campaign)
    {
        new_level();
        g_joiner.things[3].flags |= SITH_TF_INCAMFOV;
        g_host.things[4].flags |= SITH_TF_INCAMFOV;
        join(8, 0, NULL);
        CHECK(!(g_joiner.things[3].flags & SITH_TF_INCAMFOV) == !g_campaign, "in a campaign: %d", g_campaign);
        CHECK(g_joiner.things[4].flags & SITH_TF_INCAMFOV, "what the host has seen");
        CHECK(!(g_joiner.things[5].flags & SITH_TF_INCAMFOV), "what nobody has seen");
    }
    g_campaign = 0;
}

// Some 500 things can be gone from a campaign's level, more than the original game's list holds.
static void test_long_list(void)
{
    static int removed[600];
    new_level();
    for (int i = 0; i < 600; ++i) sithMulti_RemoveStaticThing(1000 + i);
    memset(removed, 0, sizeof(removed));
    g_numMail = 0;
    sithMulti_SendLevel(JOINER);
    for (int i = 0; i < g_numMail; ++i)
    {
        int guid;
        memcpy(&guid, g_mail[i].pktData, 4);
        if (g_mail[i].netMsg.cogMsgId == DSS_DESTROYTHING && guid >= 1000 && guid < 1600) removed[guid - 1000]++;
    }
    for (int i = 0; i < 600; ++i) CHECK(removed[i] == 1, "%d is told gone %d times", 1000 + i, removed[i]);
}

static void test_pace(void)
{
    new_level();
    g_interval = 30;
    Join slow = join(10, 0, NULL);
    new_level();
    g_interval = 8;
    Join fast = join(10, 0, NULL);
    // A frame may have time for several more steps than a small level needs.
    // The welcome ends this transfer. Never resume it with the broadcast id.
    new_level();
    g_numToNobody = 0;
    Join burst = join(256, 0, NULL);
    CHECK(burst.frames == 1 && burst.sent == fast.sent, "%d frames and %d messages", burst.frames, burst.sent);
    CHECK(!g_numToNobody, "%d messages sent to id zero after the welcome", g_numToNobody);
    CHECK(stdComm_currentBigSyncStage == 2 && !stdComm_dword_832208, "level cursor advanced past the welcome");
    CHECK(slow.sent == fast.sent, "%d and %d messages", slow.sent, fast.sent);
    CHECK(slow.frames >= 50 && slow.frames <= 75, "%d frames of 10 ms at 30 ms each", slow.frames);
    CHECK(fast.frames >= 13 && fast.frames <= 20, "%d frames of 10 ms at 8 ms each", fast.frames);
}

static void test_notes(void)
{
    new_level();
    join(8, 0, NULL);
    uint8_t a[12] = {DSS_THINGPOS, 0, 1, 0, 9}, b[12] = {DSS_THINGPOS, 0, 2, 0, 9};
    CHECK(!sithMulti_JoinerHas(JOINER, a, sizeof(a)), "noted with nobody joining");
    sithNet_bNeedsFullThingSyncForLeaveJoin = 1;
    sithMulti_newPlayerId = JOINER;
    sithMulti_JoinerStart();
    sithMulti_bJoinerAgain = 1;
    CHECK(!sithMulti_JoinerHas(JOINER + 1, a, sizeof(a)), "somebody else's");
    CHECK(!sithMulti_JoinerHas(JOINER, a, sizeof(a)), "new to them");
    CHECK(sithMulti_JoinerHas(JOINER, b, sizeof(b)), "the same but for its number");
    b[4] = 8;
    CHECK(!sithMulti_JoinerHas(JOINER, b, sizeof(b)), "says something else");
    // With no room for more, everything goes, and the look for a place still ends.
    for (uint32_t i = 0; i < 2 * JOINER_NOTES; i++)
    {
        memcpy(a + 4, &i, 4);
        a[8] = 1;
        CHECK(!sithMulti_JoinerHas(JOINER, a, sizeof(a)), "note %u", i);
    }
    CHECK(sithMulti_numJoinerNotes == JOINER_NOTES * 3 / 4, "%d notes", sithMulti_numJoinerNotes);
    sithMulti_bJoinerAgain = 0;
    sithNet_bNeedsFullThingSyncForLeaveJoin = 0;
}

int main(void)
{
    g_interval = 8;
    test_quiet_level();
    test_changes_meanwhile();
    test_slot_of_a_thing_gone();
    test_lift_in_a_campaign();
    test_on_a_lift();
    test_moves();
    test_on_the_way();
    test_own_screen();
    test_long_list();
    test_pace();
    test_notes();
    if (!g_failures) printf("joining a level under way: %d checks passed\n", g_checks);
    return g_failures != 0;
}
