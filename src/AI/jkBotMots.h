/* Copyright (c) 2026 Coda Lilitari. SPDX-License-Identifier: MIT
 *
 * Mysteries of the Sith (Main_bMotsCompat) support for the ordinary-client bot.
 *
 * Part 1 is pure and engine-free: retail JKMRES.GOO tables (misc/models.dat,
 * misc/per/{jedi,bounty,scout,soldier}.per, items.dat weapon bins 121..140 &
 * ammo bins 90..92), dual-slot weapon key arithmetic, canonical 1..10 slot
 * projection for zero-shot MLP policies, mode/personality parsing, KTFY phase
 * rules, and the neutral Force star planner. Unit tests can compile Part 1
 * standalone with -DJKBOTMOTS_PURE.
 *
 * Part 2 applies a planned MotS character and validated models.dat skin/sound
 * to the ordinary saved-MPC path (jkGUIMultiplayer.c and Main.c).
 */
#ifndef _JKBOTMOTS_H
#define _JKBOTMOTS_H

#define JKBOT_MOTS_ACTIVE 1

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------- */
/* Part 1: pure retail tables & predicates                                   */
/* ------------------------------------------------------------------------- */

enum {
    JKBM_NONE=120, JKBM_FISTS=121, JKBM_BRYAR=122, JKBM_STRIFLE=123, JKBM_THERMAL=124,
    JKBM_PARA_EWEB=125, JKBM_REPEATER=126, JKBM_RAIL=127, JKBM_SEQCHARGE=128,
    JKBM_CONC=129, JKBM_EWEB=130, JKBM_SABER=131, JKBM_BLASTECH=132, JKBM_SCOPE=133,
    JKBM_FLASH=134, JKBM_CROSSBOW=135, JKBM_PARA_REPEATER=136, JKBM_SEEKER=137,
    JKBM_MANSEQ=138, JKBM_PARA_CONC=139, JKBM_CARBONITE=140,
    JKBM_ENERGY=11, JKBM_POWER=12, JKBM_BATTERY=13, JKBM_FORCEMANA=14, JKBM_RAILCHARGES=15,
    JKBM_CARBPELLETS=90, JKBM_SEEKRAILS=91, JKBM_EWEBROUNDS=92,
    JKBM_BACTA=40, JKBM_GOGGLES=41, JKBM_SHIELDS=60, JKBM_SUPERSHIELD=62,
    JKBM_POWERBOOST=63, JKBM_SURGE=64, JKBM_LIGHTSURGE=65,
    JKBM_STAT_YSALAMIRI=68, JKBM_YSALAMIRI=81, JKBM_DRAWINGSABER=89
};

enum {
    JKBM_F_DEFENSE=19, JKBM_F_RANK=20, JKBM_F_JUMP=21, JKBM_F_SPEED=22, JKBM_F_SEEING=23,
    JKBM_F_PULL=24, JKBM_F_HEALING=25, JKBM_F_PERSUASION=26, JKBM_F_BLINDING=27,
    JKBM_F_ABSORB=28, JKBM_F_PROTECTION=29, JKBM_F_GRIP=31, JKBM_F_DESTRUCTION=33,
    JKBM_F_DEADLYSIGHT=34, JKBM_F_FARSIGHT=35, JKBM_F_PROJECT=36, JKBM_F_SABERTHROW=37,
    JKBM_F_PUSH=38, JKBM_F_CHAINLIGHT=39
};

enum { JKBM_PERS_AUTO=0, JKBM_PERS_JEDI=1, JKBM_PERS_BOUNTY=2, JKBM_PERS_SCOUT=3, JKBM_PERS_SOLDIER=4 };

enum {
    JKBM_MODE_FF_GUNS=0, JKBM_MODE_FF_SABERS=1, JKBM_MODE_NF_GUNS=2, JKBM_MODE_NF_SABERS=3,
    JKBM_MODE_PERSONALITIES=4, JKBM_MODE_KTFY=5, JKBM_MODE_CTF=6, JKBM_MODE_NF_CTF=7
};

/* Wire MultiModeFlags bits (types_enums.h MULTIMODEFLAG_1000/2000/TEAMS). */
enum {
    JKBM_FLAG_TEAMS=0x1, JKBM_FLAG_RANKED_JEDI=0x1000, JKBM_FLAG_SABERS=0x2000,
    JKBM_EPISODE_KTFY=0x8, JKBM_EPISODE_SABER=0x10
};

/* Hold-to-target powers and their release window (force_*.cog SetPulse(0.33)). */
#define JKBM_HOLD_MIN 0.38f
#define JKBM_HOLD_MAX 0.44f
/* jkCreateBubble(ysalamiri, 1.0, 1) plus a small network/jitter margin. */
#define JKBM_BUBBLE_RADIUS 1.02f
/* kfy_main.cog SetTimerEx(30, ...) start lockout and the bot's convergence lead. */
#define JKBM_KTFY_UNLOCK 30.0f
#define JKBM_KTFY_CONVERGE 27.5f
/* Secondary-slot weapon key re-tap interval (sithWeapon_HandleWeaponKeys). */
#define JKBM_RETAP_DELAY 0.30f

static inline int jkBotMots_NameEq(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b && tolower((unsigned char)*a)==tolower((unsigned char)*b)) { a++; b++; }
    return !*a && !*b;
}

static inline uint32_t jkBotMots_Hash(const char *s)
{
    uint32_t h=2166136261u;
    for (; s && *s; s++) h=(h^(uint32_t)tolower((unsigned char)*s))*16777619u;
    return h;
}

static inline int jkBotMots_IsWeaponBin(int bin) { return bin>=JKBM_FISTS && bin<=JKBM_CARBONITE; }
static inline int jkBotMots_IsStubBin(int bin)
{ return bin==JKBM_PARA_EWEB || bin==JKBM_PARA_REPEATER || bin==JKBM_PARA_CONC; }

/* Dual-game weapon category predicates (valid for both JK1 1..10 and MotS 121..140). */
static inline int Bot_IsFistsWeapon(int w) { return w==1 || w==JKBM_FISTS; }
static inline int Bot_IsSaberWeapon(int w) { return w==10 || w==JKBM_SABER; }
static inline int Bot_IsMeleeWeapon(int w) { return Bot_IsFistsWeapon(w) || Bot_IsSaberWeapon(w); }
static inline int Bot_IsPistolWeapon(int w) { return w==2 || w==JKBM_BRYAR || w==JKBM_BLASTECH; }
static inline int Bot_IsRifleWeapon(int w) { return w==3 || w==JKBM_STRIFLE || w==JKBM_SCOPE; }
static inline int Bot_IsCrossbowWeapon(int w) { return w==5 || w==JKBM_CROSSBOW; }
static inline int Bot_IsRepeaterWeapon(int w) { return w==6 || w==JKBM_REPEATER; }
static inline int Bot_IsRailWeapon(int w) { return w==7 || w==JKBM_RAIL || w==JKBM_SEEKER; }
static inline int Bot_IsConcussionWeapon(int w) { return w==9 || w==JKBM_CONC; }
static inline int Bot_IsExplosiveWeapon(int w) { return Bot_IsConcussionWeapon(w) || Bot_IsRailWeapon(w); }
static inline int Bot_IsOrdnanceWeapon(int w)
{
    return w==4 || w==8 || w==JKBM_THERMAL || w==JKBM_FLASH || w==JKBM_SEQCHARGE || w==JKBM_MANSEQ;
}
static inline int Bot_IsValidCombatWeapon(int w, int mots)
{
    if (!mots) return w>=1 && w<=10;
    return jkBotMots_IsWeaponBin(w) && !jkBotMots_IsStubBin(w);
}

