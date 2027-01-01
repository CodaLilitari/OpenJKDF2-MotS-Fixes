// Run the production attribution logic without a map or a network connection.
// Player slots deliberately differ from the thing numbers.
#include "Gameplay/jkCoopActor.h"
#include "Cog/sithCog.h"
#include "Cog/sithCogParse.h"
#include "Cog/sithCogFunctionPlayer.h"
#include "Dss/sithMulti.h"
#include "Gameplay/sithInventory.h"
#include "Gameplay/sithPlayer.h"
#include "General/stdHashtbl.h"
#include "Main/Main.h"
#include "World/sithSurface.h"
#include "World/sithWorld.h"
#include "World/sithThing.h"
#include "World/jkPlayer.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int sithNet_isServer = 1;
int playerThingIdx;
int32_t Main_bMotsCompat;
uint32_t jkPlayer_maxPlayers = 2;
SithPlayer jkPlayer_playerInfos[JKPLAYER_NUM_INFOS];
SithThing* sithPlayer_g_pLocalPlayerThing;
tHashTable* sithCog_g_pHashtable;
SithWorld* sithWorld_g_pCurrentWorld;
static SithWorld world;
static int co_op = 1;
static SithThing things[6];
static sithCog scripts[3];
static SithCogScript code;
enum { HOST = 3, GUEST = 4, SHOT = 5 };

int sithMulti_IsCoop(void) { return co_op; }
int sithCog_IsLoadoutTimer(const sithCog* p, int32_t msg, int32_t id) { return 0; }
SithThing* sithThing_GetThingByIndex(int idx) { return idx >= 0 && idx < 6 ? &things[idx] : NULL; }
SithThing* sithThing_GetThingParent(SithThing* t) { return t == &things[SHOT] ? &things[GUEST] : NULL; }
sithCog* sithCog_GetCogByIndex(int32_t idx) { return idx >= 0 && idx < 3 ? &scripts[idx] : NULL; }
SithCogSymbol* sithCogParse_GetSymbol(SithCogSymbolTable* t, char* name) { return NULL; }
SithCogSymbol* sithCogParse_GetSymbolByID(SithCogSymbolTable* t, unsigned id) { return NULL; }
void* stdHashtbl_Find(tHashTable* t, const char* name) { return NULL; }
void sithCogFunctionPlayer_GetLocalPlayerThing(sithCog* c) { assert(0); }
int sithInventory_SelectWeaponPrior(int i) { return i; }
int sithSurface_GetCenterPoint(SithSurface* s, rdVector3* v) { return 0; }

flex_t _frand(void) { return 0; }
int jk_printf(const char* fmt, ...) { return 0; }
void* _memset(void* to, int v, size_t n) { return memset(to, v, n); }
void stdPlatform_Memcpy32(void* to, const void* from, uint32_t n) { memcpy(to, from, n); }

#include "Gameplay/jkCoopActor.c"

static void begin(sithCog* c, int expected)
{
    jkCoopActor_Begin(c);
    assert(jkCoopActor_Get(c) == (expected < 0 ? NULL : &things[expected]));
}

static void campaign(int mots)
{
    Main_bMotsCompat = mots;
    jkCoopActor_Reset();
    memset(scripts, 0, sizeof(scripts));
    for (int i = 0; i < 3; ++i)
    {
        scripts[i].idx = i;
        scripts[i].pScript = &code;
        scripts[i].trigId = SITH_MESSAGE_ENTERED;
    }
    sithCog* trigger = &scripts[0];
    trigger->senderType = trigger->sourceType = SENDERTYPE_THING;
    trigger->senderRef = HOST;
    trigger->sourceIdx = GUEST;
    begin(trigger, GUEST);
    trigger->sourceIdx = SHOT;
    begin(trigger, GUEST);
    trigger->sourceIdx = 999;
    begin(trigger, HOST);
    trigger->senderRef = GUEST;
    begin(trigger, GUEST);

    sithCog* next = &scripts[1];
    next->senderType = SENDERTYPE_COG;
    next->senderRef = trigger->idx;
    begin(next, GUEST);
    ++next->callDepth;
    jkCoopActor_Pushed(next);
    assert(jkCoopActor_Get(next) == &things[GUEST]);
    next->sourceType = SENDERTYPE_THING;
    next->sourceIdx = HOST;
    begin(next, HOST);
    --next->callDepth;
    jkCoopActor_Popped(next);
    assert(jkCoopActor_Get(next) == &things[GUEST]);

    sithCog* boss = &scripts[2];
    boss->trigId = SITH_MESSAGE_USER0;
    boss->params[0] = GUEST;
    boss->senderType = SENDERTYPE_THING;
    boss->senderRef = HOST;
    begin(boss, GUEST);
    boss->senderType = 0;
    boss->trigId = SITH_MESSAGE_TIMER;
    begin(boss, GUEST);
    jkCoopActor_SetSender(0);
    begin(boss, HOST);
    jkCoopActor_SetSender(-1);
    begin(boss, GUEST);

    // A disconnect during a suspended script must not address a missing player.
    jkPlayer_playerInfos[1].flags = 0;
    assert(jkCoopActor_Get(boss) == &things[HOST]);
    assert(jkCoopActor_Current(boss) == 0);
    begin(boss, HOST);
    jkPlayer_playerInfos[1].flags = 1;
    assert(jkCoopActor_Get(boss) == &things[HOST]);

    trigger->trigId = SITH_MESSAGE_STARTUP;
    begin(trigger, -1);
    trigger->trigId = SITH_MESSAGE_ENTERED;
    trigger->flags = SITH_COG_LOCAL;
    begin(trigger, -1);
    trigger->flags = 0;
    sithNet_isServer = 0;
    begin(trigger, -1);
    sithNet_isServer = 1;
    co_op = 0;
    begin(trigger, -1);
    co_op = 1;
}

int main(void)
{
    sithWorld_g_pCurrentWorld = &world;
    sithPlayer_g_pLocalPlayerThing = &things[HOST];
    for (int i = 0; i < 2; ++i)
    {
        things[HOST+i].type = SITH_THING_PLAYER;
        things[HOST+i].idx = HOST+i;
        jkPlayer_playerInfos[i].pLocalPlayer = &things[HOST+i];
        jkPlayer_playerInfos[i].flags = 1;
    }
    campaign(0);
    campaign(1);
    puts("PASS JK and MotS script attribution, nested calls, powers and disconnects");
    return 0;
}
