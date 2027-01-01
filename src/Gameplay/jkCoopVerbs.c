#include "jkCoopVerbs.h"

#include "AI/sithAI.h"
#include "Cog/sithCog.h"
#include "Cog/sithCogExec.h"
#include "Cog/sithCogFunctionPlayer.h"
#include "Cog/sithCogParse.h"
#include "Devices/sithComm.h"
#include "Devices/sithControl.h"
#include "Devices/sithSoundMixer.h"
#include "Dss/sithDSSCog.h"
#include "Dss/sithMulti.h"
#include "Engine/sithCollision.h"
#include "Gameplay/jkCoop.h"
#include "Gameplay/jkCoopActor.h"
#include "Gameplay/sithEvent.h"
#include "Gameplay/sithInventory.h"
#include "Gameplay/sithPlayer.h"
#include "General/stdHashtbl.h"
#include "Main/Main.h"
#include "Primitives/rdMatrix.h"
#include "Primitives/rdVector.h"
#include "World/jkPlayer.h"
#include "World/sithThing.h"
#include "World/sithWeapon.h"
#include "World/sithWorld.h"
#include "stdPlatform.h"
#include "jk.h"

#include <math.h>
#include <string.h>

#ifdef COG_COMPRESS_VAR_SIZE

// The small machines, where a vector takes three places on a script's stack,
// have no campaigns for several players.
void jkCoopVerbs_Reset(void) {}
void jkCoopVerbs_ShareOut(void) {}
void jkCoopVerbs_Begins(sithCog* pCog) { (void)pCog; }
int jkCoopVerbs_Takes(sithCog* pCog, int32_t symbolId) { (void)pCog; (void)symbolId; return 0; }
void jkCoopVerbs_Tick(void) {}
flex_t jkCoopVerbs_SideOf(const SithThing* pPlayer) { (void)pPlayer; return sithAI_FLOAT_005a79d8; }
void jkCoopVerbs_SyncTo(int idTo) { (void)idTo; }
int jkCoopVerbs_TellsTrigger(const sithCog* pCog, int number, flex_t param0, flex_t param1, flex_t param2, flex_t param3)
{
    (void)pCog; (void)number; (void)param0; (void)param1; (void)param2; (void)param3;
    return 1;
}
int jkCoopVerbs_TakeTrigger(int senderType, int senderIdx, int srcType, int number, flex_t param0, flex_t param1, flex_t param2, flex_t param3)
{
    (void)senderType; (void)senderIdx; (void)srcType; (void)number; (void)param0; (void)param1; (void)param2; (void)param3;
    return 0;
}
int jkCoopVerbs_Process(SithMessage* pMsg) { (void)pMsg; return 0; }

#else

#define JK_COOP_MAX_COGS 1024
#define JK_COOP_MAX_SYMBOLS 1024 // SITHCOG_SYMBOL_LIMIT
#define JK_COOP_MAX_ARGS 6
#define JK_COOP_MAX_TRIGGERS 64

// In place of a weapon: the best one that the player has, by one of the ways to
// choose it (sithWeapon_AutoSelect). Only their own game knows.
#define JK_COOP_BEST_WEAPON 1000

// How a scene holds a player, and shields them.
#define JK_COOP_SCENE_FLAGS \
    ((uint32_t)SITH_AF_CONTROLSDISABLED | (uint32_t)SITH_AF_NOIDLECAMERA | (uint32_t)SITH_AF_INVULNERABLE | 0x80000000u)

#define JK_COOP_SEES_COS (0.5) // 60 degrees to every side
#define JK_COOP_HOLDS_MS 100

// ---- The scripts that a general rule doesn't fit

enum
{
    JK_COOP_KIND_LOOKED     = 0x0001,
    JK_COOP_KIND_BOSS       = 0x0002, // its Force powers are for one player
    JK_COOP_KIND_LOCK       = 0x0004, // a door or a switch that answers who tries it
    JK_COOP_KIND_TRAP       = 0x0008, // a pulse of it is for everyone who is in there
    JK_COOP_KIND_TRAP_FIRST = 0x0010, // the same, in the first of its sectors
    JK_COOP_KIND_THROWS     = 0x0020, // what throws the player throws them all
    JK_COOP_KIND_DRAINS     = 0x0040, // what it takes from the player it takes from them all
    JK_COOP_KIND_CORE       = 0x0080, // lifts whoever stands in the middle
    JK_COOP_KIND_MEAL       = 0x0100, // a scene of one player: the rancor's
    JK_COOP_KIND_PLAYER_CAM = 0x0200, // gives the player where it means their camera: both are 0 in a game for one
};

static const struct
{
    const char* pName;
    uint16_t kind;
} s_aScripts[] = {
    { "darkjedi_yun.cog", JK_COOP_KIND_BOSS },
    { "darkjedi_yun2.cog", JK_COOP_KIND_BOSS },
    { "darkjedi_sariss.cog", JK_COOP_KIND_BOSS },
    { "darkjedi_boc.cog", JK_COOP_KIND_BOSS },
    { "darkjedi_jerec.cog", JK_COOP_KIND_BOSS },
    { "darkjedi_gorc.cog", JK_COOP_KIND_BOSS },
    { "darkjedi_maw.cog", JK_COOP_KIND_BOSS },
    { "darkjedi_mara.cog", JK_COOP_KIND_BOSS },
    { "darkjedi_kyle.cog", JK_COOP_KIND_BOSS },

    { "00_1waydoor.cog", JK_COOP_KIND_LOCK },
    { "00_doorkey.cog", JK_COOP_KIND_LOCK },
    { "00_doorlocked1side.cog", JK_COOP_KIND_LOCK },
    { "00_doorswitch.cog", JK_COOP_KIND_LOCK },
    { "03_doorkey.cog", JK_COOP_KIND_LOCK },
    { "06_controldoor.cog", JK_COOP_KIND_LOCK },
    { "09_drainpipes.cog", JK_COOP_KIND_LOCK },
    { "09_tankdoors.cog", JK_COOP_KIND_LOCK },
    { "10_doorlocked1side.cog", JK_COOP_KIND_LOCK },
    { "10_hatch.cog", JK_COOP_KIND_LOCK },
    { "12_doorlocked1side.cog", JK_COOP_KIND_LOCK },
    { "12_keyedcatwalk.cog", JK_COOP_KIND_LOCK },
    { "19_airlock.cog", JK_COOP_KIND_LOCK },
    { "19_doortoggle.cog", JK_COOP_KIND_LOCK },
    { "19_keydoor.cog", JK_COOP_KIND_LOCK },
    { "19b_endlevel.cog", JK_COOP_KIND_LOCK },
    { "s1l1_bluedoor.cog", JK_COOP_KIND_LOCK },
    { "s1l2_doorswitch.cog", JK_COOP_KIND_LOCK },
    { "s1l2_doortoggle.cog", JK_COOP_KIND_LOCK },
    { "s2l1_doorkey.cog", JK_COOP_KIND_LOCK },
    { "s2l1_doorkeygoal.cog", JK_COOP_KIND_LOCK },
    { "s2l1_doorkeyns.cog", JK_COOP_KIND_LOCK },
    { "s2l1_doorswitch.cog", JK_COOP_KIND_LOCK },
    { "s2l1_doorswitch2.cog", JK_COOP_KIND_LOCK },
    { "s2l1_kitchdoor.cog", JK_COOP_KIND_LOCK },
    { "s2l1_otherugnaut.cog", JK_COOP_KIND_LOCK },
    { "s2l2_doorkey.cog", JK_COOP_KIND_LOCK },
    { "s2l2_doorlocked1side.cog", JK_COOP_KIND_LOCK },
    { "s2l2_locked1side.cog", JK_COOP_KIND_LOCK },
    { "s2l2_hangardoor.cog", JK_COOP_KIND_LOCK },
    { "s2l4_bigdoor.cog", JK_COOP_KIND_LOCK },
    { "s2l4_sewerdoor.cog", JK_COOP_KIND_LOCK },
    { "s2l4_device.cog", JK_COOP_KIND_LOCK },
    { "s4l1_evaccode.cog", JK_COOP_KIND_LOCK },
    { "s4l1_evackey.cog", JK_COOP_KIND_LOCK },
    { "s4l1_hangelev.cog", JK_COOP_KIND_LOCK },
    { "s4l1_hangplat.cog", JK_COOP_KIND_LOCK },
    { "s4l2_cameradoor.cog", JK_COOP_KIND_LOCK },
    { "s4l2_doorswitch.cog", JK_COOP_KIND_LOCK },
    { "s4l2_doorrumble.cog", JK_COOP_KIND_LOCK },
    { "s4l2_hatchwrnc1.cog", JK_COOP_KIND_LOCK },
    { "s4l2_hatchwrnc2.cog", JK_COOP_KIND_LOCK },
    { "s4l2_hatchwrnc4.cog", JK_COOP_KIND_LOCK },
    { "s4l2_hatchwrnch.cog", JK_COOP_KIND_LOCK },
    { "s4l3_waterroom.cog", JK_COOP_KIND_LOCK },
    { "s5l4_doorswitch.cog", JK_COOP_KIND_LOCK },

    { "06_bigdoordamage.cog", JK_COOP_KIND_TRAP },
    { "09_damagefloor.cog", JK_COOP_KIND_TRAP },
    { "10_damagefloor.cog", JK_COOP_KIND_TRAP },
    { "10_powercore.cog", JK_COOP_KIND_TRAP_FIRST },
    { "12_sectordamage.cog", JK_COOP_KIND_TRAP },
    { "s1l1_fan.cog", JK_COOP_KIND_TRAP },
    { "s2l4_sectorzap.cog", JK_COOP_KIND_TRAP },
    { "s4l1_damage.cog", JK_COOP_KIND_TRAP },
    { "s4l3_commandcrate.cog", JK_COOP_KIND_TRAP },

    { "09_donefueling.cog", JK_COOP_KIND_THROWS },
    { "s5l4_elev_disc2.cog", JK_COOP_KIND_DRAINS },
    { "21_core.cog", JK_COOP_KIND_CORE },
    { "s2l4_endlevel.cog", JK_COOP_KIND_MEAL },
    { "s2l4_csrancor2.cog", JK_COOP_KIND_PLAYER_CAM },
};

