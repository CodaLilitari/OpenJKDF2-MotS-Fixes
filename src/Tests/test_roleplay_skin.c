#include "Gameplay/jkRoleplayPure.h"

#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

#define SITH_THING_PLAYER 10
#define RD_THING_MODEL3 1
#define __strcmpi strcasecmp

typedef struct { const char* filename; } rdModel3;
typedef int SithWorld, sithSoundClass;
typedef struct {
    int type;
    int guid;
    struct { int type; rdModel3* model3; } renderData;
    sithSoundClass* pSoundClass;
} SithThing;
typedef struct { struct { int msg_size; } netMsg; int guid; char model[32]; uint32_t mark; } SithMessage;

static SithWorld active, prior;
static SithWorld *sithWorld_g_pCurrentWorld = &active, *sithWorld_g_pLastLoadedWorld = &prior;
static sithSoundClass base, other;
static SithThing local = {SITH_THING_PLAYER, 7, {0, NULL}, &base}, peer = {SITH_THING_PLAYER, 7, {0, NULL}, &base};
static int inDuel, enabled = 1, sithNet_isMulti = 1, sends, loads;
static int jkRoleplay_IsOn(void) { return enabled; }
static SithThing* rp_get_local_player(void) { return &local; }
static int rp_is_in_duel(SithThing* p) { assert(p == &local); return inDuel; }
static void rp_notify_local(const char* text) { (void)text; }

/* A voice past the former limit, a conflict, a repeated pair, and a failed load. */
static int line;
static char stdConffile_g_aLine[128];
static int stdConffile_Open(const char* file)
{
    assert(!strcmp(file, "misc\\models.dat"));
    line = 0;
    return 1;
}
static int stdConffile_ReadLine(void)
{
    static const char* tail[] = {
        "129: alt.3do other.snd", "130: shared.3do base.snd",
        "131: SHARED.3do other.snd", "132: ALT.3do OTHER.snd", "133: broken.3do missing.snd",
        "134: quiet.3do none", "135: long.3do abcdefghijklmnopqrstuvwxyz123456.snd"
    };
    int n = line++;
    if (!n) strcpy(stdConffile_g_aLine, "nummodels: 135");
    else if (n <= 128) snprintf(stdConffile_g_aLine, sizeof(stdConffile_g_aLine), "%d: m%d.3do base.snd", n, n);
    else if (n <= 135) strcpy(stdConffile_g_aLine, tail[n - 129]);
    else return 0;
    return 1;
}
static void stdConffile_Close(void) {}

static rdModel3* sithModel_Load(const char* name, int skipDefault)
{
    static rdModel3 models[] = {{"alt.3do"}, {"m1.3do"}, {"shared.3do"}, {"custom.3do"}, {"broken.3do"}};
    assert(skipDefault);
    for (size_t i = 0; i < sizeof(models) / sizeof(models[0]); ++i)
        if (!strcasecmp(models[i].filename, name)) return &models[i];
    return NULL;
}
static int sithThing_SetThingModel(SithThing* p, rdModel3* model)
{
    if (p->renderData.model3 == model) return 0;
    p->renderData.type = RD_THING_MODEL3;
    p->renderData.model3 = model;
    return 1;
}
static sithSoundClass* sithSoundClass_Load(char* name)
{
    assert(sithWorld_g_pLastLoadedWorld == &active);
    ++loads;
    if (!strcasecmp(name, "base.snd")) return &base;
    if (!strcasecmp(name, "other.snd")) return &other;
    assert(!strcasecmp(name, "missing.snd"));
    return NULL;
}
static int sithSoundClass_SetThingClass(SithThing* p, sithSoundClass* sound)
{
    assert(sound);
    p->pSoundClass = sound;
    return 1;
}
static SithMessage sithComm_netMsgTmp;
static void sithComm_SendMsgToPlayer(SithMessage* msg, int to, int flags, int reliable)
{
    assert(msg == &sithComm_netMsgTmp && to == -1 && flags == 255 && reliable);
    ++sends;
}
#define NETMSG_START SithMessage* out = &sithComm_netMsgTmp; out->netMsg.msg_size = 0
#define NETMSG_PUSHS32(x) do { out->guid = (x); out->netMsg.msg_size += 4; } while (0)
#define NETMSG_PUSHSTR(x,n) do { snprintf(out->model, n, "%s", x); out->netMsg.msg_size += (n); } while (0)
#define NETMSG_PUSHU32(x) do { out->mark = (x); out->netMsg.msg_size += 4; } while (0)
#define NETMSG_END(id) ((void)0)
#define NETMSG_POPU32() input->mark
static SithThing* sithThing_GetGuidThing(int guid) { assert(guid == 7); return &peer; }
#define NETMSG_IN_START(msg) SithMessage* input = (msg)
#define NETMSG_POPS32() input->guid
#define NETMSG_POPSTR(dst, size) memcpy(dst, input->model, size)

void sithDSSThing_SetRoleplaySkin(SithThing *pThing, int idTo);
#include "roleplay_skin.inc"

int main(void)
{
    inDuel = 1;
    rp_cmd_skin("alt");
    inDuel = 0;
    rp_cmd_skin("missing");
    assert(!sends && !loads && !local.renderData.model3);

    rp_cmd_skin("AlT");
    assert(local.pSoundClass == &other && sends == 1 && sithWorld_g_pLastLoadedWorld == &prior);
    SithMessage msg = sithComm_netMsgTmp;
    assert(msg.netMsg.msg_size == 40 && msg.mark == 0x5250534Bu);
    local.pSoundClass = &base;
    rp_cmd_skin("alt.3do"); /* Same model, stale voice. */
    assert(local.pSoundClass == &other);
    rp_cmd_skin("shared");
    rp_cmd_skin("custom");
    jkRoleplay_ApplySkinSound(&local, "quiet.3do");
    jkRoleplay_ApplySkinSound(&local, "long.3do");
    assert(local.pSoundClass == &other && loads == 2);
    rp_cmd_skin("broken");
    assert(local.pSoundClass == &other && loads == 3 && sithWorld_g_pLastLoadedWorld == &prior);
    rp_cmd_skin("m1");
    assert(local.pSoundClass == &base && sends == 6);

    sithDSSThing_SetModel(&local, -1);
    assert(sithComm_netMsgTmp.netMsg.msg_size == 36);
    peer.pSoundClass = &other;
    assert(sithDSSThing_ProcessSetModel(&sithComm_netMsgTmp) && peer.pSoundClass == &other);
    peer.pSoundClass = &base;
    msg.netMsg.msg_size = 39;
    assert(sithDSSThing_ProcessSetModel(&msg) && peer.pSoundClass == &base);
    msg.netMsg.msg_size = 40;
    ++msg.mark;
    assert(sithDSSThing_ProcessSetModel(&msg) && peer.pSoundClass == &base);
    --msg.mark;
    peer.type = 0;
    assert(sithDSSThing_ProcessSetModel(&msg) && peer.renderData.model3 && peer.pSoundClass == &base);
    peer.type = SITH_THING_PLAYER;
    enabled = 0;
    assert(sithDSSThing_ProcessSetModel(&msg) && peer.pSoundClass == &base);
    enabled = 1;
    assert(sithDSSThing_ProcessSetModel(&msg) && peer.pSoundClass == &other);
    assert(local.pSoundClass == &base && sends == 7 && loads == 5);
    assert(sithWorld_g_pLastLoadedWorld == &prior);
    puts("Roleplay local and peer skin voices passed.");
    return 0;
}
