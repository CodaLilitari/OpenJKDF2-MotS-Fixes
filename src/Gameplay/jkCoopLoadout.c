#include "jkCoopLoadout.h"

#include "Cog/sithCog.h"
#include "Devices/sithComm.h"
#include "Devices/sithSoundMixer.h"
#include "Dss/sithDSSThing.h"
#include "Dss/sithMulti.h"
#include "Engine/sithCamera.h"
#include "Gameplay/jkCoop.h"
#include "Gameplay/sithInventory.h"
#include "Gameplay/sithPlayer.h"
#include "Gui/jkGUIForce.h"
#include "Main/jkEpisode.h"
#include "Main/Main.h"
#include "World/jkPlayer.h"
#include "World/sithWeapon.h"
#include "jk.h"

#include <string.h>

#define JK_COOP_ARMED_MS   (500u) // by then the timers of a mission's start scripts have armed its players
#define JK_COOP_FEW_CHARGES (5)   // of those that are thrown or laid, for who joins

// ---------------------------------------------------------------------------
// What a player has when a mission begins

// The ammunition of the weapons that need any. Those that are thrown or laid
// are their own.
typedef struct jkCoopArm
{
    uint8_t weapon;
    uint8_t ammo;
    uint8_t found; // that comes with one lying in a level
    uint8_t stock; // that its owner has when a later mission begins
} jkCoopArm;

static const jkCoopArm s_aJkArms[] = {
    { SITHBIN_BRYARPISTOL,        SITHBIN_ENERGY,            10, 200 },
    { SITHBIN_STORMTROOPER_RIFLE, SITHBIN_ENERGY,            24, 200 },
    { SITHBIN_THERMAL_DETONATOR,  SITHBIN_THERMAL_DETONATOR,  1,   5 },
    { SITHBIN_TUSKEN_PROD,        SITHBIN_POWER,             16, 100 }, // the crossbow
    { SITHBIN_REPEATER,           SITHBIN_POWER,             24, 100 },
    { SITHBIN_RAIL_DETONATOR,     SITHBIN_RAILCHARGES,        6,  10 },
    { SITHBIN_SEQUENCER_CHARGE,   SITHBIN_SEQUENCER_CHARGE,   1,   5 },
    { SITHBIN_CONCUSSION_RIFLE,   SITHBIN_POWER,             32, 100 },
};

static const jkCoopArm s_aMotsArms[] = {
    { SITHBIN_MOTS_BRYARPISTOL,        SITHBIN_ENERGY,                 10, 200 },
    { SITHBIN_MOTS_STORMTROOPER_RIFLE, SITHBIN_ENERGY,                 24, 200 },
    { SITHBIN_MOTS_THERMAL_DETONATOR,  SITHBIN_MOTS_THERMAL_DETONATOR,  1,   5 },
    { SITHBIN_MOTS_REPEATER,           SITHBIN_POWER,                  24, 100 },
    { SITHBIN_MOTS_RAIL_DETONATOR,     SITHBIN_RAILCHARGES,             6,  10 },
    { SITHBIN_MOTS_SEQUENCER_CHARGE,   SITHBIN_MOTS_SEQUENCER_CHARGE,   1,   5 },
    { SITHBIN_MOTS_CONCUSSION_RIFLE,   SITHBIN_POWER,                  32, 100 },
    { SITHBIN_MOTS_BLASTECH,           SITHBIN_ENERGY,                 10, 200 },
    { SITHBIN_MOTS_FLASH_BOMB,         SITHBIN_MOTS_FLASH_BOMB,         1,   3 },
    { SITHBIN_MOTS_TUSKEN_PROD,        SITHBIN_POWER,                  16, 100 },
    { SITHBIN_MOTS_RAIL_SEEKER,        SITHBIN_SEEKRAILS,               6,   5 },
    { SITHBIN_MOTS_CARBO_GUN,          SITHBIN_CARBPELLETS,             5,  10 },
};

// The later missions, by their levels' files. Each adds to the ones above it
// the weapons that lie in the mission before. The stars are those for finishing
// the missions so far, without the ones for secrets. A mission whose scripts
// arm its player from nothing isn't here, like the first of each hero's.
// s2l2a_katraasii's are missing in Mysteries of the Sith, as in singleplayer:
// it goes straight on to s2l2b_katraasii, which starts with no new ones.
typedef struct jkCoopMission
{
    const char* pMap;
    uint8_t rank;  // Jedi Knight's; in Mysteries of the Sith the stars make it
    uint8_t stars;
    uint8_t bAnew; // what was found before is gone
    uint8_t aWeapons[12];
} jkCoopMission;