/* Zero-shot projection of MotS weapons onto the JK1 slots 1..10 seen by the
   trained integer MLP policies (RED_TACTICS_V3 / RED_NEURAL_V1). Values outside
   120..140 are returned unchanged (identity for JK1). */
static inline int Bot_CanonicalWeaponSlot(int bin)
{
    switch (bin) {
        case JKBM_NONE: return 0;
        case JKBM_FISTS: return 1;
        case JKBM_BRYAR: case JKBM_BLASTECH: return 2;
        case JKBM_STRIFLE: case JKBM_SCOPE: return 3;
        case JKBM_THERMAL: case JKBM_FLASH: return 4;
        case JKBM_PARA_EWEB: case JKBM_CROSSBOW: return 5;
        case JKBM_REPEATER: case JKBM_EWEB: case JKBM_PARA_REPEATER: return 6;
        case JKBM_RAIL: case JKBM_SEEKER: return 7;
        case JKBM_SEQCHARGE: case JKBM_MANSEQ: return 8;
        case JKBM_CONC: case JKBM_CARBONITE: case JKBM_PARA_CONC: return 9;
        case JKBM_SABER: return 10;
        default: return bin;
    }
}

/* Weapons sharing a number key: ordinal n and n+10 (sithWeapon_HandleWeaponKeys).
   121<->131, 122<->132, 123<->133, 124<->134, 127<->137, 128<->138, 130<->140. */
static inline int jkBotMots_SiblingBin(int bin)
{
    if (!jkBotMots_IsWeaponBin(bin)) return 0;
    int sib=(bin<=JKBM_EWEB) ? (bin+10) : (bin-10);
    return jkBotMots_IsStubBin(sib) ? 0 : sib;
}

/* sithInventory_SelectWeaponPrior() ordinal 1..20 -> offset 0..9 from INPUT_FUNC_SELECT1
   ((ord % 10) ? (ord % 10) - 1 : 9 [SELECT0]). -1 if invalid. */
static inline int jkBotMots_SelectKeyOffset(int ord)
{
    if (ord<1 || ord>20) return -1;
    return (ord%10) ? (ord%10)-1 : 9;
}

/* Remote weapon identification from synchronized external mesh (jkSetWeaponMesh,
   retail weap_*_m.cog). Note: E-Web hides the player and attaches to eweb.3do. */
static inline int Bot_MotsWeaponFromModel(const char *name)
{
    static const struct { const char *mesh; int bin; } rows[]={
        {"fistg.3do",JKBM_FISTS},{"bryg.3do",JKBM_BRYAR},{"blsg.3do",JKBM_BLASTECH},
        {"strg.3do",JKBM_STRIFLE},{"sscg.3do",JKBM_SCOPE},{"detg.3do",JKBM_THERMAL},
        {"flsg.3do",JKBM_FLASH},{"bowg.3do",JKBM_CROSSBOW},{"rptg.3do",JKBM_REPEATER},
        {"rldg.3do",JKBM_RAIL},{"skrg.3do",JKBM_SEEKER},{"seqg.3do",JKBM_SEQCHARGE},
        {"cong.3do",JKBM_CONC},{"sabg.3do",JKBM_SABER},{"cbng.3do",JKBM_CARBONITE}
    };
    if (!name) return -1;
    for (unsigned i=0;i<sizeof(rows)/sizeof(rows[0]);i++)
        if (jkBotMots_NameEq(name,rows[i].mesh)) return rows[i].bin;
    return -1;
}

/* Ammunition bin and minimum ammo needed to fire each MotS weapon. */
static inline int jkBotMots_AmmoBin(int bin)
{
    switch (bin) {
        case JKBM_BRYAR: case JKBM_BLASTECH: case JKBM_STRIFLE: case JKBM_SCOPE: return JKBM_ENERGY;
        case JKBM_CROSSBOW: case JKBM_REPEATER: case JKBM_CONC: return JKBM_POWER;
        case JKBM_RAIL: return JKBM_RAILCHARGES;
        case JKBM_SEEKER: return JKBM_SEEKRAILS;
        case JKBM_CARBONITE: return JKBM_CARBPELLETS;
        case JKBM_EWEB: return JKBM_EWEBROUNDS;
        case JKBM_THERMAL: case JKBM_FLASH: case JKBM_SEQCHARGE: return bin;
        case JKBM_MANSEQ: return JKBM_SEQCHARGE;
        default: return 0;
    }
}

static inline int jkBotMots_MinAmmo(int bin)
{
    switch (bin) {
        case JKBM_STRIFLE: case JKBM_CROSSBOW: return 2;
        case JKBM_SCOPE: return 4;
        case JKBM_CONC: return 8;
        case JKBM_FISTS: case JKBM_SABER: return 0;
        default: return 1;
    }
}

/* Pickup classification kinds matching BOT_ITEM_* in jkBotNavigation.inc. */
enum {
    JKBM_PK_UNKNOWN=0, JKBM_PK_WEAPON=1, JKBM_PK_AMMO=2, JKBM_PK_BACTA=3, JKBM_PK_HEALTH=4,
    JKBM_PK_SHIELD=5, JKBM_PK_MANA=6, JKBM_PK_DAMAGE=7, JKBM_PK_LIGHT=8, JKBM_PK_DARK=9,
    JKBM_PK_REVIVE=10, JKBM_PK_PACK=11, JKBM_PK_KEY=12, JKBM_PK_SUPERSHIELD=13,
    JKBM_PK_FLAG=14, JKBM_PK_TOOL=15
};

typedef struct jkBotMotsPickup { int kind, bin, ammo; float cap; } jkBotMotsPickup;

/* Exact retail JKMRES.GOO / JKM_MP.GOO / JKM_KFY.GOO pickup table (#286).
   Note: bryarpistol/blastechpistol/greedopistol all grant 132 (BlasTech DL-44);
   darkside/lightside (mana1.3do) grant neutral Force Surge (bin 64, JKBM_PK_DARK);
   ctf_redflag (ys.3do) is the KTFY Ysalamiri (bin 81). */
