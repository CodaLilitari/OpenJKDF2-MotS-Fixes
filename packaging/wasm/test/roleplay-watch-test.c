#include "Dss/sithMulti.h"
#include "Engine/rdPuppet.h"
#include "Gameplay/jkRoleplayPure.h"
#include "Primitives/rdVector.h"
#include "World/sithTrackThing.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static SithWorld world;
static SithWorld *sithWorld_g_pCurrentWorld = &world, *sithWorld_g_pStaticWorld = &world;
static SithPlayer jkPlayer_playerInfos[JKPLAYER_NUM_INFOS];
static SithThing players[2];
static rdPuppet puppets[2];
static rdModel3 model;
static rdKeyframe keys[] = { {.name="rp_sit.key"}, {.name="rp_sit_armed.key"}, {.name="rp_wave.key"} };
static SithMessage sithComm_netMsgTmp;
static int rpOn = 1, playerThingIdx, sends, receiver, wireLen;
static uint8_t wire[32];
static struct { int pose; } s_rp;
static int jkRoleplay_IsOn(void) { return rpOn; }
static SithThing* rp_get_local_player(void) { return &players[0]; }
SithThing* sithThing_GetGuidThing(int guid) {
    for (int i = 0; i < 2; ++i) if (players[i].guid == guid) return &players[i];
    return NULL;
}
static rdKeyframe* sithKeyFrame_GetByIdx(int id) {
    for (int i = 0; i < 3; ++i) if (keys[i].id == (uint32_t)id) return &keys[i];
    return NULL;
}
static void sithPuppet_DefaultCallback(SithThing* p, int32_t tr, uint32_t marker) {}
// A key on something that goes from stop to stop stops it. Players don't go that way.
void rdVector_Copy3(rdVector3* to, const rdVector3* from) { *to = *from; }
void sithTrackThing_Stop(SithThing* p) { (void)p; assert(0); }
void* _memset(void* dst, int value, size_t count) { return memset(dst, value, count); }
static struct HostServices services;
struct HostServices* rdroid_g_pHS = &services;
#undef SITH_ASSERTREL
#define SITH_ASSERTREL assert
#define stdMath_Clamp(v,lo,hi) fminf(fmaxf((v),(lo)),(hi))
static int stdComm_WSRelay_TimelineTime(SithThing* p, uint32_t* time) { *time = 123; return 1; }

// Transport only. The fixture uses the production encoders, decoders and puppet tracks.
static void sithComm_SendMsgToPlayer(SithMessage* msg, int to, int stream, int reliable)
{
    assert(stream == 1 && msg->netMsg.msg_size <= sizeof(wire)-4);
    ++sends;
    receiver = to;
    uint16_t id = msg->netMsg.cogMsgId, resend = 77;
    memcpy(wire, &id, 2);
    memcpy(wire+2, &resend, 2);
    memcpy(wire+4, msg->pktData, msg->netMsg.msg_size);
    wireLen = msg->netMsg.msg_size+4;
}

#include "handlers.inc"

static void headAim(void)
{
    SithPuppetClass cls = {0};
    cls.aJoints[JOINTTYPE_NECK] = 0;
    cls.aJoints[JOINTTYPE_TORSO] = 1;
    cls.aJoints[JOINTTYPE_PRIMARYWEAPJOINT] = cls.aJoints[JOINTTYPE_SECONDARYWEAPJOINT] = -1;
    rdVector3 joints[2] = {{0, 3, 0}, {0, -7, 0}}, look = {40, 60, 0};
    SithThing enemy = players[0];
    enemy.type = SITH_THING_ACTOR;
    SithThing* actors[] = { &enemy, &players[1], &players[0] };
    model.numHNodes = 2;
    for (int i = 0; i < 3; ++i) {
        actors[i]->pPuppetClass = &cls;
        actors[i]->renderData.hierarchyNodes2 = joints;
        for (rpOn = 0; rpOn <= 1; ++rpOn) {
            s_rp.pose = i == 2 ? JKRP_POSE_NONE : JKRP_POSE_SIT;
            sithActor_SetHeadPYR(actors[i], &look);
            assert(joints[0].y == 3 && joints[1].y == -7);
            assert(joints[0].x == 20 && joints[1].x == 20);
        }
    }
    rpOn = 1;
    for (int pose = JKRP_POSE_SIT; pose <= JKRP_POSE_SITGROUND; ++pose) {
        s_rp.pose = pose;
        look.y = 60;
        sithActor_SetHeadPYR(&players[0], &look);
        assert(joints[0].y == 15 && joints[1].y == 45);
        look.y = 0;
        sithActor_SetHeadPYR(&players[0], &look);
        assert(joints[0].y == 0 && joints[1].y == 0);
    }
    s_rp.pose = JKRP_POSE_SLEEP;
    sithActor_SetHeadPYR(&players[0], &look);
    assert(joints[0].x == 12 && joints[1].x == 0);
}