static const jkCoopMission s_aJkMissions[] = {
    { "02narshadda",   0,  0, 1, { SITHBIN_FISTS, SITHBIN_BRYARPISTOL, SITHBIN_STORMTROOPER_RIFLE, SITHBIN_THERMAL_DETONATOR } },
    { "03katarn",      0,  0, 0, { SITHBIN_TUSKEN_PROD } },
    { "04escapehouse", 0,  0, 0, { 0 } },
    { "06abarons",     1,  2, 0, { SITHBIN_LIGHTSABER } },
    { "06bbarons",     1,  2, 0, { SITHBIN_REPEATER } },
    { "07yun",         2,  4, 0, { SITHBIN_RAIL_DETONATOR, SITHBIN_SEQUENCER_CHARGE } },
    { "08escape88",    2,  4, 0, { 0 } },
    { "09fuelstation", 3,  6, 0, { 0 } },
    { "10cargo",       3,  6, 0, { SITHBIN_CONCUSSION_RIFLE } },
    { "11gorc",        4,  8, 0, { 0 } },
    { "12escape",      4,  8, 0, { 0 } },
    { "14tower",       5, 10, 0, { 0 } },
    { "15maw",         5, 10, 0, { 0 } },
    { "16aescapeship", 6, 12, 0, { 0 } },
    { "16bescapeship", 6, 12, 0, { 0 } },
    { "17asarris",     6, 12, 0, { 0 } },
    { "17bsarris",     6, 12, 0, { 0 } },
    { "18ascend",      7, 14, 0, { 0 } },
    { "19a",           7, 14, 0, { 0 } },
    { "19b",           8, 16, 0, { 0 } },
    { "20aboc",        8, 16, 0, { 0 } },
    { "20bboc",        8, 16, 0, { 0 } },
    { "21ajerec",      8, 16, 0, { 0 } },
    { "21bjerec",      8, 16, 0, { 0 } },
};

static const jkCoopMission s_aMotsMissions[] = {
    // Kyle
    { "s1l2_astcrust",      0,  7, 1, { SITHBIN_MOTS_FISTS, SITHBIN_MOTS_BRYARPISTOL, SITHBIN_MOTS_LIGHTSABER,
                                        SITHBIN_MOTS_STORMTROOPER_RIFLE, SITHBIN_MOTS_THERMAL_DETONATOR, SITHBIN_MOTS_REPEATER,
                                        SITHBIN_MOTS_RAIL_DETONATOR, SITHBIN_MOTS_RAIL_SEEKER, SITHBIN_MOTS_SEQUENCER_CHARGE,
                                        SITHBIN_MOTS_MANUAL_SEQUENCER, SITHBIN_MOTS_BLASTECH } },
    { "s1l3_astcore",       0,  9, 0, { SITHBIN_MOTS_CONCUSSION_RIFLE, SITHBIN_MOTS_STORMTROOPER_SCOPE } },
    { "s1l4_astdestruct",   0, 11, 0, { SITHBIN_MOTS_FLASH_BOMB } },
    // Mara
    { "s2l2a_katraasii",    0,  5, 1, { SITHBIN_MOTS_FISTS, SITHBIN_MOTS_LIGHTSABER, SITHBIN_MOTS_BLASTECH, SITHBIN_MOTS_BRYARPISTOL,
                                        SITHBIN_MOTS_STORMTROOPER_RIFLE, SITHBIN_MOTS_THERMAL_DETONATOR, SITHBIN_MOTS_FLASH_BOMB,
                                        SITHBIN_MOTS_TUSKEN_PROD } },
    { "s2l2b_katraasii",    0,  5, 0, { SITHBIN_MOTS_REPEATER, SITHBIN_MOTS_SEQUENCER_CHARGE, SITHBIN_MOTS_MANUAL_SEQUENCER,
                                        SITHBIN_MOTS_STORMTROOPER_SCOPE } },
    { "s2l4_stronghold",    0,  7, 0, { 0 } }, // its scripts take the weapons
    { "s4l1_escortship",    0,  9, 1, { SITHBIN_MOTS_FISTS, SITHBIN_MOTS_LIGHTSABER, SITHBIN_MOTS_BLASTECH,
                                        SITHBIN_MOTS_STORMTROOPER_RIFLE, SITHBIN_MOTS_THERMAL_DETONATOR, SITHBIN_MOTS_REPEATER,
                                        SITHBIN_MOTS_RAIL_DETONATOR, SITHBIN_MOTS_RAIL_SEEKER } },
    { "s4l2_shipyards",     0, 11, 0, { SITHBIN_MOTS_CONCUSSION_RIFLE, SITHBIN_MOTS_CARBO_GUN, SITHBIN_MOTS_BRYARPISTOL } },
    { "s4l3_kaerobanibase", 0, 13, 0, { 0 } },
    { "s5l2_darkswamp",     0, 15, 0, { 0 } },
    { "s5l3_uppersith",     0, 17, 0, { 0 } },
    { "s5l4_lowersith",     0, 19, 0, { 0 } },
};
#define JK_COOP_FIRST_OF_MARA "s2l2a_katraasii"

