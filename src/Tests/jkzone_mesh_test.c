// Minimal two-player fixture. Use the real packet layout, sender, timeline
// routing and queue. The game world and transport are not needed here.
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "jkzone_playout.h"

/* PACKET_DECLARATIONS */
#define PLATFORM_JKZONE 1
#define JKPLAYER_NUM_INFOS 2
#define SITHSOUNDFLAG_FOLLOWSTHING 0x80
typedef struct { int id; } rdModel3;
typedef struct {
    struct { rdModel3 *model3; } rd_thing;
    int maxTwinkles, twinkleSpawnRate;
} jkPlayerInfo;
typedef struct { int guid, slot; jkPlayerInfo *playerInfo; } SithThing;
typedef struct {
    int netId;
    JKZonePlayout playout;
    JKZonePlayoutPose pose;
    JKZonePlayoutHolds holds;
} JKZoneMotionPeer;

static int motion_bRunning, stdComm_JKZone_bActive, timed, drawn;
static double motion_now;
static JKZoneMotionPeer motion_aPeers[2];
static SithThing actor, *sithPlayer_g_pLocalPlayerThing;
static SithMessage sithComm_netMsgTmp;
static int motion_AnyWith(void) { return timed; }
static int motion_SlotOf(SithThing *t) { return t ? t->slot : -1; }
static JKZoneMotionPeer *motion_Peer(int i) { return i == 1 ? &motion_aPeers[1] : NULL; }
static SithThing *sithThing_GetGuidThing(int id) { return id == actor.guid ? &actor : NULL; }
static int stdComm_JKZone_MotionDrawn(SithThing *t) { return drawn && t == &actor; }
#define sithThing_GetThingByIndex(i) (assert(0), (SithThing *)NULL)
#define motion_Play(h) assert(0)
#define motion_PlayHeld(p, t, r) assert(0)
#define stdComm_JKZone_NoteSwing(t, s, d, b) assert(0)
#define sithComm_SendMsgToPlayer(m, to, flags, reliable) assert((to) == -1 && (reliable))

/* NATIVE_FUNCTIONS */

int main(void)
{
    rdModel3 model = {86};
    jkPlayerInfo info = {{&model}, 4, 7};
    actor = (SithThing){315, 1, &info};
    sithPlayer_g_pLocalPlayerThing = &actor;
    motion_now = 801.0;
    SithMessage *m = &sithComm_netMsgTmp;
    // No timestamp outside JK Zone, for Classic, without a timed peer,
    // or for an update about somebody else's player.
    for (int mask = 0; mask < 16; mask++) {
        stdComm_JKZone_bActive = mask & 1;
        motion_bRunning = mask & 2;
        timed = mask & 4;
        sithPlayer_g_pLocalPlayerThing = (mask & 8) ? &actor : NULL;
        jkDSS_SendJKSetWeaponMesh(&actor);
        assert(m->netMsg.cogMsgId == DSS_JKSETWEAPONMESH);
        assert(m->netMsg.msg_size == (mask == 15 ? 16u : 12u));
        assert(m->pktData[0] == 315 && m->pktData[1] == 86);
        assert(m->pktData[2] == (4u | (7u << 16)));
    }
    assert(m->pktData[3] == 801);
    JKZoneMotionPeer *p = &motion_aPeers[1];
    p->netId = 25;
    p->pose.r = 700.0;
    m->netMsg.idx = 25;
    assert(!stdComm_JKZone_HoldForTimeline(m));
    drawn = 1;
    m->netMsg.idx = 11;
    assert(!stdComm_JKZone_HoldForTimeline(m));
    m->netMsg.idx = 25;
    m->netMsg.msg_size = 12;
    assert(!stdComm_JKZone_HoldForTimeline(m));
    m->netMsg.msg_size = 16;
    assert(stdComm_JKZone_HoldForTimeline(m));
    JKZonePlayoutHeld out;
    assert(!jkZonePlayout_TakeHeld(&p->holds, 800, 810, &out));
    assert(jkZonePlayout_TakeHeld(&p->holds, 801, 810, &out));
    assert(out.len == sizeof(net_msg) + 16 && !memcmp(out.data, m, out.len));

    // A later snapshot may replace just the mesh, even across the wrap.
    for (int start = 0; start < JKZONEPLAYOUT_HOLDS; ++start) {
        p->holds.first = start;
        for (int i = 0; i < JKZONEPLAYOUT_HOLDS; ++i) {
            m->netMsg.msgId = i;
            m->netMsg.cogMsgId = i % 3 == 0 ? DSS_JKSETWEAPONMESH : (i % 3 == 1 ? DSS_PLAYKEY : DSS_PLAYSOUND);
            assert(motion_Hold(p, m, 820 + i));
        }
        stdComm_JKZone_ReplacePendingMesh(&actor, 11);
        assert(p->holds.count == JKZONEPLAYOUT_HOLDS);
        stdComm_JKZone_ReplacePendingMesh(&actor, 25);
        for (int i = 0; i < JKZONEPLAYOUT_HOLDS; ++i) {
            if (!(i % 3)) continue;
            assert(jkZonePlayout_TakeHeld(&p->holds, 820 + i, 850, &out));
            net_msg msg;
            memcpy(&msg, out.data, sizeof(msg));
            assert(msg.msgId == i && out.t == 820 + i);
        }
        assert(p->holds.count == 0);
    }
    puts("JK Zone mesh timing, legacy packets and appearance replacement passed");
    return 0;
}
