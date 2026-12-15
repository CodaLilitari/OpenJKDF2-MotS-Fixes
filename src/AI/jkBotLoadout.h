#ifndef _JKBOTLOADOUT_H
#define _JKBOTLOADOUT_H

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* A saved JK multiplayer character, built before joining a session.
 * The stock character editor grants three stars per rank, four per power,
 * neutral powers at rank 1 and successive side powers at ranks 4..7.
 * These are JK inventory bins, not input ordinals or MotS bins.
 * No live inventory, mana, health or ammunition is changed here.
 */
typedef struct jkBotLoadout {
    int rank, unspent;
    int stars[35];
} jkBotLoadout;

enum { JKBOT_STYLE_BALANCED, JKBOT_STYLE_MASTER, JKBOT_STYLE_COMPETITIVE };

static inline int jkBotLoadout_Style(const char *name)
{
    if (!name || !strcmp(name, "balanced")) return JKBOT_STYLE_BALANCED;
    if (!strcmp(name, "master")) return JKBOT_STYLE_MASTER;
    if (!strcmp(name, "competitive")) return JKBOT_STYLE_COMPETITIVE;
    return -1;
}

/* Generic stock JK1 .jkl template/thing throwable-debris scanner.
 * Parses SECTION: TEMPLATES (with parent inheritance) and SECTION: THINGS
 * to count placed SITH_THING_DEBRIS (type=debris, move=physics, mass>0)
 * objects without any map-name checks or hardcoded coordinates. */
enum { JKBOT_DEBRIS_MAX_TPL = 512 };
typedef struct jkBotDebrisTpl {
    char name[48];
    char parent[48];
    signed char isDebris;  /* -1 inherit, 0 no, 1 yes */
    signed char isPhysics; /* -1 inherit, 0 no, 1 yes */
    signed char hasMass;   /* -1 inherit, 0 no, 1 yes */
    signed char isItem;    /* -1 inherit, 0 no, 1 yes */
} jkBotDebrisTpl;

typedef struct jkBotDebrisScan {
    int section; /* 0=other, 1=templates, 2=things */
    int numTpls;
    int debrisThings;
    int itemThings;
    jkBotDebrisTpl tpls[JKBOT_DEBRIS_MAX_TPL];
} jkBotDebrisScan;

static inline int jkBotDebris_IEq(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        ++a; ++b;
    }
    return !*a && !*b;
}

static inline int jkBotDebris_INeq(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        if (!a[i] || !b[i]) return a[i] == b[i];
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0;
    }
    return 1;
}

static inline void jkBotDebrisScan_Init(jkBotDebrisScan *scan)
{
    if (!scan) return;
    memset(scan, 0, sizeof(*scan));
}

static inline int jkBotDebrisScan_FindTpl(const jkBotDebrisScan *scan, const char *name)
{
    for (int i = 0; i < scan->numTpls; ++i)
        if (jkBotDebris_IEq(scan->tpls[i].name, name)) return i;
    return -1;
}

static inline int jkBotDebrisScan_TplIsThrowable(const jkBotDebrisScan *scan, const char *name)
{
    int idx = jkBotDebrisScan_FindTpl(scan, name);
    if (idx < 0) return 0;
    int isDebris = -1, isPhysics = -1, hasMass = -1;
    for (int depth = 0; depth < 12 && idx >= 0; ++depth) {
        const jkBotDebrisTpl *t = &scan->tpls[idx];
        if (isDebris < 0 && t->isDebris >= 0) isDebris = t->isDebris;
        if (isPhysics < 0 && t->isPhysics >= 0) isPhysics = t->isPhysics;
        if (hasMass < 0 && t->hasMass >= 0) hasMass = t->hasMass;
        if (isDebris >= 0 && isPhysics >= 0 && hasMass >= 0) break;
        if (!t->parent[0] || jkBotDebris_IEq(t->parent, "none")) break;
        idx = jkBotDebrisScan_FindTpl(scan, t->parent);
    }
    return isDebris == 1 && isPhysics == 1 && hasMass == 1;
}

static inline int jkBotDebrisScan_TplIsItem(const jkBotDebrisScan *scan, const char *name)
{
    int idx = jkBotDebrisScan_FindTpl(scan, name);
    if (idx < 0) return 0;
    for (int depth = 0; depth < 12 && idx >= 0; ++depth) {
        const jkBotDebrisTpl *t = &scan->tpls[idx];
        if (t->isItem >= 0) return t->isItem == 1;
        if (!t->parent[0] || jkBotDebris_IEq(t->parent, "none")) break;
        idx = jkBotDebrisScan_FindTpl(scan, t->parent);
    }
    return 0;
}