// The stars the two heroes of Mysteries of the Sith begin with, already spent.
static const uint8_t s_aKylesStars[] = { 2, 1, 2, 2 }; // SITHBIN_F_JUMP, SPEED, SEEING, PULL
static const uint8_t s_aMarasStars[] = { 1, 0, 1, 1 };

// ---------------------------------------------------------------------------
// State

enum
{
    KEPT_NOTHING = 0,
    KEPT_MISSION = 1, // what the player had when they left the last mission
    KEPT_GIVEN   = 2, // what players have by a later one
};
static SithInventoryItem s_aKept[SITHBIN_NUMBINS];
static int s_kept = KEPT_NOTHING;
static int s_bInSlot = 0; // the player's slot has it too, until the next level opens and empties that
static const jkCoopMission* s_pGivenFor = NULL;

// Coming in.
static SithInventoryItem s_aHad[SITHBIN_NUMBINS];
static int s_bComing = 0;
static int s_bWasIn = 0;    // has been in this level already
static int s_take = 0;      // the weapon to take in hand
static int s_held = 0;      // the last one while alive
static int s_bAlive = 0;

// The host's weapons, how many of each. In the host's game only whether it has
// told the others already.
static uint8_t s_aHosts[SITHBIN_NUMBINS];
static int s_bHosts = 0;

void jkCoopLoadout_ResetLevel(void)
{
    s_bComing = 0;
    s_bWasIn = 0;
    s_take = 0;
    s_held = 0;
    s_bAlive = 0;
    s_bHosts = 0;
}

void jkCoopLoadout_ResetSession(void)
{
    jkCoopLoadout_ResetLevel();
    s_kept = KEPT_NOTHING;
    s_bInSlot = 0;
    s_pGivenFor = NULL;
}

static int jkCoopLoadout_IsWeapon(int bin)
{
    // The E-Web is a gun that stands in a level. Its bin says which of the
    // level's things it is.
    return (sithInventory_g_aTypes[bin].flags & ITEMINFO_WEAPON) != 0 && !(Main_bMotsCompat && bin == SITHBIN_MOTS_EWEB);
}

// What wears off: more power, endless Force, armor. The scripts that give it
// have timers that end it. Those don't outlast the level, and end it for a new
// player.
static int jkCoopLoadout_IsBoost(int bin)
{
    return (bin >= SITHBIN_FORCEARMOR && bin <= SITHBIN_REVIVE) || (Main_bMotsCompat && bin == SITHBIN_STAT_YSALIMARI);
}

static const jkCoopArm* jkCoopLoadout_FindArm(int weapon)
{
    const jkCoopArm* pArm = Main_bMotsCompat ? s_aMotsArms : s_aJkArms;
    size_t num = Main_bMotsCompat ? sizeof(s_aMotsArms) / sizeof(s_aMotsArms[0]) : sizeof(s_aJkArms) / sizeof(s_aJkArms[0]);
    for (; num; --num, ++pArm)
    {
        if (pArm->weapon == weapon)
            return pArm;
    }
    return NULL;
}

// ---------------------------------------------------------------------------
// Between missions

void jkCoopLoadout_Keep(void)
{
    if (!jkCoop_IsActive() || jkCoop_IsWatching()) // who watches has nothing
        return;

    const SithPlayer* pOwn = sithPlayer_g_pLocalPlayer;
    if (!pOwn && playerThingIdx >= 0 && playerThingIdx < JKPLAYER_NUM_INFOS)
        pOwn = &jkPlayer_playerInfos[playerThingIdx];
    if (!pOwn)
        return;

    _memcpy(s_aKept, pOwn->aItems, sizeof(s_aKept));
    s_kept = KEPT_MISSION;
    s_bInSlot = 1;
}

int jkCoopLoadout_WasInLastMission(void)
{
    return s_kept == KEPT_MISSION;
}