static inline jkBotMotsPickup Bot_MotsClassifyPickup(const char *name)
{
    static const struct { const char *name, *model; jkBotMotsPickup pickup; } rows[]={
        {"blastechpistol","blsp.3do",{JKBM_PK_WEAPON,JKBM_BLASTECH,JKBM_ENERGY,500.0f}},
        {"bryarpistol","bryp.3do",{JKBM_PK_WEAPON,JKBM_BLASTECH,JKBM_ENERGY,500.0f}},
        {"greedopistol","ggun.3do",{JKBM_PK_WEAPON,JKBM_BLASTECH,JKBM_ENERGY,500.0f}},
        {"strifle","strp.3do",{JKBM_PK_WEAPON,JKBM_STRIFLE,JKBM_ENERGY,500.0f}},
        {"stbp","stpack.3do",{JKBM_PK_WEAPON,JKBM_STRIFLE,JKBM_ENERGY,500.0f}},
        {"scope","scpe.3do",{JKBM_PK_WEAPON,JKBM_SCOPE,JKBM_ENERGY,500.0f}},
        {"npscope","scpe.3do",{JKBM_PK_WEAPON,JKBM_SCOPE,JKBM_ENERGY,500.0f}},
        {"crossbow","bowp.3do",{JKBM_PK_WEAPON,JKBM_CROSSBOW,JKBM_POWER,500.0f}},
        {"repeatergun","rptp.3do",{JKBM_PK_WEAPON,JKBM_REPEATER,JKBM_POWER,500.0f}},
        {"railgun","rldp.3do",{JKBM_PK_WEAPON,JKBM_RAIL,JKBM_RAILCHARGES,30.0f}},
        {"railseek","skrp.3do",{JKBM_PK_WEAPON,JKBM_SEEKER,JKBM_SEEKRAILS,30.0f}},
        {"concrifle","conp.3do",{JKBM_PK_WEAPON,JKBM_CONC,JKBM_POWER,500.0f}},
        {"npconcrifle","conp.3do",{JKBM_PK_WEAPON,JKBM_CONC,JKBM_POWER,500.0f}},
        {"carbgun","cbnp.3do",{JKBM_PK_WEAPON,JKBM_CARBONITE,JKBM_CARBPELLETS,20.0f}},
        {"lightsaber","sabp.3do",{JKBM_PK_WEAPON,JKBM_SABER,0,1.0f}},
        {"detonator","detp.3do",{JKBM_PK_AMMO,JKBM_THERMAL,0,30.0f}},
        {"singledetonator","detp_1.3do",{JKBM_PK_AMMO,JKBM_THERMAL,0,30.0f}},
        {"flash_bombs","flsp.3do",{JKBM_PK_AMMO,JKBM_FLASH,0,30.0f}},
        {"singleflashbomb","flsp_1.3do",{JKBM_PK_AMMO,JKBM_FLASH,0,30.0f}},
        {"seqcharge","seqp.3do",{JKBM_PK_AMMO,JKBM_SEQCHARGE,0,30.0f}},
        {"singleseqcharge","seqp_1.3do",{JKBM_PK_AMMO,JKBM_SEQCHARGE,0,30.0f}},
        {"energycell","ecel.3do",{JKBM_PK_AMMO,JKBM_ENERGY,0,500.0f}},
        {"powercell","pcel.3do",{JKBM_PK_AMMO,JKBM_POWER,0,500.0f}},
        {"railcharges","rcrg.3do",{JKBM_PK_AMMO,JKBM_RAILCHARGES,0,30.0f}},
        {"srailcharges","scrg.3do",{JKBM_PK_AMMO,JKBM_SEEKRAILS,0,30.0f}},
        {"fivepellets","cbnpk5.3do",{JKBM_PK_AMMO,JKBM_CARBPELLETS,0,20.0f}},
        {"onepellet","cbnpk1.3do",{JKBM_PK_AMMO,JKBM_CARBPELLETS,0,20.0f}},
        {"ewebammo","epack.3do",{JKBM_PK_AMMO,JKBM_EWEBROUNDS,0,800.0f}},
        {"battery","battery.3do",{JKBM_PK_AMMO,JKBM_BATTERY,0,200.0f}},
        {"bactatank","bact.3do",{JKBM_PK_BACTA,JKBM_BACTA,0,5.0f}},
        {"healthpack","hepk.3do",{JKBM_PK_HEALTH,0,0,100.0f}},
        {"shieldrecharge","shld.3do",{JKBM_PK_SHIELD,JKBM_SHIELDS,0,200.0f}},
        {"fullshield","vest.3do",{JKBM_PK_SHIELD,JKBM_SHIELDS,1,200.0f}},
        {"supershield","vestl.3do",{JKBM_PK_SUPERSHIELD,JKBM_SUPERSHIELD,0,1.0f}},
        {"manaboost","dark.3do",{JKBM_PK_MANA,JKBM_FORCEMANA,0,400.0f}},
        {"powerboost","boost.3do",{JKBM_PK_DAMAGE,JKBM_POWERBOOST,0,2.0f}},
        {"darkside","mana1.3do",{JKBM_PK_DARK,JKBM_SURGE,0,1.0f}},
        {"lightside","lite.3do",{JKBM_PK_DARK,JKBM_SURGE,0,1.0f}},
        {"revivepack","packrev.3do",{JKBM_PK_REVIVE,66,0,1.0f}},
        {"+backpack","bpck.3do",{JKBM_PK_PACK,0,0,1.0f}},
        {"ctf_redflag","ys.3do",{JKBM_PK_FLAG,JKBM_YSALAMIRI,0,1.0f}},
        {"br_ctf_redflag","br_flgr.3do",{JKBM_PK_FLAG,81,0,1.0f}},
        {"br_ctf_goldflag","br_flgy.3do",{JKBM_PK_FLAG,82,0,1.0f}},
        {"ctf_goldflag","flgy.3do",{JKBM_PK_FLAG,82,0,1.0f}},
        {"br_ctf_redkey","br_r-key.3do",{JKBM_PK_KEY,83,0,1.0f}},
        {"br_ctf_goldkey","br_y-key.3do",{JKBM_PK_KEY,84,0,1.0f}},
        {"ctf_redkey","r-key.3do",{JKBM_PK_KEY,83,0,1.0f}},
        {"ctf_goldkey","y-key.3do",{JKBM_PK_KEY,84,0,1.0f}},
        {"goggles","gogl.3do",{JKBM_PK_TOOL,JKBM_GOGGLES,0,1.0f}}
    };
    for (unsigned i=0;name && i<sizeof(rows)/sizeof(rows[0]);i++)
        if (jkBotMots_NameEq(name,rows[i].name) || jkBotMots_NameEq(name,rows[i].model)) return rows[i].pickup;
    return (jkBotMotsPickup){JKBM_PK_UNKNOWN,0,0,0.0f};
}

/* JK_BOT_PERSONALITY / Module.jkBotConfig.personality. -1 rejects invalid strings. */
static inline int jkBotMots_ParsePersonality(const char *s)
{
    if (!s || !*s || jkBotMots_NameEq(s,"auto") || !strcmp(s,"0")) return JKBM_PERS_AUTO;
    if (jkBotMots_NameEq(s,"jedi") || !strcmp(s,"1")) return JKBM_PERS_JEDI;
    if (jkBotMots_NameEq(s,"bounty") || jkBotMots_NameEq(s,"bounty_hunter") ||
        jkBotMots_NameEq(s,"bounty-hunter") || jkBotMots_NameEq(s,"bh") || !strcmp(s,"2")) return JKBM_PERS_BOUNTY;
    if (jkBotMots_NameEq(s,"scout") || !strcmp(s,"3")) return JKBM_PERS_SCOUT;
    if (jkBotMots_NameEq(s,"soldier") || !strcmp(s,"4")) return JKBM_PERS_SOLDIER;
    return -1;
}

/* Web/headless mode strings. rank is host maxRank, sabers the behaviour flag. */
static inline int jkBotMots_ParseMode(const char *mode, int mots, int *rank, int *sabers)
{
    int r=0, s=0, id=-1;
    if (!mode || !strcmp(mode,"ff-guns")) { id=JKBM_MODE_FF_GUNS; r=8; }
    else if (!strcmp(mode,"ff-sabers")) { id=JKBM_MODE_FF_SABERS; r=8; s=1; }
    else if (!strcmp(mode,"nf-guns")) id=JKBM_MODE_NF_GUNS;
    else if (!strcmp(mode,"nf-sabers")) { id=JKBM_MODE_NF_SABERS; s=1; }
    else if (mots && !strcmp(mode,"personalities")) { id=JKBM_MODE_PERSONALITIES; r=7; }
    else if (mots && !strcmp(mode,"ktfy")) { id=JKBM_MODE_KTFY; r=8; }
    else if (!mots && !strcmp(mode,"ctf")) { id=JKBM_MODE_CTF; r=8; }
    else if (!mots && !strcmp(mode,"nf-ctf")) { id=JKBM_MODE_NF_CTF; r=0; }
    if (id>=0) { if (rank) *rank=r; if (sabers) *sabers=s; }
    return id;
}