static inline void jkBotDebrisScan_FeedLine(jkBotDebrisScan *scan, const char *line)
{
    if (!scan || !line) return;
    const char *p = line;
    while (*p && isspace((unsigned char)*p)) ++p;
    if (!*p || *p == '#') return;
    if (jkBotDebris_INeq(p, "section:", 8)) {
        p += 8;
        while (*p && isspace((unsigned char)*p)) ++p;
        if (jkBotDebris_INeq(p, "templates", 9)) scan->section = 1;
        else if (jkBotDebris_INeq(p, "things", 6)) scan->section = 2;
        else scan->section = 0;
        return;
    }
    if (scan->section == 1) {
        if (jkBotDebris_INeq(p, "world", 5)) return;
        char tname[48], pname[48];
        size_t tn = 0, pn = 0;
        while (*p && !isspace((unsigned char)*p) && tn + 1 < sizeof(tname)) tname[tn++] = *p++;
        tname[tn] = 0;
        while (*p && isspace((unsigned char)*p)) ++p;
        while (*p && !isspace((unsigned char)*p) && pn + 1 < sizeof(pname)) pname[pn++] = *p++;
        pname[pn] = 0;
        if (!tn || !pn || scan->numTpls >= JKBOT_DEBRIS_MAX_TPL) return;
        int idx = jkBotDebrisScan_FindTpl(scan, tname);
        jkBotDebrisTpl *t = (idx >= 0) ? &scan->tpls[idx] : &scan->tpls[scan->numTpls++];
        memset(t, 0, sizeof(*t));
        memcpy(t->name, tname, tn + 1);
        memcpy(t->parent, pname, pn + 1);
        t->isDebris = -1; t->isPhysics = -1; t->hasMass = -1; t->isItem = -1;
        while (*p) {
            while (*p && isspace((unsigned char)*p)) ++p;
            if (!*p || *p == '#') break;
            const char *tok = p;
            while (*p && !isspace((unsigned char)*p)) ++p;
            size_t len = (size_t)(p - tok);
            if (len > 5 && jkBotDebris_INeq(tok, "type=", 5)) {
                t->isDebris = (len == 11 && jkBotDebris_INeq(tok + 5, "debris", 6)) ? 1 : 0;
                t->isItem = (len == 9 && jkBotDebris_INeq(tok + 5, "item", 4)) ? 1 : 0;
            } else if (len > 5 && jkBotDebris_INeq(tok, "move=", 5)) {
                t->isPhysics = (len == 12 && jkBotDebris_INeq(tok + 5, "physics", 7)) ? 1 : 0;
            } else if (len > 5 && jkBotDebris_INeq(tok, "mass=", 5)) {
                char num[32];
                size_t nl = len - 5;
                if (nl >= sizeof(num)) nl = sizeof(num) - 1;
                memcpy(num, tok + 5, nl); num[nl] = 0;
                t->hasMass = (strtod(num, NULL) > 0.0) ? 1 : 0;
            }
        }
    } else if (scan->section == 2) {
        if (jkBotDebris_INeq(p, "world", 5)) return;
        const char *tok0 = p;
        while (*p && !isspace((unsigned char)*p)) ++p;
        if (p == tok0 || p[-1] != ':') return;
        while (*p && isspace((unsigned char)*p)) ++p;
        char tname[48];
        size_t tn = 0;
        while (*p && !isspace((unsigned char)*p) && tn + 1 < sizeof(tname)) tname[tn++] = *p++;
        tname[tn] = 0;
        if (tn && jkBotDebrisScan_TplIsThrowable(scan, tname))
            scan->debrisThings++;
        else if (tn && jkBotDebrisScan_TplIsItem(scan, tname))
            scan->itemThings++;
    }
}

static inline int jkBotDebrisScan_Count(const jkBotDebrisScan *scan)
{
    return scan ? scan->debrisThings : 0;
}

static inline int jkBotDebrisScan_ItemCount(const jkBotDebrisScan *scan)
{
    return scan ? scan->itemThings : 0;
}