// Singleplayer's reward for whoever has kept to one side until the choice
// (jkGuiForce_Show). Here the party chooses, but everyone has their own powers.
void jkCoopLoadout_GiveSidesPower(void)
{
    if (Main_bMotsCompat)
        return;

    int alignment = jkPlayer_GetAlignment(); // 1: light powers only, 2: dark ones only
    if (alignment != 1 && alignment != 2)
        return;
    int bin = alignment == 1 ? SITHBIN_F_PROTECTION : SITHBIN_F_DEADLYSIGHT;
    sithPlayer_SetInvItemAvailable(bin, 1);
    sithPlayer_SetInvItemAmount(bin, 4.0);
}

// ---------------------------------------------------------------------------
// A later mission to begin with

static const jkCoopMission* jkCoopLoadout_FindMission(const char* pMap)
{
    const jkCoopMission* pMission = Main_bMotsCompat ? s_aMotsMissions : s_aJkMissions;
    size_t num = Main_bMotsCompat ? sizeof(s_aMotsMissions) / sizeof(s_aMotsMissions[0])
                                  : sizeof(s_aJkMissions) / sizeof(s_aJkMissions[0]);
    for (; num; --num, ++pMission)
    {
        size_t len = strlen(pMission->pMap);
        if (!__strnicmp(pMap, pMission->pMap, len) && (!pMap[len] || pMap[len] == '.'))
            return pMission;
    }
    return NULL;
}

static int jkCoopLoadout_IsMaras(const jkCoopMission* pMission)
{
    return Main_bMotsCompat && pMission >= jkCoopLoadout_FindMission(JK_COOP_FIRST_OF_MARA);
}

static flex_t jkCoopLoadout_CountStars(const SithInventoryItem* pItems)
{
    flex_t num = pItems[SITHBIN_SPEND_STARS].amount;
    for (int i = SITHBIN_F_JUMP; i <= SITHBIN_FP_END; ++i)
    {
        // In Jedi Knight these two are rewards (jkCoopLoadout_GiveSidesPower).
        if (Main_bMotsCompat || (i != SITHBIN_F_PROTECTION && i != SITHBIN_F_DEADLYSIGHT))
            num += pItems[i].amount;
    }
    return num;
}

static void jkCoopLoadout_Own(SithInventoryItem* pItems, int bin, flex_t amount)
{
    pItems[bin].amount = amount;
    pItems[bin].state |= SITHINVENTORY_ITEM_AVAILABLE;
}

// Jedi Knight's episode says which powers open up after which mission.
static void jkCoopLoadout_OpenPowers(SithInventoryItem* pItems, const jkEpisodeLoad* pEpisode, const jkEpisodeEntry* pMission)
{
    int side = jkEpisode_GetSide(pEpisode, pMission->lineNum);
    for (int i = 0; i < pEpisode->numSeq; ++i)
    {
        const jkEpisodeEntry* pRow = &pEpisode->paEntries[i];
        int rowsSide = jkEpisode_GetSide(pEpisode, pRow->lineNum);
        if (pRow->type != 0 || pRow->lineNum >= pMission->lineNum || (rowsSide != JK_EPISODE_BOTH_SIDES && rowsSide != side))
            continue;
        if (pRow->lightpow >= SITHBIN_FP_START && pRow->lightpow <= SITHBIN_FP_END)
            pItems[pRow->lightpow].state |= SITHINVENTORY_ITEM_FOUND;
        if (pRow->darkpow >= SITHBIN_FP_START && pRow->darkpow <= SITHBIN_FP_END)
            pItems[pRow->darkpow].state |= SITHINVENTORY_ITEM_FOUND;
    }
}

static void jkCoopLoadout_Fill(SithInventoryItem* pItems, const jkCoopMission* pMission)
{
    const jkCoopMission* pFrom = pMission;
    while (!pFrom->bAnew)
        --pFrom;
    for (; pFrom <= pMission; ++pFrom)
    {
        for (size_t i = 0; i < sizeof(pFrom->aWeapons) && pFrom->aWeapons[i]; ++i)
        {
            const jkCoopArm* pArm = jkCoopLoadout_FindArm(pFrom->aWeapons[i]);
            jkCoopLoadout_Own(pItems, pFrom->aWeapons[i], 1.0);
            if (pArm)
                jkCoopLoadout_Own(pItems, pArm->ammo, pArm->stock);
        }
    }
    jkCoopLoadout_Own(pItems, SITHBIN_BACTATANK, 2.0);
    if (!Main_bMotsCompat)
        jkCoopLoadout_Own(pItems, SITHBIN_IRGOGGLES, 1.0); // they lie in the first mission

    pItems[SITHBIN_JEDI_RANK].amount = pMission->rank;
    pItems[SITHBIN_SPEND_STARS].amount = pMission->stars;
    if (Main_bMotsCompat)
    {
        const uint8_t* pSpent = jkCoopLoadout_IsMaras(pMission) ? s_aMarasStars : s_aKylesStars;
        for (size_t i = 0; i < sizeof(s_aKylesStars); ++i)
            pItems[SITHBIN_F_JUMP + i].amount = pSpent[i];
    }
}

