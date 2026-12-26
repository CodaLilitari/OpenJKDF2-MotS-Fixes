/* Test real command implementations with a small in-memory content pack.
 * Only engine services (resource lookup, transport, COG and puppet) are fake. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum {
    RDPUPPET_MAX_TRACKS = 4, SITHBIN_NUMBINS = 200, JKFLAG_SABERON = 1,
    JKFLAG_SABEREXTEND = 2, JKFLAG_SABERRETRACT = 4,
    SITH_COG_LOCAL = 4, SITH_MESSAGE_TRIGGER = 21, SENDERTYPE_THING = 3,
    SITHSOUNDFLAG_FOLLOWSTHING = 8, JKRP_POSE_NONE = 0, JKRP_POSE_EMOTE = 9,
    JKRP_EMOTE_NONE = 0
};
typedef double flex_t;
typedef struct { float x, y, z; } rdVector3;
typedef struct { const char *name; uint32_t id, numFrames; } rdKeyframe, sithSound;
typedef struct { int refid; } sithPlayingSound;
typedef struct { int status, field_130; rdKeyframe *keyframe; float field_120; } rdPuppetTrack;
typedef struct { rdPuppetTrack aTracks[RDPUPPET_MAX_TRACKS]; } rdPuppet;
typedef struct {
    const char *model;
    void *pPuppetClass;
    int position, jkFlags, idx;
    struct { rdPuppet *puppet; } renderData;
    struct { rdVector3 vel; } physicsParams;
} SithThing;
typedef struct { int pScript, flags; } sithCog;
typedef struct { sithCog *cog; } SithInventoryType;
typedef struct { int actor, guid; float fade; } SithMessage;

static struct {
    uint32_t tauntStart, tauntIndex, flourishStart, poseStartMs;
    char tauntModel[32];
    int holstered, tauntUsed, flourishing, flourishUsed, flourishBin, flourishGuid;
    int emoteTrack, emoteTrackGuid, pose, activeEmoteId;
    int tauntGuid, tauntBin;
    rdKeyframe *tauntKey;
    void *tauntClass;
    rdKeyframe *flourishKey;
    void *flourishClass;
    int fanCount, fanStage, swingCount, nextSwing;
    struct { int frame, sample; } swing[32];
    struct { int frame, stage; } fanCue[64];
} s_rp;
static rdKeyframe keys[] = {
    {"idle.key", 0x8000, 100}, {"staff.key", 0x8001, 100}, {"spin.key", 0x8002, 100},
    {"rp_taunt1.key", 0x8003, 27}, {"rp_taunt2.key", 0x8004, 29}, {"rp_taunt3.key", 0x8005, 30},
    {"dynamic.key", 0x01, 100}, {"invalid.key", UINT32_MAX, 100}, {NULL, 0, 0}
};
static rdKeyframe classes[] = {{"default.pup", 0, 0}, {NULL, 0, 0}};
static sithSound voices[] = {
    {"one.wav", 0x8000, 0}, {"two.wav", 0x8001, 0}, {"three.wav", 0x8002, 0},
    {"dynamic.wav", 1, 0}, {"invalid.wav", UINT32_MAX, 0}, {NULL, 0, 0}
};
static void *sithPuppet_pKeyHashtable = keys, *sithPuppet_pClassHashtable = classes;
static void *sithSound_hashtable = voices;
static void *stdHashtbl_Find(void *table, const char *name) {
    for (rdKeyframe *k = table; k->name; ++k)
        if (!strcasecmp(name, k->name)) return k;
    return NULL;
}
static rdKeyframe *sithKeyFrame_GetByIdx(unsigned id) {
    assert((id ^ 0x8000) < 6);
    return &keys[id ^ 0x8000];
}
static sithSound *sithSound_GetFromIdx(unsigned id) {
    assert((id ^ 0x8000) < 3);
    return &voices[id ^ 0x8000];
}
static const char *tables[4], *cursor;
static char stdConffile_g_aLine[256];
static int stdConffile_Open(const char *name) {
    static const char *const names[] = {"misc\\taunts.dat", "misc\\flourish.dat",
                                        "misc\\flourishfx.dat", "misc\\flourishsnd.dat"};
    assert(!cursor);
    for (int i = 0; i < 4; ++i) if (!strcmp(name, names[i])) {
        cursor = tables[i];
        return cursor != NULL;
    }
    assert(0);
    return 0;
}
static int stdConffile_ReadLine(void) {
    if (!*cursor) return 0;
    size_t n = strcspn(cursor, "\n");
    assert(n < sizeof(stdConffile_g_aLine));
    memcpy(stdConffile_g_aLine, cursor, n);
    stdConffile_g_aLine[n] = 0;
    cursor += n;
    if (*cursor) ++cursor;
    return 1;
}
static void stdConffile_Close(void) { cursor = NULL; }
static uint32_t sithTime_g_msecGameTime;
static int sithMessage_g_outputstream = 1, played, sent, fallback, weaponMode = -1, duel, selectedBin = 10;
static int fan, swings, stopped, stoppedPeer = -1;
static rdPuppet puppet;
static SithThing player = {"hero.3do", classes, 0, JKFLAG_SABERON, 5, {&puppet}, {{0, 0, 0}}};
static sithSound *last;
static sithCog control = {1, SITH_COG_LOCAL};
static SithInventoryType inventory = {&control};
#define __strcmpi strcasecmp
#define rp_get_model_name(a) ((a)->model)
#define rp_is_player_alive(a) ((a) != NULL)
#define rp_is_in_duel(a) (duel)
#define sithWeapon_GetCurWeaponMode() (weaponMode)
#define sithInventory_GetCurrentWeapon(a) (selectedBin)
#define rp_notify_local(msg) ((void)(msg), ++fallback)
#define rp_notify(msg, flag) (++fallback)
#define NETMSG_IN_START(m) int position = 0
#define NETMSG_POPS32() (position++ ? pMsg->guid : pMsg->actor)
#define NETMSG_POPF32() (pMsg->fade)
static SithThing *sithThing_GetGuidThing(int id) { return id == 5 ? &player : NULL; }
static void sithPuppet_StopKey(rdPuppet *p, int i, float fade) {
    assert(p == &puppet && fade == 0.5f);
    stoppedPeer = i;
}
static sithPlayingSound *sithSoundMixer_PlaySoundThing(sithSound *s, SithThing *a,
                                                       float gain, float lo, float hi, int flags) {
    static sithPlayingSound sound = {49};
    assert(a == &player && gain > 0 && lo < hi && flags == SITHSOUNDFLAG_FOLLOWSTHING);
    last = s;
    ++played;
    return &sound;
}
static void sithDSSThing_PlaySound(SithThing *a, int *pos, sithSound *s, float lo, float hi,
                                   int flags, int id, int dest, int stream) {
    assert(a == &player && pos == &player.position && s == last && lo < hi);
    assert(flags == SITHSOUNDFLAG_FOLLOWSTHING && id == 49 && dest == -1 && stream == 255);
    ++sent;
}
static SithInventoryType *sithInventory_GetType(int n) { assert(n == 10); return &inventory; }
static void sithCog_SendMessageEx(sithCog *c, int msg, int type, int src, int st, int id, int tag,
                                  int op, int value, int mark, int who) {
    assert(c == &control && c->flags == SITH_COG_LOCAL && msg == SITH_MESSAGE_TRIGGER);
    assert(type == st && st == SENDERTYPE_THING && src == id && id == 5 && who == id);
    assert(tag == 1414 && mark == tag);
    if (op == 7) { assert(value == 2); ++swings; }
    else { assert(op == (value ? 3 + value : 6)); fan = value; }
}
static int rp_play_keyframe_on_thing(SithThing *a, rdKeyframe *k, int lo, int hi,
                                     int flags, int marker, int *guid) {
    assert(a == &player && lo <= hi && flags && marker == -1);
    *guid = 190;
    puppet.aTracks[0] = (rdPuppetTrack){1, *guid, k, 0};
    return 0;
}
static void rp_stop_track(SithThing *a, int *slot, int *guid, float fade) {
    assert(a == &player && fade > 0 && *guid == puppet.aTracks[*slot].field_130);
    puppet.aTracks[*slot].status = 0;
    *slot = -1;
    *guid = 0;
    ++stopped;
}

enum { INPUT_FUNC_RP_TAUNT, INPUT_FUNC_RP_FLOURISH };
static int jkHud_bChatOpen, jkQuakeConsole_bOpen, presses[2], routed[2];
static int sithControl_GetKey(int key, int *out)
{
    *out = presses[key];
    return 1; /* Key stays down past the cooldown. Only count actual presses. */
}
static int jkRoleplay_TrySlashChat(const char *cmd)
{
    assert(!strcmp(cmd, "/taunt") || !strcmp(cmd, "/flourish"));
    ++routed[!strcmp(cmd, "/flourish")];
    return 1;
}
static const char *const rp_tauntKeys[] = {"rp_taunt1.key", "rp_taunt2.key", "rp_taunt3.key"};
#include "roleplay_performances.inc"