// Scripts that see to one player's screen, body or surroundings, and touch
// nothing of the level: each game runs them itself, for its own player.
static const struct
{
    const char* pName;
    uint32_t flags;
    const char* pPlayer; // the level file gives it the player in this variable
} s_aOwn[] = {
    { "00_singlecam.cog", SITHCOG_NOSYNC, NULL }, // a monitor shows its camera to who uses it
    { "00_unicam.cog", SITHCOG_NOSYNC, NULL },
    { "s1l3_cameraviewswitch.cog", SITHCOG_NOSYNC, NULL },
    // The falling ship's red light, on and off in 360 sectors every second: from
    // the host that was a message each, to every player.
    { "16a_redlight.cog", SITHCOG_NOSYNC, NULL },
    { "s2l1_disguise.cog", 0, "ghost" },
    { "s2l1_tuskensink.cog", 0, NULL },
    { "s2l4_heal.cog", 0, NULL },
    { "s4l1_fly.cog", 0, NULL },
    { "s4l1_steam.cog", 0, NULL },
    { "s4l2_spacesector.cog", 0, NULL },
    { "s5l2_randomambient.cog", 0, NULL },
    { "s5l4_teleport.cog", 0, NULL },
};

static uint16_t s_aKinds[JK_COOP_MAX_COGS];

static int jkCoopVerbs_KindOf(const sithCog* pCog)
{
    uint16_t* pKind = &s_aKinds[pCog->idx];
    if (!*pKind)
    {
        *pKind = JK_COOP_KIND_LOOKED;
        for (size_t i = 0; i < sizeof(s_aScripts) / sizeof(s_aScripts[0]); ++i)
        {
            if (jkCoopActor_IsScript(pCog, &s_aScripts[i].pName, 1))
                *pKind |= s_aScripts[i].kind;
        }
    }
    return *pKind;
}

// ---- A call

typedef struct jkCoopCall jkCoopCall;

enum
{
    JK_COOP_GIVES_NOTHING = 0,
    JK_COOP_GIVES_INT     = 1,
    JK_COOP_GIVES_FLEX    = 2,
};

enum
{
    JK_COOP_VERB_SENT   = 0x01, // another game may be asked to make this call
    JK_COOP_VERB_WEAPON = 0x02, // the second argument is a weapon, or JK_COOP_BEST_WEAPON
    JK_COOP_VERB_SOUND  = 0x04, // gives a sound's number, which goes along
    JK_COOP_VERB_WATCHED = 0x08, // who watches gets it too
    JK_COOP_VERB_SCENE  = 0x10, // what the scene of one player does to them
    JK_COOP_VERB_ASKED  = 0x20, // a joiner's power may ask the host to make this call, on an enemy
};

typedef struct jkCoopVerb
{
    const char* pName;
    int8_t num; // arguments
    int8_t who; // which of them is the player, or -1
    uint8_t gives;
    uint8_t flags;
    int (*pTake)(jkCoopCall* pCall); // for a script of the level. NULL: only ever sent
    int (*pOwn)(jkCoopCall* pCall);  // for one that every game runs itself: a player's, or a thing's
} jkCoopVerb;

struct jkCoopCall
{
    sithCog* pCog;
    const jkCoopVerb* pVerb;
    cogSymbolFunc_t pFunc;
    uint32_t base; // where the arguments begin on the script's stack
    SithCogSymbolValue aArgs[JK_COOP_MAX_ARGS];
    int kind;      // of the script
    int actor;     // whom this run is about: the slot
    int slot;      // of the player it's called with, or -1
};

// An argument in a message.
enum
{
    JK_COOP_ARG_INT    = 0,
    JK_COOP_ARG_FLEX   = 1,
    JK_COOP_ARG_VECTOR = 2,
    JK_COOP_ARG_YOU    = 3, // the player of the game that gets it
    JK_COOP_ARG_THING  = 4, // the enemy that a joiner's power is on: to the host only
};

static uint8_t s_aRows[JK_COOP_MAX_SYMBOLS]; // of the verb with that number in s_aVerbs, plus one

static int32_t jkCoopVerbs_ToInt(const SithCogSymbolValue* pVal)
{
    if (pVal->type == SITHCOG_VALUE_INT)
        return (int32_t)pVal->data[0];
    if (pVal->type == SITHCOG_VALUE_FLOAT)
        return (int32_t)floor((flex64_t)pVal->dataAsFloat[0]);
    return -1;
}

static flex_t jkCoopVerbs_ToFlex(const SithCogSymbolValue* pVal)
{
    if (pVal->type == SITHCOG_VALUE_INT)
        return (flex_t)pVal->data[0];
    if (pVal->type == SITHCOG_VALUE_FLOAT)
        return (flex_t)pVal->dataAsFloat[0];
    return 0.0;
}

static SithCogSymbolValue jkCoopVerbs_IntValue(int32_t val)
{
    SithCogSymbolValue out;
    _memset(&out, 0, sizeof(out));
    out.type = SITHCOG_VALUE_INT;
    out.data[0] = val;
    return out;
}

static int jkCoopVerbs_IsOwn(int slot)
{
    return slot == playerThingIdx;
}

static int jkCoopVerbs_IdOf(int slot)
{
    return (int)jkPlayer_playerInfos[slot].playerNetId;
}

static SithThing* jkCoopVerbs_ThingOf(int slot)
{
    return jkPlayer_playerInfos[slot].pLocalPlayer;
}

// On the script's own stack: the verb gets this instead.
static void jkCoopVerbs_SetArg(jkCoopCall* pCall, int i, int32_t val)
{
    pCall->aArgs[i] = jkCoopVerbs_IntValue(val);
    pCall->pCog->stack[pCall->base + (uint32_t)i] = pCall->aArgs[i];
}

// The verb is dealt with: what the script finds instead of its arguments.
static int jkCoopVerbs_Give(jkCoopCall* pCall, flex_t val)
{
    pCall->pCog->stackPos = pCall->base;
    if (pCall->pVerb->gives == JK_COOP_GIVES_INT)
        sithCogExec_PushInt(pCall->pCog, (int32_t)val);
    else if (pCall->pVerb->gives == JK_COOP_GIVES_FLEX)
        sithCogExec_PushFlex(pCall->pCog, (cog_flex_t)val);
    return 1;
}

// Here, and without a word to the others.
static int jkCoopVerbs_RunSilently(jkCoopCall* pCall)
{
    int savedOut = sithMessage_g_outputstream;
    sithMessage_g_outputstream = 0;
    pCall->pFunc(pCall->pCog);
    sithMessage_g_outputstream = savedOut;
    return 1;
}

static uint8_t jkCoopVerbs_RowOf(const jkCoopVerb* pVerb);
static const jkCoopVerb* jkCoopVerbs_Find(const char* pName);

// Asks another game to make the call: the player's with this id, or all of them
// (-1). youArg: which argument is that game's own player, or -1. refid: of the
// sound it made here, or -1.
static void jkCoopVerbs_SendArgs(const jkCoopVerb* pVerb, const SithCogSymbolValue* aArgs, int youArg, int32_t refid, int idTo)
{
    NETMSG_START;
    NETMSG_PUSHU8(jkCoopVerbs_RowOf(pVerb));
    NETMSG_PUSHU8((uint8_t)pVerb->num);
    for (int i = 0; i < pVerb->num; ++i)
    {
        const SithCogSymbolValue* pVal = &aArgs[i];
        if (i == youArg)
        {
            NETMSG_PUSHU8(JK_COOP_ARG_YOU);
        }
        else if (i == pVerb->who && !sithNet_isServer)
        {
            NETMSG_PUSHU8(JK_COOP_ARG_THING);
            NETMSG_PUSHS32(sithThing_GetThingByIndex(jkCoopVerbs_ToInt(pVal))->guid);
        }
        else if (pVal->type == SITHCOG_VALUE_VECTOR)
        {
            NETMSG_PUSHU8(JK_COOP_ARG_VECTOR);
            NETMSG_PUSHF32((flex32_t)pVal->dataAsFloat[0]);
            NETMSG_PUSHF32((flex32_t)pVal->dataAsFloat[1]);
            NETMSG_PUSHF32((flex32_t)pVal->dataAsFloat[2]);
        }
        else if (pVal->type == SITHCOG_VALUE_FLOAT)
        {
            NETMSG_PUSHU8(JK_COOP_ARG_FLEX);
            NETMSG_PUSHF32((flex32_t)pVal->dataAsFloat[0]);
        }
        else
        {
            NETMSG_PUSHU8(JK_COOP_ARG_INT);
            NETMSG_PUSHS32(jkCoopVerbs_ToInt(pVal));
        }
    }
    if (pVerb->flags & JK_COOP_VERB_SOUND)
        NETMSG_PUSHS32(refid);
    NETMSG_END(DSS_COOP_PLAYER_VERB);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
}

static void jkCoopVerbs_Send(const jkCoopCall* pCall, int youArg, int32_t refid, int idTo)
{
    jkCoopVerbs_SendArgs(pCall->pVerb, pCall->aArgs, youArg, refid, idTo);
}

// ---- Whose it is

// The player's own game does it, and no other.
static int jkCoopVerbs_Theirs(jkCoopCall* pCall)
{
    if (pCall->slot < 0 || jkCoopVerbs_IsOwn(pCall->slot))
        return 0;
    jkCoopVerbs_Send(pCall, pCall->pVerb->who, -1, jkCoopVerbs_IdOf(pCall->slot));
    return jkCoopVerbs_Give(pCall, 0.0);
}

// Every game does it, to its own player.
static int jkCoopVerbs_Everyones(jkCoopCall* pCall)
{
    if (pCall->slot < 0)
        return 0;
    jkCoopVerbs_Send(pCall, pCall->pVerb->who, -1, -1);
    jkCoopVerbs_SetArg(pCall, pCall->pVerb->who, sithPlayer_g_pLocalPlayerThing->idx);
    return 0;
}

// The verb tells the others by itself when it's about the host.
static int jkCoopVerbs_Partys(jkCoopCall* pCall)
{
    if (pCall->slot >= 0)
        jkCoopVerbs_SetArg(pCall, pCall->pVerb->who, sithPlayer_g_pLocalPlayerThing->idx);
    return 0;
}

// Only in the game of the player this run is about, whom the call may not name.
static int jkCoopVerbs_Actors(jkCoopCall* pCall)
{
    if (jkCoopVerbs_IsOwn(pCall->actor))
        return jkCoopVerbs_RunSilently(pCall);
    jkCoopVerbs_Send(pCall, pCall->slot == pCall->actor ? pCall->pVerb->who : -1, -1, jkCoopVerbs_IdOf(pCall->actor));
    return jkCoopVerbs_Give(pCall, pCall->pVerb->flags & JK_COOP_VERB_SOUND ? -1.0 : 0.0);
}