// pName: the mission's, for the Force screen (NULL: without that). The game
// works on the slot of this game's player there, whose own things are put back.
static int jkCoopLoadout_Give(const jkEpisodeLoad* pEpisode, const jkEpisodeEntry* pRow, char16_t* pName)
{
    static SithInventoryItem aSlot[SITHBIN_NUMBINS];
    const jkCoopMission* pMission = jkCoopLoadout_FindMission(pRow->fileName);
    if (!pMission)
    {
        s_kept = KEPT_NOTHING;
        s_pGivenFor = NULL;
        return 1;
    }

    SithInventoryItem* pItems = jkPlayer_playerInfos[playerThingIdx].aItems;
    _memcpy(aSlot, pItems, sizeof(aSlot));
    _memset(pItems, 0, sizeof(aSlot));
    jkCoopLoadout_Fill(pItems, pMission);
    if (!Main_bMotsCompat)
        jkCoopLoadout_OpenPowers(pItems, pEpisode, pRow);

    // The party went on while this player picked their powers: they keep them,
    // and have the stars for the mission in between left to spend.
    if (s_pGivenFor && jkCoopLoadout_IsMaras(s_pGivenFor) == jkCoopLoadout_IsMaras(pMission))
    {
        flex_t left = jkCoopLoadout_CountStars(pItems);
        for (int i = SITHBIN_F_JUMP; i <= SITHBIN_FP_END; ++i)
            pItems[i].amount = s_aKept[i].amount;
        pItems[SITHBIN_SPEND_STARS].amount = 0.0;
        left -= jkCoopLoadout_CountStars(pItems);
        pItems[SITHBIN_SPEND_STARS].amount = left > 0.0 ? left : (flex_t)0.0;
    }
    jkPlayer_idkEndLevel(); // Mysteries of the Sith: the rank the stars make

    int bGo = 1;
    if (pName && !Main_bHeadless && pItems[SITHBIN_SPEND_STARS].amount > 0.0)
        bGo = jkGuiForce_ShowForMission(pName);
    else if (Main_bMotsCompat)
        jkPlayer_SyncForcePowers(jkPlayer_GetJediRank(), 0); // the powers the rank opens up; the screen does it too
    if (bGo)
    {
        if (jkEpisode_GetSide(pEpisode, pRow->lineNum) != JK_EPISODE_BOTH_SIDES)
            jkCoopLoadout_GiveSidesPower();
        _memcpy(s_aKept, pItems, sizeof(s_aKept));
        s_kept = KEPT_GIVEN;
        s_pGivenFor = pMission;
    }
    _memcpy(pItems, aSlot, sizeof(aSlot));
    return bGo;
}

int jkCoopLoadout_Choose(const jkEpisodeLoad* pEpisode, const jkEpisodeEntry* pRow, char16_t* pName)
{
    s_kept = KEPT_NOTHING;
    s_pGivenFor = NULL;
    return jkCoopLoadout_Give(pEpisode, pRow, pName);
}

// The stars of a mission come from its own scripts as it ends, and the powers it
// opens from jkMain_EndLevel, in the games that are in it then. Who was still
// loading, or at the Force screen, while the party finished it went without for
// the rest of the campaign: they have at least what who comes in now gets.
static void jkCoopLoadout_CatchUp(const jkEpisodeLoad* pEpisode, const jkEpisodeEntry* pRow)
{
    const jkCoopMission* pMission = jkCoopLoadout_FindMission(pRow->fileName);
    if (!pMission)
        return;
    if (!Main_bMotsCompat)
    {
        jkCoopLoadout_OpenPowers(s_aKept, pEpisode, pRow);
        if (s_aKept[SITHBIN_JEDI_RANK].amount < pMission->rank)
            s_aKept[SITHBIN_JEDI_RANK].amount = pMission->rank;
    }
    flex_t due = pMission->stars;
    if (Main_bMotsCompat)
    {
        const uint8_t* pSpent = jkCoopLoadout_IsMaras(pMission) ? s_aMarasStars : s_aKylesStars;
        for (size_t i = 0; i < sizeof(s_aKylesStars); ++i)
            due += pSpent[i];
    }
    flex_t have = jkCoopLoadout_CountStars(s_aKept);
    if (have < due)
        s_aKept[SITHBIN_SPEND_STARS].amount += due - have;
}