/* Vertical floor-chute CTF team-join entrance predicates:
   When a CTF map places mark_red / mark_gold below the start-room floor as a
   vertical drop shaft (with solid walls and a top ceiling adjoin whose inward
   normal points downward into mark: nz < -0.7, horizontal < 0.3), identify the
   top ceiling portal while still rejecting horizontal portals (>= 0.3, handled
   by the primary doorway pass) and shaft bottoms (nz > 0). */
static inline int jkBotMots_IsFloorChuteCeiling(float nx, float ny, float nz)
{
    float nh=sqrtf(nx*nx+ny*ny);
    return isfinite(nh) && isfinite(nz) && nh<0.3f && nz<-0.7f;
}

static inline int jkBotMots_ChuteDropPoint(float rimX, float rimY, float chuteX, float chuteY,
                                           float standZ, float stepIn,
                                           float *outX, float *outY, float *outZ)
{
    float dx=chuteX-rimX, dy=chuteY-rimY;
    float dh=sqrtf(dx*dx+dy*dy);
    if (!isfinite(dh) || dh<0.05f || stepIn<=0.0f) return 0;
    float advance=stepIn<dh ? stepIn : dh;
    if (outX) *outX=rimX+dx/dh*advance;
    if (outY) *outY=rimY+dy/dh*advance;
    if (outZ) *outZ=standZ;
    return 1;
}

/* Host MultiModeFlags additions for a MotS room:
   - Set MULTIMODEFLAG_1000 (0x1000, Ranked Jedi) EXCEPT when mode == "personalities"
     OR (mode == "ktfy" and explicit non-auto personality was requested).
   - Set MULTIMODEFLAG_2000 (0x2000) on "ff-sabers"/"nf-sabers" or JKM_EPISODE_SABER (0x10). */
static inline int jkBotMots_HostModeFlags(int mode, int explicitPersonality, int episodeType)
{
    int flags=0;
    if (!(mode==JKBM_MODE_PERSONALITIES || (mode==JKBM_MODE_KTFY && explicitPersonality>0)))
        flags|=JKBM_FLAG_RANKED_JEDI;
    if (mode==JKBM_MODE_FF_SABERS || mode==JKBM_MODE_NF_SABERS || (episodeType&JKBM_EPISODE_SABER))
        flags|=JKBM_FLAG_SABERS|JKBM_FLAG_RANKED_JEDI;
    return flags;
}

static inline int jkBotMots_EffectivePersonality(int multiModeFlags, int requested, uint32_t seed)
{
    if (multiModeFlags&JKBM_FLAG_RANKED_JEDI) return JKBM_PERS_JEDI;
    if (requested>=JKBM_PERS_JEDI && requested<=JKBM_PERS_SOLDIER) return requested;
    return JKBM_PERS_JEDI+(int)(seed%4u);
}

static inline int jkBotMots_EffectiveRank(int multiModeFlags, int hostRank)
{
    if (!(multiModeFlags&JKBM_FLAG_RANKED_JEDI)) return 7;
    return hostRank<0 ? 0 : hostRank>8 ? 8 : hostRank;
}

/* JKMRES.GOO misc/models.dat (numModels 55): model, soundclass and class. */
typedef struct jkBotMotsModel { const char *model, *sound, *label; int cls; } jkBotMotsModel;

static inline const jkBotMotsModel *jkBotMots_Models(int *count)
{
    static const jkBotMotsModel models[]={
        {"ky.3do","ky.snd","Katarn",1},{"kyE6.3do","ky.snd","DarkKyle",1},
        {"kyJ1.3do","kyJerec.snd","DarkRahn",1},{"kyA9.3do","mj.snd","Sariss",1},
        {"kyA18.3do","kyYun.snd","Yun",1},{"kyA19.3do","kyJerec.snd","Jerec",1},
        {"kyMJ.3do","mj.snd","Mara Jade",1},{"kydm.3do","mj.snd","Dark Mara",1},
        {"kyluke.3do","ky.snd","Luke Skywalker",1},{"kydarth.3do","kydarth.snd","Darth Vader",1},
        {"kyC5.3do","ky.snd","Red1Eye",2},{"kyH4.3do","kyBobaFett.snd","BobaFett",2},
        {"kyI14.3do","kybossk.snd","Bossk",2},{"kyA16.3do","ky3po.snd","C3PO",2},
        {"kyA17.3do","kygreedo.snd","Greedo",2},{"kywq.3do","ky.snd","Weequay",2},
        {"kyp2.3do","ky.snd","Pirate Raider 2",2},{"kyab.3do","ky.snd","Abron Mar",2},
        {"kyB3.3do","ky.snd","Cyborg",3},{"kyF2.3do","ky.snd","Silver",3},
        {"kyA10.3do","mj.snd","JanOrs",3},{"kyA15.3do","kytusken.snd","Tusken",3},
        {"kyPR.3do","ky.snd","Pirate",3},{"KYkb.3do","ky.snd","Kaerrobanii",3},
        {"kyst.3do","kyst.snd","Scout Trooper",3},{"kytp.3do","kyst.snd","TIE Pilot",3},
        {"kyap.3do","kyst.snd","AT-AT Pilot",3},
        {"kyG7.3do","kyipcom.snd","Admiral",4},{"kyK7.3do","ky.snd","Angry",4},
        {"kyL8.3do","ky.snd","Scarface",4},{"kyA11.3do","kyipcom.snd","Commando",4},
        {"kyA12.3do","kyipcom.snd","Officer",4},{"kyM13.3do","kyipcom.snd","Trooper",4},
        {"kyrc.3do","ky.snd","Rebel Soldier",4},{"kyro.3do","ky.snd","Rebel Officer",4},
        {"kyrm.3do","ky.snd","Rebel Commander",4},
        {"kyT0.3do","ky.snd","Green Kyle",0},{"kyU0.3do","ky.snd","Yellow Kyle",0},
        {"kyV0.3do","ky.snd","Blue Kyle",0},{"kyW0.3do","ky.snd","Purple Kyle",0},
        {"kyX0.3do","ky.snd","Red Kyle",0},{"kyY0.3do","ky.snd","Orange Kyle",0},
        {"kyD0.3do","ky.snd","Trainer Kyle",0},{"kyh4r.3do","ky.snd","Red Mandalore",0},
        {"kyh4g.3do","ky.snd","Green Mandalore",0},{"kyh4b.3do","ky.snd","Blue Mandalore",0},
        {"kyh4y.3do","ky.snd","Gold Mandalore",0},{"kyprr.3do","ky.snd","Red Pirate Raider",0},
        {"kyprg.3do","ky.snd","Green Pirate Raider",0},{"kyprb.3do","ky.snd","Blue Pirate Raider",0},
        {"kypry.3do","ky.snd","Gold Pirate Raider",0},{"kym13r.3do","ky.snd","Red Stormtrooper",0},
        {"kym13g.3do","ky.snd","Green Stormtrooper",0},{"kym13b.3do","ky.snd","Blue Stormtrooper",0},
        {"kym13y.3do","ky.snd","Gold Stormtrooper",0}
    };
    if (count) *count=(int)(sizeof(models)/sizeof(models[0]));
    return models;
}