// Said by a door, a switch, a boss: to who tried it, or is being strangled.
static int jkCoopVerbs_IsAnswer(const jkCoopCall* pCall)
{
    return pCall->pCog->trigId == SITH_MESSAGE_ACTIVATE || (pCall->kind & JK_COOP_KIND_BOSS);
}

static int jkCoopVerbs_IsLock(const jkCoopCall* pCall)
{
    return pCall->pCog->trigId == SITH_MESSAGE_ACTIVATE && (pCall->kind & JK_COOP_KIND_LOCK);
}

// ---- Who they are

static int jkCoopVerbs_Who(jkCoopCall* pCall)
{
    return jkCoopVerbs_Give(pCall, jkCoopVerbs_ThingOf(pCall->actor)->idx);
}

// ---- What they carry

static int jkCoopVerbs_BinOf(const jkCoopCall* pCall)
{
    int bin = jkCoopVerbs_ToInt(&pCall->aArgs[1]);
    return Main_bMotsCompat && bin < SITHBIN_ENERGY ? sithInventory_SelectWeaponFollowing(bin) : bin;
}

// Keys, tools, secrets and goals the party has together (jkCoop_SyncSharedInv).
static int jkCoopVerbs_Shared(jkCoopCall* pCall)
{
    return jkCoop_IsSharedQuestBin(jkCoopVerbs_BinOf(pCall)) ? jkCoopVerbs_Partys(pCall) : 0;
}

static int jkCoopVerbs_GiveItem(jkCoopCall* pCall)
{
    int bin = jkCoopVerbs_BinOf(pCall);
    if (jkCoop_IsSharedQuestBin(bin))
        return jkCoopVerbs_Partys(pCall);
    // The stars a mission is worth are for each of them.
    if ((pCall->kind & JK_COOP_KIND_DRAINS) || bin == SITHBIN_NEW_STARS || bin == SITHBIN_SPEND_STARS || bin == SITHBIN_JEDI_RANK)
        return jkCoopVerbs_Everyones(pCall);
    if (pCall->slot < 0 || jkCoopVerbs_IsOwn(pCall->slot))
        return 0;

    jkCoopVerbs_Theirs(pCall);
    return jkCoopVerbs_Give(pCall, sithInventory_GetInventory(jkCoopVerbs_ThingOf(pCall->slot), bin) + jkCoopVerbs_ToFlex(&pCall->aArgs[2]));
}

// A key that lights up as it's used, for whoever used it. It goes out for all.
static int jkCoopVerbs_LightUp(jkCoopCall* pCall)
{
    if (jkCoopVerbs_ToInt(&pCall->aArgs[2]) && !(pCall->kind & JK_COOP_KIND_DRAINS))
        return jkCoopVerbs_Theirs(pCall);
    return jkCoopVerbs_Everyones(pCall);
}

static int jkCoopVerbs_BestWeapon(jkCoopCall* pCall)
{
    if (pCall->slot < 0 || jkCoopVerbs_IsOwn(pCall->slot))
        return 0;
    return jkCoopVerbs_Give(pCall, JK_COOP_BEST_WEAPON + jkCoopVerbs_ToInt(&pCall->aArgs[1]));
}

// Whether the next weapon comes to hand by itself when one is gone: a setting of
// each player's, not the host's for all of them (DSS_COOP_HOLDS).
static uint8_t s_aAutoSwitch[JKPLAYER_NUM_INFOS];

static int jkCoopVerbs_AutoSwitch(jkCoopCall* pCall)
{
    return !jkCoopVerbs_IsOwn(pCall->actor) && jkCoopVerbs_Give(pCall, s_aAutoSwitch[pCall->actor]);
}

// A Force power that a level asks for every so often, Force Seeing at a hidden
// switch: one of those who are in there has it on, not the first of them.
static int jkCoopVerbs_IsOn(jkCoopCall* pCall)
{
    int bin = jkCoopVerbs_ToInt(&pCall->aArgs[1]);
    if (pCall->slot < 0 || pCall->pCog->trigId != SITH_MESSAGE_PULSE || bin < 0 || bin >= SITHBIN_NUMBINS)
        return 0;
    for (int i = 0; (uint32_t)i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; ++i)
    {
        if (jkCoopActor_IsInside(pCall->pCog, i, JK_COOP_ALL_SECTORS) && sithInventory_IsInventoryActivated(jkCoopVerbs_ThingOf(i), bin))
            return jkCoopVerbs_Give(pCall, 1.0);
    }
    return 0;
}

// ---- What they're told

static int jkCoopVerbs_Text(jkCoopCall* pCall)
{
    if (pCall->slot >= 0)
    {
        if (!jkCoopVerbs_IsAnswer(pCall))
            return jkCoopVerbs_Partys(pCall);
        return jkCoopVerbs_IsOwn(pCall->slot) ? jkCoopVerbs_RunSilently(pCall) : 0;
    }
    if (jkCoopVerbs_ToInt(&pCall->aArgs[0]) != -1 || !jkCoopVerbs_IsLock(pCall))
        return 0;
    if (jkCoopVerbs_IsOwn(pCall->actor))
        return jkCoopVerbs_RunSilently(pCall);
    jkCoopVerbs_SetArg(pCall, 0, jkCoopVerbs_ThingOf(pCall->actor)->idx);
    return 0;
}

// The words of what is spoken, as each player has set that: not as the host has.
static int jkCoopVerbs_Subtitle(jkCoopCall* pCall)
{
    int only = -1;
    if (pCall->slot >= 0 && jkCoopVerbs_IsAnswer(pCall))
        only = pCall->slot;
    else if (jkCoopVerbs_ToInt(&pCall->aArgs[0]) == -1 && jkCoopVerbs_IsLock(pCall))
        only = pCall->actor;

    jkCoopVerbs_SetArg(pCall, 0, -1);
    if (only < 0 || !jkCoopVerbs_IsOwn(only))
        jkCoopVerbs_Send(pCall, -1, -1, only < 0 ? -1 : jkCoopVerbs_IdOf(only));
    if (only < 0 || jkCoopVerbs_IsOwn(only))
        return jkCoopVerbs_RunSilently(pCall);
    return jkCoopVerbs_Give(pCall, 0.0);
}

static int jkCoopVerbs_Sound(jkCoopCall* pCall)
{
    return jkCoopVerbs_IsLock(pCall) ? jkCoopVerbs_Actors(pCall) : 0;
}

// What Kyle or Mara says comes from them: in every game from the one who plays
// there. A switch's or a boss's is heard where that player is.
static int jkCoopVerbs_SoundAt(jkCoopCall* pCall)
{
    if (pCall->slot < 0 || (jkCoopVerbs_IsAnswer(pCall) && pCall->pCog->trigId != SITH_MESSAGE_DAMAGED))
        return 0;
    int who = pCall->pVerb->who;
    jkCoopVerbs_SetArg(pCall, who, sithPlayer_g_pLocalPlayerThing->idx);
    jkCoopVerbs_RunSilently(pCall);
    jkCoopVerbs_Send(pCall, who, jkCoopVerbs_ToInt(&pCall->pCog->stack[pCall->base]), -1);
    return 1;
}

// ---- How they are

static int jkCoopVerbs_Heal(jkCoopCall* pCall)
{
    return jkCoopVerbs_ToFlex(&pCall->aArgs[1]) > 0.0 ? jkCoopVerbs_Theirs(pCall) : 0;
}

// Whether another player lives, their flags tell. The host's copy of them is at
// full health until they die, and at none when they've come back.
static flex_t jkCoopVerbs_HealthOf(int slot)
{
    if (!jkCoopActor_IsLiving(slot))
        return 0.0;
    flex_t health = jkCoopVerbs_ThingOf(slot)->actorParams.health;
    if (health > 0.0)
        return health;
    return jkCoopVerbs_IsOwn(slot) ? 0.0 : 100.0;
}

// A mission doesn't fail with one of them. A script that goes on only while "the
// player" lives does while anybody does.
static int jkCoopVerbs_Health(jkCoopCall* pCall)
{
    if (pCall->slot < 0)
        return 0;
    flex_t health = jkCoopVerbs_HealthOf(pCall->slot);
    if (!(pCall->kind & JK_COOP_KIND_BOSS))
    {
        for (int i = 0; health <= 0.0 && (uint32_t)i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; ++i)
            health = jkCoopVerbs_HealthOf(i);
        // With all of them down it goes on too: they come back, but the script asks
        // once. A boss who died a moment before the last player left the mission
        // without an end.
        if (health <= 0.0)
            health = 1.0;
    }
    return jkCoopVerbs_Give(pCall, health);
}

static flex_t jkCoopVerbs_HurtOne(jkCoopCall* pCall, int slot)
{
    sithCog* pCog = pCall->pCog;
    int victim = jkCoopVerbs_ThingOf(slot)->idx;
    int bBySomebody = jkCoopActor_SlotOf(sithThing_GetThingByIndex(jkCoopVerbs_ToInt(&pCall->aArgs[3]))) >= 0;

    pCog->stackPos = pCall->base;
    sithCogExec_PushInt(pCog, victim);
    sithCogExec_PushStack(pCog, &pCall->aArgs[1]);
    sithCogExec_PushStack(pCog, &pCall->aArgs[2]);
    if (bBySomebody)
        sithCogExec_PushInt(pCog, victim);
    else
        sithCogExec_PushStack(pCog, &pCall->aArgs[3]);
    pCall->pFunc(pCog);
    flex_t left = jkCoopVerbs_ToFlex(&pCog->stack[pCall->base]);
    pCog->stackPos = pCall->base;
    return left;
}

// Another player as the one who does the damage would be friendly fire.
static int jkCoopVerbs_Hurt(jkCoopCall* pCall)
{
    if (pCall->slot < 0)
        return 0;
    if (pCall->pCog->trigId != SITH_MESSAGE_PULSE || !(pCall->kind & (JK_COOP_KIND_TRAP | JK_COOP_KIND_TRAP_FIRST)))
        return jkCoopVerbs_Give(pCall, jkCoopVerbs_HurtOne(pCall, pCall->slot));

    flex_t left = 0.0;
    for (int i = 0; (uint32_t)i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; ++i)
    {
        if (jkCoopActor_IsInside(pCall->pCog, i, pCall->kind & JK_COOP_KIND_TRAP_FIRST ? 1 : JK_COOP_ALL_SECTORS))
            left = jkCoopVerbs_HurtOne(pCall, i);
    }
    return jkCoopVerbs_Give(pCall, left);
}