void jkCoopLoadout_Load(const jkEpisodeLoad* pEpisode, const jkEpisodeEntry* pRow)
{
    if (!jkCoop_IsActive() || jkCoop_IsWatching())
        return;
    if (s_kept != KEPT_MISSION)
    {
        jkCoopLoadout_Give(pEpisode, pRow, NULL);
        return;
    }
    // Stars can be spent until the last moment. But who opened a level that the
    // party had left already, and goes on into another (jkMain_FollowParty),
    // has nothing in their slot by now.
    if (s_bInSlot)
        jkCoopLoadout_Keep();
    s_bInSlot = 0;
    jkCoopLoadout_CatchUp(pEpisode, pRow);
}

void jkCoopLoadout_Bring(SithThing* pPlayer)
{
    if (!jkCoop_IsActive() || jkCoop_IsWatching() || s_kept == KEPT_NOTHING || !pPlayer || !pPlayer->actorParams.pPlayer)
        return;

    SithInventoryItem* pItems = pPlayer->actorParams.pPlayer->aItems;
    for (int i = 0; i < SITHBIN_NUMBINS; ++i)
    {
        // MotS chooses the character (and weapon hands) for each mission.
        if (jkCoop_IsSharedQuestBin(i) || jkCoopLoadout_IsBoost(i)
            || (Main_bMotsCompat && (i == SITHBIN_PLAYER_SEX || i == SITHBIN_MOTS_EWEB))
            || (sithInventory_g_aTypes[i].flags & SITHINVENTORY_TYPE_NOT_CARRIED_BETWEEN_LEVELS) != 0)
            continue;
        if (s_kept == KEPT_MISSION)
        {
            pItems[i] = s_aKept[i];
            // The next mission starts its own clock. Match ResetInventory.
            pItems[i].state &= ~SITHINVENTORY_ITEM_ACTIVATED;
            pItems[i].binWait = -1.0;
            continue;
        }
        // Whoever has nothing yet has the use of some things already.
        pItems[i].amount = s_aKept[i].amount;
        pItems[i].state |= s_aKept[i].state;
    }
}

// ---------------------------------------------------------------------------
// In the level

// NULL for who watches, and for things that aren't this game's own player.
static SithPlayer* jkCoopLoadout_GetOwn(const SithThing* pPlayer)
{
    if (!jkCoop_IsActive() || jkCoop_IsWatching() || !pPlayer || pPlayer != sithPlayer_g_pLocalPlayerThing)
        return NULL;
    return pPlayer->actorParams.pPlayer;
}

// The weapon this game's player holds, or is just taking in hand.
static int jkCoopLoadout_GetHeld(const SithPlayer* pOwn)
{
    return sithWeapon_8BD024 != -1 ? sithWeapon_8BD024 : pOwn->curWeaponID;
}

// Whoever dies at an E-Web lets go of it, which its script leaves to whatever
// weapon comes next: the player would come back as heavy as the gun, with its
// view and its limits. It puts them beside the gun, dead as they are.
static void jkCoopLoadout_LeaveGun(SithThing* pPlayer, SithPlayer* pOwn)
{
    SithInventoryType* pType = &sithInventory_g_aTypes[SITHBIN_MOTS_EWEB];
    SithCamera* pCamera = sithCamera_g_pCurCamera;
    if (pType->cog)
        sithCog_SendMessage(pType->cog, SITH_MESSAGE_DESELECTED, SENDERTYPE_SYSTEM, -1, SENDERTYPE_THING, pPlayer->idx, 0);
    if (pCamera && sithCamera_g_pCurCamera != pCamera)
        sithCamera_SetCurrentCamera(pCamera);
    pOwn->aItems[SITHBIN_MOTS_EWEB].amount = 0.0;
}