static inline int jkBotMots_ModelIndex(const char *model)
{
    int n; const jkBotMotsModel *m=jkBotMots_Models(&n);
    for (int i=0;i<n;i++) if (jkBotMots_NameEq(model,m[i].model)) return i;
    return -1;
}

static inline int jkBotMots_SoundKnown(const char *sound)
{
    int n; const jkBotMotsModel *m=jkBotMots_Models(&n);
    for (int i=0;sound && i<n;i++) if (jkBotMots_NameEq(sound,m[i].sound)) return 1;
    return 0;
}

static inline int jkBotMots_ResolveSkin(const char *model, const char *sound, int personality,
                                        int teams, int team, const char **outModel, const char **outSound)
{
    int n; const jkBotMotsModel *m=jkBotMots_Models(&n);
    int want=teams ? 0 : (personality>=JKBM_PERS_JEDI && personality<=JKBM_PERS_SOLDIER ? personality : JKBM_PERS_JEDI);
    int idx=jkBotMots_ModelIndex(model);
    if (idx>=0 && m[idx].cls==want) {
        *outModel=m[idx].model;
        *outSound=jkBotMots_SoundKnown(sound) ? sound : m[idx].sound;
        return !jkBotMots_SoundKnown(sound);
    }
    int pick=-1;
    if (teams) {
        static const int byTeam[5]={-1,40,37,38,36};
        if (team>=1 && team<=4) pick=byTeam[team];
    }
    if (pick<0) {
        int candidates[64], c=0;
        for (int i=0;i<n && c<64;i++) if (m[i].cls==want) candidates[c++]=i;
        pick=c ? candidates[jkBotMots_Hash(model)%(uint32_t)c] : 0;
    }
    *outModel=m[pick].model;
    *outSound=m[pick].sound;
    return 1;
}

/* Neutral Force categories (jkPlayer_aMotsFpBins) and per-rank power counts. */
static inline int jkBotMots_Category(int bin)
{
    switch (bin) {
        case JKBM_F_JUMP: case JKBM_F_PROJECT: case JKBM_F_SEEING: case JKBM_F_SPEED: case JKBM_F_PUSH: return 0;
        case JKBM_F_PULL: case JKBM_F_SABERTHROW: case JKBM_F_GRIP: case JKBM_F_FARSIGHT: return 1;
        case JKBM_F_PERSUASION: case JKBM_F_HEALING: case JKBM_F_BLINDING: case JKBM_F_CHAINLIGHT: return 2;
        case JKBM_F_ABSORB: case JKBM_F_DESTRUCTION: case JKBM_F_DEADLYSIGHT: case JKBM_F_PROTECTION: return 3;
        default: return -1;
    }
}

static inline int jkBotMots_CategoryCount(int rank, int category)
{
    static const unsigned char counts[9][4]={
        {0,0,0,0},{2,0,0,0},{2,1,0,0},{3,1,0,0},{4,1,0,0},{4,2,1,0},{4,2,2,0},{4,2,2,1},{4,2,2,2}};
    if (rank<0 || rank>8 || category<0 || category>3) return 0;
    return counts[rank][category];
}

static inline int jkBotMots_TopCategory(int defense)
{
    static const signed char top[5]={3,2,1,0,-1};
    return defense<0 ? 3 : defense>4 ? -1 : top[defense];
}

enum {
    JKBM_ARCH_STRIKER=0, JKBM_ARCH_BULWARK=1, JKBM_ARCH_CONTROLLER=2, JKBM_ARCH_TANK=3,
    JKBM_ARCH_DUELIST=4, JKBM_ARCH_PERSONALITY_JEDI=5, JKBM_ARCH_CLASS=6,
    /* Competitive MSN Gaming Zone / clan meta aliases (keep 0..6 enum values stable). */
    JKBM_ARCH_JUGGERNAUT=JKBM_ARCH_STRIKER,
    JKBM_ARCH_BRUISER=JKBM_ARCH_CONTROLLER,
    JKBM_ARCH_WARLOCK=JKBM_ARCH_TANK
};

typedef struct jkBotMotsLoadout {
    int personality, rank, archetype, defense, budget, spent, unspent;
    int stars[40];
} jkBotMotsLoadout;

static inline const char *jkBotMots_ArchetypeName(int archetype)
{
    static const char *names[]={"juggernaut","bulwark","bruiser","warlock","duelist","personality-jedi","class"};
    return archetype>=0 && archetype<=JKBM_ARCH_CLASS ? names[archetype] : "none";
}