static int jkCoopVerbs_Die(jkCoopCall* pCall)
{
    return jkCoopVerbs_IsOwn(pCall->actor) ? 0 : jkCoopVerbs_Actors(pCall);
}

// ---- Where they go

// A boss, or a door that has caught them, holds one player. A scene holds them
// all: the verb tells the others of the lock, and the call of the other flags.
static int jkCoopVerbs_FlagsForAll(jkCoopCall* pCall, uint32_t flags)
{
    uint32_t rest = flags & ~(uint32_t)JK_COOP_ACTOR_LOCK_MASK;
    if (rest)
    {
        pCall->aArgs[1] = jkCoopVerbs_IntValue((int32_t)rest);
        jkCoopVerbs_Send(pCall, pCall->pVerb->who, -1, -1);
    }
    return jkCoopVerbs_Partys(pCall);
}

static int jkCoopVerbs_SetFlags(jkCoopCall* pCall)
{
    if (pCall->slot < 0)
        return 0;
    uint32_t flags = (uint32_t)jkCoopVerbs_ToInt(&pCall->aArgs[1]);
    if (!(pCall->kind & JK_COOP_KIND_BOSS) && (flags & JK_COOP_SCENE_FLAGS))
        return jkCoopVerbs_FlagsForAll(pCall, flags);
    return jkCoopVerbs_IsOwn(pCall->slot) ? jkCoopVerbs_RunSilently(pCall) : jkCoopVerbs_Theirs(pCall);
}

static int jkCoopVerbs_ClearFlags(jkCoopCall* pCall)
{
    if (pCall->slot < 0)
        return 0;
    return jkCoopVerbs_FlagsForAll(pCall, (uint32_t)jkCoopVerbs_ToInt(&pCall->aArgs[1]));
}

static int jkCoopVerbs_Halt(jkCoopCall* pCall)
{
    if (pCall->slot >= 0 && (pCall->kind & JK_COOP_KIND_CORE))
        return jkCoopVerbs_Give(pCall, 0.0); // jkCoopVerbs_Lift
    return pCall->slot == pCall->actor ? jkCoopVerbs_Everyones(pCall) : jkCoopVerbs_Theirs(pCall);
}

// The core takes a player off the floor and gives them its speed on top of their
// own: the same to everyone who stands there.
static int jkCoopVerbs_Lift(jkCoopCall* pCall)
{
    const rdVector3* pVel = &jkCoopVerbs_ThingOf(pCall->slot)->physicsParams.vel;
    rdVector3 more;
    more.x = (flex_t)pCall->aArgs[1].dataAsFloat[0] - pVel->x;
    more.y = (flex_t)pCall->aArgs[1].dataAsFloat[1] - pVel->y;
    more.z = (flex_t)pCall->aArgs[1].dataAsFloat[2] - pVel->z;

    SithCogSymbolValue aArgs[2];
    _memset(aArgs, 0, sizeof(aArgs));
    aArgs[1].type = SITHCOG_VALUE_VECTOR;
    aArgs[1].dataAsFloat[0] = (cog_flex_t)more.x;
    aArgs[1].dataAsFloat[1] = (cog_flex_t)more.y;
    aArgs[1].dataAsFloat[2] = (cog_flex_t)more.z;
    for (int i = 0; (uint32_t)i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; ++i)
    {
        if (!jkCoopActor_IsLiving(i) || !jkCoopActor_IsInCore(pCall->pCog, i))
            continue;
        if (jkCoopVerbs_IsOwn(i))
        {
            sithThing_DetachThing(sithPlayer_g_pLocalPlayerThing);
            rdVector_Add3Acc(&sithPlayer_g_pLocalPlayerThing->physicsParams.vel, &more);
            continue;
        }
        jkCoopVerbs_SendArgs(jkCoopVerbs_Find("detachthing"), aArgs, 0, -1, jkCoopVerbs_IdOf(i));
        jkCoopVerbs_SendArgs(jkCoopVerbs_Find("addthingvel"), aArgs, 0, -1, jkCoopVerbs_IdOf(i));
    }
    return jkCoopVerbs_Give(pCall, 0.0);
}

static int jkCoopVerbs_Push(jkCoopCall* pCall)
{
    if (pCall->slot < 0)
        return 0;
    if (pCall->kind & JK_COOP_KIND_THROWS)
        return jkCoopVerbs_Everyones(pCall);
    if ((pCall->kind & JK_COOP_KIND_CORE) && pCall->aArgs[1].type == SITHCOG_VALUE_VECTOR)
        return jkCoopVerbs_Lift(pCall);
    return jkCoopVerbs_Theirs(pCall);
}

// ---- What they see

static int jkCoopVerbs_Look(jkCoopCall* pCall)
{
    if ((pCall->kind & JK_COOP_KIND_PLAYER_CAM) && pCall->pCog->stack[pCall->base].type == SITHCOG_VALUE_SYMBOLID)
    {
        jkCoopVerbs_SetArg(pCall, 0, 0);
        jkCoopVerbs_SetArg(pCall, 1, sithPlayer_g_pLocalPlayerThing->idx);
        return 0;
    }
    return jkCoopVerbs_Partys(pCall);
}

// From behind, a boss's power shows on the player: not on the screen.
static int jkCoopVerbs_WhichCamera(jkCoopCall* pCall)
{
    if (!(pCall->kind & JK_COOP_KIND_BOSS) || jkCoopVerbs_IsOwn(pCall->actor))
        return 0;
    return jkCoopVerbs_Give(pCall, 0.0);
}

// Reinforcements come when nobody looks. A boss asks about the one it fights.
static int jkCoopVerbs_InSight(jkCoopCall* pCall)
{
    SithThing* pFrom = sithThing_GetThingByIndex(jkCoopVerbs_ToInt(&pCall->aArgs[0]));
    SithThing* pTo = sithThing_GetThingByIndex(jkCoopVerbs_ToInt(&pCall->aArgs[1]));
    int bFrom = jkCoopActor_SlotOf(pFrom) >= 0;
    int bTo = jkCoopActor_SlotOf(pTo) >= 0;
    if ((pCall->kind & JK_COOP_KIND_BOSS) || bFrom == bTo || !pFrom || !pTo)
        return 0;

    int num = 0;
    for (int i = 0; (uint32_t)i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; ++i)
    {
        if (!jkCoopActor_IsLiving(i))
            continue;
        ++num;
        SithThing* pPlayer = jkCoopVerbs_ThingOf(i);
        if (sithCollision_HasLOS(bFrom ? pPlayer : pFrom, bTo ? pPlayer : pTo, 0))
            return jkCoopVerbs_Give(pCall, 1.0);
    }
    return num ? jkCoopVerbs_Give(pCall, 0.0) : 0;
}

static int jkCoopVerbs_IsLookingAt(SithThing* pPlayer, SithThing* pThing)
{
    rdMatrix34 look;
    rdVector3 to;
    rdMatrix_Copy34(&look, &pPlayer->orient);
    rdMatrix_PreRotate34(&look, &pPlayer->actorParams.headPYR);
    rdVector_Sub3(&to, &pThing->position, &pPlayer->position);
    rdVector_Normalize3Acc(&to);
    return rdVector_Dot3(&to, &look.lvec) >= JK_COOP_SEES_COS && sithCollision_HasLOS(pPlayer, pThing, 0);
}

// "Visible" is what this game has drawn. The other players' screens aren't here.
static int jkCoopVerbs_Seen(jkCoopCall* pCall)
{
    SithThing* pThing = sithThing_GetThingByIndex(jkCoopVerbs_ToInt(&pCall->aArgs[0]));
    if (!pThing || pThing->renderFrame + 1 >= (unsigned int)jkPlayer_currentTickIdx)
        return 0;
    for (int i = 0; (uint32_t)i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; ++i)
    {
        if (jkCoopActor_IsLiving(i) && !jkCoopVerbs_IsOwn(i) && jkCoopVerbs_IsLookingAt(jkCoopVerbs_ThingOf(i), pThing))
            return jkCoopVerbs_Give(pCall, 1.0);
    }
    return 0;
}

// ---- Between scripts