// Who joins lacks weapons that lie where the party has been already.
static void jkCoopLoadout_TakeHosts(SithThing* pPlayer, SithPlayer* pOwn)
{
    for (int i = 0; i < SITHBIN_NUMBINS; ++i)
    {
        if (!s_aHosts[i] || pOwn->aItems[i].amount > 0.0)
            continue;
        const jkCoopArm* pArm = jkCoopLoadout_FindArm(i);
        flex_t amount = 1.0;
        if (pArm && pArm->ammo == i)
        {
            // Whoever has been along all the time has used theirs up.
            if (s_kept == KEPT_MISSION)
                continue;
            amount = s_aHosts[i] < JK_COOP_FEW_CHARGES ? s_aHosts[i] : JK_COOP_FEW_CHARGES;
        }
        else if (pArm && pOwn->aItems[pArm->ammo].amount < pArm->found)
        {
            sithInventory_SetInventory(pPlayer, pArm->ammo, pArm->found);
        }
        sithInventory_SetInventory(pPlayer, i, amount);
        pOwn->aItems[i].state |= SITHINVENTORY_ITEM_AVAILABLE;
    }
}

void jkCoopLoadout_Tick(void)
{
    SithThing* pPlayer = sithPlayer_g_pLocalPlayerThing;
    SithPlayer* pOwn = jkCoopLoadout_GetOwn(pPlayer);
    if (!pOwn)
        return;

    int held = jkCoopLoadout_GetHeld(pOwn);
    int bAtGun = Main_bMotsCompat && held == SITHBIN_MOTS_EWEB;
    if (!(pPlayer->flags & (SITH_TF_DEAD | SITH_TF_DESTROYED | SITH_TF_DISABLED)))
    {
        s_bAlive = 1;
        if (!bAtGun)
            s_held = held;
    }
    else if (s_bAlive)
    {
        s_bAlive = 0;
        if (Main_bMotsCompat && (bAtGun || pOwn->curWeaponID == SITHBIN_MOTS_EWEB))
            jkCoopLoadout_LeaveGun(pPlayer, pOwn);
    }

    if (sithTime_g_msecGameTime < JK_COOP_ARMED_MS)
        return;
    if (sithNet_isServer && !s_bHosts)
    {
        s_bHosts = 1;
        jkCoopLoadout_SendWeapons(-1);
    }
    else if (!sithNet_isServer && s_bHosts)
    {
        s_bHosts = 0;
        jkCoopLoadout_TakeHosts(pPlayer, pOwn);
    }
}

void jkCoopLoadout_BeginNewPlayer(SithThing* pPlayer)
{
    const SithPlayer* pOwn = jkCoopLoadout_GetOwn(pPlayer);
    s_bComing = 0;
    if (!pOwn)
        return;

    _memcpy(s_aHad, pOwn->aItems, sizeof(s_aHad));
    // A mission's start scripts say what its players begin with in hand. After
    // that it's what they held when they died, not what they dropped it for.
    s_take = s_bWasIn ? s_held : jkCoopLoadout_GetHeld(pOwn);
    s_bComing = 1;
}

// As the game's own scripts arm a player who comes back, whatever the weapon's
// script was doing when they died.
static void jkCoopLoadout_TakeInHand(SithThing* pPlayer, SithPlayer* pOwn, int weapon)
{
    // What hums for as long as it's in hand, or on, would go on beside the new
    // one, and the moves of the last weapon leave no room for others.
    const int loop = SITHSOUNDFLAG_LOOP | SITHSOUNDFLAG_FOLLOWSTHING;
    for (int i = 0; i < SITH_MIXER_NUMPLAYINGSOUNDS; ++i)
    {
        sithPlayingSound* pPlaying = &sithSoundMixer_aPlayingSounds[i];
        if (!pPlaying->sound || pPlaying->thing != pPlayer || (pPlaying->flags & loop) != loop)
            continue;
        if (sithMessage_g_outputstream)
            sithDSSThing_StopSound(pPlaying, 0.0, -1, 255);
        sithSoundMixer_StopSound(pPlaying);
    }
    jkPlayer_SetPovModel(&playerThings[playerThingIdx], NULL);

    sithWeapon_8BD024 = -1;
    sithWeapon_SetFireWait(pPlayer, -1.0);
    sithWeapon_SetMountWait(pPlayer, 0.0);
    pOwn->curWeaponID = SITHBIN_NONE;
    if (weapon > SITHBIN_NONE && weapon < SITHBIN_NUMBINS && sithWeapon_SelectWeapon(pPlayer, weapon, 0))
        return;
    weapon = sithWeapon_AutoSelect(pPlayer, 1); // out of ammunition
    if (weapon > SITHBIN_NONE && sithWeapon_SelectWeapon(pPlayer, weapon, 0))
        return;
    weapon = Main_bMotsCompat ? SITHBIN_MOTS_FISTS : SITHBIN_FISTS;
    jkCoopLoadout_Own(pOwn->aItems, weapon, 1.0);
    sithWeapon_SelectWeapon(pPlayer, weapon, 0);
}

