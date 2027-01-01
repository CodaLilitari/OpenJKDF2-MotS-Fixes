// Numbers another player's game sends that pick a place in this game's lists:
// the speaker and the length of a chat message (sithMulti_ProcessChat), and
// whose saber a saber message is about (jkDSS_ProcessSetSaberInfo2), in Jedi
// Knight and in Mysteries of the Sith. One that's outside the list leaves
// everything as it was. The ones games do send work as before. And the kinds of
// message that only a save should hold (sithComm_IsSaveOnly).
//
// From JKWeb's packaging/wasm/test/message-bounds-test.c (tristamus/OpenJKDF2#241).
// run_jkweb_ports_test.py cuts the handlers out of src/.

#include "Dss/sithMulti.h"
#include "Dss/jkDSS.h"
#include "World/jkPlayer.h"
#include "Gameplay/jkSaber.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks = 0, failed = 0;
#define CHECK(cond, ...) do { \
    checks++; \
    if (!(cond)) { \
        failed++; \
        fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
        fprintf(stderr, __VA_ARGS__); \
        fputc('\n', stderr); \
    } \
} while (0)

// ---- What the two handlers use of the engine, with its lists at their real sizes.

int Main_bMotsCompat = 0;
uint32_t jkPlayer_maxPlayers = 4;
int jkPlayer_numOtherThings = 0;
SithPlayer jkPlayer_playerInfos[JKPLAYER_NUM_INFOS];
jkPlayerInfo playerThings[NUM_JKPLAYER_THINGS];
jkPlayerInfo jkPlayer_otherThings[NUM_JKPLAYER_THINGS];
jkPlayerInfo jkPlayer_aMotsInfos[NUM_JKPLAYER_THINGS];

char* _strncpy(char* to, const char* from, size_t n) { return strncpy(to, from, n); }
// Not a campaign here.
int sithMulti_IsCoop(void) { return 0; }

static char16_t sithMulti_chatWStrTmp[256];
static int shown;
static int test_snwprintf(char16_t* out, size_t n, const char16_t* format, ...)
{
    // The speaker's name and the message are read as the game reads them.
    va_list args;
    va_start(args, format);
    size_t at = 0;
    if (format[1] == 's') // u"%s says '%S'"
        for (const char16_t* name = va_arg(args, const char16_t*); *name && at + 1 < n; name++)
            out[at++] = *name;
    for (const char* text = va_arg(args, const char*); *text && at + 1 < n; text++)
        out[at++] = (uint8_t)*text;
    out[at] = 0;
    va_end(args);
    return (int)at;
}
#define jk_snwprintf test_snwprintf
#define sithConsole_AlertSound() ((void)0)
#define sithConsole_PrintWString(line) ((void)(line), shown++)

static SithThing thing;
static rdPolyline polyline;
static int sabers;
SithThing* sithThing_GetGuidThing(int guid) { return guid == 77 ? &thing : NULL; }
#define sithModel_GetModelByIndex(idx) ((void)(idx), (rdModel3*)NULL)
#define jkSaber_SetWeaponModel(info, model, mesh) ((void)(model), sabers++, 0)
#define jkSaber_RefreshGlowForWeapon(info) ((void)(info))
#define jkSaber_InitializeSaberInfo(t, side, tip, base, end, len, wall, blood, saber) \
    ((void)(side), (void)(tip), (t)->playerInfo->polylineThing.polyline = &polyline)
#define sithTemplate_GetTemplateByIndex(idx) ((void)(idx), (SithThing*)NULL)

#include "message-bounds-code.inc"

// ---- The tests.

static SithMessage chat(int speaker, int length, const char* text)
{
    SithMessage msg = {0};
    int32_t head[3] = { -1, speaker, length };
    memcpy(msg.pktData, head, sizeof(head));
    strcpy((char*)msg.pktData + sizeof(head), text);
    msg.netMsg.cogMsgId = DSS_CHAT;
    msg.netMsg.msg_size = sizeof(head) + strlen(text) + 1;
    return msg;
}