// To one of an item, or another that each game runs itself: theirs.
static int jkCoopVerbs_Message(jkCoopCall* pCall)
{
    if (jkCoopVerbs_IsOwn(pCall->actor))
        return 0;
    sithCog* pTo = sithCog_GetCogByIndex(jkCoopVerbs_ToInt(&pCall->aArgs[0]));
    int message = jkCoopVerbs_ToInt(&pCall->aArgs[1]);
    if (!pTo || !(pTo->flags & SITH_COG_LOCAL) || message <= 0 || message > 0xFF)
        return 0;

    flex32_t aParams[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    for (int i = 2; i < pCall->pVerb->num; ++i)
        aParams[i - 2] = (flex32_t)jkCoopVerbs_ToFlex(&pCall->aArgs[i]);
    sithDSSCog_SendMessage(pTo, message, SENDERTYPE_COG, pCall->pCog->idx, (int)pCall->pCog->sourceType, (int)pCall->pCog->sourceIdx, 0,
                           aParams[0], aParams[1], aParams[2], aParams[3], jkCoopVerbs_IdOf(pCall->actor));
    return jkCoopVerbs_Give(pCall, 0.0);
}

// ---- What a player's own scripts do to the others
//
// Those of the weapons, powers and pickups run in the player's own game. The
// enemies live in the host's: what a joiner's power does to one is done there.

// What some of them do in a game for several players suits a match, and not a
// campaign. These go by the rules of a game for one.
static const char* const s_aAlone[] = {
    // What is pulled stays until somebody has it. A match puts it back where it was.
    "force_pull.cog",
    // The most mana one can have goes by their rank as it is now, not as it was
    // when the mission began: with none by then, the powers cost nothing.
    "force_well.cog",
    "pow_mana.cog",
    // Hurts enemies: in a match, only what answers to it as a player does.
    "force_chainlight.cog",
    // Enemies fall for the image.
    "force_project.cog", "thing_proj_image.cog",
    "force_farsight.cog",
    // A thrown saber that nobody caught is gone after a while.
    "00_returnsaber.cog",
    "00_forcefield.cog", "s4l3_columnfield.cog",
    // Who can't use it leaves it to the others.
    "pow_blastech_m.cog", "pow_bryar_m.cog", "pow_carbgun_m.cog", "pow_concrifle_m.cog", "pow_crossbow_m.cog",
    "pow_dconcrifle_m.cog", "pow_dcrossbow_m.cog", "pow_drailgun_m.cog", "pow_drepeater_m.cog", "pow_droidarm.cog",
    "pow_dstrifle_m.cog", "pow_ewebammo_m.cog", "pow_flashbombs_m.cog", "pow_railgun_m.cog", "pow_railseek_m.cog",
    "pow_repeater_m.cog", "pow_saber_m.cog", "pow_scope_m.cog", "pow_sequencer_m.cog", "pow_single_flashbomb_m.cog",
    "pow_single_sequencer_m.cog", "pow_single_thermal_m.cog", "pow_strifle_m.cog", "pow_thermal_m.cog",
    "pow_tusken_clothes.cog",
};

static int jkCoopVerbs_Alone(jkCoopCall* pCall)
{
    return JK_COOP_IS_SCRIPT(pCall->pCog, s_aAlone) ? jkCoopVerbs_Give(pCall, 0.0) : 0;
}

// Of a weapon, a power or something else that the player of this game carries.
static int jkCoopVerbs_IsCarried(const sithCog* pCog)
{
    for (int i = 0; i < SITHBIN_NUMBINS; ++i)
    {
        if (sithInventory_g_aTypes[i].cog == pCog)
            return 1;
    }
    return 0;
}

// While the players of the party can't hurt each other, one's powers pass by the
// rest, as they do by a droid: nobody gets a friend's weapon pulled away, or is
// held by the neck. A teammate's flash doesn't blind either.
static int jkCoopVerbs_FlagsOf(jkCoopCall* pCall)
{
    const SithThing* pThing = sithThing_GetThingByIndex(jkCoopVerbs_ToInt(&pCall->aArgs[0]));
    if (jkCoop_IsFriendlyFireAllowed() || jkCoopActor_SlotOf(pThing) < 0
        || jkCoopVerbs_IsCarried(pCall->pCog) != (pThing != sithPlayer_g_pLocalPlayerThing))
        return 0;
    if (pThing == sithPlayer_g_pLocalPlayerThing)
    {
        SithThing* pFlash = pCall->pCog->senderType == SENDERTYPE_THING ? sithThing_GetThingByIndex((int)pCall->pCog->senderRef) : NULL;
        SithThing* pBy = pFlash ? sithThing_GetThingParent(pFlash) : NULL;
        if (pBy == pThing || jkCoopActor_SlotOf(pBy) < 0)
            return 0;
    }
    return jkCoopVerbs_Give(pCall, (flex_t)(int32_t)(pThing->actorParams.flags | SITH_AF_DROID));
}

// What lives in the host's game: the enemies, and what Force Throw hurls at them.
static int jkCoopVerbs_IsHosts(const SithThing* pThing)
{
    return pThing && (pThing->type == SITH_THING_ACTOR || pThing->type == SITH_THING_DEBRIS);
}

// A joiner's own script, about one of those.
static SithThing* jkCoopVerbs_HostsThing(const jkCoopCall* pCall, int arg)
{
    SithThing* pThing = sithThing_GetThingByIndex(jkCoopVerbs_ToInt(&pCall->aArgs[arg]));
    if (!jkCoopVerbs_IsHosts(pThing) || sithNet_isServer || jkCoop_IsWatching()
        || !sithMessage_g_outputstream || !jkCoopVerbs_IsCarried(pCall->pCog))
        return NULL;
    return pThing;
}

static int jkCoopVerbs_Ask(jkCoopCall* pCall)
{
    if (!jkCoopVerbs_HostsThing(pCall, pCall->pVerb->who))
        return 0;
    jkCoopVerbs_Send(pCall, -1, -1, sithNet_serverNetId);
    return jkCoopVerbs_Give(pCall, 0.0);
}

// The number that weap_carbgun_m.cog and what it freezes know each other by.
#define JK_COOP_SKILL_FREEZE 1035
#define JK_COOP_FROZEN 17

static void jkCoopVerbs_SendSkill(const SithThing* pEnemy, int skill, flex_t param)
{
    NETMSG_START;
    NETMSG_PUSHS32(pEnemy->guid);
    NETMSG_PUSHU16((uint16_t)skill);
    NETMSG_PUSHF32((flex32_t)param);
    NETMSG_END(DSS_COOP_SKILL_TARGET);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, sithNet_serverNetId, 1, 1);
}

// To the other powers an enemy's script only answers how much they hurt it. Its
// weapon is pulled away by the script itself, and what force_pull.cog then does
// with the weapon, the host does too (jkCoopVerbs_PullWeapon).
static int jkCoopVerbs_Skill(jkCoopCall* pCall)
{
    SithThing* pEnemy = jkCoopVerbs_ToInt(&pCall->aArgs[2]) == SITHBIN_F_PULL ? jkCoopVerbs_HostsThing(pCall, 0) : NULL;
    if (!pEnemy)
        return 0;
    jkCoopVerbs_SendSkill(pEnemy, SITHBIN_F_PULL, 0.0);
    return jkCoopVerbs_Give(pCall, -1.0); // it has let go of nothing here
}

// weap_carbgun_m.cog has hit an enemy often enough, and asks whether its script
// sees to the freezing. The host does.
static int jkCoopVerbs_Freeze(jkCoopCall* pCall)
{
    if (jkCoopVerbs_ToInt(&pCall->aArgs[1]) != SITH_MESSAGE_SKILL || jkCoopVerbs_ToInt(&pCall->aArgs[2]) != JK_COOP_SKILL_FREEZE)
        return 0;
    SithThing* pEnemy = jkCoopVerbs_HostsThing(pCall, 4);
    if (!pEnemy)
        return 0;
    jkCoopVerbs_SendSkill(pEnemy, JK_COOP_SKILL_FREEZE, jkCoopVerbs_ToFlex(&pCall->aArgs[3]));
    return jkCoopVerbs_Give(pCall, JK_COOP_FROZEN);
}

// Who pulls at an enemy, for its script: it was written for a game in which that
// is the one who plays.
static SithThing* s_pPuller = NULL;

static int jkCoopVerbs_Puller(jkCoopCall* pCall)
{
    return s_pPuller ? jkCoopVerbs_Give(pCall, s_pPuller->idx) : 0;
}

// An image that is gone leaves another player's to be fallen for.
static int jkCoopVerbs_Decoy(jkCoopCall* pCall)
{
    const SithThing* pNew = sithThing_GetThingByIndex(jkCoopVerbs_ToInt(&pCall->aArgs[0]));
    if (pNew || !sithAI_pDistractor || pCall->pCog->senderType != SENDERTYPE_THING)
        return 0;
    return (int)pCall->pCog->senderRef == sithAI_pDistractor->idx ? 0 : jkCoopVerbs_Give(pCall, 0.0);
}

// ---- The verbs