int main(void) {
    presses[0] = 1;
    rp_performance_controls();
    presses[0] = 0;
    for (int i = 0; i < 360; ++i) rp_performance_controls();
    presses[1] = 1;
    rp_performance_controls();
    jkHud_bChatOpen = 1;
    rp_performance_controls();
    jkHud_bChatOpen = 0;
    jkQuakeConsole_bOpen = 1;
    presses[0] = 1;
    rp_performance_controls();
    jkQuakeConsole_bOpen = 0;
    assert(routed[0] == 1 && routed[1] == 1);

    tables[0] = "@grip.3do hero.3do\n"
                "@cycle.3do cycle.3do\n"
                "HERO.3do one.wav two.wav three.wav\n"
                "other.3do three.wav missing.wav one.wav\n"
                "bad.3do invalid.wav dynamic.wav absent.wav";
    sithTime_g_msecGameTime = UINT32_MAX - 100;
    for (int i = 0; i < 4; ++i) {
        player.model = (i == 1 || i == 2) ? "GRIP.3do" : "hero.3do";
        rp_cmd_taunt(&player);
        assert(!strcasecmp(s_rp.tauntModel, "hero.3do"));
        assert(played == i + 1 && sent == played && last == &voices[i % 3]);
        assert(s_rp.tauntKey == &keys[3 + i % 3] && s_rp.pose == JKRP_POSE_EMOTE);
        assert(puppet.aTracks[0].keyframe == s_rp.tauntKey);
        rp_update_taunt(&player, 0);
        assert(s_rp.tauntKey);
        puppet.aTracks[0].status = 0;
        rp_update_taunt(&player, 0);
        assert(!s_rp.tauntKey && !s_rp.pose);
        sithTime_g_msecGameTime += 2499;
        rp_cmd_taunt(&player);
        assert(played == i + 1 && !fallback);
        ++sithTime_g_msecGameTime;
    }
    player.model = "other.3do";
    sithMessage_g_outputstream = 0;
    rp_cmd_taunt(&player);
    assert(last == &voices[2] && sent == 4 && played == 5);
    assert(s_rp.tauntKey == &keys[3]);
    player.physicsParams.vel.x = 1;
    rp_update_taunt(&player, 0);
    assert(!s_rp.tauntKey && !s_rp.pose && stopped == 1);
    player.physicsParams.vel.x = 0;
    sithTime_g_msecGameTime += 2500;
    rp_cmd_taunt(&player);
    assert(!fallback && played == 5 && sent == 4 && s_rp.tauntKey == &keys[4]);
    puppet.aTracks[0].keyframe = &keys[0]; /* same slot and guid, different KEY */
    rp_update_taunt(&player, 0);
    assert(stopped == 1 && puppet.aTracks[0].status && !s_rp.tauntKey && !s_rp.pose);
    player.model = "unlisted.3do";
    sithTime_g_msecGameTime += 2500;
    for (int i = 0; i < RDPUPPET_MAX_TRACKS; ++i) puppet.aTracks[i].status = 1;
    rp_cmd_taunt(&player);
    assert(!s_rp.tauntKey && stopped == 1 && !fallback);
    memset(&puppet, 0, sizeof(puppet));
    rp_cmd_taunt(&player);
    assert(s_rp.tauntKey == &keys[3] && !fallback && sent == 4 && played == 5);
    weaponMode = 1;
    rp_update_taunt(&player, 0);
    assert(!s_rp.tauntKey && stopped == 2);
    weaponMode = -1;
    sithTime_g_msecGameTime += 2500;
    rp_cmd_taunt(&player);
    rp_update_taunt(&player, 1);
    assert(stopped == 3 && !fallback && !s_rp.pose && !s_rp.tauntKey);
    stopped = 0;
    player.model = "other.3do";
    char model[32] = "bad.3do", clips[3][32];
    assert(rp_taunt_clips(model, clips));
    for (unsigned i = 0; i < 3; ++i) assert(!rp_taunt_voice(clips[i]));
    strcpy(model, "cycle.3do");
    assert(!rp_taunt_clips(model, clips) && !cursor);
    tables[1] = "10 * idle.key\n10 default.pup staff.key\n10 @hero.3do spin.key\n"
                "11 * dynamic.key\n12 * invalid.key";
    assert(rp_flourish_key(&player, 10) == &keys[1]);
    assert(!rp_flourish_key(&player, 11) && !rp_flourish_key(&player, 12));
    player.model = "hero.3do";
    tables[2] = "spin.key 0 6 0\nspin.key 10 4 1\nspin.key 48 6 0";
    tables[3] = "spin.key 10 2\nspin.key 32 0";
    duel = 1;
    rp_cmd_flourish(&player);
    assert(!s_rp.flourishing);
    duel = 0;
    player.physicsParams.vel.x = 0.4f;
    rp_cmd_flourish(&player);
    assert(!s_rp.flourishing);
    player.physicsParams.vel.x = 0;
    weaponMode = 1;
    rp_cmd_flourish(&player);
    assert(!s_rp.flourishing);
    weaponMode = -1;
    rp_cmd_flourish(&player);
    assert(s_rp.flourishing && s_rp.flourishKey == &keys[2] && !fan && !swings);
    puppet.aTracks[0].field_120 = 11;
    rp_update_flourish(&player, 0);
    rp_update_flourish(&player, 0);
    assert(fan == 1 && swings == 1);
    puppet.aTracks[0].field_120 = 40;
    rp_update_flourish(&player, 0);
    assert(swings == 1); /* missed a cue while stalled */
    selectedBin = 11;
    rp_update_flourish(&player, 0);
    assert(!fan && stopped == 1 && !s_rp.flourishing && !s_rp.pose);
    selectedBin = 10;
    rp_cmd_flourish(&player);
    assert(!s_rp.flourishing);
    sithTime_g_msecGameTime += 1250;
    control.flags = 0;
    rp_cmd_flourish(&player);
    puppet.aTracks[0].field_120 = 10;
    rp_update_flourish(&player, 0);
    assert(swings == 1 && !fan);
    puppet.aTracks[0].field_130 = 191;
    rp_update_flourish(&player, 0);
    assert(stopped == 1 && !s_rp.flourishing && puppet.aTracks[0].status);
    puppet.aTracks[0].status = 9;
    puppet.aTracks[1] = (rdPuppetTrack){1, 191, &keys[1], 0};
    SithMessage msg = {5, 191, 0.5f};
    assert(sithDSSThing_ProcessStopKey(&msg) && stoppedPeer == 1);
    puppet.aTracks[1].status = 0;
    assert(sithDSSThing_ProcessStopKey(&msg) && stoppedPeer == 0);
    msg.guid = 190;
    stoppedPeer = -1;
    assert(sithDSSThing_ProcessStopKey(&msg) && stoppedPeer == -1);
    tables[2] = "spin.key 0 6 0\nspin.key 17 4 1\nspin.key 16 6 0";
    tables[3] = "spin.key 0 0\nspin.key 6 1";
    rp_flourish_fx_load(&keys[2]);
    rp_flourish_swing_load(&keys[2]);
    assert(!s_rp.fanCount && !s_rp.swingCount && !cursor);
    puts("Roleplay performances, cancellation, cues and peer STOP passed.");
    return 0;
}