static inline int jkBotMots_PlanStars(int personality, int rank, int sabersOnly, uint32_t seed,
                                      int rankedJedi, jkBotMotsLoadout *out)
{
    if (!out || rank<0 || rank>8 || personality<JKBM_PERS_JEDI || personality>JKBM_PERS_SOLDIER) return 0;
    memset(out,0,sizeof(*out));
    out->personality=personality; out->rank=rank;
    if (personality!=JKBM_PERS_JEDI) {
        out->archetype=JKBM_ARCH_CLASS;
        if (personality==JKBM_PERS_BOUNTY) { out->defense=3; out->stars[JKBM_F_PUSH]=3; }
        else if (personality==JKBM_PERS_SCOUT) {
            out->defense=2; out->stars[JKBM_F_JUMP]=2; out->stars[JKBM_F_SEEING]=4; out->stars[JKBM_F_PERSUASION]=2;
        } else out->defense=4;
        out->stars[JKBM_F_DEFENSE]=out->defense;
        return 1;
    }
    typedef struct { int bin, level; } Wish;
    /* Competitive MotS neutral Force meta builds (#323):
       - Zero wasted passive Seeing stars on core Ranked Jedi builds
       - Full Cat-4 Protection / Absorb / Destruction scaling at R7..R8
       - Auto-step Def 0 -> Def 1 at R4..R6 (Cat4 slots == 0 at R<=6, so Def 1 locks nothing!)
       - Sabers-only Duelist drops useless Pull (Jedi sabers are unpullable) for Prot/Absorb/Push/SaberThrow/ChainLight/Heal
       - Zero unspent stars across R6 (18*), R7 (21*), and R8 (24*)! */
    static const Wish juggernautR8[]={{29,4},{28,4},{22,4},{21,3},{39,4},{24,2},{38,2},{25,1},{0,0}};
    static const Wish juggernautR7[]={{29,4},{22,4},{21,3},{39,4},{24,2},{38,2},{25,1},{37,1},{0,0}};
    static const Wish bulwark[]={{22,4},{21,3},{38,4},{24,4},{31,4},{23,1},{0,0}};
    static const Wish bruiserR8[]={{22,4},{21,3},{38,3},{39,4},{25,2},{24,3},{37,3},{0,0}};
    static const Wish bruiserR7[]={{22,4},{21,3},{38,2},{39,4},{25,2},{24,2},{37,2},{0,0}};
    static const Wish warlockR8[]={{28,4},{33,4},{22,3},{21,3},{39,4},{25,2},{24,2},{38,2},{0,0}};
    static const Wish warlockR7[]={{33,4},{22,3},{21,3},{39,4},{25,2},{24,2},{38,2},{37,1},{0,0}};
    static const Wish duelistProt[]={{29,4},{28,4},{39,4},{25,2},{37,3},{22,3},{38,2},{21,3},{0,0}};
    static const Wish duelistPit[]={{22,4},{38,4},{21,3},{37,4},{39,4},{25,3},{0,0}};
    static const Wish pjediHunter[]={{22,4},{38,3},{21,2},{23,1},{24,3},{37,2},{39,4},{25,2},{0,0}};
    static const Wish pjediProt[]={{29,4},{39,4},{25,2},{24,2},{37,1},{22,4},{38,2},{21,2},{0,0}};
    const Wish *wish; int defense=0;
    if (!rankedJedi) {
        out->archetype=JKBM_ARCH_PERSONALITY_JEDI;
        if ((seed&1u)==0) { wish=pjediHunter; defense=1; }
        else { wish=pjediProt; defense=0; }
    } else if (sabersOnly) {
        out->archetype=JKBM_ARCH_DUELIST;
        if (rank>=7 && (seed&1u)==0) { wish=duelistProt; defense=0; }
        else { wish=duelistPit; defense=(rank>=4) ? 1 : 0; }
    } else {
        static const int pool[4]={JKBM_ARCH_JUGGERNAUT,JKBM_ARCH_BULWARK,JKBM_ARCH_BRUISER,JKBM_ARCH_WARLOCK};
        out->archetype=pool[seed%4u];
        if (out->archetype==JKBM_ARCH_BULWARK) {
            wish=bulwark; defense=2;
        } else if (out->archetype==JKBM_ARCH_BRUISER) {
            wish=(rank>=8) ? bruiserR8 : bruiserR7; defense=1;
        } else if (out->archetype==JKBM_ARCH_WARLOCK) {
            wish=(rank>=8) ? warlockR8 : warlockR7;
            defense=(rank<=6 && rank>=4) ? 1 : 0;
        } else {
            wish=(rank>=8) ? juggernautR8 : juggernautR7;
            defense=(rank<=6 && rank>=4) ? 1 : 0;
        }
    }
    out->budget=rank*3;
    while (defense>0 && out->budget-out->spent<2*defense+4) defense--;
    out->defense=defense; out->stars[JKBM_F_DEFENSE]=defense; out->spent=2*defense;
    int used[4]={0,0,0,0};
    int top=jkBotMots_TopCategory(defense);
    for (int i=0;wish[i].bin;i++) {
        int bin=wish[i].bin, cat=jkBotMots_Category(bin);
        if (cat<0 || cat>top || used[cat]>=jkBotMots_CategoryCount(rank,cat)) continue;
        int want=wish[i].level;
        /* Duelist Prot R8 spends 2 stars on Jump (21:2) when both Prot 4 & Absorb 4 fit. */
        if (wish==duelistProt && rank==8 && bin==JKBM_F_JUMP) want=2;
        int level=0;
        while (level<want && level<4 && out->spent<out->budget) { level++; out->spent++; }
        if (level) { out->stars[bin]=level; used[cat]++; }
    }
    /* Spend any remaining budget legally on open wish/utility slots for ranks 1..6. */
    static const int fillers[]={22,38,21,24,39,25,37,31,0};
    for (int fi=0;out->spent<out->budget && fillers[fi];fi++) {
        int bin=fillers[fi];
        if (sabersOnly && bin==JKBM_F_PULL) continue;
        int cat=jkBotMots_Category(bin);
        if (cat<0 || cat>top) continue;
        if (out->stars[bin]==0) {
            if (used[cat]>=jkBotMots_CategoryCount(rank,cat)) continue;
            used[cat]++;
        }
        while (out->stars[bin]<4 && out->spent<out->budget) {
            out->stars[bin]++; out->spent++;
        }
    }
    out->unspent=out->budget-out->spent;
    return 1;
}

static inline int jkBotMots_LoadoutLegal(const jkBotMotsLoadout *l)
{
    if (!l || l->rank<0 || l->rank>8) return 0;
    if (l->personality!=JKBM_PERS_JEDI) return 1;
    int used[4]={0,0,0,0}, spent=2*l->stars[JKBM_F_DEFENSE];
    int top=jkBotMots_TopCategory(l->stars[JKBM_F_DEFENSE]);
    for (int bin=JKBM_F_JUMP;bin<=JKBM_F_CHAINLIGHT;bin++) {
        int v=l->stars[bin]; if (!v) continue;
        int cat=jkBotMots_Category(bin);
        if (v<0 || v>4 || cat<0 || cat>top) return 0;
        used[cat]++; spent+=v;
    }
    for (int c=0;c<4;c++) if (used[c]>jkBotMots_CategoryCount(l->rank,c)) return 0;
    return spent<=l->rank*3;
}

static inline int jkBotMots_HoldPower(int bin)
{
    return bin==JKBM_F_PUSH || bin==JKBM_F_PULL || bin==JKBM_F_GRIP ||
        bin==JKBM_F_BLINDING || bin==JKBM_F_CHAINLIGHT;
}

static inline int jkBotMots_TargetedPower(int bin)
{
    return jkBotMots_HoldPower(bin) || bin==JKBM_F_DEADLYSIGHT;
}

static inline float jkBotMots_ForceCost(int bin, int rank)
{
    switch (bin) {
        case JKBM_F_FARSIGHT: return 50.0f;
        case JKBM_F_PROJECT: return 50.0f;
        case JKBM_F_SABERTHROW: return 120.0f-20.0f*(float)(rank<1 ? 1 : rank>4 ? 4 : rank);
        case JKBM_F_PUSH: return 20.0f;
        case JKBM_F_CHAINLIGHT: return 100.0f;
        default: return 0.0f;
    }
}

static inline float jkBotMots_ForceRange(int bin, int rank)
{
    float r=(float)(rank<1 ? 1 : rank>4 ? 4 : rank);
    switch (bin) {
        case JKBM_F_PUSH: case JKBM_F_PULL: return 0.5f+0.5f*r;
        case JKBM_F_GRIP: return 1.0f;
        case JKBM_F_BLINDING: return 1.0f+r;
        case JKBM_F_CHAINLIGHT: return 1.25f;
        case JKBM_F_DEADLYSIGHT: return 2.0f+r;
        case JKBM_F_SABERTHROW: return 4.5f;
        default: return 20.0f;
    }
}

static inline float jkBotMots_ChainLightningSolo(int rank)
{
    int r=rank<1 ? 1 : rank>4 ? 4 : rank;
    return 25.0f+10.0f*(float)(r-1);
}

typedef struct jkBotMotsProfile {
    int personality;
    float preferMin, preferMax;
    float damageTaken, maxShields;
    int sniper, trapper, ambusher, anchor, rusher;
} jkBotMotsProfile;

static inline jkBotMotsProfile Bot_MotsPersonalityProfile(int personality)
{
    switch (personality) {
        case JKBM_PERS_BOUNTY: return (jkBotMotsProfile){2,0.25f,1.45f,1.25f,225.0f,0,0,1,0,0};
        case JKBM_PERS_SCOUT: return (jkBotMotsProfile){3,1.80f,6.50f,1.50f,150.0f,1,1,0,0,0};
        case JKBM_PERS_SOLDIER: return (jkBotMotsProfile){4,1.20f,5.50f,0.95f,250.0f,0,0,0,1,0};
        default: return (jkBotMotsProfile){1,0.20f,2.50f,1.00f,200.0f,0,0,0,0,1};
    }
}