// A mission can disarm someone before a late entry (Mara in Stronghold).
// NEWPLAYER would otherwise put an invisible stock of 50 energy back.
// Never remove an armed player's allowance, or change a later respawn.
static int jkCoopLoadout_DisarmedEntry(void)
{
    if (!Main_bMotsCompat || s_bWasIn
        || s_aHad[SITHBIN_ENERGY].amount > 0.0
        || (s_aHad[SITHBIN_ENERGY].state & SITHINVENTORY_ITEM_AVAILABLE))
        return 0;
    for (size_t i = 0; i < sizeof(s_aMotsArms) / sizeof(s_aMotsArms[0]); ++i)
    {
        const jkCoopArm* pArm = &s_aMotsArms[i];
        if (pArm->ammo == SITHBIN_ENERGY && s_aHad[pArm->weapon].amount > 0.0)
            return 0;
    }
    return 1;
}

void jkCoopLoadout_EndNewPlayer(SithThing* pPlayer)
{
    SithPlayer* pOwn = jkCoopLoadout_GetOwn(pPlayer);
    if (!s_bComing || !pOwn)
        return;

    int bDisarmed = jkCoopLoadout_DisarmedEntry();
    s_bComing = 0;
    s_bWasIn = 1;
    for (int i = 0; i < SITHBIN_NUMBINS; ++i)
    {
        SithInventoryItem* pItem = &pOwn->aItems[i];
        if (jkCoopLoadout_IsBoost(i))
            continue;
        // At least what the game gives everyone who begins a mission.
        int bLeast = (i == SITHBIN_ENERGY && !bDisarmed) || i == SITHBIN_BATTERY
            || i == SITHBIN_FORCEMANA || i == SITHBIN_SHIELDS;
        if (!bLeast || pItem->amount < s_aHad[i].amount)
            pItem->amount = s_aHad[i].amount;
        // The scripts have switched off whatever was on.
        pItem->state = (s_aHad[i].state & ~SITHINVENTORY_ITEM_ACTIVATED) | (pItem->state & SITHINVENTORY_ITEM_ACTIVATED);
    }
    jkCoopLoadout_TakeInHand(pPlayer, pOwn, s_take);
}

// ---------------------------------------------------------------------------
// The host's weapons

void jkCoopLoadout_SendWeapons(int idTo)
{
    const SithPlayer* pOwn = jkCoopLoadout_GetOwn(sithPlayer_g_pLocalPlayerThing);
    // Before the host's own start scripts have armed it, it has the weapons that
    // some of them are about to take. Everyone hears of them afterwards.
    if (!pOwn || !sithNet_isServer || !s_bHosts || !(sithMessage_g_outputstream & 1))
        return;

    uint8_t num = 0;
    for (int i = 0; i < SITHBIN_NUMBINS; ++i)
        num += jkCoopLoadout_IsWeapon(i) && pOwn->aItems[i].amount > 0.0;

    NETMSG_START;
    NETMSG_PUSHU8(num);
    for (int i = 0; i < SITHBIN_NUMBINS; ++i)
    {
        flex_t amount = pOwn->aItems[i].amount;
        if (!jkCoopLoadout_IsWeapon(i) || !(amount > 0.0))
            continue;
        NETMSG_PUSHU8(i);
        NETMSG_PUSHU8(amount < 1.0 ? 1 : amount > 255.0 ? 255 : (int)amount);
    }
    NETMSG_END(DSS_COOP_WEAPONS);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
}

int jkCoopLoadout_ProcessWeapons(SithMessage* pMsg)
{
    NETMSG_IN_START(pMsg);
    if (sithNet_isServer || NETMSG_IN_LEFT(pMsg) < 1)
        return 0;
    int num = NETMSG_POPU8();
    if (NETMSG_IN_LEFT(pMsg) < num * 2)
        return 0;

    _memset(s_aHosts, 0, sizeof(s_aHosts));
    for (int i = 0; i < num; ++i)
    {
        uint8_t bin = NETMSG_POPU8();
        uint8_t amount = NETMSG_POPU8();
        if (bin < SITHBIN_NUMBINS && jkCoopLoadout_IsWeapon(bin))
            s_aHosts[bin] = amount;
    }
    s_bHosts = 1; // jkCoopLoadout_Tick takes them, once this player is armed
    return 1;
}