// Where one stands goes over the network: new ones at the end.
static const jkCoopVerb s_aVerbs[] = {
    { "getlocalplayerthing", 0, -1, JK_COOP_GIVES_INT, 0, jkCoopVerbs_Who, jkCoopVerbs_Puller },
    { "jkgetlocalplayer", 0, -1, JK_COOP_GIVES_INT, 0, jkCoopVerbs_Who, jkCoopVerbs_Puller },

    { "setgoalflags", 3, 0, JK_COOP_GIVES_NOTHING, 0, jkCoopVerbs_Partys },
    { "cleargoalflags", 3, 0, JK_COOP_GIVES_NOTHING, 0, jkCoopVerbs_Partys },
    { "getinv", 2, 0, JK_COOP_GIVES_FLEX, 0, jkCoopVerbs_Shared },
    { "isinvavailable", 2, 0, JK_COOP_GIVES_INT, 0, jkCoopVerbs_Shared },
    { "setinv", 3, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT, jkCoopVerbs_GiveItem },
    { "changeinv", 3, 0, JK_COOP_GIVES_FLEX, JK_COOP_VERB_SENT, jkCoopVerbs_GiveItem },
    { "setinvavailable", 3, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT, jkCoopVerbs_GiveItem },
    { "setinvactivated", 3, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT, jkCoopVerbs_LightUp },
    { "autoselectweapon", 2, 0, JK_COOP_GIVES_INT, 0, jkCoopVerbs_BestWeapon },
    { "selectweapon", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT | JK_COOP_VERB_WEAPON, jkCoopVerbs_Theirs },
    { "assignweapon", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT | JK_COOP_VERB_WEAPON, jkCoopVerbs_Theirs },
    { "setcurweapon", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT | JK_COOP_VERB_WEAPON, jkCoopVerbs_Theirs },
    { "setcurinvweapon", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT | JK_COOP_VERB_WEAPON, jkCoopVerbs_Theirs },
    { "setfirewait", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT, jkCoopVerbs_Theirs },
    { "setmountwait", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT, jkCoopVerbs_Theirs },

    { "jkprintunistring", 2, 0, JK_COOP_GIVES_NOTHING, 0, jkCoopVerbs_Text },
    { "jkprintunivoice", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT | JK_COOP_VERB_WATCHED, jkCoopVerbs_Subtitle },
    { "playsoundlocal", 4, -1, JK_COOP_GIVES_INT, JK_COOP_VERB_SENT | JK_COOP_VERB_SOUND | JK_COOP_VERB_SCENE, jkCoopVerbs_Sound },
    { "playvoicelocal", 4, -1, JK_COOP_GIVES_INT, JK_COOP_VERB_SENT | JK_COOP_VERB_SOUND, jkCoopVerbs_Sound },
    { "playsoundthing", 6, 1, JK_COOP_GIVES_INT, JK_COOP_VERB_SENT | JK_COOP_VERB_SOUND | JK_COOP_VERB_WATCHED, jkCoopVerbs_SoundAt },
    { "playvoicething", 6, 1, JK_COOP_GIVES_INT, JK_COOP_VERB_SENT | JK_COOP_VERB_SOUND | JK_COOP_VERB_WATCHED, jkCoopVerbs_SoundAt },

    { "healthing", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT, jkCoopVerbs_Heal },
    { "setthinghealth", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT | JK_COOP_VERB_SCENE, jkCoopVerbs_Theirs },
    { "sethealth", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT, jkCoopVerbs_Theirs },
    { "getthinghealth", 1, 0, JK_COOP_GIVES_FLEX, 0, jkCoopVerbs_Health },
    { "gethealth", 1, 0, JK_COOP_GIVES_FLEX, 0, jkCoopVerbs_Health },
    { "damagething", 4, 0, JK_COOP_GIVES_FLEX, JK_COOP_VERB_ASKED, jkCoopVerbs_Hurt, jkCoopVerbs_Ask },
    { "killplayerquietly", 0, -1, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT, jkCoopVerbs_Die },

    { "setactorflags", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT | JK_COOP_VERB_SCENE | JK_COOP_VERB_ASKED,
      jkCoopVerbs_SetFlags, jkCoopVerbs_Ask },
    { "clearactorflags", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT | JK_COOP_VERB_ASKED, jkCoopVerbs_ClearFlags, jkCoopVerbs_Ask },
    { "setphysicsflags", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT, jkCoopVerbs_Theirs },
    { "clearphysicsflags", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT, jkCoopVerbs_Theirs },
    { "stopthing", 1, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT | JK_COOP_VERB_SCENE, jkCoopVerbs_Halt },
    { "detachthing", 1, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT | JK_COOP_VERB_ASKED, jkCoopVerbs_Halt, jkCoopVerbs_Ask },
    { "setthingvel", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT, jkCoopVerbs_Push },
    { "addthingvel", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT, jkCoopVerbs_Push },
    { "applyforce", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT | JK_COOP_VERB_ASKED, jkCoopVerbs_Push, jkCoopVerbs_Ask },
    { "setthingrotvel", 2, 0, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT, jkCoopVerbs_Push },
    { "setthingpos", 2, 0, JK_COOP_GIVES_INT, 0, jkCoopVerbs_Partys },
    { "setthingposex", 3, 0, JK_COOP_GIVES_INT, 0, jkCoopVerbs_Partys },
    { "teleportthing", 2, 0, JK_COOP_GIVES_NOTHING, 0, jkCoopVerbs_Partys },

    { "setcamerafocus", 2, 1, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT | JK_COOP_VERB_SCENE, jkCoopVerbs_Look },
    { "setcurrentcamera", 1, -1, JK_COOP_GIVES_NOTHING, JK_COOP_VERB_SENT | JK_COOP_VERB_SCENE, NULL },
    { "getcurrentcamera", 0, -1, JK_COOP_GIVES_INT, 0, jkCoopVerbs_WhichCamera },
    { "haslos", 2, -1, JK_COOP_GIVES_INT, 0, jkCoopVerbs_InSight },
    { "isthingvisible", 1, -1, JK_COOP_GIVES_INT, 0, jkCoopVerbs_Seen },

    { "sendmessage", 2, -1, JK_COOP_GIVES_NOTHING, 0, jkCoopVerbs_Message },
    { "sendmessageex", 6, -1, JK_COOP_GIVES_FLEX, 0, jkCoopVerbs_Message, jkCoopVerbs_Freeze },

    { "ismulti", 0, -1, JK_COOP_GIVES_INT, 0, jkCoopVerbs_Alone, jkCoopVerbs_Alone },
    { "getactorflags", 1, 0, JK_COOP_GIVES_INT, 0, NULL, jkCoopVerbs_FlagsOf },
    { "skilltarget", 4, 0, JK_COOP_GIVES_FLEX, 0, NULL, jkCoopVerbs_Skill },
    { "aisetdistractor", 1, 0, JK_COOP_GIVES_NOTHING, 0, NULL, jkCoopVerbs_Decoy },
    { "getautoswitch", 0, -1, JK_COOP_GIVES_INT, 0, jkCoopVerbs_AutoSwitch },
    { "isinvactivated", 2, 0, JK_COOP_GIVES_INT, 0, jkCoopVerbs_IsOn },
};
#define JK_COOP_NUM_VERBS (sizeof(s_aVerbs) / sizeof(s_aVerbs[0]))

static uint8_t jkCoopVerbs_RowOf(const jkCoopVerb* pVerb)
{
    return (uint8_t)(pVerb - s_aVerbs);
}

static const jkCoopVerb* jkCoopVerbs_Find(const char* pName)
{
    for (size_t i = 0; i < JK_COOP_NUM_VERBS; ++i)
    {
        if (!strcmp(s_aVerbs[i].pName, pName))
            return &s_aVerbs[i];
    }
    return NULL;
}

static cogSymbolFunc_t jkCoopVerbs_FuncOf(const jkCoopVerb* pVerb)
{
    const SithCogSymbol* pSymbol = sithCogParse_GetSymbol(sithCog_g_pSymbolTable, (char*)pVerb->pName);
    return pSymbol && pSymbol->val.type == SITHCOG_VALUE_POINTER ? pSymbol->val.dataAsFunc : NULL;
}

// ---- One player's scene

// The rancor eats one of them, for all to go on around it. In a game for one
// that was the end, and the scene has no second time: whoever it bites later is
// only killed.
static int s_meal = -1; // whose scene is on: the slot

static int jkCoopVerbs_IsMeal(const sithCog* pCog)
{
    return pCog->trigId == SITH_MESSAGE_USER7 && (jkCoopVerbs_KindOf(pCog) & JK_COOP_KIND_MEAL);
}

static int jkCoopVerbs_Meal(jkCoopCall* pCall)
{
    int bOver = pCall->pVerb->pTake == jkCoopVerbs_Die;
    int slot = s_meal;
    if (bOver)
        s_meal = -1;
    if (slot != pCall->actor) // they've left the game
        return jkCoopVerbs_Give(pCall, 0.0);
    return bOver ? jkCoopVerbs_Die(pCall) : jkCoopVerbs_Actors(pCall);
}

void jkCoopVerbs_Begins(sithCog* pCog)
{
    if (!jkCoopActor_IsRun(pCog) || !jkCoopVerbs_IsMeal(pCog))
        return;
    const SithCogSymbol* pEaten = jkCoopActor_FindVariable(pCog, "eaten");
    int slot = jkCoopActor_SlotOf(jkCoopActor_Get(pCog));
    if (!pEaten || slot < 0)
        return;
    if (!jkCoopVerbs_ToInt(&pEaten->val))
        s_meal = slot;
    else if (slot == s_meal)
        ; // the same bite is told more than once
    else if (jkCoopVerbs_IsOwn(slot))
        sithCogFunctionPlayer_KillPlayerQuietly(pCog);
    else
        jkCoopVerbs_SendArgs(jkCoopVerbs_Find("killplayerquietly"), NULL, -1, -1, jkCoopVerbs_IdOf(slot));
}

// ---- A script calls a verb

int jkCoopVerbs_Takes(sithCog* pCog, int32_t symbolId)
{
    uint32_t symbol = (uint32_t)symbolId - 0x100u;
    if (symbol >= JK_COOP_MAX_SYMBOLS || !s_aRows[symbol])
        return 0;

    jkCoopCall call;
    call.pVerb = &s_aVerbs[s_aRows[symbol] - 1];
    int bLevels = jkCoopActor_IsRun(pCog);
    if (!bLevels && !call.pVerb->pOwn)
        return 0;
    call.pCog = pCog;
    call.actor = bLevels ? jkCoopActor_Current(pCog) : playerThingIdx; // before the arguments: one may be the script's "player"
    call.pFunc = sithCog_g_pSymbolTable->aSymbols[symbol].val.dataAsFunc;
    if (pCog->stackPos < (uint32_t)call.pVerb->num)
        return 0;
    call.base = pCog->stackPos - (uint32_t)call.pVerb->num;
    for (int i = 0; i < call.pVerb->num; ++i)
    {
        // As sithCogExec_PopSymbol does.
        call.aArgs[i] = pCog->stack[call.base + (uint32_t)i];
        if (call.aArgs[i].type != SITHCOG_VALUE_SYMBOLID)
            continue;
        const SithCogSymbol* pSymbol = sithCogParse_GetSymbolByID(pCog->pSymbolTable, (unsigned int)call.aArgs[i].data[0]);
        call.aArgs[i] = pSymbol ? pSymbol->val : jkCoopVerbs_IntValue(0);
        if (call.aArgs[i].type == SITHCOG_VALUE_POINTER)
            call.aArgs[i].type = SITHCOG_VALUE_INT;
    }
    call.kind = bLevels ? jkCoopVerbs_KindOf(pCog) : 0;
    call.slot = call.pVerb->who < 0 ? -1
        : jkCoopActor_SlotOf(sithThing_GetThingByIndex(jkCoopVerbs_ToInt(&call.aArgs[call.pVerb->who])));
    if (!bLevels)
        return call.pVerb->pOwn(&call);

    if (((call.pVerb->flags & JK_COOP_VERB_SCENE) || call.pVerb->pTake == jkCoopVerbs_Die) && jkCoopVerbs_IsMeal(pCog))
        return jkCoopVerbs_Meal(&call);
    return call.pVerb->pTake ? call.pVerb->pTake(&call) : 0;
}

// ---- Another game asks this one to make the call

// A script of nobody's: its stack is what the verbs read.
static sithCog* jkCoopVerbs_Nobody(uint32_t flags)
{
    static sithCog s_cog;
    static SithCogScript s_script;
    _memset(&s_cog, 0, sizeof(s_cog));
    s_cog.pScript = &s_script;
    s_cog.flags = SITH_COG_LOCAL | flags;
    s_cog.trigId = SITH_MESSAGE_USER0;
    return &s_cog;
}

// On desktop a campaign participant has a local player. Feed viewers are
// handled by the browser and do not run the desktop client.
static SithThing* jkCoopVerbs_You(void)
{
    return sithPlayer_g_pLocalPlayerThing;
}

// As the verb gives it (sithCogFunction_AutoSelectWeapon).
static int jkCoopVerbs_FindBest(int mode)
{
    int bin = sithWeapon_AutoSelect(sithPlayer_g_pLocalPlayerThing, mode);
    return Main_bMotsCompat ? sithInventory_SelectWeaponPrior(bin) : bin;
}

// The body of the player who sends a message.
static SithThing* jkCoopVerbs_SenderOf(const SithMessage* pMsg)
{
    int slot = (int)sithPlayer_GetPlayerNum(pMsg->netMsg.idx);
    return slot >= 0 && slot < JKPLAYER_NUM_INFOS ? jkCoopVerbs_ThingOf(slot) : NULL;
}