static void testChat(void)
{
    memcpy(jkPlayer_playerInfos[JKPLAYER_NUM_INFOS - 1].player_name, u"Last", sizeof(u"Last"));
    struct { int speaker, length, shows; } cases[] = {
        { 0, 3, 1 }, { -1, 3, 1 }, { JKPLAYER_NUM_INFOS - 1, 3, 1 }, { 1, 1, 1 }, { 1, 500, 1 },
        { JKPLAYER_NUM_INFOS, 3, 0 }, { 0x7fffffff, 3, 0 }, { 0, 0, 0 }, { 0, -1, 0 }, { -1, (int)0x80000000, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
    {
        SithMessage msg = chat(cases[i].speaker, cases[i].length, "hi");
        shown = 0;
        sithMulti_ProcessChat(&msg);
        CHECK(shown == cases[i].shows, "chat from %d, length %d, was shown %d times", cases[i].speaker, cases[i].length, shown);
    }
}

static SithMessage saber(int notPlayer, int index)
{
    SithMessage msg = {0};
    uint8_t* p = (uint8_t*)msg.pktData;
    uint16_t kind = (uint16_t)notPlayer;
    int16_t idx = (int16_t)index;
    int32_t guid = 77, model = -1;
    memcpy(p, &kind, 2);
    memcpy(p + 2, &idx, 2);
    memcpy(p + 4, &guid, 4);
    memcpy(p + 8, &model, 4);
    msg.netMsg.cogMsgId = DSS_SABERINFO2;
    msg.netMsg.msg_size = 64;
    return msg;
}

static void testSabers(void)
{
    static jkPlayerInfo own;
    for (int mots = 0; mots <= 1; mots++)
    {
        struct { int notPlayer, index; jkPlayerInfo* gets; } cases[] = {
            { 0, 0, &playerThings[0] }, { 0, 3, &playerThings[3] }, { 0, JKPLAYER_NUM_INFOS - 1, &playerThings[JKPLAYER_NUM_INFOS - 1] },
            { 1, 0, &jkPlayer_otherThings[0] }, { 1, NUM_JKPLAYER_THINGS - 1, &jkPlayer_otherThings[NUM_JKPLAYER_THINGS - 1] },
            { 1, 0x4005, mots ? &jkPlayer_aMotsInfos[5] : NULL }, // a MotS enemy's saber
            { 1, 0x7fff, NULL }, // what a game sends for one that's in no list
            { 0, JKPLAYER_NUM_INFOS, NULL }, { 0, NUM_JKPLAYER_THINGS - 1, NULL }, { 0, NUM_JKPLAYER_THINGS, NULL }, { 0, -1, NULL },
            { 1, NUM_JKPLAYER_THINGS, NULL }, { 1, 0x4000 + NUM_JKPLAYER_THINGS, NULL }, { 1, -1, NULL }, { 1, -0x8000, NULL },
        };
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
        {
            Main_bMotsCompat = mots;
            jkPlayer_maxPlayers = 4;
            jkPlayer_numOtherThings = 0;
            thing.playerInfo = &own;
            sabers = 0;
            SithMessage msg = saber(cases[i].notPlayer, cases[i].index);
            jkDSS_ProcessSetSaberInfo2(&msg);
            CHECK(thing.playerInfo == (cases[i].gets ? cases[i].gets : &own) && sabers == !!cases[i].gets,
                  "%s, %s %d", mots ? "MotS" : "JK", cases[i].notPlayer ? "other thing" : "player", cases[i].index);
            CHECK(jkPlayer_maxPlayers <= JKPLAYER_NUM_INFOS && jkPlayer_numOtherThings <= NUM_JKPLAYER_THINGS,
                  "%s, %d players and %d others after %d", mots ? "MotS" : "JK", (int)jkPlayer_maxPlayers, jkPlayer_numOtherThings, cases[i].index);
        }
    }
}

static void testSaveOnly(void)
{
    const int kept[] = { DSS_INVENTORY, DSS_ID_1F, DSS_SYNCEVENTS, DSS_SYNCCAMERAS, DSS_SYNCPALEFFECTS,
                         DSS_ID_32, DSS_ID_33, DSS_HUDTARGET, DSS_ID_36 };
    int count = 0;
    for (int id = 0; id < 65536; id++)
        count += sithComm_IsSaveOnly(id);
    for (size_t i = 0; i < sizeof(kept) / sizeof(kept[0]); i++)
        CHECK(sithComm_IsSaveOnly(kept[i]), "message %d is taken from a player", kept[i]);
    CHECK(count == (int)(sizeof(kept) / sizeof(kept[0])), "%d kinds of message are left out", count);
}

int main(void)
{
    testChat();
    testSabers();
    testSaveOnly();
    printf("%s: %d checks, %d failed\n", failed ? "FAIL" : "PASS", checks, failed);
    return failed ? 1 : 0;
}
