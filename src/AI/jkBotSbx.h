/* Copyright (c) 2026 Coda Lilitari. SPDX-License-Identifier: MIT
 *
 * Saber Battle X (SBX-JK v3.1 + SBX Dual Sabers) support for the ordinary-client bot.
 *
 * Pure, engine-free tables, predicates, stance/color/combat/Force/evasion/navigation planners.
 * Unit tests can compile this header standalone with -DJKBOTSBX_PURE.
 * Completely inert when SBX bins (142..144) are absent or Main_bMotsCompat != 0.
 */
#ifndef _JKBOTSBX_H
#define _JKBOTSBX_H

#define JKBOT_SBX_ACTIVE 1

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* SBX weapon, Force, and utility inventory bins (misc/items.dat). */
enum {
    JKBSBX_WEAP_FISTS   = 1,
    JKBSBX_WEAP_BRYAR   = 2,
    JKBSBX_WEAP_SITH    = 5,   /* weap_sithsaber.cog: Staff / Sariss / Boc Dual / Reverse Grip Dual */
    JKBSBX_WEAP_LONG    = 9,   /* weap_longsaber.cog: 0.246 JKU reach, 40 dmg */
    JKBSBX_WEAP_SINGLE  = 10,  /* weap_saber.cog: 0.123 JKU reach, 60 dmg */

    JKBSBX_F_SABERTHROW = 37,  /* force_saberthrow.cog (ACTIVATE14) */
    JKBSBX_F_PUSH       = 38,  /* force_push.cog (ACTIVATE15) */

    JKBSBX_BIN_GLOWCOLOR      = 45,  /* glowcolor.cog: non-hotkey item (flags=0x022), sends user4 */
    JKBSBX_BIN_SABERDMG       = 49,  /* saberdamage.cog: DANGER toggles saber dmg off - NEVER use! */
    JKBSBX_BIN_TRAILS         = 50,  /* toggletrails.cog: NEVER use */
    JKBSBX_BIN_TALISMAN       = 62,  /* pow_supershield.cog: Sith Talisman drains ALL mana */
    JKBSBX_BIN_DRAWINGSABER   = 89,  /* 1 for 0.5s while drawing/toggling saber */
    JKBSBX_BIN_EVASION        = 142, /* evasion.cog (ACTIVATE17): flips, handspring, 6-way rolls, kicks */
    JKBSBX_BIN_SABERSWITCH    = 143, /* saberswitch.cog (ACTIVATE18): saber on/off */
    JKBSBX_BIN_SABERSTANCE    = 144, /* saberstance.cog (ACTIVATE19): cycle stances */
    JKBSBX_BIN_CLIENT_WEAPONS = 145, /* client_weapons.cog */
    JKBSBX_BIN_MATANIM        = 146, /* sabermatanim.cog */
    JKBSBX_BIN_DUALSABERS     = 147  /* dualsabers.cog (ACTIVATE20, SBX Dual Sabers add-on) */
};

/* Player jkFlags bits used by SBX + SBX Dual Sabers. */
enum {
    JKBSBX_FLAG_SABERON      = 0x001u,
    JKBSBX_FLAG_SABERDAMAGE  = 0x002u,
    JKBSBX_FLAG_SABERRETRACT = 0x008u,
    JKBSBX_FLAG_DUALSABERS   = 0x010u,
    JKBSBX_FLAG_REVERSEGRIP  = 0x200u
};

/* SBX 10-color cycle order (weap_sithsaber.cog:49-114, saberstance.cog:55-86). */
enum {
    JKBSBX_COLOR_GREEN   = 0,
    JKBSBX_COLOR_YELLOW  = 1,
    JKBSBX_COLOR_ORANGE  = 2,
    JKBSBX_COLOR_DRED    = 3, /* Dark Red (-dr.3do), distinct from Pure Red (6) */
    JKBSBX_COLOR_BLUE    = 4,
    JKBSBX_COLOR_DPURPLE = 5,
    JKBSBX_COLOR_RED     = 6, /* Pure Red (-r.3do, saberred0/1.mat) */
    JKBSBX_COLOR_LBLUE   = 7,
    JKBSBX_COLOR_PURPLE  = 8,
    JKBSBX_COLOR_SILVER  = 9,
    JKBSBX_COLOR_COUNT   = 10
};

/* Weapon 5 (Sith Lightsaber) stances (saberstance.cog: sithSaberStance 0..4 in Dual v2). */
enum {
    JKBSBX_STANCE_UNKNOWN      = -1,
    JKBSBX_STANCE_MAUL_STAFF   = 0, /* ky_ls.pup */
    JKBSBX_STANCE_SARISS_STAFF = 1, /* ky_ls2.pup */
    JKBSBX_STANCE_BOC_DUAL     = 2, /* ky_bo.pup (second hilt in k_lhand) */
    JKBSBX_STANCE_REVERSE_DUAL = 3, /* ky_rg.pup / ky_rgd.pup (JKFLAG_REVERSEGRIP = 0x200) */
    JKBSBX_STANCE_ACADEMY_DUAL = 4  /* ky_ja.pup (Dual Sabers v2 Weapon 5 Dual Stance 3) */
};

/* Weapon 10 (Single Lightsaber, 60 dmg, 0.123 JKU) stances (saberstance.cog: saberStance 0..4). */
enum {
    JKBSBX_SINGLE_CLASSIC = 0, /* ky.pup     (trigger 1431) */
    JKBSBX_SINGLE_KYLE    = 1, /* ky_ext.pup (trigger 1432) */
    JKBSBX_SINGLE_NINJA   = 2, /* ky_nk.pup  (trigger 1433) */
    JKBSBX_SINGLE_JEREC   = 3, /* ky_je.pup  (trigger 1434) */
    JKBSBX_SINGLE_SARISS  = 4  /* ky_sa.pup  (trigger 1435) */
};

/* Weapon 9 (Long Lightsaber, 40 dmg, 0.246 JKU 2x reach) stances (saberstance.cog: extSaberStance 0..4). */
enum {
    JKBSBX_LONG_KYLE    = 0, /* ky_ext.pup (trigger 1432) */
    JKBSBX_LONG_NINJA   = 1, /* ky_nk.pup  (trigger 1433) */
    JKBSBX_LONG_JEREC   = 2, /* ky_je.pup  (trigger 1434) */
    JKBSBX_LONG_SARISS  = 3, /* ky_sa.pup  (trigger 1435) */
    JKBSBX_LONG_CLASSIC = 4  /* ky.pup     (trigger 1431) */
};

/* Configurable SBX style preference (JK_BOT_SBX_STYLE). */
enum {
    JKBSBX_STYLE_AUTO           = 0,
    JKBSBX_STYLE_REVERSE_DUAL   = 1,  /* Wep 5 Stance 3: dual-reverse / reverse / rg */
    JKBSBX_STYLE_BOC_DUAL       = 2,  /* Wep 5 Stance 2: dual-boc / boc */
    JKBSBX_STYLE_MAUL_STAFF     = 3,  /* Wep 5 Stance 0: staff-maul / staff / maul */
    JKBSBX_STYLE_SARISS_STAFF   = 4,  /* Wep 5 Stance 1: staff-sariss / sariss */
    JKBSBX_STYLE_DUAL_ANY       = 5,  /* Wep 5 Dual rotation: dual / dualsabers */
    JKBSBX_STYLE_SINGLE         = 6,  /* Wep 10 default: single */
    JKBSBX_STYLE_LONG           = 7,  /* Wep 9 default: long */
    JKBSBX_STYLE_LILY_STAFF     = 8,  /* Wep 5 Lilitari Light Staff alternation: 1->0->1->0 */
    JKBSBX_STYLE_SINGLE_CLASSIC = 9,  /* Wep 10 Stance 0: single-classic (ky.pup) */
    JKBSBX_STYLE_SINGLE_KYLE    = 10, /* Wep 10 Stance 1: single-kyle (ky_ext.pup) */
    JKBSBX_STYLE_SINGLE_NINJA   = 11, /* Wep 10 Stance 2: single-ninja (ky_nk.pup) */
    JKBSBX_STYLE_SINGLE_JEREC   = 12, /* Wep 10 Stance 3: single-jerec (ky_je.pup) */
    JKBSBX_STYLE_SINGLE_SARISS  = 13, /* Wep 10 Stance 4: single-sariss (ky_sa.pup) */
    JKBSBX_STYLE_LONG_KYLE      = 14, /* Wep 9 Stance 0: long-kyle (ky_ext.pup) */
    JKBSBX_STYLE_LONG_NINJA     = 15, /* Wep 9 Stance 1: long-ninja (ky_nk.pup) */
    JKBSBX_STYLE_LONG_JEREC     = 16, /* Wep 9 Stance 2: long-jerec (ky_je.pup) */
    JKBSBX_STYLE_LONG_SARISS    = 17, /* Wep 9 Stance 3: long-sariss (ky_sa.pup) */
    JKBSBX_STYLE_LONG_CLASSIC   = 18, /* Wep 9 Stance 4: long-classic (ky.pup) */
    JKBSBX_STYLE_ACADEMY_DUAL   = 19  /* Wep 5 Dual Stance 3: dual-ja / ja / academy / dual-academy */
};

/* SBX evasion moves (evasion.cog, Bin 142 = ACTIVATE17, 0 mana). */
enum {
    JKBSBX_EVADE_NONE           = 0,
    JKBSBX_EVADE_BACK_HANDSPRING= 1,
    JKBSBX_EVADE_FRONT_FLIP     = 2,
    JKBSBX_EVADE_ROLL_LEFT      = 3,
    JKBSBX_EVADE_ROLL_RIGHT     = 4,
    JKBSBX_EVADE_ROLL_DIAG_FL   = 5,
    JKBSBX_EVADE_ROLL_DIAG_FR   = 6,
    JKBSBX_EVADE_ROLL_DIAG_BL   = 7,
    JKBSBX_EVADE_ROLL_DIAG_BR   = 8,
    JKBSBX_EVADE_FLYING_KICK    = 9,
    JKBSBX_EVADE_HOOK_KICK      = 10
};

/* SBX Force Saber Throw directions (weap_*.cog throw:). */
enum {
    JKBSBX_THROW_NONE  = 0,
    JKBSBX_THROW_FWD   = 1, /* saberthrowf.key (T_y > 0.1) */
    JKBSBX_THROW_LEFT  = 2, /* saberthrowl.key (T_x < -0.1, T_y <= 0.1) -> +X right hook */
    JKBSBX_THROW_RIGHT = 3, /* saberthrowr.key (T_x > 0.1, T_y <= 0.1)  -> -X left hook */
    JKBSBX_THROW_BACK  = 4  /* saberthrow.key  (T_y < -0.1, T_x == 0)   -> retreat kite */
};

/* SBX attack tags for active-frame aim shaping (Bot_SbxCombatAim). */
enum {
    JKBSBX_ATK_GENERIC  = 0,
    JKBSBX_ATK_XWRAP    = 1, /* +X sweep: KYsabrshred / ls_sabrl1 / sbxd_left (-8 deg drag) */
    JKBSBX_ATK_KYSTAB2  = 2, /* analog +-0.35f FAST=0 KYstab2 */
    JKBSBX_ATK_RETREAT  = 3, /* straight-back KYsabrb1/b2 / ls_sabrb / rg_catch */
    JKBSBX_ATK_STAFF_F2 = 4  /* Staff ls_charge (wantForward == 0.0f mandatory) */
};

/* SBX midair Force Jump actions (force_jump.cog, Bin 21 = ACTIVATE0, 20 mana). */
enum {
    JKBSBX_MIDAIR_NONE            = 0,
    JKBSBX_MIDAIR_FORCE_FLIP_FWD  = 1,
    JKBSBX_MIDAIR_FORCE_FLIP_BACK = 2,
    JKBSBX_MIDAIR_FORCE_HALT      = 3
};

static inline int jkBotSbx_StrIEq(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { a++; b++; }
    return !*a && !*b;
}

static inline int jkBotSbx_StartsWithI(const char *s, const char *prefix)
{
    if (!s || !prefix) return 0;
    while (*prefix) {
        if (!*s || tolower((unsigned char)*s) != tolower((unsigned char)*prefix)) return 0;
        s++; prefix++;
    }
    return 1;
}

static inline int jkBotSbx_EndsWithI(const char *s, const char *suffix)
{
    if (!s || !suffix) return 0;
    size_t sl = strlen(s), tl = strlen(suffix);
    if (sl < tl) return 0;
    return jkBotSbx_StrIEq(s + (sl - tl), suffix);
}