enum {
    JKBM_KTFY_OFF=0, JKBM_KTFY_FARM=1, JKBM_KTFY_CONVERGE_HOME=2, JKBM_KTFY_CAPTURE=3,
    JKBM_KTFY_FOOL=4, JKBM_KTFY_HUNT=5, JKBM_KTFY_RECOVER=6
};

static inline int jkBotMots_KtfyPhase(float levelTime, int ysAtHome, int ysCarried, int selfFool, int otherFool)
{
    if (selfFool) return JKBM_KTFY_FOOL;
    if (otherFool || ysCarried) return JKBM_KTFY_HUNT;
    if (ysAtHome && levelTime<JKBM_KTFY_CONVERGE) return JKBM_KTFY_FARM;
    if (ysAtHome && levelTime<JKBM_KTFY_UNLOCK) return JKBM_KTFY_CONVERGE_HOME;
    return ysAtHome ? JKBM_KTFY_CAPTURE : JKBM_KTFY_RECOVER;
}

static inline int jkBotMots_KtfyMayAttack(int friendly, int selfTeam, int otherTeam, int selfFool, int otherFool)
{
    if (selfFool || otherFool) return 1;
    if (friendly) return 0;
    (void)selfTeam; (void)otherTeam;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Candidate v158: Thrust-Cap Escape, Rib-Pocket Exclusion, Destruction      */
/* Splash Clearance, Abyss RunJump Margin & ff-guns Combat Cooldowns         */
/* ------------------------------------------------------------------------- */

#define JKBM_CD_PUSH_COMBAT 5.8f
#define JKBM_CD_PUSH_EMERGENCY 2.4f
#define JKBM_CD_PULL_COMBAT 6.8f
#define JKBM_CD_CHAIN_COMBAT 4.2f
#define JKBM_CD_GRIP_COMBAT 4.8f
#define JKBM_ABYSS_RUNJUMP_MARGIN 0.85f

/* True when a non-thrust sector sits directly atop an upward SITH_SECTOR_USETHRUST
   column with zero lateral movement exits (e.g. mdm02_freezer 124/173, mdm17_bespin
   169/199): entering it hover-locks an actor at the thrust/gravity equilibrium! */
static inline int jkBotMots_IsSealedCapAboveThrust(int sectorHasThrust, int numLateralMoveAdjoins,
                                                   int hasBottomThrustAdjoin)
{
    return !sectorHasThrust && numLateralMoveAdjoins<=0 && hasBottomThrustAdjoin!=0;
}

/* Decide horizontal portal escape + crouch/aim overrides inside an upward thrust
   column (or its upper cap): duck whenever approaching the upper portal lintel,
   and override combat aim with direct portal exit aim before hitting the cap! */
static inline int jkBotMots_ThrustExitDecision(float selfZ, float portalMinZ, float portalMaxZ,
                                               float moveSize, int *outWantDuck, int *outOverrideAim)
{
    float r=(moveSize>=0.02f && moveSize<=0.25f) ? moveSize : 0.065f;
    if (outWantDuck) *outWantDuck=0;
    if (outOverrideAim) *outOverrideAim=0;
    if (portalMaxZ-portalMinZ < 2.0f*r+0.04f) return 0;
    if (outWantDuck) *outWantDuck=(selfZ > portalMaxZ-(r+0.18f)) ? 1 : 0;
    if (outOverrideAim) *outOverrideAim=(selfZ > portalMaxZ-0.58f) ? 1 : 0;
    return 1;
}

/* Classify whether (px, py) inside a low dry sector (secHeight <= 0.455 JKU, e.g.
   mdm02_freezer 54..82 & mdm17_bespin 117..128 diagonal rib staircases) lies inside
   a recessed side-rib/trench pocket off the open movement-adjoin channel.
   Outputs the closest safe point (outProjX, outProjY) on the open adjoin channel. */
static inline int jkBotMots_RibPocketClassify(float secHeight, int numMoveAdjoins, int hasSlantedRib,
                                              float c0x, float c0y, float c1x, float c1y,
                                              float maxPortalWidth, float px, float py,
                                              float *outProjX, float *outProjY, float *outPerpDist)
{
    float projX=px, projY=py, perp=0.0f;
    if (numMoveAdjoins==2) {
        float dx=c1x-c0x, dy=c1y-c0y;
        float len2=dx*dx+dy*dy;
        float t=len2>1e-6f ? ((px-c0x)*dx+(py-c0y)*dy)/len2 : 0.5f;
        if (t<0.0f) t=0.0f;
        else if (t>1.0f) t=1.0f;
        projX=c0x+dx*t;
        projY=c0y+dy*t;
        perp=sqrtf((px-projX)*(px-projX)+(py-projY)*(py-projY));
    } else if (numMoveAdjoins==1) {
        projX=c0x;
        projY=c0y;
        perp=sqrtf((px-projX)*(px-projX)+(py-projY)*(py-projY));
    }
    if (outProjX) *outProjX=projX;
    if (outProjY) *outProjY=projY;
    if (outPerpDist) *outPerpDist=perp;
    if (!(secHeight>0.0f && secHeight<=0.455f)) return 0;
    if (numMoveAdjoins==2 && maxPortalWidth<=0.98f) {
        float limit=hasSlantedRib ? 0.085f : 0.145f;
        return perp>limit ? 1 : 0;
    }
    if (numMoveAdjoins==1 && hasSlantedRib && maxPortalWidth<=0.98f)
        return perp>0.085f ? 1 : 0;
    return 0;
}

/* Verify that two horizontal movement portals form an opposing straight through-channel
   (e.g. mdm02_freezer 54..82 & mdm17_bespin 117..128 rib slices) rather than a laterally
   offset S-bend / light-trap chicane (e.g. rats.jkl Secret Armory baffle Sec 152/153). */
static inline int jkBotMots_RibChannelCollinear(float c0x, float c0y, float n0x, float n0y,
                                                float c1x, float c1y, float n1x, float n1y)
{
    float nh0=sqrtf(n0x*n0x+n0y*n0y), nh1=sqrtf(n1x*n1x+n1y*n1y);
    if (nh0<0.45f || nh1<0.45f) return 0;
    float u0x=n0x/nh0, u0y=n0y/nh0, u1x=n1x/nh1, u1y=n1y/nh1;
    if (u0x*u1x+u0y*u1y > -0.65f) return 0;
    float dx=c1x-c0x, dy=c1y-c0y;
    float dlen=sqrtf(dx*dx+dy*dy);
    if (dlen<1e-4f) return 1;
    float align=fabsf((dx*u0x+dy*u0y)/dlen);
    return align>=0.80f ? 1 : 0;
}

static inline float jkBotMots_DestructionBlastRange(int rank)
{
    int r=rank<1 ? 1 : rank>4 ? 4 : rank;
    return 0.50f*(float)r; /* retail +force_dest1..4: 0.5, 1.0, 1.5, 2.0 JKU */
}

/* Strict self-preservation gate for Force Destruction (bin 33):
   retail +force_dest4 explodes in a 2.0 JKU radius with autoAimFOV=10 deg! */
static inline int jkBotMots_DestructionAllowed(int rank, float selfHealth, int grounded,
                                               int jumpingOrRunningJump, float targetDist,
                                               float aimError, float forwardClearDist,
                                               float coneMinClearDist, int splashSafe)
{
    if (rank<1 || !grounded || jumpingOrRunningJump || !splashSafe) return 0;
    if (selfHealth<65.0f) return 0;
    float blast=jkBotMots_DestructionBlastRange(rank);
    float minDist=blast+0.55f;
    if (minDist<2.45f) minDist=2.45f;
    if (targetDist<minDist || targetDist>5.20f) return 0;
    if (aimError>4.2f) return 0;
    if (forwardClearDist<3.20f || coneMinClearDist<2.30f) return 0;
    return 1;
}

static inline int jkBotMots_PushCooldownOk(float now, float nextPushAt, float nextEmergPushAt,
                                           int ringout, int pointBlankEmergency)
{
    if (ringout || pointBlankEmergency) return now>=nextEmergPushAt;
    return now>=nextPushAt;
}

static inline int jkBotMots_PullAllowed(float now, float nextPullAt, int isItemPull,
                                        int hasCombatTarget, float targetDist)
{
    if (isItemPull) {
        if (hasCombatTarget && targetDist<=12.0f) return 0;
        return 1;
    }
    return now>=nextPullAt;
}

static inline int jkBotMots_SaberGuardAllowed(int sabersOnly, int carryingObj, int hasHeavierGun,
                                              int hasAnyRangedGun, int targetHasMeleeOnly,
                                              float selfHealth, float targetDist)
{
    if (sabersOnly) return 0;
    if (carryingObj) return 1;
    if (hasHeavierGun) return 0;
    if (hasAnyRangedGun)
        return (!targetHasMeleeOnly && selfHealth<28.0f && targetDist>2.40f) ? 1 : 0;
    return (!targetHasMeleeOnly && targetDist>1.35f) ? 1 : 0;
}

#ifndef JKBOTMOTS_PURE
/* ------------------------------------------------------------------------- */
/* Part 2: saved-MPC character application                                   */
/* ------------------------------------------------------------------------- */
#include "types.h"
#include "Main/Main.h"
#include "Main/jkRes.h"
#include "World/jkPlayer.h"
#include "Gameplay/sithPlayer.h"
#include "General/stdString.h"

_Static_assert(INPUT_FUNC_SELECT0 == INPUT_FUNC_SELECT1 + 9, "SELECT1..SELECT0 must be contiguous");

static inline int Bot_IsMots(void) { return Main_bMotsCompat != 0; }

static inline int jkBotMots_ResFileExists(const char *winPath, const char *posixPath)
{
    stdFile_t fd=jkRes_FileOpen(winPath,"rb");
    if (!fd && posixPath) fd=jkRes_FileOpen(posixPath,"rb");
    if (!fd) return 0;
    jkRes_FileClose(fd);
    return 1;
}

static inline int jkBotMots_CustomModSkinExists(const char *model, const char *sound)
{
    if (!model || !model[0] || !sound || !sound[0] ||
        strlen(model)>31 || strlen(sound)>31) return 0;
    const char *webMod=getenv("JK_BOT_WEB_MOD");
    if (Main_path[0]=='\0' && !(webMod && !strcmp(webMod,"1"))) return 0;
    char mWin[64], mPosix[64], sWin[64], sPosix[64];
    snprintf(mWin,sizeof(mWin),"3do\\%s",model);
    snprintf(mPosix,sizeof(mPosix),"3do/%s",model);
    snprintf(sWin,sizeof(sWin),"misc\\snd\\%s",sound);
    snprintf(sPosix,sizeof(sPosix),"misc/snd/%s",sound);
    return jkBotMots_ResFileExists(mWin,mPosix) && jkBotMots_ResFileExists(sWin,sPosix);
}

static inline void jkBotMots_ApplySkin(char *model, size_t modelSize, char *sound, size_t soundSize,
                                       int personality, int teams, int team)
{
    if (!teams && model && model[0] && jkBotMots_ModelIndex(model)<0 &&
        jkBotMots_CustomModSkinExists(model,sound)) {
        fprintf(stderr,"BOT_MOTS_SKIN custom=1 model=%s sound=%s\n",
                model,sound ? sound : "");
        return;
    }
    const char *m=NULL, *s=NULL;
    int substituted=jkBotMots_ResolveSkin(model,sound,personality,teams,team,&m,&s);
    char before[32];
    stdString_SafeStrCopy(before,model ? model : "",sizeof(before));
    if (model && m) stdString_SafeStrCopy(model,m,modelSize);
    if (sound && s && s!=sound) stdString_SafeStrCopy(sound,s,soundSize);
    if (substituted)
        fprintf(stderr,"BOT_MOTS_SKIN requested=%s model=%s sound=%s class=%d teams=%d\n",
                before,model ? model : "",sound ? sound : "",teams ? 0 : personality,teams);
}

static inline int jkBotMots_PlanLoadout(int rank, int multiModeFlags, int requestedPersonality,
                                        int sabersOnly, uint32_t seed, jkBotMotsLoadout *out)
{
    jkBotMotsLoadout plan;
    int rankedJedi=(multiModeFlags&JKBM_FLAG_RANKED_JEDI)!=0;
    int personality=jkBotMots_EffectivePersonality(multiModeFlags,requestedPersonality,seed);
    rank=jkBotMots_EffectiveRank(multiModeFlags,rank);
    if (!jkBotMots_PlanStars(personality,rank,sabersOnly || (multiModeFlags&JKBM_FLAG_SABERS),
                             seed>>2,rankedJedi,&plan) || !jkBotMots_LoadoutLegal(&plan)) return 0;
    jkPlayer_personality=personality;
    jkPlayer_SetAmmoMaximums(personality);
    for (int bin=JKBM_F_DEFENSE;bin<=JKBM_F_CHAINLIGHT;bin++)
        if (bin!=JKBM_F_RANK) sithPlayer_SetInvItemAmount(bin,(flex_t)plan.stars[bin]);
    jkPlayer_SetRank(rank);
    jkPlayer_SetChoice(0);
    sithPlayer_SetInvItemAmount(SITHBIN_NEW_STARS,0);
    sithPlayer_SetInvItemAmount(SITHBIN_SPEND_STARS,(flex_t)plan.unspent);
    int surplus=jkPlayer_SyncForcePowers(rank,1);
    jkPlayer_InitForceBins();
    for (int bin=JKBM_F_DEFENSE;bin<=JKBM_F_CHAINLIGHT;bin++)
        if (bin!=JKBM_F_RANK) plan.stars[bin]=(int)sithPlayer_GetInvItemAmount(bin);
    plan.unspent=(int)sithPlayer_GetInvItemAmount(SITHBIN_SPEND_STARS);
    fprintf(stderr,"BOT_MOTS_LOADOUT personality=%d rank=%d archetype=%s defense=%d spent=%d unspent=%d sync=%d "
            "jump=%d speed=%d seeing=%d push=%d pull=%d throw=%d grip=%d heal=%d blind=%d chain=%d absorb=%d dest=%d prot=%d\n",
            personality,rank,jkBotMots_ArchetypeName(plan.archetype),plan.stars[JKBM_F_DEFENSE],plan.spent,plan.unspent,surplus,
            plan.stars[21],plan.stars[22],plan.stars[23],plan.stars[38],plan.stars[24],plan.stars[37],plan.stars[31],
            plan.stars[25],plan.stars[27],plan.stars[39],plan.stars[28],plan.stars[33],plan.stars[29]);
    fflush(stderr);
    if (out) *out=plan;
    return 1;
}
#endif /* !JKBOTMOTS_PURE */

#endif /* _JKBOTMOTS_H */