/* Map-size-aware general debris density rule (zero map-name checks):
 * - Sparse/zero debris (debris < 12 OR debris*10 < items): 0 -> Throw 0 + Lightning 3
 * - Moderate debris (12 <= debris < 25 AND debris*10 >= items): 1 -> Throw 1 + Lightning 2
 * - Dense debris (debris >= 25 AND debris*10 >= items): 2 -> Throw 2 + Lightning 1 */
static inline int jkBotLoadout_ThrowTier(int debrisCount, int itemCount)
{
    if (debrisCount < 12 || debrisCount * 10 < itemCount) return 0;
    return (debrisCount >= 25) ? 2 : 1;
}

static inline int jkBotLoadout_PlanEx(int rank, int dark, int style, int throwTier, jkBotLoadout *out)
{
    if (!out || rank < 0 || rank > 8 || (dark != 0 && dark != 1)
            || style < JKBOT_STYLE_BALANCED || style > JKBOT_STYLE_COMPETITIVE) return 0;
    *out = (jkBotLoadout){0};
    out->rank = rank;
    out->unspent = rank * 3;
    if (!rank) return 1;
    const int side = dark ? 30 : 25;
    if (rank == 8 && style == JKBOT_STYLE_MASTER) {
        /* The original editor derives the rank-eight special only with all
         * four side powers at four stars and no neutral/opposite powers.
         * The remaining eight stars stay unspent, exactly as in the editor. */
        for (int i = 0; i < 4; ++i) out->stars[side + i] = 4;
        out->unspent -= 16;
        return 1;
    }
    const int balanced[] = {21, 22, side, 24, 23, side+1, side+2, side+3};
    if (style == JKBOT_STYLE_COMPETITIVE) {
        /* Rank-8 competitive metas (24 legal spendable stars, 0 unspent):
         * Light:             Jump 4, Speed 4, Pull 4, Absorb 4, Healing 4, Blinding 3, Seeing 1
         * Dark (tier 0):     Jump 4, Speed 4, Pull 4, Grip 4, Destruction 4, Lightning 3, Throw 0, Seeing 1
         * Dark (tier 1):     Jump 4, Speed 4, Pull 4, Grip 4, Destruction 4, Lightning 2, Throw 1, Seeing 1
         * Dark (tier 2):     Jump 4, Speed 4, Pull 4, Grip 4, Destruction 4, Lightning 1, Throw 2, Seeing 1 */
        if (dark) {
            const int tCap = (throwTier >= 2) ? 2 : (throwTier == 1 ? 1 : 0);
            const int lCap = 3 - tCap;
            const int order[] = {21, 22, 24, 31, 33, 32, 30, 23};
            const int cap[]   = { 4,  4,  4,  4,  4, lCap, tCap, 1};
            const int count = (int)(sizeof(order) / sizeof(*order));
            for (int level = 1; level <= 4 && out->unspent; ++level) {
                for (int i = 0; i < count && out->unspent; ++i) {
                    int bin = order[i];
                    if (level > cap[i]) continue;
                    if (bin >= side && bin < side+4 && rank < 4 + bin-side) continue;
                    out->stars[bin]++;
                    out->unspent--;
                }
            }
            return 1;
        }
        const int order[] = {21, 22, 24, 28, 25, 27, 23};
        const int cap[]   = { 4,  4,  4,  4,  4,  3,  1};
        const int count = (int)(sizeof(order) / sizeof(*order));
        for (int level = 1; level <= 4 && out->unspent; ++level) {
            for (int i = 0; i < count && out->unspent; ++i) {
                int bin = order[i];
                if (level > cap[i]) continue;
                if (bin >= side && bin < side+4 && rank < 4 + bin-side) continue;
                out->stars[bin]++;
                out->unspent--;
            }
        }
        return 1;
    }
    int count = (int)(sizeof(balanced) / sizeof(*balanced));
    for (int level = 1; level <= 4 && out->unspent; ++level) {
        for (int i = 0; i < count && out->unspent; ++i) {
            int bin = balanced[i];
            if (bin >= side && bin < side+4 && rank < 4 + bin-side) continue;
            out->stars[bin]++;
            out->unspent--;
        }
    }
    return 1;
}

static inline int jkBotLoadout_Plan(int rank, int dark, int style, jkBotLoadout *out)
{
    return jkBotLoadout_PlanEx(rank, dark, style, 0, out);
}
#endif