static inline int jkBotSbx_ContainsI(const char *s, const char *needle)
{
    if (!s || !needle || !*needle) return 0;
    size_t nl = strlen(needle);
    for (; *s; s++) {
        size_t i = 0;
        while (i < nl && s[i] && tolower((unsigned char)s[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == nl) return 1;
    }
    return 0;
}

/* Exact case-insensitive puppet basename compare (strips optional "misc\\pup\\" prefix). */
static inline int jkBotSbx_PupNameEq(const char *pup, const char *base)
{
    if (!pup || !*pup || !base) return 0;
    const char *p = pup;
    for (const char *c = pup; *c; c++) {
        if (*c == '/' || *c == '\\') p = c + 1;
    }
    return jkBotSbx_StrIEq(p, base);
}

static inline int jkBotSbx_IsLilitari(const char *botName)
{
    if (!botName || !*botName) return 0;
    return jkBotSbx_StrIEq(botName, "Bot_Lilitari") ||
           jkBotSbx_StrIEq(botName, "Lilitari") ||
           jkBotSbx_StrIEq(botName, "lily") ||
           jkBotSbx_ContainsI(botName, "lilitari");
}

static inline int jkBotSbx_IsT800(const char *botName)
{
    if (!botName || !*botName) return 0;
    return jkBotSbx_StrIEq(botName, "Bot_T800Hybrid") ||
           jkBotSbx_StrIEq(botName, "t800") ||
           jkBotSbx_ContainsI(botName, "t800");
}

/* Lilitari's empirically backed Weapon 5 Light Staff default (94m Room 1324 data:
 * Light Staff 0.913 K/D, 1.125 vs human TDK_NeO, vs Dual Sabers 0.724 K/D).
 * Weighted ~70% Maul Staff (0, ky_ls.pup: ls_run 4@1 + +0.139 front lance) /
 * ~30% Sariss Staff (1, ky_ls2.pup), starting Life 1 on Maul Staff (0).
 * Explicit JK_BOT_SBX_STYLE=reverse/boc/dual overrides still work whenever requested. */
static inline int jkBotSbx_LilitariSithStance(int canDual, int lifeIndex)
{
    (void)canDual;
    int idx = lifeIndex < 0 ? 0 : lifeIndex;
    return ((idx % 3) == 2) ? JKBSBX_STANCE_SARISS_STAFF : JKBSBX_STANCE_MAUL_STAFF;
}

/* Built-in per-bot SBX defaults (weapon, stance, color) when JK_BOT_SBX_STYLE is unset or "auto". */
static inline void jkBotSbx_DefaultBotProfile(const char *botName,
                                              int hasDualAddon, int dualRetargetLive,
                                              int lifeIndex,
                                              int *weaponOut, int *stanceOut, int *colorOut)
{
    int canDual = hasDualAddon && dualRetargetLive;
    int wep = JKBSBX_WEAP_SITH;
    int stance = canDual ? ((lifeIndex & 1) ? JKBSBX_STANCE_BOC_DUAL : JKBSBX_STANCE_REVERSE_DUAL)
                         : JKBSBX_STANCE_MAUL_STAFF;
    int color = JKBSBX_COLOR_GREEN;

    if (botName && *botName) {
        if (jkBotSbx_IsLilitari(botName)) {
            wep = JKBSBX_WEAP_SITH;
            stance = jkBotSbx_LilitariSithStance(canDual, lifeIndex);
            color = JKBSBX_COLOR_RED;
        } else if (jkBotSbx_IsT800(botName)) {
            wep = JKBSBX_WEAP_SINGLE;
            stance = JKBSBX_SINGLE_JEREC;
            color = JKBSBX_COLOR_RED;
        } else if (jkBotSbx_StrIEq(botName, "Bot_JanOrs") || jkBotSbx_StrIEq(botName, "jan") ||
                   jkBotSbx_StrIEq(botName, "jan_ors") || jkBotSbx_ContainsI(botName, "janors")) {
            wep = JKBSBX_WEAP_SINGLE;
            stance = JKBSBX_SINGLE_KYLE;
            color = JKBSBX_COLOR_BLUE;
        } else if (jkBotSbx_StrIEq(botName, "Bot_Yun") || jkBotSbx_StrIEq(botName, "yun")) {
            wep = JKBSBX_WEAP_LONG;
            stance = JKBSBX_LONG_NINJA;
            color = JKBSBX_COLOR_YELLOW;
        } else if (jkBotSbx_StrIEq(botName, "Bot_BobaFett") || jkBotSbx_StrIEq(botName, "boba") ||
                   jkBotSbx_StrIEq(botName, "boba_fett") || jkBotSbx_ContainsI(botName, "bobafett")) {
            wep = JKBSBX_WEAP_LONG;
            stance = JKBSBX_LONG_KYLE; /* ky_ext.pup (+0.307 idle guard, +0.191 sprint; avoids ky_sa -0.002 rear trail!) */
            color = JKBSBX_COLOR_ORANGE;
        } else if (jkBotSbx_StrIEq(botName, "Bot_Red") || jkBotSbx_StrIEq(botName, "red")) {
            wep = JKBSBX_WEAP_SITH;
            stance = canDual ? JKBSBX_STANCE_BOC_DUAL : JKBSBX_STANCE_MAUL_STAFF;
            color = JKBSBX_COLOR_RED;
        } else if (jkBotSbx_StrIEq(botName, "Bot_Lilivane") || jkBotSbx_StrIEq(botName, "lilivane") ||
                   jkBotSbx_ContainsI(botName, "lilivane")) {
            wep = JKBSBX_WEAP_SITH;
            stance = canDual ? JKBSBX_STANCE_REVERSE_DUAL : JKBSBX_STANCE_SARISS_STAFF;
            color = JKBSBX_COLOR_PURPLE;
        } else if (jkBotSbx_StrIEq(botName, "Bot_BiddyBlas") || jkBotSbx_StrIEq(botName, "biddy") ||
                   jkBotSbx_ContainsI(botName, "biddy")) {
            wep = JKBSBX_WEAP_SITH;
            stance = JKBSBX_STANCE_MAUL_STAFF;
            color = JKBSBX_COLOR_GREEN;
        } else if (jkBotSbx_StrIEq(botName, "Bot_CrownBraid") || jkBotSbx_StrIEq(botName, "crownbraid") ||
                   jkBotSbx_ContainsI(botName, "crownbraid")) {
            wep = JKBSBX_WEAP_SINGLE;
            stance = JKBSBX_SINGLE_SARISS;
            color = JKBSBX_COLOR_SILVER;
        } else if (jkBotSbx_StrIEq(botName, "Bot_Vader") || jkBotSbx_StrIEq(botName, "Bot_LordVader") ||
                   jkBotSbx_StrIEq(botName, "vader") || jkBotSbx_StrIEq(botName, "lord_vader") ||
                   jkBotSbx_ContainsI(botName, "vader")) {
            wep = JKBSBX_WEAP_SINGLE;
            stance = JKBSBX_SINGLE_JEREC;
            color = JKBSBX_COLOR_DRED;
        } else if (jkBotSbx_StrIEq(botName, "Bot_Luke") || jkBotSbx_StrIEq(botName, "luke")) {
            wep = JKBSBX_WEAP_SINGLE;
            stance = JKBSBX_SINGLE_CLASSIC;
            color = JKBSBX_COLOR_GREEN;
        } else if (jkBotSbx_StrIEq(botName, "Bot_DarkMara") || jkBotSbx_StrIEq(botName, "dark_mara") ||
                   jkBotSbx_ContainsI(botName, "darkmara")) {
            wep = JKBSBX_WEAP_SITH;
            stance = JKBSBX_STANCE_SARISS_STAFF;
            color = JKBSBX_COLOR_DPURPLE;
        } else if (jkBotSbx_StrIEq(botName, "Bot_MaraJade") || jkBotSbx_StrIEq(botName, "Bot_EmperorsHnd") ||
                   jkBotSbx_StrIEq(botName, "mara") || jkBotSbx_StrIEq(botName, "emperors_hand") ||
                   jkBotSbx_ContainsI(botName, "marajade") || jkBotSbx_ContainsI(botName, "emperorshnd")) {
            wep = JKBSBX_WEAP_SINGLE;
            stance = JKBSBX_SINGLE_NINJA;
            color = JKBSBX_COLOR_PURPLE;
        }
    }

    if (weaponOut) *weaponOut = wep;
    if (stanceOut) *stanceOut = stance;
    if (colorOut)  *colorOut  = color;
}

static inline int jkBotSbx_DefaultBotColor(const char *botName)
{
    int col = JKBSBX_COLOR_GREEN;
    jkBotSbx_DefaultBotProfile(botName, 1, 1, 0, NULL, NULL, &col);
    return col;
}

static inline const char *jkBotSbx_ColorName(int color)
{
    switch (color) {
        case JKBSBX_COLOR_GREEN:   return "green";
        case JKBSBX_COLOR_YELLOW:  return "yellow";
        case JKBSBX_COLOR_ORANGE:  return "orange";
        case JKBSBX_COLOR_DRED:    return "dred";
        case JKBSBX_COLOR_BLUE:    return "blue";
        case JKBSBX_COLOR_DPURPLE: return "dpurple";
        case JKBSBX_COLOR_RED:     return "red";
        case JKBSBX_COLOR_LBLUE:   return "lblue";
        case JKBSBX_COLOR_PURPLE:  return "purple";
        case JKBSBX_COLOR_SILVER:  return "silver";
        default:                   return "green";
    }
}

/* Map SBX color index (0..9) to canonical saber name + .mpc side/tip .mat filenames. */
static inline void jkBotSbx_MpcColorMats(int color, int hasSbxMats,
                                         const char **nameOut,
                                         const char **sideOut,
                                         const char **tipOut)
{
    const char *nm = "green", *side = "sabergreen1.mat", *tip = "sabergreen0.mat";
    switch (color) {
        case JKBSBX_COLOR_RED:
            nm = "red"; side = "saberred1.mat"; tip = "saberred0.mat"; break;
        case JKBSBX_COLOR_GREEN:
            nm = "green"; side = "sabergreen1.mat"; tip = "sabergreen0.mat"; break;
        case JKBSBX_COLOR_YELLOW:
            nm = "yellow"; side = "saberyellow1.mat"; tip = "saberyellow0.mat"; break;
        case JKBSBX_COLOR_ORANGE:
            nm = "orange"; side = "saberorange1.mat"; tip = "saberorange0.mat"; break;
        case JKBSBX_COLOR_BLUE:
            nm = "blue"; side = "saberblue1.mat"; tip = "saberblue0.mat"; break;
        case JKBSBX_COLOR_PURPLE:
            nm = "purple"; side = "saberpurple1.mat"; tip = "saberpurple0.mat"; break;
        case JKBSBX_COLOR_DRED:
            nm = "dred";
            side = hasSbxMats ? "saberdred1.mat" : "saberred1.mat";
            tip  = hasSbxMats ? "saberdred0.mat" : "saberred0.mat";
            break;
        case JKBSBX_COLOR_DPURPLE:
            nm = "dpurple";
            side = hasSbxMats ? "saberdpurple1.mat" : "saberpurple1.mat";
            tip  = hasSbxMats ? "saberdpurple0.mat" : "saberpurple0.mat";
            break;
        case JKBSBX_COLOR_LBLUE:
            nm = "lblue";
            side = hasSbxMats ? "saberlblue1.mat" : "saberblue1.mat";
            tip  = hasSbxMats ? "saberlblue0.mat" : "saberblue0.mat";
            break;
        case JKBSBX_COLOR_SILVER:
            nm = "silver";
            side = hasSbxMats ? "sabersilver1.mat" : "saberblue1.mat";
            tip  = hasSbxMats ? "sabersilver0.mat" : "saberblue0.mat";
            break;
        default: break;
    }
    if (nameOut) *nameOut = nm;
    if (sideOut) *sideOut = side;
    if (tipOut)  *tipOut  = tip;
}

static inline int jkBotSbx_IsSaberWeapon(int w)
{
    return w == JKBSBX_WEAP_SITH || w == JKBSBX_WEAP_LONG || w == JKBSBX_WEAP_SINGLE;
}

static inline int jkBotSbx_IsForbiddenWeapon(int w)
{
    return (w >= 1 && w <= 10) && !jkBotSbx_IsSaberWeapon(w);
}

static inline int jkBotSbx_IsForbiddenBin(int bin)
{
    return bin == JKBSBX_BIN_SABERDMG || bin == JKBSBX_BIN_TRAILS || bin == JKBSBX_BIN_TALISMAN;
}

static inline int jkBotSbx_IsLit(uint32_t jkFlags)
{
    return (jkFlags & (JKBSBX_FLAG_SABERON | JKBSBX_FLAG_SABERRETRACT)) == JKBSBX_FLAG_SABERON;
}

static inline int jkBotSbx_HasReverseGripFlags(uint32_t jkFlags)
{
    return (jkFlags & (JKBSBX_FLAG_DUALSABERS | JKBSBX_FLAG_REVERSEGRIP)) ==
           (JKBSBX_FLAG_DUALSABERS | JKBSBX_FLAG_REVERSEGRIP);
}

/* Classify an SBX external weapon 3DO mesh back into weapon bin (5/9/10) or -1. */
static inline int jkBotSbx_WeaponFromModel(const char *meshName)
{
    if (!meshName || !*meshName) return -1;
    if (jkBotSbx_StartsWithI(meshName, "ls_sabg") || jkBotSbx_StartsWithI(meshName, "ls_sabfan") ||
        jkBotSbx_StartsWithI(meshName, "ls_fan"))
        return JKBSBX_WEAP_SITH;
    if (jkBotSbx_StartsWithI(meshName, "2x_sabg") || jkBotSbx_StartsWithI(meshName, "2x_sabfan") ||
        jkBotSbx_StartsWithI(meshName, "2x_fan"))
        return JKBSBX_WEAP_LONG;
    if (jkBotSbx_StartsWithI(meshName, "sabg") || jkBotSbx_StartsWithI(meshName, "sabfan") ||
        jkBotSbx_ContainsI(meshName, "saber"))
        return JKBSBX_WEAP_SINGLE;
    return -1;
}

/* Parse desired SBX color index (0..9). When colorEnv is unset/empty, returns
 * the bot's built-in SBX default color (Lilitari & T800 = pure RED 6, etc.). */
static inline int jkBotSbx_ParseColor(const char *colorEnv, const char *botName)
{
    if (colorEnv && *colorEnv) {
        if (jkBotSbx_StrIEq(colorEnv, "red") || jkBotSbx_StrIEq(colorEnv, "6")) return JKBSBX_COLOR_RED;
        if (jkBotSbx_StrIEq(colorEnv, "dred") || jkBotSbx_StrIEq(colorEnv, "darkred") ||
            jkBotSbx_StrIEq(colorEnv, "3")) return JKBSBX_COLOR_DRED;
        if (jkBotSbx_StrIEq(colorEnv, "green") || jkBotSbx_StrIEq(colorEnv, "0")) return JKBSBX_COLOR_GREEN;
        if (jkBotSbx_StrIEq(colorEnv, "yellow") || jkBotSbx_StrIEq(colorEnv, "1")) return JKBSBX_COLOR_YELLOW;
        if (jkBotSbx_StrIEq(colorEnv, "orange") || jkBotSbx_StrIEq(colorEnv, "2")) return JKBSBX_COLOR_ORANGE;
        if (jkBotSbx_StrIEq(colorEnv, "blue") || jkBotSbx_StrIEq(colorEnv, "dblue") ||
            jkBotSbx_StrIEq(colorEnv, "4")) return JKBSBX_COLOR_BLUE;
        if (jkBotSbx_StrIEq(colorEnv, "dpurple") || jkBotSbx_StrIEq(colorEnv, "5")) return JKBSBX_COLOR_DPURPLE;
        if (jkBotSbx_StrIEq(colorEnv, "lblue") || jkBotSbx_StrIEq(colorEnv, "lightblue") ||
            jkBotSbx_StrIEq(colorEnv, "7")) return JKBSBX_COLOR_LBLUE;
        if (jkBotSbx_StrIEq(colorEnv, "purple") || jkBotSbx_StrIEq(colorEnv, "violet") ||
            jkBotSbx_StrIEq(colorEnv, "8")) return JKBSBX_COLOR_PURPLE;
        if (jkBotSbx_StrIEq(colorEnv, "silver") || jkBotSbx_StrIEq(colorEnv, "white") ||
            jkBotSbx_StrIEq(colorEnv, "9")) return JKBSBX_COLOR_SILVER;
    }
    return jkBotSbx_DefaultBotColor(botName);
}

/* Extract SBX color index (0..9) from an ignited blade or swing-fan mesh filename
 * (e.g., sabg-r.3do, ls_sabg-r.3do, 2x_sabg-r.3do, sabgfan-r1.3do, ls_sabg-dr.3do).
 * Strictly distinguishes pure RED ("-r.3do"/"-r1.3do") from Dark Red ("-dr.3do").
 * Returns -1 for unlit hilt meshes or unknown models. */
static inline int jkBotSbx_MeshColor(const char *meshName)
{
    if (!meshName || !*meshName) return -1;
    const char *dot = strrchr(meshName, '.');
    if (!dot || !jkBotSbx_StrIEq(dot, ".3do")) return -1;
    const char *dash = NULL;
    for (const char *p = meshName; p < dot; p++) {
        if (*p == '-') dash = p;
    }
    if (!dash) return -1;
    const char *tag = dash + 1;
    size_t len = (size_t)(dot - tag);
    while (len > 1 && isdigit((unsigned char)tag[len - 1])) len--;
    if (len == 1) {
        int c = tolower((unsigned char)tag[0]);
        switch (c) {
            case 'g': return JKBSBX_COLOR_GREEN;
            case 'y': return JKBSBX_COLOR_YELLOW;
            case 'o': return JKBSBX_COLOR_ORANGE;
            case 'b': return JKBSBX_COLOR_BLUE;
            case 'r': return JKBSBX_COLOR_RED;
            case 'p': return JKBSBX_COLOR_PURPLE;
            case 's': return JKBSBX_COLOR_SILVER;
            default: return -1;
        }
    }
    if (len == 2) {
        int c0 = tolower((unsigned char)tag[0]), c1 = tolower((unsigned char)tag[1]);
        if (c0 == 'd' && c1 == 'r') return JKBSBX_COLOR_DRED;
        if (c0 == 'd' && c1 == 'p') return JKBSBX_COLOR_DPURPLE;
        if (c0 == 'l' && c1 == 'b') return JKBSBX_COLOR_LBLUE;
    }
    return -1;
}

static inline int jkBotSbx_IsRedMesh(const char *meshName)
{
    return jkBotSbx_MeshColor(meshName) == JKBSBX_COLOR_RED;
}

/* True iff the SBX saber is genuinely ignited (not a stale JKFLAG_SABERON left over
 * after respawn while weap_saber/weap_longsaber swapped back to an unlit hilt mesh
 * like sabg-jerec.3do / ls_sabg.3do). */
static inline int jkBotSbx_IsLitMesh(uint32_t jkFlags, const char *meshName)
{
    if (!jkBotSbx_IsLit(jkFlags)) return 0;
    if (meshName && *meshName) return jkBotSbx_MeshColor(meshName) >= 0;
    return 1;
}

/* Number of Bin 45 (glowcolor.cog -> user4) pulses needed to reach wantColor. */
static inline int jkBotSbx_ColorStepsNeeded(int curColor, int wantColor)
{
    if (wantColor < 0 || wantColor >= JKBSBX_COLOR_COUNT) return 0;
    if (curColor < 0 || curColor >= JKBSBX_COLOR_COUNT) return 1;
    return (wantColor - curColor + JKBSBX_COLOR_COUNT) % JKBSBX_COLOR_COUNT;
}

static inline int jkBotSbx_ParseStyle(const char *s)
{
    if (!s || !*s || jkBotSbx_StrIEq(s, "auto")) return JKBSBX_STYLE_AUTO;
    if (jkBotSbx_StrIEq(s, "dual-reverse") || jkBotSbx_StrIEq(s, "dual_reverse") ||
        jkBotSbx_StrIEq(s, "reverse") || jkBotSbx_StrIEq(s, "reverse-dual") ||
        jkBotSbx_StrIEq(s, "reverse_dual") || jkBotSbx_StrIEq(s, "rg"))
        return JKBSBX_STYLE_REVERSE_DUAL;
    if (jkBotSbx_StrIEq(s, "dual-boc") || jkBotSbx_StrIEq(s, "dual_boc") ||
        jkBotSbx_StrIEq(s, "boc") || jkBotSbx_StrIEq(s, "boc-dual") ||
        jkBotSbx_StrIEq(s, "boc_dual"))
        return JKBSBX_STYLE_BOC_DUAL;
    if (jkBotSbx_StrIEq(s, "dual-ja") || jkBotSbx_StrIEq(s, "dual_ja") ||
        jkBotSbx_StrIEq(s, "ja") || jkBotSbx_StrIEq(s, "academy") ||
        jkBotSbx_StrIEq(s, "dual-academy") || jkBotSbx_StrIEq(s, "dual_academy") ||
        jkBotSbx_StrIEq(s, "academy-dual") || jkBotSbx_StrIEq(s, "academy_dual") ||
        jkBotSbx_StrIEq(s, "jarkai"))
        return JKBSBX_STYLE_ACADEMY_DUAL;
    if (jkBotSbx_StrIEq(s, "dual") || jkBotSbx_StrIEq(s, "dualsabers"))
        return JKBSBX_STYLE_DUAL_ANY;
    if (jkBotSbx_StrIEq(s, "staff-maul") || jkBotSbx_StrIEq(s, "staff_maul") ||
        jkBotSbx_StrIEq(s, "staff") || jkBotSbx_StrIEq(s, "maul") ||
        jkBotSbx_StrIEq(s, "maul-staff") || jkBotSbx_StrIEq(s, "maul_staff"))
        return JKBSBX_STYLE_MAUL_STAFF;
    if (jkBotSbx_StrIEq(s, "staff-sariss") || jkBotSbx_StrIEq(s, "staff_sariss") ||
        jkBotSbx_StrIEq(s, "sariss") || jkBotSbx_StrIEq(s, "sariss-staff") ||
        jkBotSbx_StrIEq(s, "sariss_staff"))
        return JKBSBX_STYLE_SARISS_STAFF;
    if (jkBotSbx_StrIEq(s, "lily-staff") || jkBotSbx_StrIEq(s, "lily_staff"))
        return JKBSBX_STYLE_LILY_STAFF;
    if (jkBotSbx_StrIEq(s, "single-classic") || jkBotSbx_StrIEq(s, "single_classic"))
        return JKBSBX_STYLE_SINGLE_CLASSIC;
    if (jkBotSbx_StrIEq(s, "single-kyle") || jkBotSbx_StrIEq(s, "single_kyle"))
        return JKBSBX_STYLE_SINGLE_KYLE;
    if (jkBotSbx_StrIEq(s, "single-ninja") || jkBotSbx_StrIEq(s, "single_ninja"))
        return JKBSBX_STYLE_SINGLE_NINJA;
    if (jkBotSbx_StrIEq(s, "single-jerec") || jkBotSbx_StrIEq(s, "single_jerec"))
        return JKBSBX_STYLE_SINGLE_JEREC;
    if (jkBotSbx_StrIEq(s, "single-sariss") || jkBotSbx_StrIEq(s, "single_sariss"))
        return JKBSBX_STYLE_SINGLE_SARISS;
    if (jkBotSbx_StrIEq(s, "single")) return JKBSBX_STYLE_SINGLE;
    if (jkBotSbx_StrIEq(s, "long-kyle") || jkBotSbx_StrIEq(s, "long_kyle"))
        return JKBSBX_STYLE_LONG_KYLE;
    if (jkBotSbx_StrIEq(s, "long-ninja") || jkBotSbx_StrIEq(s, "long_ninja"))
        return JKBSBX_STYLE_LONG_NINJA;
    if (jkBotSbx_StrIEq(s, "long-jerec") || jkBotSbx_StrIEq(s, "long_jerec"))
        return JKBSBX_STYLE_LONG_JEREC;
    if (jkBotSbx_StrIEq(s, "long-sariss") || jkBotSbx_StrIEq(s, "long_sariss"))
        return JKBSBX_STYLE_LONG_SARISS;
    if (jkBotSbx_StrIEq(s, "long-classic") || jkBotSbx_StrIEq(s, "long_classic"))
        return JKBSBX_STYLE_LONG_CLASSIC;
    if (jkBotSbx_StrIEq(s, "long")) return JKBSBX_STYLE_LONG;
    return JKBSBX_STYLE_AUTO;
}

/* Classify active stance across ALL THREE SBX saber weapons (5, 10, 9). */
static inline int jkBotSbx_ClassifyStance(int curWeapon, uint32_t jkFlags,
                                          int hasSecondHilt, const char *puppetName)
{
    if (curWeapon == JKBSBX_WEAP_SITH) {
        if (jkBotSbx_HasReverseGripFlags(jkFlags)) return JKBSBX_STANCE_REVERSE_DUAL;
        if (jkBotSbx_PupNameEq(puppetName, "ky_rg.pup") ||
            jkBotSbx_PupNameEq(puppetName, "ky_rgd.pup"))
            return JKBSBX_STANCE_REVERSE_DUAL;
        /* Check Academy Dual (ky_ja.pup) BEFORE hasSecondHilt, since Academy Dual also equips 2 hilts! */
        if (jkBotSbx_PupNameEq(puppetName, "ky_ja.pup"))
            return JKBSBX_STANCE_ACADEMY_DUAL;
        if (hasSecondHilt || jkBotSbx_PupNameEq(puppetName, "ky_bo.pup"))
            return JKBSBX_STANCE_BOC_DUAL;
        if (jkBotSbx_PupNameEq(puppetName, "ky_ls2.pup"))
            return JKBSBX_STANCE_SARISS_STAFF;
        return JKBSBX_STANCE_MAUL_STAFF;
    }
    if (curWeapon == JKBSBX_WEAP_SINGLE) {
        if (jkBotSbx_PupNameEq(puppetName, "ky.pup"))     return JKBSBX_SINGLE_CLASSIC;
        if (jkBotSbx_PupNameEq(puppetName, "ky_ext.pup")) return JKBSBX_SINGLE_KYLE;
        if (jkBotSbx_PupNameEq(puppetName, "ky_nk.pup"))  return JKBSBX_SINGLE_NINJA;
        if (jkBotSbx_PupNameEq(puppetName, "ky_je.pup"))  return JKBSBX_SINGLE_JEREC;
        if (jkBotSbx_PupNameEq(puppetName, "ky_sa.pup"))  return JKBSBX_SINGLE_SARISS;
        return JKBSBX_STANCE_UNKNOWN;
    }
    if (curWeapon == JKBSBX_WEAP_LONG) {
        if (jkBotSbx_PupNameEq(puppetName, "ky_ext.pup")) return JKBSBX_LONG_KYLE;
        if (jkBotSbx_PupNameEq(puppetName, "ky_nk.pup"))  return JKBSBX_LONG_NINJA;
        if (jkBotSbx_PupNameEq(puppetName, "ky_je.pup"))  return JKBSBX_LONG_JEREC;
        if (jkBotSbx_PupNameEq(puppetName, "ky_sa.pup"))  return JKBSBX_LONG_SARISS;
        if (jkBotSbx_PupNameEq(puppetName, "ky.pup"))     return JKBSBX_LONG_CLASSIC;
        return JKBSBX_STANCE_UNKNOWN;
    }
    return JKBSBX_STANCE_UNKNOWN;
}

static inline int jkBotSbx_ClassifySithStance(int curWeapon, uint32_t jkFlags,
                                              int hasSecondHilt, const char *puppetName)
{
    if (curWeapon != JKBSBX_WEAP_SITH) return JKBSBX_STANCE_UNKNOWN;
    return jkBotSbx_ClassifyStance(curWeapon, jkFlags, hasSecondHilt, puppetName);
}

static inline int jkBotSbx_StyleIsSingle(int stylePref)
{
    return stylePref == JKBSBX_STYLE_SINGLE ||
           (stylePref >= JKBSBX_STYLE_SINGLE_CLASSIC && stylePref <= JKBSBX_STYLE_SINGLE_SARISS);
}

static inline int jkBotSbx_StyleIsLong(int stylePref)
{
    return stylePref == JKBSBX_STYLE_LONG ||
           (stylePref >= JKBSBX_STYLE_LONG_KYLE && stylePref <= JKBSBX_STYLE_LONG_CLASSIC);
}

static inline int jkBotSbx_TargetWeapon(int stylePref, int isLilitari,
                                        int hasSith, int hasLong, int hasSingle,
                                        int inFormalDuel)
{
    if (inFormalDuel) return hasSingle ? JKBSBX_WEAP_SINGLE : (hasSith ? JKBSBX_WEAP_SITH : JKBSBX_WEAP_LONG);
    if (jkBotSbx_StyleIsSingle(stylePref) && hasSingle) return JKBSBX_WEAP_SINGLE;
    if (jkBotSbx_StyleIsLong(stylePref) && hasLong) return JKBSBX_WEAP_LONG;
    if (hasSith && (isLilitari || !jkBotSbx_StyleIsSingle(stylePref))) return JKBSBX_WEAP_SITH;
    if (hasSingle) return JKBSBX_WEAP_SINGLE;
    if (hasLong) return JKBSBX_WEAP_LONG;
    return JKBSBX_WEAP_SINGLE;
}

static inline int jkBotSbx_PreferredSithStance(int stylePref, int isLilitari,
                                               int hasDualAddon, int dualRetargetLive,
                                               int lifeIndex)
{
    int canDual = hasDualAddon && dualRetargetLive;
    int idx = lifeIndex < 0 ? 0 : lifeIndex;
    switch (stylePref) {
        case JKBSBX_STYLE_REVERSE_DUAL:
            return canDual ? JKBSBX_STANCE_REVERSE_DUAL : JKBSBX_STANCE_MAUL_STAFF;
        case JKBSBX_STYLE_BOC_DUAL:
            return canDual ? JKBSBX_STANCE_BOC_DUAL : JKBSBX_STANCE_SARISS_STAFF;
        case JKBSBX_STYLE_ACADEMY_DUAL:
            return canDual ? JKBSBX_STANCE_ACADEMY_DUAL : JKBSBX_STANCE_MAUL_STAFF;
        case JKBSBX_STYLE_MAUL_STAFF:
            return JKBSBX_STANCE_MAUL_STAFF;
        case JKBSBX_STYLE_SARISS_STAFF:
            return JKBSBX_STANCE_SARISS_STAFF;
        case JKBSBX_STYLE_DUAL_ANY: {
            if (!canDual) return (idx & 1) ? JKBSBX_STANCE_SARISS_STAFF : JKBSBX_STANCE_MAUL_STAFF;
            static const int dualRing[3] = {
                JKBSBX_STANCE_BOC_DUAL, JKBSBX_STANCE_ACADEMY_DUAL, JKBSBX_STANCE_REVERSE_DUAL
            };
            return dualRing[idx % 3];
        }
        case JKBSBX_STYLE_LILY_STAFF:
            return jkBotSbx_LilitariSithStance(canDual, lifeIndex);
        default: break;
    }
    if (isLilitari) return jkBotSbx_LilitariSithStance(canDual, lifeIndex);
    if (canDual) return (idx & 1) ? JKBSBX_STANCE_BOC_DUAL : JKBSBX_STANCE_REVERSE_DUAL;
    return JKBSBX_STANCE_MAUL_STAFF;
}

typedef struct jkBotSbxLoadoutPlan {
    int weapon; /* 5, 9, or 10 */
    int stance; /* 0..3 for Wep 5; 0..4 for Wep 9 / Wep 10 */
    int color;  /* 0..9 */
} jkBotSbxLoadoutPlan;

static inline void jkBotSbx_ResolveLoadout(int stylePref, const char *botName,
                                           const char *colorEnv,
                                           int hasSith, int hasLong, int hasSingle,
                                           int hasDualAddon, int dualRetargetLive,
                                           int lifeIndex, int inFormalDuel,
                                           jkBotSbxLoadoutPlan *out)
{
    int defWep = JKBSBX_WEAP_SITH, defStance = JKBSBX_STANCE_MAUL_STAFF, defCol = JKBSBX_COLOR_GREEN;
    jkBotSbx_DefaultBotProfile(botName, hasDualAddon, dualRetargetLive, lifeIndex,
                               &defWep, &defStance, &defCol);
    int color = jkBotSbx_ParseColor(colorEnv, botName);
    int canDual = hasDualAddon && dualRetargetLive;
    int wep = defWep;
    int stance = defStance;

    if (inFormalDuel) {
        wep = hasSingle ? JKBSBX_WEAP_SINGLE : (hasSith ? JKBSBX_WEAP_SITH : JKBSBX_WEAP_LONG);
        if (wep == JKBSBX_WEAP_SINGLE) {
            if (stylePref >= JKBSBX_STYLE_SINGLE_CLASSIC && stylePref <= JKBSBX_STYLE_SINGLE_SARISS)
                stance = stylePref - JKBSBX_STYLE_SINGLE_CLASSIC;
            else if (defWep == JKBSBX_WEAP_SINGLE)
                stance = defStance;
            else
                stance = JKBSBX_SINGLE_CLASSIC;
        } else {
            stance = 0;
        }
        out->weapon = wep;
        out->stance = stance;
        out->color = color;
        return;
    }

    switch (stylePref) {
        case JKBSBX_STYLE_AUTO:
            wep = defWep;
            stance = defStance;
            break;
        case JKBSBX_STYLE_REVERSE_DUAL:
        case JKBSBX_STYLE_BOC_DUAL:
        case JKBSBX_STYLE_ACADEMY_DUAL:
        case JKBSBX_STYLE_MAUL_STAFF:
        case JKBSBX_STYLE_SARISS_STAFF:
        case JKBSBX_STYLE_DUAL_ANY:
        case JKBSBX_STYLE_LILY_STAFF:
            wep = JKBSBX_WEAP_SITH;
            stance = jkBotSbx_PreferredSithStance(stylePref, jkBotSbx_IsLilitari(botName),
                                                  hasDualAddon, dualRetargetLive, lifeIndex);
            break;
        case JKBSBX_STYLE_SINGLE:
            wep = JKBSBX_WEAP_SINGLE;
            stance = (defWep == JKBSBX_WEAP_SINGLE) ? defStance : JKBSBX_SINGLE_CLASSIC;
            break;
        case JKBSBX_STYLE_SINGLE_CLASSIC:
        case JKBSBX_STYLE_SINGLE_KYLE:
        case JKBSBX_STYLE_SINGLE_NINJA:
        case JKBSBX_STYLE_SINGLE_JEREC:
        case JKBSBX_STYLE_SINGLE_SARISS:
            wep = JKBSBX_WEAP_SINGLE;
            stance = stylePref - JKBSBX_STYLE_SINGLE_CLASSIC;
            break;
        case JKBSBX_STYLE_LONG:
            wep = JKBSBX_WEAP_LONG;
            stance = (defWep == JKBSBX_WEAP_LONG) ? defStance : JKBSBX_LONG_KYLE;
            break;
        case JKBSBX_STYLE_LONG_KYLE:
        case JKBSBX_STYLE_LONG_NINJA:
        case JKBSBX_STYLE_LONG_JEREC:
        case JKBSBX_STYLE_LONG_SARISS:
        case JKBSBX_STYLE_LONG_CLASSIC:
            wep = JKBSBX_WEAP_LONG;
            stance = stylePref - JKBSBX_STYLE_LONG_KYLE;
            break;
        default:
            wep = defWep;
            stance = defStance;
            break;
    }

    if ((wep == JKBSBX_WEAP_SITH && !hasSith) ||
        (wep == JKBSBX_WEAP_LONG && !hasLong) ||
        (wep == JKBSBX_WEAP_SINGLE && !hasSingle)) {
        if (hasSingle) {
            wep = JKBSBX_WEAP_SINGLE;
            stance = (defWep == JKBSBX_WEAP_SINGLE) ? defStance : JKBSBX_SINGLE_CLASSIC;
        } else if (hasSith) {
            wep = JKBSBX_WEAP_SITH;
            stance = canDual ? JKBSBX_STANCE_SARISS_STAFF : JKBSBX_STANCE_MAUL_STAFF;
        } else if (hasLong) {
            wep = JKBSBX_WEAP_LONG;
            stance = (defWep == JKBSBX_WEAP_LONG) ? defStance : JKBSBX_LONG_KYLE;
        } else {
            wep = JKBSBX_WEAP_SINGLE;
            stance = JKBSBX_SINGLE_CLASSIC;
        }
    }

    out->weapon = wep;
    out->stance = stance;
    out->color = color;
}

static inline float jkBotSbx_BladeLength(int weapon)
{
    if (weapon == JKBSBX_WEAP_LONG) return 0.246f;
    return 0.123f;
}

static inline float jkBotSbx_ContactReach(int weapon, float bodyRadius)
{
    float body = bodyRadius < 0.08f ? 0.08f : bodyRadius > 0.20f ? 0.20f : bodyRadius;
    return body + (weapon == JKBSBX_WEAP_LONG ? 0.26f : 0.16f);
}

/* SBX Force power costs (weap_sithsaber.cog:727-729, force_push.cog:72-74, force_speed.cog:55-57). */
static inline float jkBotSbx_SaberThrowCost(int jediRank)
{
    if (jediRank <= 1) return 30.0f;
    if (jediRank == 2) return 70.0f;
    return 100.0f;
}

static inline float jkBotSbx_PushCost(int jediRank)
{
    if (jediRank <= 1) return 30.0f;
    if (jediRank == 2) return 50.0f;
    return 60.0f;
}

static inline float jkBotSbx_SpeedDrainPerSec(int jediRank)
{
    if (jediRank <= 1) return 10.0f;
    if (jediRank == 2) return 15.0f;
    return 20.0f;
}

static inline float jkBotSbx_SaberThrowMaxRange(int weapon)
{
    return weapon == JKBSBX_WEAP_LONG ? 1.06f : 0.96f;
}

/* In FF SBX games, Force Saber Throw (Bin 37) replaces Force Lightning (32) and Force Throw (30). */
static inline int jkBotSbx_ForceReplacedBySaberThrow(int bin, int sbxActive,
                                                     int forceEnabled, int hasSaberThrow)
{
    if (!sbxActive || !forceEnabled || !hasSaberThrow) return 0;
    return bin == 30 /* SITHBIN_F_THROW */ || bin == 32 /* SITHBIN_F_LIGHTNING */;
}

/* Upgraded SBX Force Speed ON gate (v168 void-mana preservation paired with ShouldToggleOffPowerEx):
 *  - Midair ledge recovery: ON >= 140 mana (never burn < 140 survival mana on 0.3x mid-air Speed!)
 *  - Near void (<= 1.35u):  ON >= 100 mana (100 - 20 = 80 >= manaFloorNearVoid)
 *  - Active combat/chase:   ON >= 45 mana
 *  - Roaming / traversal:   ON >= 60 mana */
static inline int jkBotSbx_WantSpeedOnEx(float mana, float selfHealth,
                                         int hasTarget, int inLedgeRecovery,
                                         int nearVoid)
{
    (void)selfHealth;
    if (inLedgeRecovery) return mana >= 140.0f;
    if (nearVoid) return mana >= 100.0f;
    if (hasTarget) return mana >= 45.0f;
    return mana >= 60.0f;
}

static inline int jkBotSbx_WantSpeedOn(float mana, float selfHealth,
                                       int hasTarget, int inLedgeRecovery)
{
    return jkBotSbx_WantSpeedOnEx(mana, selfHealth, hasTarget, inLedgeRecovery, 0);
}

/* SBX toggleable Force power shutoff rule (Speed 22, Seeing 23, Persuasion 26, Absorb 28,
 * Deadly Sight 34 all drain mana/sec continuously until toggled OFF).
 * v168: raises all nearVoid shutoff floors to 80.0f (100 ON / 80 OFF clean 20-mana hysteresis). */
static inline int jkBotSbx_ShouldToggleOffPowerEx(int bin, float mana, float selfHealth,
                                                  int hasTarget, int targetInLos, float targetDist,
                                                  int forceThreat, int gripped, int needsSeeing,
                                                  int nearVoid)
{
    switch (bin) {
        case 22: /* SITHBIN_F_SPEED: ON >= 100 near void / >= 60 roam / >= 45 chase; OFF < 80 near void, < 25 chase >0.95u, < 35 roam/close */
            if (nearVoid) return mana < 80.0f;
            if (hasTarget && targetDist > 0.95f) return mana < 25.0f;
            return mana < 35.0f;
        case 28: /* SITHBIN_F_ABSORB (20/s): ON >= 110 (or >= 35 gripped), OFF when threat gone or low mana */
            if (gripped) return mana < 25.0f;
            if (nearVoid && mana < 80.0f) return 1;
            return !forceThreat || mana < 80.0f;
        case 23: /* SITHBIN_F_SEEING (15/s): ON >= 100, OFF when not needed or low mana */
            if (nearVoid && mana < 80.0f) return 1;
            return !needsSeeing || mana < 60.0f;
        case 26: /* SITHBIN_F_PERSUASION (25/s): ON >= 110, OFF once healthy or low mana */
            if (nearVoid && mana < 80.0f) return 1;
            return selfHealth >= 55.0f || mana < 60.0f;
        case 34: /* SITHBIN_F_DEADLYSIGHT (55/s): ON >= 200, OFF when no close LOS foe or low mana */
            if (nearVoid && mana < 80.0f) return 1;
            return !hasTarget || !targetInLos || targetDist > 3.60f || mana < 120.0f;
        default:
            return 0;
    }
}

/* Active drain shutoff inside Bot_SbxLedgeRecovery while airborne over void:
 * immediately kills Deadly Sight (34), Persuasion (26), Seeing (23), trims Absorb (28)
 * below 140 (or 40 if gripped), and drops Speed (22) below 100 (140 ON / 100 OFF hysteresis). */
static inline int jkBotSbx_ShouldToggleOffInVoidRecovery(int bin, float mana, int gripped)
{
    switch (bin) {
        case 34: /* SITHBIN_F_DEADLYSIGHT */
        case 26: /* SITHBIN_F_PERSUASION */
        case 23: /* SITHBIN_F_SEEING */
            return 1;
        case 28: /* SITHBIN_F_ABSORB */
            return gripped ? (mana < 40.0f) : (mana < 140.0f);
        case 22: /* SITHBIN_F_SPEED */
            return mana < 100.0f;
        default:
            return 0;
    }
}

/* Effective SBX Force Destruction (+force_dest1..4) blast range.
 * Uses live template explosionParams.range when valid in (0.05, 3.00], else 0.50*rank. */
static inline float jkBotSbx_DestructionBlastRange(int rank, float liveTemplateRange)
{
    if (liveTemplateRange > 0.05f && liveTemplateRange <= 3.00f)
        return liveTemplateRange;
    if (rank < 1) rank = 1;
    if (rank > 4) rank = 4;
    return 0.50f * (float)rank;
}

/* Blast-safe Dark Side Force Destruction (Bin 33, cost=250, binWait=2.75s, autoAimFOV=10 deg)
 * decision gate for SBX. Respects live explosionParams.range & 0x40 shooter-immunity flag,
 * nearVoid mana reserve (250 + manaFloorNearVoid = 330), Absorb veto, +-10 deg cone clearance,
 * and lateral target speed envelope. */
static inline int jkBotSbx_DestructionAllowed(int destRank, int activated, int binWaitReady,
                                              int grounded, int navJumpActive, int underwater,
                                              int inFormalDuel, float mana, int nearVoid,
                                              float manaFloorNearVoid, float selfHealth,
                                              float targetHealth, float targetDist,
                                              float targetLatSpeed, int targetImmobile,
                                              float aimErrorDeg, int hasLos,
                                              int enemyAbsorbing, float effBlastRange,
                                              int shooterImmune, int splashSafe,
                                              float forwardClearDist, float cone10MinClearDist)
{
    if (inFormalDuel || destRank < 1 || activated || !binWaitReady) return 0;
    if (!grounded || navJumpActive || underwater || !hasLos || enemyAbsorbing || !splashSafe) return 0;

    float minMana;
    if (nearVoid && manaFloorNearVoid > 0.0f) {
        minMana = 250.0f + manaFloorNearVoid; /* 330.0f -> leaves >= 80 mana near void */
    } else {
        minMana = (targetHealth > 0.0f && targetHealth <= 80.0f) ? 265.0f : 275.0f;
    }
    if (mana < minMana) return 0;

    float minDist, needFwd, needCone;
    if (shooterImmune) {
        /* 0x40 SITHEXPLOSION_FLAG_NO_DAMAGE_TO_SHOOTER (stock JK1MP/Bespin/JHS): 0 self splash! */
        minDist = 1.65f;
        needFwd = 1.65f;
        needCone = 1.45f;
    } else {
        if (selfHealth < (effBlastRange > 1.0f ? 65.0f : 45.0f)) return 0;
        minDist = effBlastRange + 0.55f;
        if (minDist < 2.15f) minDist = 2.15f;
        needFwd = minDist;
        needCone = effBlastRange + 0.85f;
        if (needCone < 1.75f) needCone = 1.75f;
    }

    float maxDist = (targetImmobile || targetLatSpeed < 0.50f) ? 6.20f
                  : (targetLatSpeed <= 1.35f ? 5.40f : 4.60f);
    if (targetDist < minDist || targetDist > maxDist || aimErrorDeg > 7.5f) return 0;

    if (forwardClearDist < needFwd || cone10MinClearDist < needCone) return 0;

    return 1;
}

static inline int jkBotSbx_ShouldToggleOffPower(int bin, float mana, float selfHealth,
                                                int hasTarget, int targetInLos, float targetDist,
                                                int forceThreat, int gripped, int needsSeeing)
{
    return jkBotSbx_ShouldToggleOffPowerEx(bin, mana, selfHealth, hasTarget, targetInLos,
                                           targetDist, forceThreat, gripped, needsSeeing, 0);
}

/* Decision gate for SBX Force Saber Throw (Bin 37 = ACTIVATE14).
 * Uses jkEnableSaber (saber damage 16, NOT Force 0x8), so it bypasses enemy Absorb. */
static inline int jkBotSbx_SaberThrowAllowed(int curWeapon, int drawingSaber, int activated,
                                             int binWaitReady, float mana, int jediRank,
                                             int hasSurge, float dist, float aimErrorDeg,
                                             int hasLos, int enemyAbsorbing,
                                             int selfAbsorbDown, int absorbReserveOn,
                                             float enemyHealth, float sepRate,
                                             int inFormalDuel)
{
    (void)enemyAbsorbing;
    (void)hasSurge;
    if (inFormalDuel || !jkBotSbx_IsSaberWeapon(curWeapon)) return 0;
    if (drawingSaber || activated || !binWaitReady) return 0;
    if (!hasLos || aimErrorDeg > 22.0f) return 0;
    float maxRange = jkBotSbx_SaberThrowMaxRange(curWeapon);
    float minRange = (enemyHealth > 0.0f && enemyHealth <= 60.0f) || sepRate > 0.15f ? 0.28f : 0.34f;
    if (dist < minRange || dist > maxRange) return 0;
    float cost = jkBotSbx_SaberThrowCost(jediRank);
    float need = cost + ((selfAbsorbDown && absorbReserveOn) ? 25.0f : 0.0f);
    if (mana < need) return 0;
    return 1;
}

/* Decision gate for SBX Force Push (Bin 38 = ACTIVATE15, range rank/4 = 1.0 JKU, 80-deg cone).
 * ledgeTier: 2 = lethal ringout (60 mana!), 1 = high-ledge knockoff >=1.15u / air drop >=0.75u (80 mana!),
 * 0 = routine close-range spacing push (150 mana, or 80 mana when selfHealth < 35). */
static inline int jkBotSbx_PushAllowed(int pushRank, int activated, int binWaitReady,
                                       float mana, int jediRank, int hasSurge,
                                       float dist, float aimErrorDeg, int hasLos,
                                       int enemyAbsorbing, int ledgeTier,
                                       float selfHealth, int inFormalDuel)
{
    (void)hasSurge;
    if (inFormalDuel || pushRank < 1 || activated || !binWaitReady) return 0;
    if (!hasLos || enemyAbsorbing || aimErrorDeg > 28.0f) return 0;
    float maxRange = 0.25f * (float)(pushRank > 4 ? 4 : pushRank) - 0.04f;
    if (dist <= 0.05f || dist > maxRange) return 0;
    float cost = jkBotSbx_PushCost(jediRank);
    float minMana = (ledgeTier >= 2) ? cost
                  : (ledgeTier >= 1 || selfHealth < 35.0f) ? (cost + 20.0f)
                  : (cost + 90.0f);
    if (mana < minMana) return 0;
    return ledgeTier >= 1 || selfHealth < 35.0f || dist < 0.55f;
}

typedef struct jkBotSbxThrowPlan {
    int fire;          /* 1 = throw saber, 0 = skip */
    int dir;           /* JKBSBX_THROW_FWD / LEFT / RIGHT / BACK */
    float wantForward; /* exact thrust.y for weap_*.cog throw: */
    float wantSlide;   /* exact thrust.x for weap_*.cog throw: */
    int curveSide;     /* +1 = saberthrowl (+X right hook), -1 = saberthrowr (-X left hook), 0 = straight */
} jkBotSbxThrowPlan;

/* Plane-gated 5-direction SBX Force Saber Throw planner (P2 & P3):
 *  - Horizontal plane gate: |predDz| <= 0.18f (player->orient has 0 pitch in jkSaber.c:591!)
 *  - Boc/RG Dual (bocStance==1, 1-hit cap): skip unless targetHealth <= 50 && !enemyGuarding
 *  - Frontal blocker (0.46..0.88): curved saberthrowl (+X hook) / saberthrowr (-X hook)
 *  - Rusher (closingSpeed > 0.35 at 0.45..0.76): retreat saberthrow back
 *  - Open / fleeing / post-knockback combo: saberthrowf */
static inline void jkBotSbx_PlanSaberThrow(int curWeapon, int stance, int drawingSaber,
                                           int activated, int binWaitReady,
                                           float mana, int jediRank,
                                           float dist, float aimErrorDeg, int hasLos,
                                           float selfZ, float targetZ, float targetVz,
                                           int selfAbsorbDown, int absorbReserveOn,
                                           int enemyGuarding, float enemyFacingMeDot,
                                           float targetHealth, float closingSpeed,
                                           int clearLeft, int clearRight,
                                           int postKnockback, int inFormalDuel,
                                           jkBotSbxThrowPlan *out)
{
    memset(out, 0, sizeof(*out));
    if (inFormalDuel || !jkBotSbx_IsSaberWeapon(curWeapon)) return;
    if (drawingSaber || activated || !binWaitReady) return;
    if (!hasLos || aimErrorDeg > 22.0f) return;

    /* 1. Horizontal plane gate (player->orient has zero pitch!). */
    float predDz = (targetZ + targetVz * 0.55f) - selfZ;
    if (fabsf(predDz) > 0.18f) return;

    /* 2. Boc/RG Dual (bocStance == 1) caps throws at 1 hit (50 dmg): skip unless open finisher! */
    if (curWeapon == JKBSBX_WEAP_SITH && stance >= JKBSBX_STANCE_BOC_DUAL) {
        if (!(targetHealth > 0.0f && targetHealth <= 50.0f && !enemyGuarding)) return;
    }

    /* 3. Mana check (keep exact COG-verified 30/70/100 cost!). */
    float cost = jkBotSbx_SaberThrowCost(jediRank);
    float need = postKnockback ? cost : (cost + ((selfAbsorbDown && absorbReserveOn) ? 25.0f : 0.0f));
    if (mana < need) return;

    float maxRange = jkBotSbx_SaberThrowMaxRange(curWeapon);
    if (dist < 0.42f || dist > maxRange) return;

    /* 4. Frontal blocker (0.46..0.88): curved saberthrowl (+X right hook) or saberthrowr (-X left hook)! */
    if (enemyGuarding && enemyFacingMeDot >= 0.71f && dist >= 0.46f && dist <= 0.88f) {
        if (clearRight) {
            out->fire = 1;
            out->dir = JKBSBX_THROW_LEFT;  /* T_x < -0.1 -> saberthrowl.key (+X right hook!) */
            out->wantForward = 0.0f;
            out->wantSlide = -1.0f;
            out->curveSide = 1;
            return;
        }
        if (clearLeft) {
            out->fire = 1;
            out->dir = JKBSBX_THROW_RIGHT; /* T_x > +0.1 -> saberthrowr.key (-X left hook!) */
            out->wantForward = 0.0f;
            out->wantSlide = 1.0f;
            out->curveSide = -1;
            return;
        }
        if (!postKnockback) return; /* Dead-center throw into frontal blocker with walls on both sides */
    }

    /* 5. Post-knockback combo follow-up (Hook Kick / Force Push -> Saber Throw at 0.46..0.98). */
    if (postKnockback && dist >= 0.46f && dist <= maxRange) {
        out->fire = 1;
        out->dir = JKBSBX_THROW_FWD;
        out->wantForward = 1.0f;
        out->wantSlide = 0.0f;
        out->curveSide = 0;
        return;
    }

    /* 6. Retreating vs rusher (closingSpeed > 0.35 at 0.45..0.76): backward saberthrow.key. */
    if (closingSpeed > 0.35f && dist >= 0.45f && dist <= 0.76f) {
        out->fire = 1;
        out->dir = JKBSBX_THROW_BACK;
        out->wantForward = -1.0f;
        out->wantSlide = 0.0f;
        out->curveSide = 0;
        return;
    }

    /* 7. Open / fleeing / mid-long throw (safely outside 0.42 point-blank block-drop danger zone). */
    if (dist >= 0.50f || (targetHealth > 0.0f && targetHealth <= 60.0f && dist >= 0.44f)) {
        out->fire = 1;
        out->dir = JKBSBX_THROW_FWD;
        out->wantForward = 1.0f;
        out->wantSlide = 0.0f;
        out->curveSide = 0;
    }
}

typedef struct jkBotSbxAttackPlan {
    int fire;            /* 1 = press attack trigger, 0 = hold */
    int alternate;       /* 0 = FIRE1, 1 = FIRE2 */
    float wantForward;   /* continuous [-1.0, +1.0]: +-0.35f walk KYstab2/chop, -1.0f straight-back */
    float wantSlide;     /* continuous [-1.0, +1.0] */
    int wantFast;        /* 1 = force FAST=1 (run), 0 = force FAST=0 (analog walk!) */
    int wantDuck;        /* 1 = crouch low-hemisphere KYstab2 */
    int overrideAxes;    /* 1 = lock axes + fast + duck on trigger tick */
    int wantSpin;        /* -1/+1 = yaw impulse (|rotVel.y| > 200) for 360-deg Cyclone Spin */
    int pulseSingleTick; /* 1 = Staff 1-tick press + immediate release on tick 2 (deactivated: reset!) */
    int moveTag;         /* JKBSBX_ATK_* */
    float releaseSec;    /* cooldown before next pulse */
} jkBotSbxAttackPlan;

/* Carbon High Elite SBX saber attack planner (P0-B, P0-C):
 *  - Analog +-0.35f FAST=0 KYstab2 (0.468 c2c W9 / 0.345 c2c W10; works even with Force Speed ON!)
 *  - Straight-back counter-attacks (KYsabrb1/b2, ls_sabrb, rg_catch) — Long Saber NEVER charges <0.29
 *  - Staff 1-tick trigger pulse+release (deactivated: multi-hit reset) & wantForward=0.0f on FIRE2 (0% ls_stab!)
 *  - Boc Dual hard-bans sbxd_heavy (1.20s), sbxd_back (1.125s), rt_bochop (1.18s) -> 90%+ sbxd_left/right (0.462s)
 *  - Reverse Grip exploits 0.373-0.410 c2c via rg_highlow/rg_catch/rg_twinl/r, capping rg_hopspin <= 12% */
static inline void jkBotSbx_PlanSaberAttackEx(int weapon, int stance, float dist,
                                              float bodyRadius, float dz, int grounded,
                                              int underwater, int enemyGuarding,
                                              int enemyImmobile, int nearLedgeOrWater,
                                              int hopReady, int nearbyEnemies, int spinReady,
                                              int strafeSide, float closingSpeed,
                                              float facingDot, float enemyFacingMeDot,
                                              float selfHealth, float enemyHealth,
                                              int enemyWeapon, int swingCount,
                                              int flipDisarmed, jkBotSbxAttackPlan *out)
{
    memset(out, 0, sizeof(*out));
    if (!jkBotSbx_IsSaberWeapon(weapon)) return;
    int side = strafeSide >= 0 ? 1 : -1;
    int isStaff = (weapon == JKBSBX_WEAP_SITH &&
                   (stance == JKBSBX_STANCE_MAUL_STAFF || stance == JKBSBX_STANCE_SARISS_STAFF));

    /* P0-B: If nkfrontflip/nkbackflip emitted Marker 5 (disarming JKFLAG_SABERDAMAGE), immediately
     * pulse a fast FIRE1 tap within 0.75 JKU so Marker 4 re-arms blade collision before contact! */
    if (flipDisarmed && !underwater && dist <= 0.75f) {
        out->fire = 1;
        out->alternate = 0;
        out->overrideAxes = 1;
        out->wantFast = 1;
        out->pulseSingleTick = isStaff ? 1 : 0;
        out->releaseSec = 0.12f;
        if (weapon == JKBSBX_WEAP_SITH) {
            out->wantForward = 0.0f;
            out->wantSlide = 1.0f; /* ls_sabrr1 (0.50s) / sbxd_right (0.462s) / rg_twinr (0.475s) */
        } else {
            out->wantForward = 1.0f;
            out->wantSlide = 0.0f; /* KYsabrf1 (0.35s) */
        }
        return;
    }

    float contact = jkBotSbx_ContactReach(weapon, bodyRadius);
    float maxSwing = contact + (underwater ? 0.0f : 0.06f);
    if (!underwater) {
        if (weapon == JKBSBX_WEAP_LONG && maxSwing < 0.47f) maxSwing = 0.47f;
        else if (weapon == JKBSBX_WEAP_SINGLE && maxSwing < 0.35f) maxSwing = 0.35f;
        else if (weapon == JKBSBX_WEAP_SITH && stance == JKBSBX_STANCE_REVERSE_DUAL && maxSwing < 0.41f)
            maxSwing = 0.41f;
        else if (weapon == JKBSBX_WEAP_SITH &&
                 (stance == JKBSBX_STANCE_BOC_DUAL || stance == JKBSBX_STANCE_ACADEMY_DUAL) &&
                 maxSwing < 0.36f)
            maxSwing = 0.36f;
    }
    if (dist > maxSwing || fabsf(dz) > bodyRadius + 0.18f) return;

    out->fire = 1;
    out->wantFast = 1;
    out->releaseSec = 0.14f;

    if (underwater) {
        out->alternate = 0;
        return;
    }

    if (weapon == JKBSBX_WEAP_SITH) {
        if (stance == JKBSBX_STANCE_REVERSE_DUAL) {
            /* Reverse-Grip Dual (ky_rg.pup): full rotation across rg_highlow/rg_slash2,
             * rg_advance, rg_twinl/rg_twinr, rg_catch, rg_hopspin (~18% FIRE2), and rg_spinl/r! */
            if (grounded && spinReady && dist <= contact + 0.04f &&
                (nearbyEnemies >= 2 || (swingCount % 9 == 8))) {
                out->alternate = 0;
                out->overrideAxes = 1;
                out->wantForward = 0.0f;
                out->wantSlide = 0.0f;
                out->wantSpin = (nearbyEnemies >= 2 || (((swingCount / 8) & 1) != 0)) ? side : -side;
                out->releaseSec = 0.18f;
                return;
            }
            /* Hop-Spin heavy (rg_hopspin, FIRE2, ~18% via swingCount % 5 == 4). */
            if (grounded && !nearLedgeOrWater && hopReady && dist <= 0.36f &&
                (enemyImmobile || (swingCount % 5 == 4))) {
                out->alternate = 1;
                out->overrideAxes = 1;
                out->wantForward = 0.0f;
                out->wantSlide = 0.0f;
                out->releaseSec = 0.22f;
                return;
            }
            out->alternate = 0;
            out->overrideAxes = 1;
            out->wantFast = 1;
            /* Retreating scissor counter (rg_catch, 0.373 c2c). */
            if (dist >= 0.18f && dist <= 0.38f &&
                ((closingSpeed > 0.25f && (swingCount % 3 != 0)) || (swingCount % 5 == 3))) {
                out->wantForward = -1.0f;
                out->wantSlide = 0.0f;
                out->moveTag = JKBSBX_ATK_RETREAT;
                out->releaseSec = 0.15f;
                return;
            }
            /* Standing high-low / slash2 combo (rg_highlow / rg_slash2, 0.410 c2c!). */
            if (dist >= 0.34f || (dist >= 0.30f && (swingCount % 2 == 0)) || (swingCount % 4 == 0)) {
                out->wantForward = 0.0f;
                out->wantSlide = 0.0f;
                out->releaseSec = 0.15f;
                return;
            }
            /* Advancing lunge slash (rg_advance). */
            if (dist >= 0.27f && closingSpeed < 0.05f && (swingCount % 6 == 1)) {
                out->wantForward = 1.0f;
                out->wantSlide = 0.0f;
                out->releaseSec = 0.15f;
                return;
            }
            /* Alternating left & right twin slashes (rg_twinl / rg_twinr). */
            {
                float s = (swingCount & 1) ? 1.0f : -1.0f;
                out->wantForward = 0.0f;
                out->wantSlide = s;
                out->moveTag = (s < 0.0f) ? JKBSBX_ATK_XWRAP : JKBSBX_ATK_GENERIC;
            }
            return;
        }
        if (stance == JKBSBX_STANCE_ACADEMY_DUAL) {
            /* Academy Dual / Jar'Kai (ky_ja.pup): rotate cleanly across ja_slash1/ja_slash2,
             * ja_fwd flurry, alternating ja_left/ja_right, ja_backatk, ja_spinl/r, and
             * 360-deg cyclone vortex heavy (ja_heavy, FIRE2, ~18%)! */
            if (grounded && hopReady && dist <= 0.32f &&
                (enemyImmobile || nearbyEnemies >= 2 ||
                 (swingCount % 5 == 4) || (enemyGuarding && (swingCount % 6 == 5)))) {
                out->alternate = 1;
                out->overrideAxes = 1;
                out->wantForward = 0.0f;
                out->wantSlide = 0.0f;
                out->releaseSec = 0.22f;
                return;
            }
            if (grounded && spinReady && dist <= contact + 0.04f &&
                (nearbyEnemies >= 2 || (swingCount % 8 == 7))) {
                out->alternate = 0;
                out->overrideAxes = 1;
                out->wantForward = 0.0f;
                out->wantSlide = 0.0f;
                out->wantSpin = (nearbyEnemies >= 2 || (((swingCount / 8) & 1) != 0)) ? side : -side;
                out->releaseSec = 0.20f;
                return;
            }
            out->alternate = 0;
            out->overrideAxes = 1;
            out->wantFast = 1;
            if ((closingSpeed > 0.30f && dist <= 0.33f && (swingCount % 3 != 0)) ||
                (dist < 0.24f && (swingCount % 5 == 3))) {
                out->wantForward = -1.0f; /* ja_backatk */
                out->wantSlide = 0.0f;
                out->moveTag = JKBSBX_ATK_RETREAT;
                out->releaseSec = 0.16f;
                return;
            }
            if ((swingCount % 4 == 0) || (dist <= 0.24f && (swingCount % 3 == 0))) {
                out->wantForward = 0.0f; /* ja_slash1 / ja_slash2 standing combo */
                out->wantSlide = 0.0f;
                out->releaseSec = 0.15f;
                return;
            }
            if (dist >= 0.26f && (swingCount % 3 == 1 || (closingSpeed < -0.08f && (swingCount % 2 == 1)))) {
                out->wantForward = 1.0f; /* ja_fwd advancing flurry */
                out->wantSlide = 0.0f;
                out->releaseSec = 0.16f;
                return;
            }
            {
                float s = (swingCount & 1) ? 1.0f : -1.0f; /* alternating ja_left / ja_right */
                out->wantForward = 0.0f;
                out->wantSlide = s;
                out->moveTag = (s < 0.0f) ? JKBSBX_ATK_XWRAP : JKBSBX_ATK_GENERIC;
            }
            return;
        }
        if (stance == JKBSBX_STANCE_BOC_DUAL) {
            /* Boc Dual (ky_bo.pup, Dual Sabers v2): full move variety across standing combo
             * (rt_bochop/rt_bocut), advancing cross-cut (sbxd_fwd), retreating rising X-cut
             * (sbxd_back), heavy twin cleave (sbxd_heavy FIRE2), 360-deg twin cyclone
             * (sbxd_spinl/r), and alternating left/right strafe sweeps (sbxd_left/right)! */
            if (grounded && spinReady && dist <= contact + 0.04f &&
                (nearbyEnemies >= 2 || (swingCount % 9 == 8))) {
                out->alternate = 0;
                out->overrideAxes = 1;
                out->wantForward = 0.0f;
                out->wantSlide = 0.0f; /* Pure zero thrust so weap_sithsaber hits GetThingRotVel spin! */
                out->wantSpin = (nearbyEnemies >= 2 || (((swingCount / 8) & 1) != 0)) ? side : -side;
                out->releaseSec = 0.20f;
                return;
            }
            if (grounded && hopReady && dist <= 0.30f &&
                (enemyImmobile || (!enemyGuarding && (swingCount % 7 == 6)))) {
                out->alternate = 1; /* sbxd_heavy twin cleave */
                out->overrideAxes = 1;
                out->wantForward = 0.0f;
                out->wantSlide = 0.0f;
                out->releaseSec = 0.22f;
                return;
            }
            out->alternate = 0;
            out->overrideAxes = 1;
            out->wantFast = 1;
            if (closingSpeed > 0.35f && dist <= 0.32f && (swingCount % 3 != 0)) {
                out->wantForward = -1.0f; /* sbxd_back rising X-cut */
                out->wantSlide = 0.0f;
                out->moveTag = JKBSBX_ATK_RETREAT;
                out->releaseSec = 0.16f;
                return;
            }
            if ((swingCount % 5 == 0) || (dist <= 0.25f && (swingCount % 3 == 0))) {
                out->wantForward = 0.0f; /* rt_bochop / rt_bocut standing combo */
                out->wantSlide = 0.0f;
                out->releaseSec = 0.16f;
                return;
            }
            if (dist >= 0.26f && (swingCount % 3 == 1 || (closingSpeed < -0.10f && (swingCount % 2 == 1)))) {
                out->wantForward = 1.0f; /* sbxd_fwd advancing cross-cut */
                out->wantSlide = 0.0f;
                out->releaseSec = 0.16f;
                return;
            }
            {
                float s = (swingCount & 1) ? 1.0f : -1.0f; /* alternating sbxd_left / sbxd_right */
                out->wantForward = 0.0f;
                out->wantSlide = s;
                out->moveTag = (s < 0.0f) ? JKBSBX_ATK_XWRAP : JKBSBX_ATK_GENERIC;
            }
            return;
        }
        /* Darth Maul Staff (0) & Sariss Staff (1):
         *  - pulseSingleTick = 1 -> 1-tick press + immediate release triggers deactivated: jkEnableSaber reset!
         *  - FIRE2 (ls_charge) ALWAYS forces wantForward = 0.0f -> 0% chance of midair/walk ls_stab freeze! */
        out->pulseSingleTick = 1;
        if (grounded && spinReady && nearbyEnemies >= 2 && dist <= contact + 0.02f) {
            out->alternate = 0;
            out->overrideAxes = 1;
            out->wantForward = 0.0f;
            out->wantSlide = 0.0f;
            out->wantSpin = side;
            out->releaseSec = 0.20f;
            return;
        }
        /* Anti-rush / anti-air straight-back twin buzzsaw (ls_sabrb). */
        if ((closingSpeed > 0.40f || dz > 0.08f) && dist <= 0.27f) {
            out->alternate = 0;
            out->overrideAxes = 1;
            out->wantForward = -1.0f;
            out->wantSlide = 0.0f;
            out->wantFast = 1;
            out->moveTag = JKBSBX_ATK_RETREAT;
            out->releaseSec = 0.16f;
            return;
        }
        /* Multi-hit heavy cleave (ls_charge, 100 dmg via +0.50s timer 1): wantForward = 0.0f MANDATORY! */
        if (dist <= 0.28f && (enemyImmobile || (!enemyGuarding && (swingCount % 3 == 2)))) {
            out->alternate = 1;
            out->overrideAxes = 1;
            out->wantForward = 0.0f;
            out->wantSlide = (float)side;
            out->wantFast = 1;
            out->moveTag = JKBSBX_ATK_STAFF_F2;
            out->releaseSec = 0.20f;
            return;
        }
        out->alternate = 0;
        out->overrideAxes = 1;
        out->wantFast = 1;
        if (dist > contact - 0.03f) {
            /* Outer double-ended sweep closing: Forward Paddle Slashes (ls_sabrf). */
            out->wantForward = 1.0f;
            out->wantSlide = 0.0f;
            return;
        }
        /* Frontal guard-wrap: alternate ls_sabrl1 (0.07s startup, +X wrap) & ls_sabrr1 (0.50s fastest DPS). */
        out->wantForward = 0.0f;
        if (enemyGuarding && (swingCount % 2 == 0)) {
            out->wantSlide = -1.0f;
            out->moveTag = JKBSBX_ATK_XWRAP;
        } else {
            out->wantSlide = (side < 0 && (swingCount & 1)) ? -1.0f : 1.0f;
            out->moveTag = (out->wantSlide < 0.0f) ? JKBSBX_ATK_XWRAP : JKBSBX_ATK_GENERIC;
        }
        return;
    }

    /* Multi-enemy Cyclone Spin for Wep 9 Long & Wep 10 Single. */
    if (grounded && spinReady && nearbyEnemies >= 2 && dist <= contact + 0.02f) {
        out->alternate = 0;
        out->overrideAxes = 1;
        out->wantForward = 0.0f;
        out->wantSlide = 0.0f;
        out->wantSpin = side;
        out->releaseSec = 0.20f;
        return;
    }

    if (weapon == JKBSBX_WEAP_LONG) {
        /* Weapon 9 Long Saber (0.246 JKU, 40 dmg, Optimal Spacing 0.31..0.46 JKU). */
        /* 1. Out-Range Max-Reach Lance (0.36..0.47): analog +-0.35f FAST=0 KYstab2 (0.468 c2c!). */
        if (dist >= 0.36f && dist <= 0.47f && facingDot >= 0.90f) {
            out->alternate = 1;
            out->overrideAxes = 1;
            out->wantForward = (closingSpeed > 0.25f) ? -0.35f : 0.35f;
            out->wantSlide = 0.0f;
            out->wantFast = 0; /* Works even with Force Speed ON: |0.35*4.5| = 1.575 <= 3.9! */
            out->moveTag = JKBSBX_ATK_KYSTAB2;
            out->releaseSec = 0.18f;
            return;
        }
        /* 2. Crowded Inside Pocket (< 0.29): NEVER hold +1.0f forward -> KYsabrb1/b2 retreat slash! */
        if (dist < 0.29f) {
            out->alternate = 0;
            out->overrideAxes = 1;
            out->wantForward = -1.0f;
            out->wantSlide = 0.0f;
            out->wantFast = 1;
            out->moveTag = JKBSBX_ATK_RETREAT;
            out->releaseSec = 0.14f;
            return;
        }
        /* 3. Mid-Sweet-Spot (0.29..0.36). */
        if (enemyImmobile) {
            out->alternate = 1; /* KYQuiGonSlash (0.10s instant hit) */
            out->overrideAxes = 1;
            out->wantForward = 1.0f;
            out->wantSlide = 0.0f;
            out->wantFast = 1;
            out->releaseSec = 0.18f;
            return;
        }
        if (enemyGuarding && enemyFacingMeDot >= 0.71f) {
            if (grounded && hopReady) {
                out->alternate = 1; /* KYsabrshred (Rad 0.409 flank wrap) */
                out->overrideAxes = 1;
                out->wantForward = 0.0f;
                out->wantSlide = (float)side;
                out->wantFast = 1;
                out->moveTag = JKBSBX_ATK_XWRAP;
                out->releaseSec = 0.18f;
                return;
            }
            if (grounded && (swingCount & 1)) {
                out->alternate = 0; /* KYsabrchop (Z=+0.42 overhead top-of-sphere!) */
                out->overrideAxes = 1;
                out->wantForward = 0.35f;
                out->wantSlide = 0.0f;
                out->wantFast = 0;
                out->releaseSec = 0.16f;
                return;
            }
            out->alternate = 0; /* KYsabrl1 (Rad 0.374 +X flank wrap) */
            out->overrideAxes = 1;
            out->wantForward = 0.0f;
            out->wantSlide = -1.0f;
            out->wantFast = 1;
            out->moveTag = JKBSBX_ATK_XWRAP;
            return;
        }
        if (grounded && hopReady && closingSpeed > 0.15f) {
            out->alternate = 1; /* KYQuiGonSlash burst */
            out->overrideAxes = 1;
            out->wantForward = 1.0f;
            out->wantSlide = 0.0f;
            out->wantFast = 1;
            out->releaseSec = 0.18f;
            return;
        }
        out->alternate = 0; /* KYsabrf1/f2 (0.35s FW) */
        out->overrideAxes = 1;
        out->wantForward = 1.0f;
        out->wantSlide = 0.0f;
        out->wantFast = 1;
        return;
    }

    /* Weapon 10 Single Saber (0.123 JKU, 60 dmg, Optimal Spacing 0.22..0.34 JKU). */
    /* 1. Max-Reach Entry / Counter-Poke (0.29..0.35): analog +-0.35f FAST=0 KYstab2 (0.345 c2c!). */
    if (dist >= 0.29f && dist <= 0.35f && facingDot >= 0.90f) {
        out->alternate = 1;
        out->overrideAxes = 1;
        out->wantForward = (enemyWeapon == JKBSBX_WEAP_LONG || closingSpeed < 0.25f) ? 0.35f : -0.35f;
        out->wantSlide = 0.0f;
        out->wantFast = 0;
        out->moveTag = JKBSBX_ATK_KYSTAB2;
        out->releaseSec = 0.18f;
        return;
    }
    /* 2. Retreat Whiff-Punish (< 0.22 when rushed & down on HP): KYsabrb1/b2. */
    if (dist < 0.22f && closingSpeed > 0.40f && selfHealth < enemyHealth) {
        out->alternate = 0;
        out->overrideAxes = 1;
        out->wantForward = -1.0f;
        out->wantSlide = 0.0f;
        out->wantFast = 1;
        out->moveTag = JKBSBX_ATK_RETREAT;
        return;
    }
    /* 3. Frozen enemy punish or open rush burst: KYQuiGonSlash (0.10s hit!). */
    if (enemyImmobile ||
        (grounded && hopReady && dist >= 0.25f && dist < 0.31f && closingSpeed > 0.20f && !enemyGuarding)) {
        out->alternate = 1;
        out->overrideAxes = 1;
        out->wantForward = 1.0f;
        out->wantSlide = 0.0f;
        out->wantFast = 1;
        out->releaseSec = 0.18f;
        return;
    }
    /* 4. Frontal Guard-Wrap (0.20..0.31): KYsabrshred / crouched KYstab2 / KYsabrl1. */
    if (dist >= 0.20f && dist <= 0.31f && enemyGuarding) {
        if (grounded && hopReady) {
            out->alternate = 1; /* KYsabrshred */
            out->overrideAxes = 1;
            out->wantForward = 0.0f;
            out->wantSlide = (float)side;
            out->wantFast = 1;
            out->moveTag = JKBSBX_ATK_XWRAP;
            out->releaseSec = 0.18f;
            return;
        }
        if (grounded && (swingCount % 3 == 2) && facingDot >= 0.90f) {
            out->alternate = 1; /* Crouched low-hemisphere KYstab2 */
            out->overrideAxes = 1;
            out->wantForward = 0.35f;
            out->wantSlide = 0.0f;
            out->wantFast = 0;
            out->wantDuck = 1;
            out->moveTag = JKBSBX_ATK_KYSTAB2;
            out->releaseSec = 0.18f;
            return;
        }
        out->alternate = 0; /* KYsabrl1 */
        out->overrideAxes = 1;
        out->wantForward = 0.0f;
        out->wantSlide = -1.0f;
        out->wantFast = 1;
        out->moveTag = JKBSBX_ATK_XWRAP;
        return;
    }
    /* 5. Default fast slash: KYsabrf1/f2 (0.35s FW). */
    out->alternate = 0;
    out->overrideAxes = 1;
    out->wantForward = 1.0f;
    out->wantSlide = 0.0f;
    out->wantFast = 1;
}

/* Backwards-compatible wrapper for legacy unit-test signature. */
static inline void jkBotSbx_PlanSaberAttack(int weapon, int stance, float dist,
                                            float bodyRadius, float dz, int grounded,
                                            int underwater, int enemyGuarding,
                                            int enemyImmobile, int nearLedgeOrWater,
                                            int hopReady, int nearbyEnemies, int spinReady,
                                            int strafeSide, jkBotSbxAttackPlan *out)
{
    jkBotSbx_PlanSaberAttackEx(weapon, stance, dist, bodyRadius, dz, grounded, underwater,
                               enemyGuarding, enemyImmobile, nearLedgeOrWater, hopReady,
                               nearbyEnemies, spinReady, strafeSide, 0.0f, 0.96f,
                               enemyGuarding ? 0.90f : 0.30f, 100.0f, 100.0f, 10, 0, 0, out);
}

typedef struct jkBotSbxEvadePlan {
    int move;          /* JKBSBX_EVADE_* */
    float wantForward; /* exact thrust.y for evasion.cog */
    float wantSlide;   /* exact thrust.x for evasion.cog */
} jkBotSbxEvadePlan;

/* Midair 0-mana Ledge Recovery Roll planner (evasion.cog:141-240, ACTIVATE17, 0.50s wait).
 * ALWAYS sets |*wantSlideOut| == 1.0f (NEVER 0, which would trigger Flying Kick!).
 * Injects 141.4 force on diagonal rolls or 100 force on pure lateral rolls toward the ledge. */
static inline int jkBotSbx_PlanLedgeRecoveryRoll(float dotL, float dotR, float velR,
                                                 float *wantFwdOut, float *wantSlideOut)
{
    float slide;
    if (fabsf(dotR) < 0.20f) {
        /* Target nearly straight ahead/behind: pick the side that cancels lateral drift velR! */
        if (velR > 0.05f) slide = -1.0f;
        else if (velR < -0.05f) slide = 1.0f;
        else slide = (dotR >= 0.0f) ? 1.0f : -1.0f;
    } else {
        slide = (dotR >= 0.0f) ? 1.0f : -1.0f;
    }

    float fwd = 0.0f;
    int move;
    if (dotL > 0.20f) {
        fwd = 1.0f;
        move = (slide > 0.0f) ? JKBSBX_EVADE_ROLL_DIAG_FR : JKBSBX_EVADE_ROLL_DIAG_FL;
    } else if (dotL < -0.20f) {
        fwd = -1.0f;
        move = (slide > 0.0f) ? JKBSBX_EVADE_ROLL_DIAG_BR : JKBSBX_EVADE_ROLL_DIAG_BL;
    } else {
        fwd = 0.0f;
        move = (slide > 0.0f) ? JKBSBX_EVADE_ROLL_RIGHT : JKBSBX_EVADE_ROLL_LEFT;
    }
    if (wantFwdOut) *wantFwdOut = fwd;
    if (wantSlideOut) *wantSlideOut = slide;
    return move;
}

/* Repeatable Midair Force Halt (+3.0 Z) + Force Flip (+2.0 Z) chain for Ledge Recovery
 * (force_jump.cog:99-132, 199: doneFlip resets automatically whenever vel.z < 0!). */
static inline int jkBotSbx_PlanLedgeRecoveryForceJump(int forceEnabled, int forceJumpRank,
                                                      float mana, int jumpActivated,
                                                      float vz, float selfZ, float recoverZ,
                                                      int doneFlipHint)
{
    if (!forceEnabled || forceJumpRank < 1 || mana < 20.0f || jumpActivated)
        return JKBSBX_MIDAIR_NONE;
    if (vz <= -0.005f)
        return JKBSBX_MIDAIR_FORCE_HALT;
    if (vz >= 0.005f && !doneFlipHint && selfZ < recoverZ + 0.45f)
        return JKBSBX_MIDAIR_FORCE_FLIP_FWD;
    return JKBSBX_MIDAIR_NONE;
}

/* Unblockable, shield/protection/absorb-piercing Standing Hook Kick (evasion.cog 1421..1425,
 * 5 ticks x 10 raw HP = up to 50 HP, force=70/tick -> 1.40 JKU/s knockback, 0.41s 0x40000 freeze).
 * Returns 0 = skip, 1..5 = high-EV trigger reason (1=finisher, 2=ledge ringout,
 * 3=guard break, 4=frozen/immobile punish, 5=close-quarters peel/tempo mixup). */
static inline int jkBotSbx_EvalHookKick(int grounded, int onWaterSurf, int underwater,
                                        int crouching, int isMaw, int binWaitReady,
                                        float thirdPartyDist, float dist, float dz,
                                        float facingDot, float radialOutVel,
                                        float enemyFacingMeDot, int enemyGuarding,
                                        int enemyImmobile, float selfHealth,
                                        float targetHealth, float mana,
                                        float closingSpeed, int lethalDropBehindTarget,
                                        int recentlyBlocked, float stalemateSec)
{
    (void)mana;
    (void)recentlyBlocked;
    (void)stalemateSec;
    if (!grounded || onWaterSurf || underwater || crouching || isMaw || !binWaitReady) return 0;
    /* Safety vetoes (v167: relaxed 3rd-party <=0.60u & widened 0.10..0.30u standing kick window) */
    if (thirdPartyDist <= 0.60f) return 0;
    if (dist < 0.10f || dist > 0.30f || fabsf(dz) > 0.14f) return 0;
    if (facingDot < 0.80f || radialOutVel > 0.45f) return 0;
    /* 5 high-EV triggers */
    if (targetHealth > 0.0f && targetHealth <= 45.0f) return 1;
    if (lethalDropBehindTarget) return 2;
    if (enemyGuarding && enemyFacingMeDot >= 0.65f) return 3;
    if (enemyImmobile) return 4;
    if (dist <= 0.26f && (closingSpeed > 0.30f || selfHealth < 45.0f)) return 5;
    return 0;
}

/* Smoothly level stuck headPYR.x (e.g. -80 deg after drops/traps/objectives) back toward 0 deg
 * when roaming dry ground with no active combat target, no routeAim, and no pitch input this frame. */
static inline float jkBotSbx_ComputeLevelPitch(int hasTarget, int routeAim, int underwater,
                                               float curRawPitch, float curAxisPitch,
                                               float headPitchDeg, float frameDt)
{
    if (hasTarget || routeAim || underwater) return 0.0f;
    if (fabsf(curRawPitch) >= 0.01f || fabsf(curAxisPitch) >= 0.01f) return 0.0f;
    if (fabsf(headPitchDeg) <= 3.0f) return 0.0f;
    float dt = frameDt > 0.001f ? frameDt : 0.001f;
    float step = 240.0f * dt;
    float want = -headPitchDeg;
    if (want > step) want = step;
    if (want < -step) want = -step;
    return want;
}

/* Smoothly clamped combat target pitch in [-42, +55] deg so close overlaps (horiz < 0.15u)
 * never snap headPYR.x straight down to -80 deg. */
static inline float jkBotSbx_CombatTargetPitch(float dz, float horiz)
{
    float effHoriz = horiz < 0.15f ? 0.15f : horiz;
    float deg = atan2f(dz, effHoriz) * (180.0f / 3.14159265f);
    if (deg < -42.0f) deg = -42.0f;
    if (deg > 55.0f)  deg = 55.0f;
    return deg;
}

/* Airborne Lead-Predicted Flying Kick (evasion.cog 1426, 20 raw HP, 0.00s freeze,
 * +0.16s startup delay, foot ray origin offset lookDir*0.07 + (0, 0, -0.13)). */
static inline int jkBotSbx_EvalFlyingKick(int grounded, int onWaterSurf, int underwater,
                                          int crouching, int isMaw, int binWaitReady,
                                          float selfX, float selfY, float selfZ,
                                          float selfVx, float selfVy, float selfVz,
                                          float lookX, float lookY,
                                          float targX, float targY, float targZ,
                                          float targVx, float targVy, float targVz)
{
    if (grounded || onWaterSurf || underwater || crouching || isMaw || !binWaitReady) return 0;
    const float dt = 0.16f;
    float sx = selfX + selfVx * dt;
    float sy = selfY + selfVy * dt;
    float sz = selfZ + selfVz * dt;
    float tx = targX + targVx * dt;
    float ty = targY + targVy * dt;
    float tz = targZ + targVz * dt;
    float ox = sx + lookX * 0.07f;
    float oy = sy + lookY * 0.07f;
    float dx = tx - ox, dy = ty - oy;
    float horiz = sqrtf(dx * dx + dy * dy);
    float dzRel = sz - tz;
    if (horiz > 0.215f) return 0;
    if (dzRel < -0.04f || dzRel > 0.26f) return 0;
    return 1;
}

/* Route mode constants mirroring jkBotNavigation.inc enum for pure -DJKBOTSBX_PURE planners. */
enum {
    JKBSBX_RMODE_NONE        = -1,
    JKBSBX_RMODE_WALK        = 0,
    JKBSBX_RMODE_DROP        = 1,
    JKBSBX_RMODE_JUMP        = 2,
    JKBSBX_RMODE_SWIM        = 3,
    JKBSBX_RMODE_LIFT        = 4,
    JKBSBX_RMODE_FORCEJUMP   = 5,
    JKBSBX_RMODE_WATER_ENTRY = 6,
    JKBSBX_RMODE_WATER_EXIT  = 7,
    JKBSBX_RMODE_RUNJUMP     = 8,
    JKBSBX_RMODE_GATE        = 9
};

/* Soft-landing tap decision codes returned by jkBotSbx_PlanSoftLandingTap. */
enum {
    JKBSBX_SOFT_TAP_NONE      = 0,
    JKBSBX_SOFT_TAP_PREBRAKE  = 1, /* Stage-1 ultra-high drop pre-brake (mana >= 40, d in [0.55, 1.20]) */
    JKBSBX_SOFT_TAP_TOUCHDOWN = 2, /* Stage-2 primary touchdown tap (d in [d_min, d_max]) */
    JKBSBX_SOFT_TAP_EMERGENCY = 3  /* Last-ditch anti-death tap when d < d_min and dmg >= health - 5 */
};

/* Exact SBX fall/ceiling impact damage (sithCollision_FallHurt / CollideHurt + kyle.cog 0.5x):
 * Engine applies raw = 45 * (v_n - 2.5)^2 iff raw > 1.0 (v_n > 2.5 + sqrt(1/45) = 2.6491106).
 * SBX kyle.cog:202-205 halves SITH_DAMAGE_FALL (64) -> 22.5 * (v_n - 2.5)^2. */
static inline float jkBotSbx_FallDamage(float impactNormalSpeed)
{
    if (impactNormalSpeed <= 2.6491106f) return 0.0f;
    float dv = impactNormalSpeed - 2.5f;
    return 22.5f * dv * dv;
}

/* Free-fall downward speed (JKU/s) after dropping dropDz JKU from rest under stock JK1
 * physics (g = 4.0, airDrag = 0.5, terminal velocity v_inf = 8.0). Exact 3-step Newton
 * inversion of h(u) = (v_inf / k) * (-ln(1 - u) - u) = 16 * (-ln(1 - u) - u), u = v / 8. */
static inline float jkBotSbx_DropImpactSpeed(float dropDz)
{
    if (dropDz <= 0.0f) return 0.0f;
    float v0 = sqrtf(8.0f * dropDz);
    float u = v0 / (8.0f + 0.35f * v0);
    if (u > 0.995f) u = 0.995f;
    float target = dropDz / 16.0f;
    for (int i = 0; i < 4; i++) {
        float om = 1.0f - u;
        if (om < 0.001f) { u = 0.999f; break; }
        float f = -logf(om) - u - target;
        float df = u / om;
        if (df > 1e-5f) u -= f / df;
        if (u < 0.0f) u = 0.0f;
        if (u > 0.999f) u = 0.999f;
    }
    return 8.0f * u;
}

/* Ceiling splatter governor for ground Force Jump & midair mflip (sithCollision_CollideHurt):
 * Solves exact 3D ballistic intersection with flat or sloped ceiling plane passing through
 * (0, 0, ceilH) with inward-facing unit normal (cnx, cny, cnz) (cnz < 0):
 *   d_n(t) = n_z * hEff - v_in0 * t + 2 * n_z * t^2, where n_z = -cnz and
 *   v_in0 = -(vx*cnx + vy*cny) + n_z*vzNew.
 * Reduces identically to apex = vzNew^2/8 + 0.22 for flat ceilings (cnx=cny=0, cnz=-1),
 * and accurately catches sloped-arch splatters (m_boss17, m2, m5) when horizontal speed
 * drives the player into a downward-sloping arch! */
static inline int jkBotSbx_CeilingSafeForImpulse(float vx, float vy, float vzNew,
                                                 float ceilH, float cnx, float cny, float cnz,
                                                 float maxAllowDmg)
{
    if (vzNew <= 0.0f) return 1;
    float nLen = sqrtf(cnx * cnx + cny * cny + cnz * cnz);
    if (nLen > 0.01f) {
        cnx /= nLen; cny /= nLen; cnz /= nLen;
    } else {
        cnx = 0.0f; cny = 0.0f; cnz = -1.0f;
    }
    float nz = -cnz;
    if (nz < 0.05f) nz = 0.05f;
    float vinXY = -(vx * cnx + vy * cny);
    /* Ignore distant horizontal arch tilts when ceiling overhead is very high (>= 3.5u)
       and pure vertical apex won't even come close. */
    if (ceilH >= 3.5f && (vzNew * vzNew) / 8.0f + 0.22f <= ceilH) {
        vinXY = 0.0f;
    }
    float vin0 = vinXY + nz * vzNew;
    if (vin0 <= 0.0f) return 1;
    /* Vertical/normal apex clearance check (includes 0.22u head/margin buffer) */
    float apexN = (vin0 * vin0) / (8.0f * nz) + 0.22f * nz;
    if (nz * ceilH >= apexN) return 1;
    float hEff = ceilH > 0.12f ? (ceilH - 0.12f) : 0.0f;
    float vnSq = vin0 * vin0 - 8.0f * nz * nz * hEff;
    if (vnSq <= 0.0f) return 1;
    float vn = sqrtf(vnSq);
    float tHit = (vin0 - vn) / (4.0f * nz);
    if (tHit > 0.85f && (vzNew * vzNew) / 8.0f + 0.22f <= ceilH) return 1;
    if (maxAllowDmg <= 0.0f) return vn <= 2.35f ? 1 : 0;
    return jkBotSbx_FallDamage(vn) <= maxAllowDmg ? 1 : 0;
}

/* Physics-exact SBX Soft-Landing Force Jump Tap controller (force_jump.cog:125-132, +0.75*rank Z):
 *  - Never fires at high altitude (zero sky-high pogo spam!), over FALLDEATH, over water,
 *    or on harmless drops (vz >= -2.35 or dmg_pred < 3.5 HP unless lethal-for-HP).
 *  - Stage-1 pre-brake (returns 1): ultra-high shafts (-vz > 0.75*rank + 2.35, mana >= 40)
 *    at dFloor in [0.55, 1.20], leaving >= 20 mana for Stage-2 near touchdown.
 *  - Stage-2 primary touchdown tap (returns 2): fires in [d_min, d_max] so frame T+1 stays
 *    airborne (zero grounded deactivated: +3.90 Z re-launch!) and landing hits at < 2.65 JKU/s.
 *  - Emergency anti-death tap (returns 3): if dFloor < d_min and dmg_pred >= health - 5.0. */
static inline int jkBotSbx_PlanSoftLandingTap(float vx, float vy, float vz,
                                              float fnx, float fny, float fnz,
                                              float dFloor, float ceilH,
                                              float mana, float health,
                                              int fjRank, float dt,
                                              int overFallDeath, int overWater)
{
    if (overFallDeath || overWater || dFloor < 0.0f) return JKBSBX_SOFT_TAP_NONE;
    if (fjRank < 1) return JKBSBX_SOFT_TAP_NONE;
    if (fjRank > 4) fjRank = 4;
    if (mana < 20.0f || vz >= -2.35f) return JKBSBX_SOFT_TAP_NONE;

    if (dt < 0.016f) dt = 0.016f;
    if (dt > 0.055f) dt = 0.055f;

    float fnLen = sqrtf(fnx * fnx + fny * fny + fnz * fnz);
    if (fnLen > 0.01f) {
        fnx /= fnLen; fny /= fnLen; fnz /= fnLen;
    } else {
        fnx = 0.0f; fny = 0.0f; fnz = 1.0f;
    }

    float vzImp = -sqrtf(vz * vz + 8.0f * (dFloor > 0.0f ? dFloor : 0.0f));
    float vnImp = -(vx * fnx + vy * fny + vzImp * fnz);
    if (vnImp < -vzImp) vnImp = -vzImp;
    float dmgPred = jkBotSbx_FallDamage(vnImp);
    int lethalForHp = (dmgPred > 0.5f && dmgPred >= health - 15.0f);
    if (dmgPred < 3.5f && !lethalForHp) return JKBSBX_SOFT_TAP_NONE;

    float dvTap = 0.75f * (float)fjRank;

    /* Stage 1: Ultra-high shaft drop pre-brake (e.g. m4 5.68-8.90u shafts). */
    if ((-vz > dvTap + 2.35f) && mana >= 40.0f && dFloor >= 0.55f && dFloor <= 1.20f)
        return JKBSBX_SOFT_TAP_PREBRAKE;

    /* Stage 2: Primary soft-landing tap right before touchdown (airborne release guaranteed). */
    float vzPost = vz + dvTap;
    if (vzPost > 0.20f && ceilH <= 0.25f && dmgPred < health - 5.0f)
        return JKBSBX_SOFT_TAP_NONE;

    float downPost = (-vzPost) * (1.0f - 0.5f * dt) + 4.0f * dt;
    if (downPost < 0.0f) downPost = 0.0f;
    float dMin = downPost * dt + 0.025f;
    if (dMin < 0.06f) dMin = 0.06f;

    float stepPre = (-vz) * dt;
    float dPhys = 0.52f;
    if (vzPost < 0.0f) {
        float gEff = 4.0f - 0.5f * (-vzPost + 0.20f);
        if (gEff < 2.0f) gEff = 2.0f;
        float num = 2.63f * 2.63f - vzPost * vzPost;
        dPhys = num > 0.0f ? (num / (2.0f * gEff)) : 0.0f;
    }
    float dMax = dMin + 0.18f;
    if (dPhys > dMax) dMax = dPhys;
    if (dMin + stepPre + 0.02f > dMax) dMax = dMin + stepPre + 0.02f;
    if (dMax > 0.52f) dMax = 0.52f;

    if (dFloor >= dMin && dFloor <= dMax)
        return JKBSBX_SOFT_TAP_TOUCHDOWN;

    /* Last-ditch anti-death tap if already below dMin and impact would kill us. */
    if (dFloor < dMin && dmgPred >= health - 5.0f)
        return JKBSBX_SOFT_TAP_EMERGENCY;

    return JKBSBX_SOFT_TAP_NONE;
}

/* Tactical SBX evasion.cog (Bin 142 = ACTIVATE17, 0 mana) planner.
 * v165: removes flat-ground periodic neutral front-flips (Marker-5 saber disarm spam);
 * requires ceilH >= 1.35u for any Front Flip and never hijacks BOT_ROUTE_JUMP / RUNJUMP. */
static inline void jkBotSbx_PlanEvasionEx(int grounded, int onWaterSurf, int underwater,
                                          int crouching, int binWaitReady,
                                          float dist, float dz, float selfHealth, float mana,
                                          int enemyThreatClose, int incomingThreat,
                                          int enemyGuardingFront,
                                          int safeBack, int safeFwd, int safeLeft, int safeRight,
                                          int wantClimbOrGap, int strafeSide, int isMaw,
                                          int allowLegacyFlyingKick,
                                          float ceilH, int routeMode,
                                          jkBotSbxEvadePlan *out)
{
    (void)mana;
    (void)dz;
    memset(out, 0, sizeof(*out));
    if (underwater || crouching || !binWaitReady) return;

    int jumpRouteActive = (routeMode == JKBSBX_RMODE_JUMP || routeMode == JKBSBX_RMODE_RUNJUMP);
    int flipCeilOk = (ceilH >= 1.35f);

    if ((grounded || onWaterSurf) && safeFwd && flipCeilOk &&
        (onWaterSurf || (wantClimbOrGap && !jumpRouteActive))) {
        out->move = JKBSBX_EVADE_FRONT_FLIP;
        out->wantForward = 1.0f;
        out->wantSlide = 0.0f;
        return;
    }

    if (grounded && !onWaterSurf && safeBack &&
        ((enemyThreatClose && dist <= 0.54f) || (selfHealth < 65.0f && dist <= 0.68f))) {
        out->move = JKBSBX_EVADE_BACK_HANDSPRING;
        out->wantForward = -1.0f;
        out->wantSlide = 0.0f;
        return;
    }

    if (!onWaterSurf && incomingThreat) {
        int prefRight = strafeSide >= 0;
        if (prefRight && safeRight) {
            out->move = JKBSBX_EVADE_ROLL_RIGHT;
            out->wantSlide = 1.0f;
            out->wantForward = (selfHealth < 55.0f && safeBack) ? -1.0f : (dist > 0.60f && safeFwd ? 1.0f : 0.0f);
            if (out->wantForward > 0.0f) out->move = JKBSBX_EVADE_ROLL_DIAG_FR;
            else if (out->wantForward < 0.0f) out->move = JKBSBX_EVADE_ROLL_DIAG_BR;
            return;
        }
        if (safeLeft) {
            out->move = JKBSBX_EVADE_ROLL_LEFT;
            out->wantSlide = -1.0f;
            out->wantForward = (selfHealth < 55.0f && safeBack) ? -1.0f : (dist > 0.60f && safeFwd ? 1.0f : 0.0f);
            if (out->wantForward > 0.0f) out->move = JKBSBX_EVADE_ROLL_DIAG_FL;
            else if (out->wantForward < 0.0f) out->move = JKBSBX_EVADE_ROLL_DIAG_BL;
            return;
        }
        if (safeRight) {
            out->move = JKBSBX_EVADE_ROLL_RIGHT;
            out->wantSlide = 1.0f;
            out->wantForward = 0.0f;
            return;
        }
        if (grounded && safeFwd && flipCeilOk && !jumpRouteActive) {
            out->move = JKBSBX_EVADE_FRONT_FLIP;
            out->wantForward = 1.0f;
            out->wantSlide = 0.0f;
            return;
        }
    }

    if (!onWaterSurf && enemyGuardingFront && dist >= 0.38f && dist <= 0.80f) {
        if (strafeSide >= 0 && safeRight) {
            out->move = safeFwd ? JKBSBX_EVADE_ROLL_DIAG_FR : JKBSBX_EVADE_ROLL_RIGHT;
            out->wantSlide = 1.0f;
            out->wantForward = safeFwd ? 1.0f : 0.0f;
            return;
        }
        if (safeLeft) {
            out->move = safeFwd ? JKBSBX_EVADE_ROLL_DIAG_FL : JKBSBX_EVADE_ROLL_LEFT;
            out->wantSlide = -1.0f;
            out->wantForward = safeFwd ? 1.0f : 0.0f;
            return;
        }
        if (safeRight) {
            out->move = safeFwd ? JKBSBX_EVADE_ROLL_DIAG_FR : JKBSBX_EVADE_ROLL_RIGHT;
            out->wantSlide = 1.0f;
            out->wantForward = safeFwd ? 1.0f : 0.0f;
            return;
        }
    }

    if (allowLegacyFlyingKick && !grounded && !onWaterSurf && !isMaw &&
        dist > 0.04f && dist <= 0.26f && fabsf(dz) <= 0.18f) {
        out->move = JKBSBX_EVADE_FLYING_KICK;
        out->wantForward = 0.0f;
        out->wantSlide = 0.0f;
        return;
    }
}

static inline void jkBotSbx_PlanEvasion(int grounded, int onWaterSurf, int underwater,
                                        int crouching, int binWaitReady,
                                        float dist, float dz, float selfHealth,
                                        int enemyThreatClose, int incomingThreat,
                                        int enemyGuardingFront,
                                        int safeBack, int safeFwd, int safeLeft, int safeRight,
                                        int wantClimbOrGap, int strafeSide, int isMaw,
                                        jkBotSbxEvadePlan *out)
{
    jkBotSbx_PlanEvasionEx(grounded, onWaterSurf, underwater, crouching, binWaitReady,
                           dist, dz, selfHealth, 0.0f, enemyThreatClose, incomingThreat,
                           enemyGuardingFront, safeBack, safeFwd, safeLeft, safeRight,
                           wantClimbOrGap, strafeSide, isMaw, 1, 2.0f, JKBSBX_RMODE_NONE, out);
}

/* Plan general SBX midair Force Jump actions (v165):
 *  - JKBSBX_MIDAIR_FORCE_HALT is DELETED here (owned exclusively by jkBotSbx_PlanSoftLandingTap).
 *  - JKBSBX_MIDAIR_FORCE_FLIP_FWD (mflip) requires mana >= 40 (20 landing reserve), !inUpwardThrust,
 *    zero-damage ceiling safety (flat & sloped arches), and real vertical need
 *    (targetDz > 0.55 or chasingHighGround && goalDz > 0.65). */
static inline int jkBotSbx_PlanMidairForceJumpEx(int grounded, int underwater, int inUpwardThrust,
                                                 int forceEnabled, int forceJumpRank, float mana,
                                                 float vx, float vy, float vz,
                                                 float targetDz, int hasTarget,
                                                 int chasingHighGround, float goalDz,
                                                 float ceilH, float cnx, float cny, float cnz,
                                                 int doneFlipHint)
{
    if (grounded || underwater || inUpwardThrust || !forceEnabled || forceJumpRank < 1)
        return JKBSBX_MIDAIR_NONE;
    if (forceJumpRank > 4) forceJumpRank = 4;
    if (mana < 40.0f) return JKBSBX_MIDAIR_NONE;
    if (vz <= 0.20f || doneFlipHint) return JKBSBX_MIDAIR_NONE;
    if (!((hasTarget && targetDz > 0.55f) || (chasingHighGround && goalDz > 0.65f)))
        return JKBSBX_MIDAIR_NONE;
    float vzNew = vz + 0.5f * (float)forceJumpRank;
    if (!jkBotSbx_CeilingSafeForImpulse(vx, vy, vzNew, ceilH, cnx, cny, cnz, 0.0f))
        return JKBSBX_MIDAIR_NONE;
    return JKBSBX_MIDAIR_FORCE_FLIP_FWD;
}

static inline int jkBotSbx_PlanMidairForceJump(int grounded, int underwater, int forceEnabled,
                                               int forceJumpRank, float mana, int hasSurge,
                                               float vz, float targetDz, int hasTarget,
                                               int chasingHighGround, int doneFlipHint)
{
    (void)hasSurge;
    return jkBotSbx_PlanMidairForceJumpEx(grounded, underwater, 0, forceEnabled, forceJumpRank, mana,
                                          0.0f, 0.0f, vz, targetDz, hasTarget,
                                          chasingHighGround, chasingHighGround ? 0.80f : 0.0f,
                                          10.0f, 0.0f, 0.0f, -1.0f, doneFlipHint);
}

/* Proactive SBX Ground Force Jump planner (v165 anti-spam + ceiling-safe):
 *  - Removes flat-ground combat jump spam: requires targetDz >= 0.65f and mana >= (health<65 ? 45 : 40).
 *  - Forbids routeElevated when routeMode in {WALK, LIFT, SWIM, WATER_EXIT} (stairs/ramps/lifts!).
 *  - Forbids ground FJ inside SITH_SECTOR_USETHRUST (m5 antigrav tubes) or under unsafe ceilings.
 *  Returns 0 = none, 1 = genuine elevation climb / nav shortcut. */
static inline int jkBotSbx_PlanGroundForceJumpEx(int grounded, int underwater, int crouching,
                                                 int inUpwardThrust, int forceEnabled,
                                                 int forceJumpRank, float mana, float health,
                                                 int hasTarget, float targetDist, float targetDz,
                                                 int routeElevated, int routeMode, float routeDist,
                                                 int incomingThreat, float ceilingClear,
                                                 float vx, float vy, float cnx, float cny, float cnz,
                                                 float safeHoldSec, int safeLandingAhead,
                                                 float *holdOut)
{
    (void)incomingThreat;
    if (holdOut) *holdOut = 0.0f;
    if (!grounded || underwater || crouching || inUpwardThrust || !forceEnabled || forceJumpRank < 1)
        return 0;
    if (forceJumpRank > 4) forceJumpRank = 4;
    if (ceilingClear < 1.05f) return 0;

    float minMana = (health < 65.0f) ? 45.0f : 40.0f;
    if (mana < minMana) return 0;

    float vzTap = 2.5f + 0.35f * (float)forceJumpRank;
    float hold;
    if (ceilingClear >= 1.55f &&
        jkBotSbx_CeilingSafeForImpulse(vx, vy, vzTap, ceilingClear, cnx, cny, cnz, 0.0f)) {
        hold = 0.08f; /* < 0.15s tap -> full rank*0.35 + 2.5 = 3.90 JKU/s! */
    } else {
        if (safeHoldSec < 0.18f) return 0;
        hold = safeHoldSec < 0.20f ? 0.20f : (safeHoldSec > 0.35f ? 0.35f : safeHoldSec);
        if (!jkBotSbx_CeilingSafeForImpulse(vx, vy, 2.5f + hold, ceilingClear, cnx, cny, cnz, 0.0f))
            return 0;
    }

    int routeModeForbidden = (routeMode == JKBSBX_RMODE_WALK || routeMode == JKBSBX_RMODE_LIFT ||
                              routeMode == JKBSBX_RMODE_SWIM || routeMode == JKBSBX_RMODE_WATER_EXIT);
    int routeOk = routeElevated && !routeModeForbidden && routeDist <= 2.60f;
    int combatHighOk = hasTarget && targetDz >= 0.65f && targetDist <= 3.80f && safeLandingAhead;

    if (combatHighOk || routeOk) {
        if (holdOut) *holdOut = hold;
        return 1;
    }
    return 0;
}

static inline int jkBotSbx_PlanGroundForceJump(int grounded, int underwater, int crouching,
                                               int forceEnabled, int forceJumpRank, float mana,
                                               int hasTarget, float targetDist, float targetDz,
                                               int routeElevated, float routeDist,
                                               int incomingThreat, float ceilingClear,
                                               float safeHoldSec, int safeLandingAhead,
                                               float *holdOut)
{
    return jkBotSbx_PlanGroundForceJumpEx(grounded, underwater, crouching, 0, forceEnabled,
                                          forceJumpRank, mana, 100.0f,
                                          hasTarget, targetDist, targetDz,
                                          routeElevated, JKBSBX_RMODE_FORCEJUMP, routeDist,
                                          incomingThreat, ceilingClear,
                                          0.0f, 0.0f, 0.0f, 0.0f, -1.0f,
                                          safeHoldSec, safeLandingAhead, holdOut);
}

/* =========================================================================
 * v166 Option 1 Pure Physics Profile & Locomotion Planners (Seam 1-3)
 * ========================================================================= */

typedef struct BotNavPhysicsProfile {
    float maxWalkDrop;
    float maxSafeFall;
    float deadEndDrop;
    float maxJumpRise;
    int   allowMflipJumpEdge;
    float manaFloorNearVoid;
} BotNavPhysicsProfile;

/* Seam 1: Pure navigation/physics envelope.
 *  - Vanilla (!sbxActive): exact stock JK1/MotS bounds (1.70 / 2.15 / 1.60, 0 mflip, 0 void reserve).
 *  - SBX FF (sbxActive && softTapCapable): 0.95 walk drop, 9.20 soft-tap safe fall / dead-end drop,
 *    2.95 Tap-FJ + ascending mflip jump rise, 25-mana void-edge reserve.
 *  - SBX NF (sbxActive && !softTapCapable): 0.95 walk drop, 3.10 survivable fall, 1.60 jump rise. */
static inline BotNavPhysicsProfile jkBotSbx_NavPhysicsProfile(int sbxActive, int softTapCapable)
{
    BotNavPhysicsProfile p;
    if (!sbxActive) {
        p.maxWalkDrop        = 0.28f;
        p.maxSafeFall        = 1.70f;
        p.deadEndDrop        = 2.15f;
        p.maxJumpRise        = 1.60f;
        p.allowMflipJumpEdge = 0;
        p.manaFloorNearVoid  = 0.0f;
        return p;
    }
    p.maxWalkDrop        = 0.95f;
    p.maxSafeFall        = softTapCapable ? 9.20f : 3.10f;
    p.deadEndDrop        = softTapCapable ? 9.20f : 3.10f;
    p.maxJumpRise        = softTapCapable ? 2.95f : 1.60f;
    p.allowMflipJumpEdge = softTapCapable ? 1 : 0;
    p.manaFloorNearVoid  = softTapCapable ? 80.0f : 0.0f;
    return p;
}

/* Seam 3: Void-edge 25-mana reserve check for offensive casts & Speed pulses near FALLDEATH. */
static inline int jkBotSbx_VoidManaReserveAllows(float mana, float castCost,
                                                 int nearVoid, float manaFloorNearVoid)
{
    if (!nearVoid || manaFloorNearVoid <= 0.0f) return 1;
    return (mana - castCost) >= manaFloorNearVoid ? 1 : 0;
}

/* Seam 3: Block Evasion Rolls & Back-Handsprings within 1.20u of FALLDEATH (never leap into void). */
static inline int jkBotSbx_EvasionAllowedNearVoid(int evadeMove, int nearVoid120)
{
    if (!nearVoid120) return 1;
    switch (evadeMove) {
        case JKBSBX_EVADE_BACK_HANDSPRING:
        case JKBSBX_EVADE_ROLL_LEFT:
        case JKBSBX_EVADE_ROLL_RIGHT:
        case JKBSBX_EVADE_ROLL_DIAG_FL:
        case JKBSBX_EVADE_ROLL_DIAG_FR:
        case JKBSBX_EVADE_ROLL_DIAG_BL:
        case JKBSBX_EVADE_ROLL_DIAG_BR:
            return 0;
        default:
            return 1;
    }
}

/* Seam 3: Ceiling-aware under-bridge void recovery action codes. */
enum {
    JKBSBX_VOIDREC_NONE          = 0,
    JKBSBX_VOIDREC_SWING_LATERAL = 1, /* Blocked underside overhead -> swing laterally past bridge edge */
    JKBSBX_VOIDREC_MHALTTAP      = 2, /* ACTIVATE0 descending mhalt (+0.75*rank = +3.00 Z) */
    JKBSBX_VOIDREC_MFLIP         = 3  /* ACTIVATE0 ascending mflip (+0.50*rank = +2.00 Z) */
};

/* Seam 3 (v168): Aggressive, ceiling-safe under-bridge & abyss void recovery planner.
 *  - Zero vz dead zone (<= -0.005f descending / >= +0.005f ascending matching force_jump.cog:260,286).
 *  - Early ceiling-safe under-bridge hover-halt: when overheadBlocked, halts at vz <= -1.15f if
 *    post-halt vzPost is ceiling-safe (or emergency vz <= -1.85f, keeping >= 1.15 JKU/s margin above
 *    FALLDEATH's -3.0 instant kill!) while continuing lateral sky-steer.
 *  - Immediate ballistic MFLIP (+0.50*fjRank) chaining after MHALTTAP whenever predApexZ < needZ
 *    (needZ = recoverZ + 0.35 + 0.35*clamp(horizToSafe,0,2.50)) and ceiling-safe, up to vz <= 2.95f! */
static inline int jkBotSbx_PlanVoidRecoveryEx(int forceEnabled, int fjRank, float mana,
                                              int jumpActivated, int inUpwardThrust,
                                              float vx, float vy, float vz,
                                              float selfZ, float recoverZ,
                                              float ceilH, float cnx, float cny, float cnz,
                                              int doneFlipHint, float horizToSafe)
{
    float dzToSafe = recoverZ - selfZ;
    int overheadBlocked = (dzToSafe > 0.15f && ceilH < dzToSafe + 0.25f && ceilH < 2.15f);

    if (!forceEnabled || fjRank < 1 || mana < 20.0f || jumpActivated)
        return overheadBlocked ? JKBSBX_VOIDREC_SWING_LATERAL : JKBSBX_VOIDREC_NONE;
    if (fjRank > 4) fjRank = 4;

    if (overheadBlocked) {
        float vzPost = vz + 0.75f * (float)fjRank;
        if ((vz <= -1.15f &&
             jkBotSbx_CeilingSafeForImpulse(vx, vy, vzPost, ceilH, cnx, cny, cnz, 0.0f)) ||
            vz <= -1.85f)
            return JKBSBX_VOIDREC_MHALTTAP;
        return JKBSBX_VOIDREC_SWING_LATERAL;
    }

    if (vz <= -0.005f)
        return JKBSBX_VOIDREC_MHALTTAP;

    if (!inUpwardThrust && !doneFlipHint && vz >= 0.005f && vz <= 2.95f) {
        float hClamp = horizToSafe < 0.0f ? 0.0f : (horizToSafe > 2.50f ? 2.50f : horizToSafe);
        float needZ = recoverZ + 0.35f + 0.35f * hClamp;
        float predApexZ = selfZ + (vz * vz) / 8.80f;
        if (predApexZ < needZ) {
            float vzNew = vz + 0.50f * (float)fjRank;
            if (jkBotSbx_CeilingSafeForImpulse(vx, vy, vzNew, ceilH, cnx, cny, cnz, 0.0f))
                return JKBSBX_VOIDREC_MFLIP;
        }
    }
    return JKBSBX_VOIDREC_NONE;
}

static inline int jkBotSbx_PlanVoidRecovery(int forceEnabled, int fjRank, float mana,
                                            int jumpActivated, int inUpwardThrust,
                                            float vx, float vy, float vz,
                                            float selfZ, float recoverZ,
                                            float ceilH, float cnx, float cny, float cnz,
                                            int doneFlipHint)
{
    return jkBotSbx_PlanVoidRecoveryEx(forceEnabled, fjRank, mana, jumpActivated, inUpwardThrust,
                                       vx, vy, vz, selfZ, recoverZ, ceilH, cnx, cny, cnz,
                                       doneFlipHint, 0.35f);
}

/* Seam 2: Turn-bounded runway probe cap for Bot_SbxRunSafeDrop (P2 #9).
 * When an active route waypoint dn ahead turns away from the cliff (turnCos < 0.70f),
 * cap stepLethal forward probe to dn + 0.32f instead of probing 1.65u past the corner. */
static inline float jkBotSbx_TurnBoundedProbeDist(float runway, int hasTurnWaypoint,
                                                  float distToWaypoint, float turnCos)
{
    if (!hasTurnWaypoint || distToWaypoint <= 0.02f || distToWaypoint >= runway)
        return runway;
    if (turnCos >= 0.70f)
        return runway;
    float cap = distToWaypoint + 0.32f;
    return cap < runway ? cap : runway;
}

/* Seam 2: Pit jump-out predicate (P1 #6: m4 Sec 45/52 0.275u pit lip). */
static inline int jkBotSbx_PitJumpOutAllowed(float stepRise, int targetWalkable, int targetHazard)
{
    return (!targetHazard && targetWalkable && stepRise > 0.25f && stepRise <= 0.65f) ? 1 : 0;
}

/* Seam 2: Slope skim vertical velocity tolerance under Force Speed in Bot_Runway (P2 #11). */
static inline int jkBotSbx_SpeedSkimAllowed(float vz)
{
    return (vz <= 1.10f && vz >= -2.20f) ? 1 : 0;
}

#endif /* _JKBOTSBX_H */