static void remember(int from)
{
    uint16_t id;
    memcpy(&id, wire, 2);
    wsrelay_ViewerUpdatePose(id, wire, wireLen, from);
}

static void watchPose(int slot, int key, int cancel)
{
    const int guid = ((slot+1)<<16) | 3;
    const int feed = 12345;
    SithThing* player = &players[slot];
    rdPuppet* puppet = player->renderData.puppet;
    int before = sends;
    puppet->aTracks[2] = (rdPuppetTrack){ .status=0x41, .keyframe=&keys[key], .lowPri=4, .field_130=guid };
    puppet->aTracks[3] = (rdPuppetTrack){ .status=1, .keyframe=&keys[2] }; // a wave layered over it
    sithMulti_FeedPlayerPose(player, feed);
    assert(sends == before+1 && receiver == feed);
    remember(1); // the host snapshots every player's puppet
    memset(puppet->aTracks, 0, sizeof(puppet->aTracks)); // fresh viewer

    sithDSSThing_PlayKey(player, &keys[2], 0x28, 5, guid+1, -1, 1);
    remember(slot+1);
    if (cancel) {
        sithDSSThing_StopKey(player, guid, 0, -1, 1);
        remember(slot+1);
    }
    wsrelay_viewLooksAt = 0; // level models are ready
    int from, len, out[8];
    int rc = wsrelay_ViewerNextLooks(&from, out, &len, sizeof(out));
    if (cancel) {
        assert(rc < 0 && !puppet->aTracks[0].status);
        return;
    }
    uint16_t header[2];
    memcpy(header, out, sizeof(header));
    assert(!rc && from == 1 && len == 22 && header[0] == DSS_PLAYKEY && !header[1]);
    SithMessage restored = {0};
    memcpy(restored.pktData, (uint8_t*)out+4, len-4);
    assert(sithDSSThing_ProcessPlayKey(&restored));
    assert(puppet->aTracks[0].keyframe == &keys[key] && puppet->aTracks[0].field_130 == guid);
    assert(wsrelay_ViewerNextLooks(&from, out, &len, sizeof(out)) < 0);
    // A snapshot replayed on reconnect must reuse the same puppet track.
    assert(sithDSSThing_ProcessPlayKey(&restored) && !puppet->aTracks[1].status);
    sithDSSThing_StopKey(player, guid, 0, -1, 1);
    assert(sithDSSThing_ProcessStopKey(&sithComm_netMsgTmp) && !puppet->aTracks[0].status);
}

int main(void)
{
    for (int i = 0; i < 2; ++i) {
        players[i].type = SITH_THING_PLAYER;
        players[i].guid = i + 13;
        players[i].renderData.type = RD_THING_MODEL3;
        players[i].renderData.model3 = &model;
        players[i].renderData.puppet = &puppets[i];
        puppets[i].renderData = &players[i].renderData;
        jkPlayer_playerInfos[i].pLocalPlayer = &players[i];
        jkPlayer_playerInfos[i].playerNetId = i+1;
        jkPlayer_playerInfos[i].flags = 5;
        players[i].actorParams.pPlayer = &jkPlayer_playerInfos[i];
    }
    for (int i = 0; i < 3; ++i) keys[i].id = 0x8000+i;
    for (int id = 1; id <= JKRP_EMOTE_MAX; ++id) {
        const jkRpEmoteSpec* spec = jkRoleplay_GetEmoteSpec(id);
        assert(jkRoleplay_PersistentKeyFlags(spec->keyFilename) == (spec->isLockedPose ? spec->playFlags : -1));
    }
    headAim();
    watchPose(0, 0, 0);
    watchPose(1, 1, 0);
    watchPose(1, 0, 1);
    puts("Roleplay joint angles, Watch snapshot, catch-up, and live stand passed.");
}