// From the host: about this game's player. To the host: about an enemy, that who
// sends it has a power on.
static int jkCoopVerbs_TakeCall(SithMessage* pMsg)
{
    if (sithNet_isServer && !jkCoopVerbs_SenderOf(pMsg))
        return 0;

    NETMSG_IN_START(pMsg);
    if (!sithWorld_g_pCurrentWorld || !sithPlayer_g_pLocalPlayerThing || NETMSG_IN_LEFT(pMsg) < 2)
        return 0;
    int row = NETMSG_POPU8();
    int num = NETMSG_POPU8();
    if (row >= (int)JK_COOP_NUM_VERBS || num != s_aVerbs[row].num
        || !(s_aVerbs[row].flags & (sithNet_isServer ? JK_COOP_VERB_ASKED : JK_COOP_VERB_SENT)))
        return 0;
    const jkCoopVerb* pVerb = &s_aVerbs[row];
    cogSymbolFunc_t pFunc = jkCoopVerbs_FuncOf(pVerb);
    if (!pFunc)
        return 0;

    // What the host does to an enemy, the others hear of.
    sithCog* pCall = jkCoopVerbs_Nobody(sithNet_isServer ? 0 : SITHCOG_NOSYNC);
    for (int i = 0; i < num; ++i)
    {
        if (NETMSG_IN_LEFT(pMsg) < 1)
            return 0;
        int kind = NETMSG_POPU8();
        intptr_t size = kind == JK_COOP_ARG_VECTOR ? 12 : kind == JK_COOP_ARG_YOU ? 0 : 4;
        if (kind > JK_COOP_ARG_THING || NETMSG_IN_LEFT(pMsg) < size
            || (kind == JK_COOP_ARG_THING) != (sithNet_isServer && i == pVerb->who))
            return 0;

        SithCogSymbolValue val = jkCoopVerbs_IntValue(0);
        if (kind == JK_COOP_ARG_YOU)
        {
            val.data[0] = jkCoopVerbs_You()->idx;
        }
        else if (kind == JK_COOP_ARG_THING)
        {
            const SithThing* pThing = sithThing_GetGuidThing(NETMSG_POPS32());
            if (!jkCoopVerbs_IsHosts(pThing))
                return 1; // it's gone
            val.data[0] = pThing->idx;
        }
        else if (kind == JK_COOP_ARG_INT)
        {
            val.data[0] = NETMSG_POPS32();
            if (i == 1 && (pVerb->flags & JK_COOP_VERB_WEAPON) && val.data[0] >= JK_COOP_BEST_WEAPON)
                val.data[0] = jkCoopVerbs_FindBest((int)val.data[0] - JK_COOP_BEST_WEAPON);
        }
        else
        {
            val.type = kind == JK_COOP_ARG_VECTOR ? SITHCOG_VALUE_VECTOR : SITHCOG_VALUE_FLOAT;
            for (int j = 0; j < (int)(size / 4); ++j)
                val.dataAsFloat[j] = (cog_flex_t)NETMSG_POPF32();
        }
        sithCogExec_PushStack(pCall, &val);
    }
    int32_t refid = -1;
    if (pVerb->flags & JK_COOP_VERB_SOUND)
    {
        if (NETMSG_IN_LEFT(pMsg) < 4)
            return 0;
        refid = NETMSG_POPS32();
    }
    if (jkCoop_IsWatching() && !(pVerb->flags & JK_COOP_VERB_WATCHED))
        return 1;

    pFunc(pCall);
    if (refid >= 0)
    {
        // The script may stop it, or fade it out, by the number it has there.
        sithPlayingSound* pPlaying = sithSoundMixer_GetChannelHandle(sithCogExec_PopInt(pCall));
        if (pPlaying)
            pPlaying->refid = refid;
    }
    return 1;
}

// The host's game: what another player's power does to an enemy, and no single
// verb says.

// A verb, as a script of the host's calls it: the others hear of it.
static void jkCoopVerbs_Do(const char* pName, int num, SithCogSymbolValue* aArgs)
{
    const SithCogSymbol* pSymbol = sithCogParse_GetSymbol(sithCog_g_pSymbolTable, (char*)pName);
    if (!pSymbol || pSymbol->val.type != SITHCOG_VALUE_POINTER)
        return;
    sithCog* pCall = jkCoopVerbs_Nobody(0);
    for (int i = 0; i < num; ++i)
        sithCogExec_PushStack(pCall, &aArgs[i]);
    pSymbol->val.dataAsFunc(pCall);
}

static void jkCoopVerbs_StartTimer(const sithCog* pCog, uint32_t ms, int id, flex_t param)
{
    SithEventParams params;
    _memset(&params, 0, sizeof(params));
    params.idx = pCog->idx;
    params.timerIdx = id;
    params.field_10 = param;
    sithEvent_CreateEvent(4, &params, ms);
}

// As force_pull.cog goes on, in the puller's own game: the enemy has no weapon
// any more, nor the hand that held it, and the weapon flies to the player. The
// script's timers, that give it weight again, run in the host's own copy of it.
static void jkCoopVerbs_PullWeapon(SithThing* pEnemy, SithThing* pBy)
{
    if (!pEnemy->pCog || !pEnemy->actorParams.pWeaponTemplate)
        return;
    s_pPuller = pBy;
    int idx = (int)sithCog_SendMessageEx(pEnemy->pCog, SITH_MESSAGE_SKILL, SENDERTYPE_THING, pEnemy->idx, SENDERTYPE_THING, pBy->idx, 0,
                                         (flex_t)SITHBIN_F_PULL, 0.0, 0.0, 0.0);
    s_pPuller = NULL;
    SithThing* pWeapon = sithThing_GetThingByIndex(idx);
    if (!pWeapon)
        return;

    SithCogSymbolValue aNoWeapon[] = { jkCoopVerbs_IntValue(pEnemy->idx), jkCoopVerbs_IntValue(1), jkCoopVerbs_IntValue(-1) };
    SithCogSymbolValue aNoHand[] = { jkCoopVerbs_IntValue(pEnemy->idx), jkCoopVerbs_IntValue(3) };
    jkCoopVerbs_Do("setactorweapon", 3, aNoWeapon);
    jkCoopVerbs_Do("amputatejoint", 2, aNoHand);
    if (Main_bMotsCompat && (pWeapon->type == SITH_THING_ACTOR || pWeapon->type == SITH_THING_PLAYER))
        return;

    const sithCog* pPull = sithInventory_g_aTypes[SITHBIN_F_PULL].cog;
    if (pPull)
    {
        jkCoopVerbs_StartTimer(pPull, 1500, 1, (flex_t)pWeapon->idx);
        jkCoopVerbs_StartTimer(pPull, 3500, 2, (flex_t)pWeapon->idx);
        jkCoopVerbs_StartTimer(pPull, 3600, 2, (flex_t)pWeapon->idx);
    }
    rdVector3 dir;
    rdVector_Sub3(&dir, &pBy->position, &pWeapon->position);
    rdVector_Normalize3Acc(&dir);
    SithCogSymbolValue aWeightless[] = { jkCoopVerbs_IntValue(pWeapon->idx), jkCoopVerbs_IntValue(SITH_PF_USEGRAVITY) };
    SithCogSymbolValue aForce[] = { jkCoopVerbs_IntValue(pWeapon->idx), jkCoopVerbs_IntValue(0) };
    aForce[1].type = SITHCOG_VALUE_VECTOR;
    aForce[1].dataAsFloat[0] = (cog_flex_t)(dir.x * 30.0);
    aForce[1].dataAsFloat[1] = (cog_flex_t)(dir.y * 30.0);
    aForce[1].dataAsFloat[2] = (cog_flex_t)(dir.z * 30.0);
    jkCoopVerbs_Do("clearphysicsflags", 2, aWeightless);
    jkCoopVerbs_Do("applyforce", 2, aForce);
}

// The gun's script knows how to freeze what another one tells it to (user0): the
// host's own copy of it does.
static void jkCoopVerbs_FreezeEnemy(SithThing* pEnemy, flex_t secs)
{
    const flex_t victim = (flex_t)pEnemy->idx;
    if ((pEnemy->flags & SITH_TF_4)
        || (pEnemy->pCog && sithCog_SendMessageEx(pEnemy->pCog, SITH_MESSAGE_SKILL, SENDERTYPE_COG, 0, 0, 0, 0,
                                                  (flex_t)JK_COOP_SKILL_FREEZE, secs, victim, 0.0) == (cog_flex_t)JK_COOP_FROZEN))
        return;
    sithCog* pGun = sithInventory_g_aTypes[SITHBIN_MOTS_CARBO_GUN].cog;
    if (pGun)
        sithCog_SendMessageEx(pGun, SITH_MESSAGE_USER0, SENDERTYPE_COG, 0, 0, 0, 0, 1.0, secs, victim, 0.0);
}

static int jkCoopVerbs_TakeSkill(SithMessage* pMsg)
{
    SithThing* pBy = jkCoopVerbs_SenderOf(pMsg);
    NETMSG_IN_START(pMsg);
    if (!sithNet_isServer || !sithWorld_g_pCurrentWorld || !pBy || NETMSG_IN_LEFT(pMsg) < 10)
        return 0;
    SithThing* pEnemy = sithThing_GetGuidThing(NETMSG_POPS32());
    int skill = NETMSG_POPU16();
    flex_t param = (flex_t)NETMSG_POPF32();
    if (!pEnemy || pEnemy->type != SITH_THING_ACTOR || (pEnemy->flags & (SITH_TF_DEAD | SITH_TF_DESTROYED | SITH_TF_DISABLED)))
        return 1; // it's gone
    if (skill == SITHBIN_F_PULL)
        jkCoopVerbs_PullWeapon(pEnemy, pBy);
    else if (skill == JK_COOP_SKILL_FREEZE && Main_bMotsCompat)
        jkCoopVerbs_FreezeEnemy(pEnemy, param);
    return 1;
}

// The image that a joiner's power made is gone, and its script doesn't say so in
// the host's game: that hears only of its own things' ends.
static void jkCoopVerbs_WatchDecoy(void)
{
    static const SithThing* s_pDecoy = NULL;
    static int32_t s_signature = 0;
    if (s_pDecoy != sithAI_pDistractor)
    {
        s_pDecoy = sithAI_pDistractor;
        s_signature = s_pDecoy ? s_pDecoy->signature : 0;
    }
    if (s_pDecoy && (s_pDecoy->signature != s_signature || s_pDecoy->type == SITH_THING_FREE || (s_pDecoy->flags & SITH_TF_DESTROYED)))
        sithAI_SetDistractor(NULL);
}

// ---- What the host has to know of the others

#define JK_COOP_FIRST_POWER 20 // of the 40 bins from here on, which ones are on
#define JK_COOP_NUM_POWERS 40

static flex_t s_aSides[JKPLAYER_NUM_INFOS];
static struct
{
    uint8_t weapon;
    uint8_t autoSwitch;
    uint8_t aOn[JK_COOP_NUM_POWERS / 8];
    flex32_t side;
} s_told;
static int s_bTold = 0;
static uint32_t s_toldMs = 0;

void jkCoopVerbs_Tick(void)
{
    if (sithMulti_IsCoop() && sithNet_isServer)
        jkCoopVerbs_WatchDecoy();
    if (!sithMulti_IsCoop() || sithNet_isServer || jkCoop_IsWatching() || (g_submodeFlags & 8) || !sithPlayer_g_pLocalPlayer)
        return;
    uint32_t now = stdPlatform_GetTimeMsec();
    if (s_bTold && now - s_toldMs < JK_COOP_HOLDS_MS)
        return;
    s_toldMs = now;

    const SithPlayer* pOwn = sithPlayer_g_pLocalPlayer;
    uint8_t weapon = (uint8_t)pOwn->curWeaponID;
    uint8_t autoSwitch = (uint8_t)sithWeapon_bMultiplayerAutoSwitch;
    uint8_t aOn[JK_COOP_NUM_POWERS / 8] = { 0 };
    for (int i = 0; i < JK_COOP_NUM_POWERS; ++i)
    {
        if (pOwn->aItems[JK_COOP_FIRST_POWER + i].state & SITHINVENTORY_ITEM_ACTIVATED)
            aOn[i / 8] |= (uint8_t)(1 << (i % 8));
    }
    flex32_t side = (flex32_t)sithAI_FLOAT_005a79d8;
    if (s_bTold && s_told.weapon == weapon && s_told.autoSwitch == autoSwitch && !memcmp(s_told.aOn, aOn, sizeof(aOn)) && s_told.side == side)
        return;
    s_bTold = 1;
    s_told.weapon = weapon;
    s_told.autoSwitch = autoSwitch;
    _memcpy(s_told.aOn, aOn, sizeof(aOn));
    s_told.side = side;

    NETMSG_START;
    NETMSG_PUSHU8(weapon);
    NETMSG_PUSHU8(autoSwitch);
    for (size_t i = 0; i < sizeof(aOn); ++i)
        NETMSG_PUSHU8(aOn[i]);
    NETMSG_PUSHF32(side);
    NETMSG_END(DSS_COOP_HOLDS);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, sithNet_serverNetId, 1, 1);
}

static int jkCoopVerbs_TakeHolds(SithMessage* pMsg)
{
    int slot = (int)sithPlayer_GetPlayerNum(pMsg->netMsg.idx);
    NETMSG_IN_START(pMsg);
    if (slot < 0 || slot >= JKPLAYER_NUM_INFOS || jkCoopVerbs_IsOwn(slot) || NETMSG_IN_LEFT(pMsg) < 2 + JK_COOP_NUM_POWERS / 8 + 4)
        return 0;

    SithPlayer* pInfo = &jkPlayer_playerInfos[slot];
    pInfo->curWeaponID = NETMSG_POPU8();
    s_aAutoSwitch[slot] = NETMSG_POPU8();
    for (int i = 0; i < JK_COOP_NUM_POWERS; i += 8)
    {
        uint8_t on = NETMSG_POPU8();
        for (int j = 0; j < 8; ++j)
        {
            if (on & (1 << j))
                pInfo->aItems[JK_COOP_FIRST_POWER + i + j].state |= SITHINVENTORY_ITEM_ACTIVATED;
            else
                pInfo->aItems[JK_COOP_FIRST_POWER + i + j].state &= ~SITHINVENTORY_ITEM_ACTIVATED;
        }
    }
    s_aSides[slot] = NETMSG_POPF32();
    return 1;
}

flex_t jkCoopVerbs_SideOf(const SithThing* pPlayer)
{
    int slot = sithMulti_IsCoop() && sithNet_isServer ? jkCoopActor_SlotOf(pPlayer) : -1;
    return slot < 0 || jkCoopVerbs_IsOwn(slot) ? sithAI_FLOAT_005a79d8 : s_aSides[slot];
}

// ---- Triggers

// The scripts of the level get them in the host's game, once each. In the
// others' games they're for those that each game runs itself: the monitors, that
// have to know which cameras there are. So the start scripts, which run in all
// of them, needn't tell; and who comes in later is told of the rest.
static struct
{
    int32_t number;
    flex32_t aParams[4];
} s_aTriggers[JK_COOP_MAX_TRIGGERS];
static int s_numTriggers = 0;

int jkCoopVerbs_TellsTrigger(const sithCog* pCog, int number, flex_t param0, flex_t param1, flex_t param2, flex_t param3)
{
    if (!sithMulti_IsCoop() || (pCog->flags & SITH_COG_LOCAL))
        return 1;
    if (!sithNet_isServer || pCog->trigId == SITH_MESSAGE_STARTUP)
        return 0;

    flex32_t aParams[4] = { (flex32_t)param0, (flex32_t)param1, (flex32_t)param2, (flex32_t)param3 };
    for (int i = 0; i < s_numTriggers; ++i)
    {
        if (s_aTriggers[i].number == number && !memcmp(s_aTriggers[i].aParams, aParams, sizeof(aParams)))
            return 1;
    }
    if (s_numTriggers < JK_COOP_MAX_TRIGGERS)
    {
        s_aTriggers[s_numTriggers].number = number;
        _memcpy(s_aTriggers[s_numTriggers].aParams, aParams, sizeof(aParams));
        ++s_numTriggers;
    }
    return 1;
}

int jkCoopVerbs_TakeTrigger(int senderType, int senderIdx, int srcType, int number, flex_t param0, flex_t param1, flex_t param2, flex_t param3)
{
    if (!sithMulti_IsCoop() || sithNet_isServer)
        return 0;
    SithWorld* const apWorlds[] = { sithWorld_g_pStaticWorld, sithWorld_g_pCurrentWorld };
    for (size_t w = 0; w < sizeof(apWorlds) / sizeof(apWorlds[0]); ++w)
    {
        for (uint32_t i = 0; apWorlds[w] && i < (uint32_t)apWorlds[w]->numCogs; ++i)
        {
            sithCog* pCog = &apWorlds[w]->aCogs[i];
            if (pCog->flags & SITH_COG_LOCAL)
                sithCog_SendMessageEx(pCog, SITH_MESSAGE_TRIGGER, senderType, senderIdx, srcType, number, 0, param0, param1, param2, param3);
        }
    }
    return 1;
}

void jkCoopVerbs_SyncTo(int idTo)
{
    for (int i = 0; i < s_numTriggers; ++i)
    {
        const flex32_t* p = s_aTriggers[i].aParams;
        sithDSSCog_SendMessage(NULL, SITH_MESSAGE_TRIGGER, SENDERTYPE_THING, sithPlayer_g_pLocalPlayerThing->idx, 0, s_aTriggers[i].number,
                               0, p[0], p[1], p[2], p[3], idTo);
    }
}

// ----

// A script that has the player's number from the level file has the host's.
static void jkCoopVerbs_SetOwn(sithCog* pCog, const char* pName)
{
    SithCogSymbol* pSymbol = jkCoopActor_FindVariable(pCog, pName);
    if (pSymbol && sithPlayer_g_pLocalPlayerThing)
        pSymbol->val = jkCoopVerbs_IntValue(sithPlayer_g_pLocalPlayerThing->idx);
}

void jkCoopVerbs_ShareOut(void)
{
    const SithWorld* pWorld = sithWorld_g_pCurrentWorld;
    if (!sithMulti_IsCoop() || !pWorld)
        return;
    for (uint32_t i = 0; i < (uint32_t)pWorld->numCogs; ++i)
    {
        sithCog* pCog = &pWorld->aCogs[i];
        for (size_t j = 0; j < sizeof(s_aOwn) / sizeof(s_aOwn[0]); ++j)
        {
            if (!jkCoopActor_IsScript(pCog, &s_aOwn[j].pName, 1))
                continue;
            pCog->flags |= SITH_COG_LOCAL | s_aOwn[j].flags;
            if (s_aOwn[j].pPlayer)
                jkCoopVerbs_SetOwn(pCog, s_aOwn[j].pPlayer);
        }
    }
}

void jkCoopVerbs_Reset(void)
{
    _memset(s_aRows, 0, sizeof(s_aRows));
    _memset(s_aKinds, 0, sizeof(s_aKinds));
    s_meal = -1;
    s_pPuller = NULL;
    s_bTold = 0;
    s_numTriggers = 0;
    for (int i = 0; i < JKPLAYER_NUM_INFOS; ++i)
    {
        s_aSides[i] = 1.0;
        s_aAutoSwitch[i] = 3; // as it comes (sithWeapon.c)
    }
    if (!sithMulti_IsCoop() || !sithCog_g_pSymbolTable)
        return;

    for (size_t i = 0; i < JK_COOP_NUM_VERBS; ++i)
    {
        const SithCogSymbol* pSymbol = sithCogParse_GetSymbol(sithCog_g_pSymbolTable, (char*)s_aVerbs[i].pName);
        if (pSymbol && (uint32_t)pSymbol->id - 0x100u < JK_COOP_MAX_SYMBOLS)
            s_aRows[(uint32_t)pSymbol->id - 0x100u] = (uint8_t)(i + 1);
    }
}

int jkCoopVerbs_Process(SithMessage* pMsg)
{
    if (!sithMulti_IsCoop())
        return 0;
    if (pMsg->netMsg.cogMsgId == DSS_COOP_HOLDS)
        return jkCoopVerbs_TakeHolds(pMsg);
    if (pMsg->netMsg.cogMsgId == DSS_COOP_SKILL_TARGET)
        return jkCoopVerbs_TakeSkill(pMsg);
    return jkCoopVerbs_TakeCall(pMsg);
}

#endif // COG_COMPRESS_VAR_SIZE
