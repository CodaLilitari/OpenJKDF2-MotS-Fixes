/* Copyright (c) 2026 Coda Lilitari. SPDX-License-Identifier: MIT
 *
 * Runtime Saber Battle X (SBX-JK v3.1 + SBX Dual Sabers) bot support:
 *  - Auto-detection via bins 142..144 (+ 147 Dual Sabers add-on)
 *  - Strict Sabers-Only enforcement (never guns/fists/forbidden bins 49,50,62)
 *  - Multi-weapon stance selection & maintenance across Weapon 5 (Sith Staff/Dual),
 *    Weapon 10 (Single: Classic/Kyle/Ninja/Jerec/Sariss), and Weapon 9 (Long: 2x reach)
 *  - Per-bot built-in SBX defaults (Lilitari = Light Staff Sariss/Maul RED) + explicit overrides
 *  - Saber color maintenance via Bin 45 glowcolor.cog (0..9) + post-respawn re-ignition guard
 *  - SBX Force Push off ledges (multi-step probe, lethal priority, active ledge-angle flanking)
 *  - SBX Force Saber Throw (Bin 37) in FF in lieu of Force Lightning (32) / Force Throw (30)
 *  - Full 4-part SBX Midair Ledge Recovery (yaw snap + Speed + 0-mana Roll + Halt/Flip chain)
 *  - Upgraded Force Speed + proactive SBX Navigation/Shortcut/Combat Force Jump chaining
 *  - Generic 00_sectordamage.cog hazard exclusion + large 3DO terrain node seeding
 *
 * Included by src/AI/jkBot.c; 100% inert when Bot_SbxActive() == 0.
 */

static struct {
    int detected, active, hasDualAddon, dualRetargetLive, academyDualMissing;
    int forceOverride; /* -1=auto, 0=off, 1=on */
    int stylePref, wantColor, isLilitari, inFormalDuel;
    int lifeIndex;
    int targetWeapon, targetStance;
    int stanceSteps, colorSteps;
    flex_t nextDualTapAt, nextIgniteAt, nextStanceAt, nextColorAt;
    flex_t saberThrowUntil, nextSaberThrowAt, nextPushAt, nextDestructionAt, nextToggleOffAt;
    flex_t nextEvadeAt, nextHopSpinAt, nextSpinAt, nextMidairAt;
    flex_t nextGroundJumpAt, nextSpeedOnAt, nextFlankScanAt;
    int doneMidairFlip, inLedgeRec;
    int hasLastSafe;
    rdVector3 lastSafePos;
    SithSector *lastSafeSec;
    int navJumpActive, navJumpNeedMflip;
    rdVector3 navJumpTarget;
    flex_t navJumpStartZ;
    flex_t navJumpLaunchedAt;
    flex_t navJumpGraceUntil;
    flex_t navJumpUntil;
    flex_t lastCombatAt;
    int fjTapPhase;
    flex_t nextMidairFjAt;
    struct { int fromNode, toNode; flex_t until; } failedShortcuts[16];
    int shortcutFromIdx, shortcutTargetIdx;
    flex_t shortcutStartedAt;
    int flankBiasSide;
    flex_t flankBiasUntil;
    int axisLock, axisLockFast, axisLockDuck, axisLockSpin;
    flex_t axisLockFwd, axisLockSlide;
    int saberDisarmedByFlip;
    int swingCount, lastAtkTag;
    flex_t hookKickAt, nextHookKickAt;
    flex_t saberThrowStartAt;
    int saberThrowCurveSide, saberThrowVsBlocker;
    int lastKnockbackSlot;
    flex_t lastKnockbackUntil;
    int stalemateSlot;
    flex_t stalemateSince, lastTargetHp, recentlyBlockedUntil;
    int colorLogged, stanceLogged, detectLogged;
    uint32_t hazardSectorMask[8];
    int teleSaberThrows, telePushes, telePushLedge, teleDestruction, teleTogglesOff;
    int teleFrontFlips, teleBackFlips, teleRolls, teleHookKicks, teleFlyingKicks;
    int teleMidairFlips, teleMidairHalts, teleSoftTaps, teleCeilBlocked, teleHopSpins, teleCycloneSpins;
    int teleForceJumps, teleNavForceJumps, teleSpeedOn, teleLedgeRec;
    int teleMoveTicks, teleFastTicks;
    int teleStanceTaps, teleColorTaps;
} sbx;

static int Bot_SbxActive(void)
{
    return sbx.active && !Main_bMotsCompat;
}

static int Bot_SbxNavJumpActive(void)
{
    return Bot_SbxActive() && sbx.navJumpActive && bot.now < sbx.navJumpUntil;
}

static void Bot_SbxOnForceRequested(int bin)
{
    if (!Bot_SbxActive()) return;
    if (bin == SITHBIN_F_SPEED) sbx.teleSpeedOn++;
    else if (bin == SITHBIN_F_DESTRUCTION) sbx.teleDestruction++;
}

static void Bot_SbxCountNavForceJump(void)
{
    if (!Bot_SbxActive()) return;
    sbx.teleForceJumps++;
    sbx.teleNavForceJumps++;
}

static void Bot_SbxOnNavForceJumpStart(rdVector3 startPos, rdVector3 landingPos, flex_t flight, flex_t hold)
{
    if (!Bot_SbxActive()) return;
    sbx.navJumpActive = 1;
    sbx.navJumpNeedMflip = (landingPos.z - startPos.z > 1.45f) ? 1 : 0;
    sbx.navJumpTarget = landingPos;
    sbx.navJumpStartZ = startPos.z;
    sbx.navJumpLaunchedAt = bot.now + hold;
    sbx.navJumpGraceUntil = bot.now + hold + 0.18f;
    flex_t airCap = Bot_Min(1.65f, Bot_Max(0.80f, flight + 0.35f));
    sbx.navJumpUntil = bot.now + hold + airCap;
    sbx.teleForceJumps++;
    sbx.teleNavForceJumps++;
}

static void Bot_SbxConfigure(void)
{
    memset(&sbx, 0, sizeof(sbx));
    sbx.forceOverride = -1;
    const char *envSbx = getenv("JK_BOT_SBX");
    if (envSbx && !strcmp(envSbx, "0")) sbx.forceOverride = 0;
    else if (envSbx && !strcmp(envSbx, "1")) sbx.forceOverride = 1;
    sbx.stylePref = jkBotSbx_ParseStyle(getenv("JK_BOT_SBX_STYLE"));
    sbx.isLilitari = jkBotSbx_IsLilitari(bot.name);
    const char *colorEnv = getenv("JK_BOT_WEB_SABER_COLOR");
    if (!colorEnv || !*colorEnv) colorEnv = getenv("JK_BOT_SABER_COLOR");
    sbx.wantColor = jkBotSbx_ParseColor(colorEnv, bot.name);
    sbx.dualRetargetLive = 1;
    jkBotSbxLoadoutPlan initPlan;
    jkBotSbx_ResolveLoadout(sbx.stylePref, bot.name, colorEnv, 1, 1, 1, 1, 1, 0, 0, &initPlan);
    sbx.targetWeapon = initPlan.weapon;
    sbx.targetStance = initPlan.stance;
}

static void Bot_SbxResetLife(void)
{
    sbx.lifeIndex++;
    sbx.stanceSteps = 0;
    sbx.colorSteps = 0;
    sbx.nextDualTapAt = 0.0f;
    sbx.nextIgniteAt = 0.0f;
    sbx.nextStanceAt = 0.0f;
    sbx.nextColorAt = 0.0f;
    sbx.saberThrowUntil = 0.0f;
    sbx.nextSaberThrowAt = 0.0f;
    sbx.nextPushAt = 0.0f;
    sbx.nextDestructionAt = 0.0f;
    sbx.nextToggleOffAt = 0.0f;
    sbx.nextEvadeAt = 0.0f;
    sbx.nextHopSpinAt = 0.0f;
    sbx.nextSpinAt = 0.0f;
    sbx.nextMidairAt = 0.0f;
    sbx.nextGroundJumpAt = 0.0f;
    sbx.nextSpeedOnAt = 0.0f;
    sbx.nextFlankScanAt = 0.0f;
    sbx.doneMidairFlip = 0;
    sbx.inLedgeRec = 0;
    sbx.hasLastSafe = 0;
    sbx.lastSafeSec = NULL;
    sbx.navJumpActive = 0;
    sbx.navJumpNeedMflip = 0;
    sbx.navJumpLaunchedAt = 0.0f;
    sbx.navJumpGraceUntil = 0.0f;
    sbx.navJumpUntil = 0.0f;
    sbx.lastCombatAt = bot.now;
    sbx.fjTapPhase = 0;
    sbx.nextMidairFjAt = 0.0f;
    sbx.shortcutFromIdx = -1;
    sbx.shortcutTargetIdx = -1;
    sbx.shortcutStartedAt = 0.0f;
    sbx.flankBiasSide = 0;
    sbx.flankBiasUntil = 0.0f;
    sbx.saberDisarmedByFlip = 0;
    sbx.lastAtkTag = 0;
    sbx.hookKickAt = 0.0f;
    sbx.nextHookKickAt = 0.0f;
    sbx.saberThrowStartAt = 0.0f;
    sbx.saberThrowCurveSide = 0;
    sbx.saberThrowVsBlocker = 0;
    sbx.lastKnockbackSlot = -1;
    sbx.lastKnockbackUntil = 0.0f;
    sbx.stalemateSlot = -1;
    sbx.stalemateSince = 0.0f;
    sbx.lastTargetHp = 0.0f;
    sbx.recentlyBlockedUntil = 0.0f;
    sbx.colorLogged = 0;
    sbx.stanceLogged = 0;
}

static void Bot_SbxResetState(void)
{
    int ov = sbx.forceOverride, sp = sbx.stylePref, wc = sbx.wantColor, lil = sbx.isLilitari;
    memset(&sbx, 0, sizeof(sbx));
    sbx.forceOverride = ov;
    sbx.stylePref = sp;
    sbx.wantColor = wc;
    sbx.isLilitari = lil;
    sbx.dualRetargetLive = 1;
    sbx.lastKnockbackSlot = -1;
    sbx.stalemateSlot = -1;
    sbx.shortcutFromIdx = -1;
    sbx.shortcutTargetIdx = -1;
    jkBotSbxLoadoutPlan initPlan;
    jkBotSbx_ResolveLoadout(sbx.stylePref, bot.name, NULL, 1, 1, 1, 1, 1, 0, 0, &initPlan);
    sbx.targetWeapon = initPlan.weapon;
    sbx.targetStance = initPlan.stance;
}

static int Bot_SbxDetect(void)
{
    sbx.detected = 1;
    if (Main_bMotsCompat || sbx.forceOverride == 0) {
        sbx.active = 0;
        sbx.hasDualAddon = 0;
        return 0;
    }
    const SithInventoryType *ev = sithInventory_GetType(JKBSBX_BIN_EVASION);
    const SithInventoryType *sw = sithInventory_GetType(JKBSBX_BIN_SABERSWITCH);
    const SithInventoryType *st = sithInventory_GetType(JKBSBX_BIN_SABERSTANCE);
    int binsOk = ev && sw && st &&
        (ev->flags & SITHINVENTORY_TYPE_REGISTERED) && ev->cog &&
        (sw->flags & SITHINVENTORY_TYPE_REGISTERED) && sw->cog &&
        (st->flags & SITHINVENTORY_TYPE_REGISTERED) && st->cog &&
        jkBotSbx_StrIEq(ev->fpath, "evasion");
    if (!binsOk) {
        sbx.active = 0;
        sbx.hasDualAddon = 0;
        return 0;
    }
    sbx.active = 1;
    const SithInventoryType *ds = sithInventory_GetType(JKBSBX_BIN_DUALSABERS);
    sbx.hasDualAddon = (ds && (ds->flags & SITHINVENTORY_TYPE_REGISTERED) && ds->cog) ? 1 : 0;
    bot.sabersOnly = 1;
    jkBotSbxLoadoutPlan plan;
    jkBotSbx_ResolveLoadout(sbx.stylePref, bot.name, NULL, 1, 1, 1,
                            sbx.hasDualAddon, sbx.dualRetargetLive, sbx.lifeIndex,
                            sbx.inFormalDuel, &plan);
    sbx.targetWeapon = plan.weapon;
    sbx.targetStance = plan.stance;
    if (!sbx.detectLogged) {
        sbx.detectLogged = 1;
        fprintf(stderr, "BOT_SBX_DETECT name=%s active=1 dual=%d lilitari=%d style=%d want_wep=%d want_stance=%d want_color=%d\n",
                bot.name, sbx.hasDualAddon, sbx.isLilitari, sbx.stylePref,
                sbx.targetWeapon, sbx.targetStance, sbx.wantColor);
        fflush(stderr);
    }
    return 1;
}

static void Bot_SbxScanHazardSectors(void)
{
    memset(sbx.hazardSectorMask, 0, sizeof(sbx.hazardSectorMask));
    if (!Bot_SbxActive() || !bot.world || !bot.world->aCogs) return;
#ifndef COG_CRC32_SYMBOL_NAMES
    for (int c = 0; c < bot.world->numCogs; c++) {
        sithCog *cog = &bot.world->aCogs[c];
        if (!cog->pSymbolTable || !cog->pSymbolTable->aSymbols) continue;
        SithCogSymbolTable *table = cog->pSymbolTable;
        int damSec = -1;
        flex_t damage = 0.0f;
        int sawDamSec = 0, sawDamage = 0;
        for (uint32_t i = 0; i < table->numUsedSymbols && i < table->tableSize; i++) {
            SithCogSymbol *sym = &table->aSymbols[i];
            if (!sym->pName) continue;
            if (jkBotSbx_StrIEq(sym->pName, "damageSector")) {
                if (sym->val.type == SITHCOG_VALUE_INT) {
                    damSec = (int)sym->val.data[0]; sawDamSec = 1;
                } else if (sym->val.type == SITHCOG_VALUE_FLOAT) {
                    damSec = (int)sym->val.dataAsFloat[0]; sawDamSec = 1;
                }
            } else if (jkBotSbx_StrIEq(sym->pName, "damage")) {
                if (sym->val.type == SITHCOG_VALUE_FLOAT) {
                    damage = sym->val.dataAsFloat[0]; sawDamage = 1;
                } else if (sym->val.type == SITHCOG_VALUE_INT) {
                    damage = (flex_t)(int)sym->val.data[0]; sawDamage = 1;
                }
            }
        }
        if (sawDamSec && sawDamage && damage >= 20.0f && damSec >= 0 && damSec < 256)
            sbx.hazardSectorMask[damSec >> 5] |= 1u << (damSec & 31);
    }
#endif
}

static int Bot_SbxSectorHazard(const SithSector *s)
{
    if (!Bot_SbxActive() || !s) return 0;
    if (s->id < 256u && (sbx.hazardSectorMask[s->id >> 5] & (1u << (s->id & 31))))
        return 1;
    return 0;
}

static void Bot_SbxOnNewWorld(void)
{
    Bot_SbxResetState();
    if (Bot_SbxDetect()) {
        Bot_SbxScanHazardSectors();
    }
}

/* Seed walkable grid nodes across large standable static 3DO terrain fixtures
 * (e.g. islandruins 3DO islands & ruin tops inside open Sector 0). */
static void Bot_SbxSeedTerrainNodes(void)
{
    if (!Bot_SbxActive() || !bot.world) return;
    for (int i = 0; i < Bot_ThingCount() && bot.nNodes < BOT_NODES - 32; i++) {
        SithThing *thing = &bot.world->aThings[i];
        if (!Bot_StaticFixture(thing) || !(thing->flags & SITH_TF_STANDABLE) ||
            !thing->sector || !Bot_SectorSafe(thing->sector) ||
            !thing->renderData.model3) continue;
        rdModel3 *model = thing->renderData.model3;
        if (!model->numGeos || !model->aGeos[0].aMeshes) continue;
        flex_t minX = 1e20f, maxX = -1e20f, minY = 1e20f, maxY = -1e20f;
        flex_t minZ = 1e20f, maxZ = -1e20f;
        int nVerts = 0;
        for (uint32_t m = 0; m < model->aGeos[0].numMeshes; m++) {
            rdMesh *mesh = &model->aGeos[0].aMeshes[m];
            for (int v = 0; v < mesh->numVertices; v++) {
                rdVector3 p = mesh->aVertices[v];
                flex_t wx = thing->position.x + p.x * thing->orient.rvec.x + p.y * thing->orient.lvec.x + p.z * thing->orient.uvec.x;
                flex_t wy = thing->position.y + p.x * thing->orient.rvec.y + p.y * thing->orient.lvec.y + p.z * thing->orient.uvec.y;
                flex_t wz = thing->position.z + p.x * thing->orient.rvec.z + p.y * thing->orient.lvec.z + p.z * thing->orient.uvec.z;
                if (!isfinite(wx) || !isfinite(wy) || !isfinite(wz)) continue;
                minX = Bot_Min(minX, wx); maxX = Bot_Max(maxX, wx);
                minY = Bot_Min(minY, wy); maxY = Bot_Max(maxY, wy);
                minZ = Bot_Min(minZ, wz); maxZ = Bot_Max(maxZ, wz);
                nVerts++;
            }
        }
        flex_t spanX = maxX - minX, spanY = maxY - minY, spanZ = maxZ - minZ;
        if (nVerts < 6 || (spanX < 2.5f && spanY < 2.5f) || !isfinite(spanZ)) continue;
        flex_t step = 1.60f;
        flex_t probeDepth = Bot_Clamp(spanZ + 0.45f, 0.60f, 5.0f);
        for (flex_t gx = minX + 0.60f; gx <= maxX - 0.60f && bot.nNodes < BOT_NODES - 32; gx += step) {
            for (flex_t gy = minY + 0.60f; gy <= maxY - 0.60f && bot.nNodes < BOT_NODES - 32; gy += step) {
                rdVector3 probe = {gx, gy, maxZ + BOT_FOOT_HEIGHT + 0.12f};
                SithSector *psec = Bot_SectorAt(&probe, thing->sector);
                if (!Bot_SectorSafe(psec) || (psec->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_USETHRUST | SITH_SECTOR_NOGRAVITY)))
                    continue;
                rdVector3 standing;
                SithSector *fsec = NULL;
                int fixIdx = -1;
                if (!Bot_StandingFloor(probe, psec, probeDepth, &standing, &fsec, 0, &fixIdx, 0))
                    continue;
                if (fixIdx < 0 || !Bot_SectorSafe(fsec) ||
                    (fsec->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_USETHRUST | SITH_SECTOR_NOGRAVITY)))
                    continue;
                Bot_AddNode(standing, fsec, -1, 0.90f);
            }
        }
    }
}

/* Portable second-hilt detector matching jkPlayer_HasSecondHilt without requiring a WASM-only symbol. */
static int Bot_SbxHasSecondHilt(const SithThing *self)
{
    if (!self || !(self->jkFlags & JKBSBX_FLAG_DUALSABERS) ||
        !self->pPuppetClass || !self->renderData.model3)
        return 0;
    const rdModel3 *model = self->renderData.model3;
    int primary = self->pPuppetClass->aJoints[JOINTTYPE_PRIMARYWEAP];
    int secondary = self->pPuppetClass->aJoints[JOINTTYPE_SECONDARYWEAP];
    if (primary == secondary || secondary < 0 || secondary >= (int)model->numHNodes || !model->aHierarchyNodes)
        return 0;
    return jkBotSbx_EndsWithI(model->aHierarchyNodes[secondary].name, "lhand");
}

static const char *Bot_SbxPuppetName(const SithThing *self)
{
    if (!self || !self->pPuppetClass) return NULL;
#ifdef SITH_DEBUG_STRUCT_NAMES
    return self->pPuppetClass->name;
#else
    if (!sithPuppet_pClassHashtable) return NULL;
    static const char *const kSbxPups[] = {
        "ky.pup", "ky_ext.pup", "ky_nk.pup", "ky_je.pup", "ky_sa.pup",
        "ky_ls.pup", "ky_ls2.pup", "ky_bo.pup", "ky_ja.pup", "ky_rg.pup", "ky_rgd.pup"
    };
    for (unsigned i = 0; i < sizeof(kSbxPups) / sizeof(kSbxPups[0]); i++) {
        if (stdHashtbl_Find(sithPuppet_pClassHashtable, kSbxPups[i]) == self->pPuppetClass)
            return kSbxPups[i];
    }
    return NULL;
#endif
}

static int Bot_SbxCurrentStance(const SithThing *self)
{
    if (!self || !self->actorParams.pPlayer) return JKBSBX_STANCE_UNKNOWN;
    int curWep = sithInventory_GetCurrentWeapon((SithThing *)self);
    int hasSecond = Bot_SbxHasSecondHilt(self);
    const char *pup = Bot_SbxPuppetName(self);
    return jkBotSbx_ClassifyStance(curWep, self->jkFlags, hasSecond, pup);
}

static int Bot_SbxHasWeapon(SithThing *self, int weapon)
{
    if (!self || !jkBotSbx_IsSaberWeapon(weapon)) return 0;
    if (sbx.inFormalDuel && weapon != JKBSBX_WEAP_SINGLE) return 0;
    return sithInventory_IsInventoryAvailable(self, weapon) &&
           sithInventory_GetInventory(self, weapon) > 0.0f;
}

static int Bot_SbxHasSaberThrow(SithThing *self)
{
    if (!Bot_SbxActive() || !self || !bot.forceEnabled || sbx.inFormalDuel) return 0;
    return sithInventory_IsInventoryAvailable(self, JKBSBX_F_SABERTHROW) &&
           sithInventory_GetInventory(self, JKBSBX_F_SABERTHROW) > 0.0f &&
           Bot_PowerKey(JKBSBX_F_SABERTHROW) >= 0;
}

static int Bot_SbxIsMawSkin(const SithThing *self)
{
    if (!self || !self->renderData.model3) return 0;
    return jkBotSbx_StrIEq(self->renderData.model3->filename, "maw.3do");
}

static const char *Bot_SbxWeaponMeshName(const SithThing *self)
{
    return (self && self->playerInfo && self->playerInfo->rd_thing.model3)
        ? self->playerInfo->rd_thing.model3->filename : NULL;
}

static int Bot_SbxIsLit(const SithThing *self)
{
    if (!self) return 0;
    return jkBotSbx_IsLitMesh(self->jkFlags, Bot_SbxWeaponMeshName(self));
}

/* Effective Jedi rank: falls back to SITHBIN_F_JUMP when jhs_start.cog pulses bin 20 = 0! */
static int Bot_SbxEffectiveJediRank(SithThing *self)
{
    if (!self) return 0;
    int jRank = (int)sithInventory_GetInventory(self, SITHBIN_JEDI_RANK);
    if (jRank > 0) return jRank;
    int fjRank = (int)sithInventory_GetInventory(self, SITHBIN_F_JUMP);
    return fjRank > 0 ? fjRank : 0;
}

/* True inside upward antigrav tubes (e.g. m5.jkl M5_ANTIGRAV.COG +5.0 Z thrust):
 * adding +2.0..+3.9 Z Force Jump/Flip inside upward thrust guarantees ceiling splatter! */
static int Bot_SbxInUpwardThrust(const SithThing *self)
{
    if (!self || !self->sector) return 0;
    return (self->sector->flags & SITH_SECTOR_USETHRUST) != 0 &&
           self->sector->thrust.z > 0.5f;
}

/* Suppress all non-FJ Force/item hotkeys & skill cycle keys during 2-frame airborne FJ tap/release
 * so sithInventory.c:1363 sees curPower == SITHBIN_F_JUMP (21) and dispatches DEACTIVATED cleanly! */
static void Bot_SbxSuppressOtherForceHotkeys(int fjKey)
{
    for (int k = INPUT_FUNC_ACTIVATE0; k <= INPUT_FUNC_ACTIVATE31 && k < INPUT_FUNC_MAX; k++) {
        if (k != fjKey) bot.keys[k] = 0;
    }
    bot.keys[INPUT_FUNC_USESKILL] = 0;
    bot.keys[INPUT_FUNC_NEXTSKILL] = 0;
    bot.keys[INPUT_FUNC_PREVSKILL] = 0;
}

/* Extended SBX ceiling clearance probe up to 3.20 JKU (covers +3.90 Z launch + +2.00 Z mflip),
 * sampling current position plus 0.22s & 0.35s horizontal drift to catch sloped ceiling arches! */
static flex_t Bot_SbxMeasureCeiling(SithThing *self, rdVector3 horizVel, rdVector3 *normOut)
{
    const flex_t maxProbe = 3.20f;
    rdVector3 bestNorm = {0.0f, 0.0f, -1.0f};
    if (!self || !self->sector) {
        if (normOut) *normOut = bestNorm;
        return 0.0f;
    }
    flex_t r = (self->moveSize >= 0.02f && self->moveSize <= 0.25f) ? self->moveSize : 0.065f;
    flex_t best = Bot_ProbeCeilingUp(self, self->position, self->sector, maxProbe, &bestNorm);
    if (Bot_Horizontal(horizVel) > 0.15f && best > 0.02f) {
        static const flex_t times[2] = {0.22f, 0.35f};
        for (int k = 0; k < 2; k++) {
            rdVector3 p = {self->position.x + horizVel.x * times[k],
                           self->position.y + horizVel.y * times[k],
                           self->position.z};
            if (!Bot_Clear(self, self->sector, self->position, p, r, 1)) break;
            SithSector *psec = Bot_SectorAt(&p, self->sector);
            if (!Bot_SectorSafe(psec)) break;
            rdVector3 n = {0.0f, 0.0f, -1.0f};
            flex_t h = Bot_ProbeCeilingUp(self, p, psec, maxProbe, &n);
            if (h < best) { best = h; bestNorm = n; }
        }
    }
    if (normOut) *normOut = bestNorm;
    return best;
}

/* Forward declarations for locomotion helpers defined in jkBotSbxLoco.inc. */
static BotNavPhysicsProfile Bot_SbxNavPhysicsProfile(void);
static int Bot_SbxNeedsLandingManaReserve(SithThing *self);
static int Bot_SbxVoidReserveBlocks(SithThing *self, int bin);
static int Bot_SbxCenterlineLethalAhead(SithThing *self, rdVector3 pos, SithSector *hint, rdVector3 dir, flex_t reach);
static int Bot_SbxHasDryFloorAt(const SithThing *self, rdVector3 pos, SithSector *hint);
static int Bot_SbxNearestDryNode(const SithThing *self, rdVector3 *outPos, flex_t *outDist);
static int Bot_SbxDirSafe(SithThing *self, rdVector3 dir, flex_t probeDist, int allowNarrowWaterGap);
static int Bot_SbxTryGroundForceJump(SithThing *self, SithThing *target);
static void Bot_SbxLevelPitch(SithThing *self, SithThing *target);

/* Maintain strict Sabers-Only weapon (5 Sith / 9 Long / 10 Single), ignition,
 * multi-weapon stance (ACTIVATE19 = Bin 144), and saber color (Bin 45 glowcolor.cog). */
static void Bot_SbxMaintainLoadout(SithThing *self)
{
    sbx.axisLock = 0;
    sbx.axisLockFast = 0;
    sbx.axisLockDuck = 0;
    sbx.axisLockSpin = 0;
    sbx.axisLockFwd = 0.0f;
    sbx.axisLockSlide = 0.0f;
    if (!Bot_SbxActive() || !self || !self->actorParams.pPlayer) return;
    bot.sabersOnly = 1;

    int hasSith = Bot_SbxHasWeapon(self, JKBSBX_WEAP_SITH);
    int hasLong = Bot_SbxHasWeapon(self, JKBSBX_WEAP_LONG);
    int hasSingle = Bot_SbxHasWeapon(self, JKBSBX_WEAP_SINGLE);
    jkBotSbxLoadoutPlan plan;
    jkBotSbx_ResolveLoadout(sbx.stylePref, bot.name, NULL,
                            hasSith, hasLong, hasSingle,
                            sbx.hasDualAddon, sbx.dualRetargetLive,
                            sbx.lifeIndex, sbx.inFormalDuel, &plan);
    int wantWep = plan.weapon;
    int wantStance = plan.stance;
    if (wantWep == JKBSBX_WEAP_SITH &&
        wantStance == JKBSBX_STANCE_ACADEMY_DUAL && sbx.academyDualMissing) {
        wantStance = (sbx.lifeIndex & 1) ? JKBSBX_STANCE_BOC_DUAL : JKBSBX_STANCE_REVERSE_DUAL;
    }
    sbx.targetWeapon = wantWep;
    sbx.targetStance = wantStance;

    int curWep = sithInventory_GetCurrentWeapon(self);
    int lit = Bot_SbxIsLit(self);
    int drawing = sithInventory_GetInventory(self, JKBSBX_BIN_DRAWINGSABER) > 0.0f;
    int isDualTarget = (wantWep == JKBSBX_WEAP_SITH &&
                        (wantStance == JKBSBX_STANCE_BOC_DUAL ||
                         wantStance == JKBSBX_STANCE_ACADEMY_DUAL ||
                         wantStance == JKBSBX_STANCE_REVERSE_DUAL));

    /* 1. Equip target saber (5 / 9 / 10) and keep it ignited (never guns or fists!). */
    if (curWep != wantWep || !lit) {
        int wantDual = (isDualTarget && sbx.hasDualAddon && sbx.dualRetargetLive);
        int dualKey = wantDual ? Bot_PowerKey(JKBSBX_BIN_DUALSABERS) : -1;
        if (wantDual && dualKey >= 0) {
            if (bot.now >= sbx.nextDualTapAt && !bot.previous[dualKey]) {
                bot.keys[dualKey] = 1;
                sbx.nextDualTapAt = bot.now + 1.15f;
                bot.nextSelect = bot.now + 0.50f;
            }
            return;
        }
        if (curWep != wantWep) {
            int selKey = INPUT_FUNC_SELECT1 + wantWep - 1;
            if (selKey >= INPUT_FUNC_SELECT1 && selKey <= INPUT_FUNC_SELECT0 &&
                bot.now >= bot.nextSelect && !bot.previous[selKey]) {
                bot.keys[selKey] = 1;
                bot.nextSelect = bot.now + 0.45f;
            }
            return;
        }
        if (!lit && !drawing && bot.now >= sbx.nextIgniteAt) {
            int swKey = Bot_PowerKey(JKBSBX_BIN_SABERSWITCH);
            if (swKey >= 0 && !bot.previous[swKey]) {
                bot.keys[swKey] = 1;
                sbx.nextIgniteAt = bot.now + 0.65f;
            }
        }
        return;
    }

    if (drawing) return;

    /* 2. Maintain preferred stance across ALL THREE SBX weapons (5, 9, 10). */
    if (!sbx.inFormalDuel && jkBotSbx_IsSaberWeapon(curWep)) {
        const char *pup = Bot_SbxPuppetName(self);
        int curStance = Bot_SbxCurrentStance(self);
        if (curStance == wantStance) {
            if (!sbx.stanceLogged) {
                sbx.stanceLogged = 1;
                sbx.stanceSteps = 0;
                fprintf(stderr, "BOT_SBX_STANCE name=%s weapon=%d stance=%d pup=%s jkflags=0x%x second_hilt=%d\n",
                        bot.name, curWep, curStance, pup ? pup : "",
                        (unsigned)self->jkFlags, Bot_SbxHasSecondHilt(self));
                fflush(stderr);
            }
        } else if (bot.now >= sbx.nextStanceAt) {
            if (curWep == JKBSBX_WEAP_SITH &&
                wantStance == JKBSBX_STANCE_ACADEMY_DUAL && sbx.stanceSteps >= 4) {
                /* Older Dual Sabers v1 pack without ky_ja.pup: fall back cleanly without looping. */
                sbx.academyDualMissing = 1;
                sbx.stanceSteps = 0;
                return;
            }
            if (curWep == JKBSBX_WEAP_SITH && isDualTarget && sbx.stanceSteps >= 5) {
                sbx.dualRetargetLive = 0;
                sbx.stanceSteps = 0;
                return;
            }
            if (sbx.stanceSteps < 6) {
                /* Lit on Staff (0/1) targeting any Dual stance (2/3/4): tap ACTIVATE20 (dualsabers)
                 * once to split straight into Boc Dual (2) so every Dual stance is <= 3 taps away! */
                if (curWep == JKBSBX_WEAP_SITH && isDualTarget &&
                    curStance <= JKBSBX_STANCE_SARISS_STAFF &&
                    sbx.hasDualAddon && sbx.dualRetargetLive) {
                    int dualKey = Bot_PowerKey(JKBSBX_BIN_DUALSABERS);
                    if (dualKey >= 0) {
                        if (!bot.previous[dualKey]) {
                            bot.keys[dualKey] = 1;
                            sbx.nextStanceAt = bot.now + 0.35f;
                            sbx.stanceSteps++;
                            sbx.teleStanceTaps++;
                        }
                        return;
                    }
                }
                int stKey = Bot_PowerKey(JKBSBX_BIN_SABERSTANCE);
                if (stKey >= 0 && !bot.previous[stKey]) {
                    bot.keys[stKey] = 1;
                    sbx.nextStanceAt = bot.now + 0.35f;
                    sbx.stanceSteps++;
                    sbx.teleStanceTaps++;
                }
                return;
            }
        }
    }

    /* 3. Maintain target saber color (0..9) via Bin 45 (glowcolor.cog), strictly gating curItemID == 45. */
    if (bot.now >= sbx.nextColorAt &&
        sithInventory_IsInventoryAvailable(self, JKBSBX_BIN_GLOWCOLOR) &&
        sithInventory_GetInventory(self, JKBSBX_BIN_GLOWCOLOR) > 0.0f) {
        const char *mesh = Bot_SbxWeaponMeshName(self);
        int curColor = jkBotSbx_MeshColor(mesh);
        if (curColor == sbx.wantColor) {
            if (!sbx.colorLogged) {
                sbx.colorLogged = 1;
                sbx.colorSteps = 0;
                fprintf(stderr, "BOT_SBX_COLOR name=%s weapon=%d color=%d mesh=%s\n",
                        bot.name, curWep, curColor, mesh ? mesh : "");
                fflush(stderr);
            }
        } else if (curColor >= 0 && sbx.colorSteps < 14) {
            int curItem = self->actorParams.pPlayer->curItemID;
            if (curItem != JKBSBX_BIN_GLOWCOLOR) {
                if (!bot.previous[INPUT_FUNC_NEXTINV]) {
                    bot.keys[INPUT_FUNC_NEXTINV] = 1;
                }
            } else if (!bot.previous[INPUT_FUNC_USEINV]) {
                bot.keys[INPUT_FUNC_USEINV] = 1;
                sbx.nextColorAt = bot.now + 0.06f;
                sbx.colorSteps++;
                sbx.teleColorTaps++;
            }
        }
    }
}

/* Multi-step Force Push ledge/pit probe along pushDir from target->position:
 *  2 = Lethal Ringout (Bot_DropIsLethal or SBX hazardSectorMask along clear trajectory)
 *  1 = High-Ledge Knockoff (>= 1.15 JKU drop, or airborne target with >= 0.75 JKU drop)
 *  0 = Routine flat ground */
static int Bot_SbxPushLedgeTier(SithThing *self, SithThing *target, rdVector3 pushDir)
{
    (void)self;
    if (!target || !target->sector || (target->sector->flags & SITH_SECTOR_UNDERWATER)) return 0;
    flex_t h = Bot_Horizontal(pushDir);
    if (h < 0.01f) return 0;
    flex_t ux = pushDir.x / h, uy = pushDir.y / h;
    static const flex_t steps[6] = { 0.35f, 0.70f, 1.05f, 1.45f, 1.90f, 2.35f };
    rdVector3 prev = {target->position.x, target->position.y, target->position.z + 0.08f};
    SithSector *prevSec = target->sector;
    flex_t rad = Bot_Clamp(target->moveSize * 0.65f, 0.02f, 0.08f);
    int targetAir = (target->attach_flags == 0);
    int tier = 0;

    for (int i = 0; i < 6; i++) {
        rdVector3 p = {target->position.x + ux * steps[i],
                       target->position.y + uy * steps[i],
                       prev.z};
        if (!Bot_Clear(target, prevSec, prev, p, rad, 1)) break;
        SithSector *psec = Bot_SectorAt(&p, prevSec);
        if (!psec) break;
        if (Bot_DropIsLethal(p, psec) || Bot_SbxSectorHazard(psec)) return 2;
        rdVector3 flr;
        SithSector *fsec = NULL;
        if (Bot_Floor(p, psec, 3.6f, &flr, &fsec)) {
            if (fsec && Bot_SbxSectorHazard(fsec)) return 2;
            flex_t drop = target->position.z - flr.z;
            if (drop >= 1.15f || (targetAir && drop >= 0.75f)) {
                if (tier < 1) tier = 1;
            }
        } else {
            if (tier < 1) tier = 1;
        }
        prev = p;
        prevSec = psec;
    }
    return tier;
}

/* Active Ledge-Angle Flanking: when target is within 2.0 JKU and Push is ready,
 * scan 8 radial directions around target for a lethal pit/high ledge and circle
 * to the inland side of target (while keeping ourselves strictly safe!).
 * Returns -1/+1 desired lateral strafe bias, or 0 when no flank bias needed. */
static int Bot_SbxLedgeFlankBias(SithThing *self, SithThing *target)
{
    if (!Bot_SbxActive() || sbx.inFormalDuel || !bot.forceEnabled || !self || !target || !self->sector)
        return 0;
    if (!(self->attach_flags & (SITH_ATTACH_SURFACE | SITH_ATTACH_THINGFACE))) return 0;
    if (bot.now < sbx.flankBiasUntil && sbx.flankBiasSide != 0) {
        rdVector3 stepDir = {self->orient.rvec.x * (flex_t)sbx.flankBiasSide,
                             self->orient.rvec.y * (flex_t)sbx.flankBiasSide, 0.0f};
        if (Bot_SbxDirSafe(self, stepDir, 0.55f, 0)) return sbx.flankBiasSide;
        sbx.flankBiasSide = 0;
    }
    if (bot.now < sbx.nextFlankScanAt || bot.now < sbx.nextPushAt) return 0;
    if (!sithInventory_IsInventoryAvailable(self, JKBSBX_F_PUSH) ||
        sithInventory_GetInventory(self, JKBSBX_F_PUSH) < 1.0f ||
        Bot_PowerKey(JKBSBX_F_PUSH) < 0)
        return 0;
    int jRank = Bot_SbxEffectiveJediRank(self);
    if (sithInventory_GetInventory(self, SITHBIN_FORCEMANA) < jkBotSbx_PushCost(jRank)) return 0;
    if (Bot_EnemyAbsorbing(target)) return 0;

    rdVector3 toT = Bot_Sub(target->position, self->position);
    flex_t dist = Bot_Horizontal(toT);
    if (dist < 0.12f || dist > 2.00f) return 0;
    sbx.nextFlankScanAt = bot.now + 0.15f;

    rdVector3 pushDir = {toT.x / dist, toT.y / dist, 0.0f};
    int curTier = Bot_SbxPushLedgeTier(self, target, pushDir);
    if (curTier >= 2) {
        sbx.flankBiasSide = 0;
        return 0; /* Already aligned to push straight into a lethal ringout! */
    }

    static const flex_t dirs[8][2] = {
        {1,0}, {-1,0}, {0,1}, {0,-1},
        {0.7071f,0.7071f}, {-0.7071f,0.7071f}, {0.7071f,-0.7071f}, {-0.7071f,-0.7071f}
    };
    int bestTier = curTier;
    flex_t bestDot = -2.0f;
    rdVector3 bestDrop = pushDir;
    for (int i = 0; i < 8; i++) {
        rdVector3 d8 = {dirs[i][0], dirs[i][1], 0.0f};
        int t = Bot_SbxPushLedgeTier(self, target, d8);
        if (t < bestTier || t < 1) continue;
        flex_t dot = pushDir.x * d8.x + pushDir.y * d8.y;
        if (t > bestTier || dot > bestDot) {
            bestTier = t;
            bestDot = dot;
            bestDrop = d8;
        }
    }
    if (bestTier < 1 || (curTier >= bestTier && curTier >= 1)) {
        sbx.flankBiasSide = 0;
        return 0;
    }

    if (pushDir.x * bestDrop.x + pushDir.y * bestDrop.y >= 0.70f) {
        sbx.flankBiasSide = 0;
        return 0; /* Already aligned to push straight off the ledge! */
    }
    /* Circle toward the inland side (-bestDrop) relative to our right vector. */
    flex_t inlandRight = -bestDrop.x * self->orient.rvec.x - bestDrop.y * self->orient.rvec.y;
    int wantSide = inlandRight >= 0.0f ? 1 : -1;
    rdVector3 stepDir = {self->orient.rvec.x * (flex_t)wantSide,
                         self->orient.rvec.y * (flex_t)wantSide, 0.0f};
    if (!Bot_SbxDirSafe(self, stepDir, 0.55f, 0)) {
        sbx.flankBiasSide = 0;
        return 0;
    }
    sbx.flankBiasSide = wantSide;
    sbx.flankBiasUntil = bot.now + 0.35f;
    bot.strafeSide = wantSide;
    bot.strafeUntil = bot.now + 0.35f;
    return wantSide;
}

/* Detect enemy weapon class from 3DO mesh filename (2x_* = Long Saber, ls_* = Staff, else Single). */
static int Bot_SbxGuessEnemyWeapon(const SithThing *target)
{
    const char *m = Bot_SbxWeaponMeshName(target);
    if (!m || !*m) return JKBSBX_WEAP_SINGLE;
    if (jkBotSbx_StartsWithI(m, "2x_")) return JKBSBX_WEAP_LONG;
    if (jkBotSbx_StartsWithI(m, "ls_")) return JKBSBX_WEAP_SITH;
    return JKBSBX_WEAP_SINGLE;
}

/* P0-A + P1 + P2 Carbon High SBX Aiming (replaces stock Bot_SaberSwingYawAccel -24 deg yank!):
 *  1. Hook Kick yaw counter-sweep (+14 deg -> -8 deg across t in [0.14, 0.31]) stacking 4-5 rays
 *  2. 2-phase Saber Throw boomerang yaw-whip (outbound +-10 deg past blocker -> return backstab snap)
 *  3. Offensive active-frame micro-drag (-8 deg right on +X sweeps t in [0.08, 0.34])
 *  4. Defensive headPYR.x pitch alignment (keeps v52 dot local_3c >= 0.71 vs jump-chops/crouch-stabs)
 *     + FireWait lateral guard bias (<= 18 deg toward enemy weapon/blade side at dist < 0.42) */
static void Bot_SbxCombatAim(SithThing *self, SithThing *target)
{
    if (!Bot_SbxActive() || !self || !target || bot.routeAim) return;
    rdVector3 toT = Bot_Sub(target->position, self->position);
    flex_t horiz = Bot_Horizontal(toT);
    flex_t dist = Bot_Len(toT);
    if (dist > 1.80f) return;

    flex_t maxStep = (BT(TURN_RATE) > 0.0f ? BT(TURN_RATE) : 400.0f) * Bot_Max(bot.frameDt, 0.001f);

    /* 4. Defensive headPYR.x pitch alignment so v52 tracks airborne/crouched attackers,
     *    clamping close overlaps (horiz < 0.15u) into [-42, +55] deg so headPYR.x never snaps to -80! */
    int targAir = (target->attach_flags == 0);
    int targCrouch = (target->physicsParams.flags & SITH_PF_CROUCHING) != 0;
    flex_t aimZ = target->position.z + (targAir ? 0.0f : (targCrouch ? -0.02f : 0.02f));
    flex_t targetPitch = jkBotSbx_CombatTargetPitch(aimZ - self->position.z, horiz);
    flex_t wantPitch = targetPitch - self->actorParams.headPYR.x;
    if (BT(TURN_RATE) > 0.0f) {
        bot.rawPitch = Bot_Clamp(wantPitch, -maxStep, maxStep);
        bot.axes[INPUT_FUNC_PITCH] = 0.0f;
    }
    if (horiz < 0.01f) return;

    flex_t extraYaw = 0.0f;

    /* 1. Standing Hook Kick (+14 deg -> -8 deg yaw counter-sweep across t in [0.14, 0.31]). */
    if (sbx.hookKickAt > 0.0f) {
        flex_t hkAge = bot.now - sbx.hookKickAt;
        if (hkAge >= 0.14f && hkAge <= 0.31f) {
            flex_t frac = (hkAge - 0.14f) / 0.17f;
            extraYaw = 14.0f - 22.0f * frac;
        } else if (hkAge > 0.45f) {
            sbx.hookKickAt = 0.0f;
        }
    }

    /* 2. 2-Phase Saber Throw Boomerang Yaw-Whip during 1.80s flight! */
    if (fabsf(extraYaw) < 0.1f &&
        (sithInventory_IsInventoryActivated(self, JKBSBX_F_SABERTHROW) ||
         bot.now < sbx.saberThrowUntil) && sbx.saberThrowStartAt > 0.0f) {
        flex_t stAge = bot.now - sbx.saberThrowStartAt;
        if (stAge >= 0.35f && stAge <= 0.78f && sbx.saberThrowVsBlocker) {
            /* Outbound: skim +-10 deg outside enemy blocker's shoulder to overshoot behind spine! */
            int cs = sbx.saberThrowCurveSide != 0 ? sbx.saberThrowCurveSide : 1;
            extraYaw = -10.0f * (flex_t)cs;
        } else if (stAge >= 0.88f && stAge <= 1.30f) {
            /* Inbound return (after timer 1 reset): align K_RHAND straight through enemy spine! */
            if (sbx.saberThrowCurveSide > 0) extraYaw = 18.0f;
            else if (sbx.saberThrowCurveSide < 0) extraYaw = -12.0f;
            else extraYaw = 12.0f;
        }
    }

    /* 3. Offensive active-frame micro-drag (-8 deg right on +X sweeps t in [0.08, 0.34]). */
    if (fabsf(extraYaw) < 0.1f && sbx.lastAtkTag == JKBSBX_ATK_XWRAP && bot.saberSwingAt > 0.0f) {
        flex_t swAge = bot.now - bot.saberSwingAt;
        if (swAge >= 0.08f && swAge <= 0.34f && dist <= 0.65f)
            extraYaw = -8.0f;
    }

    /* 4b. Defensive lateral guard bias during FireWait recovery at dist < 0.42 (clamped <= 18 deg!). */
    if (fabsf(extraYaw) < 0.1f && dist < 0.42f &&
        sithWeapon_fireWait > sithTime_g_secGameTime &&
        !sithInventory_IsInventoryActivated(self, JKBSBX_F_SABERTHROW) &&
        bot.now >= sbx.saberThrowUntil) {
        rdVector3 bpos = target->actorParams.saberBladePos;
        flex_t bDist = Bot_Distance(bpos, target->position);
        if (bDist > 0.02f && bDist <= 0.45f) {
            rdVector3 toB = Bot_Sub(bpos, self->position);
            flex_t bh = Bot_Horizontal(toB);
            if (bh > 0.02f) {
                flex_t bYaw = -atan2f(Bot_Dot(toB, self->orient.rvec), Bot_Dot(toB, self->orient.lvec)) * BOT_DEG;
                flex_t tYaw = -atan2f(Bot_Dot(toT, self->orient.rvec), Bot_Dot(toT, self->orient.lvec)) * BOT_DEG;
                flex_t relYaw = bYaw - tYaw;
                while (relYaw > 180.0f) relYaw -= 360.0f;
                while (relYaw < -180.0f) relYaw += 360.0f;
                extraYaw = Bot_Clamp(relYaw * 0.55f, -18.0f, 18.0f);
            }
        } else {
            extraYaw = 5.0f; /* Right-handed swingers approach from our left (+yaw) */
        }
    }

    if (fabsf(extraYaw) > 0.5f && BT(TURN_RATE) > 0.0f) {
        flex_t targetYaw = -atan2f(Bot_Dot(toT, self->orient.rvec), Bot_Dot(toT, self->orient.lvec)) * BOT_DEG;
        flex_t wantYaw = targetYaw + extraYaw;
        while (wantYaw > 180.0f) wantYaw -= 360.0f;
        while (wantYaw < -180.0f) wantYaw += 360.0f;
        bot.rawTurn = Bot_Clamp(wantYaw, -maxStep, maxStep);
        bot.axes[INPUT_FUNC_TURN] = 0.0f;
    }
}

/* SBX saber combat fire handler (Weapons 5/9/10 — P0-B, P0-C). */
static int Bot_SbxFireSaber(SithThing *self, SithThing *target, int weapon,
                            flex_t error, flex_t distance)
{
    if (!Bot_SbxActive() || !jkBotSbx_IsSaberWeapon(weapon)) return 0;
    if (!self || !target || !Bot_SbxHasWeapon(self, weapon)) return 1;
    if (!Bot_SbxIsLit(self) ||
        sithInventory_GetInventory(self, JKBSBX_BIN_DRAWINGSABER) > 0.0f)
        return 1;
    if (sithInventory_IsInventoryActivated(self, JKBSBX_F_SABERTHROW) ||
        bot.now < sbx.saberThrowUntil)
        return 1;
    if (Bot_SaberAllyHazard(self, NULL)) {
        bot.saberTapTicks = 0;
        return 1;
    }
    if (error >= 18.0f && !sbx.saberDisarmedByFlip) return 1;

    int slot = Bot_PlayerSlot(target);
    int enemyGuarding = Bot_EnemySaberGuarding(self, target);
    /* Track frontal block stalemate & recently-blocked state for P1 Hook Kick guard-break. */
    if (slot != sbx.stalemateSlot || target->actorParams.health < sbx.lastTargetHp - 1.0f ||
        distance > 0.40f || !enemyGuarding) {
        sbx.stalemateSlot = slot;
        sbx.lastTargetHp = target->actorParams.health;
        sbx.stalemateSince = bot.now;
    } else if (bot.saberSwingAt > 0.0f &&
               bot.now - bot.saberSwingAt >= 0.25f && bot.now - bot.saberSwingAt <= 0.55f &&
               distance <= 0.36f) {
        sbx.recentlyBlockedUntil = bot.now + 0.90f;
    }

    flex_t body = Bot_Clamp(self->collideSize + target->collideSize, 0.08f, 0.20f);
    int underwater = (self->puppet && self->puppet->majorMode == 5) ||
        Bot_ActuallyOnWaterSurface(self) ||
        (self->sector && (self->sector->flags & SITH_SECTOR_UNDERWATER));
    int grounded = (self->attach_flags & (SITH_ATTACH_SURFACE | SITH_ATTACH_THINGFACE)) != 0;
    int stance = Bot_SbxCurrentStance(self);
    int enemyImmobile = (target->actorParams.flags & SITH_AF_IMMOBILE) != 0;
    rdVector3 ahead = {self->position.x + self->orient.lvec.x * 0.35f,
                       self->position.y + self->orient.lvec.y * 0.35f,
                       self->position.z};
    int nearHazard = Bot_NearLethalDrop(self, self->position, self->sector, 0.35f) ||
        !Bot_SbxHasDryFloorAt(self, ahead, self->sector);
    int hopReady = bot.now >= sbx.nextHopSpinAt;
    int spinReady = bot.now >= sbx.nextSpinAt;
    int nearbyEnemies = 0;
    for (unsigned i = 0; i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; i++) {
        if (!Bot_EnemyAllowed(self, (int)i)) continue;
        SithThing *et = jkPlayer_playerInfos[i].pLocalPlayer;
        if (et && Bot_Distance(self->position, et->position) <= 0.75f) nearbyEnemies++;
    }
    int side = bot.strafeSide ? bot.strafeSide : 1;

    rdVector3 toT = Bot_Sub(target->position, self->position);
    flex_t th = Bot_Horizontal(toT);
    flex_t facingDot = th > 0.01f ? (toT.x * self->orient.lvec.x + toT.y * self->orient.lvec.y) / th : 1.0f;
    flex_t enemyFacingMeDot = th > 0.01f ? (-toT.x * target->orient.lvec.x - toT.y * target->orient.lvec.y) / th : 0.0f;
    rdVector3 relV = Bot_Sub(self->physicsParams.vel, target->physicsParams.vel);
    flex_t closingSpeed = distance > 0.01f ? Bot_Dot(relV, toT) / distance : 0.0f;
    int enemyWep = Bot_SbxGuessEnemyWeapon(target);

    jkBotSbxAttackPlan plan;
    jkBotSbx_PlanSaberAttackEx(weapon, stance, distance, body, target->position.z - self->position.z,
                               grounded, underwater, enemyGuarding, enemyImmobile, nearHazard,
                               hopReady, nearbyEnemies, spinReady, side,
                               closingSpeed, facingDot, enemyFacingMeDot,
                               self->actorParams.health, target->actorParams.health,
                               enemyWep, sbx.swingCount, sbx.saberDisarmedByFlip, &plan);
    if (!plan.fire) {
        bot.saberTapTicks = 0;
        return 1;
    }

    int isStaff = (weapon == JKBSBX_WEAP_SITH &&
                   (stance == JKBSBX_STANCE_MAUL_STAFF || stance == JKBSBX_STANCE_SARISS_STAFF));
    int prevFire = bot.previous[INPUT_FUNC_FIRE1] || bot.previous[INPUT_FUNC_FIRE2];
    flex_t waitRem = (sithWeapon_fireWait > 0.0f) ? (sithWeapon_fireWait - sithTime_g_secGameTime) : 0.0f;
    flex_t waitCap = (isStaff && plan.alternate) || sbx.saberDisarmedByFlip ? 0.0f : 0.06f;
    if (!prevFire && (bot.now < bot.saberReleaseUntil || waitRem > waitCap)) return 1;

    int key = plan.alternate ? INPUT_FUNC_FIRE2 : INPUT_FUNC_FIRE1;
    int other = plan.alternate ? INPUT_FUNC_FIRE1 : INPUT_FUNC_FIRE2;
    if (bot.previous[other]) return 1;

    if (!bot.previous[key]) {
        bot.saberTapTicks = 1;
        bot.saberSwingAt = bot.now;
        bot.saberSwingHeavy = plan.alternate;
        bot.saberSwingDir = bot.saberSwingDir > 0 ? -1 : 1;
        bot.saberSwingSnapped = 0;
        sbx.saberDisarmedByFlip = 0; /* Marker 4 re-arms JKFLAG_SABERDAMAGE on swing! */
        sbx.swingCount++;
        sbx.lastAtkTag = plan.moveTag;
        if (plan.pulseSingleTick)
            bot.saberReleaseUntil = bot.now + plan.releaseSec;
        if (plan.alternate) {
            bot.tele.saberHeavy++;
            if (weapon == JKBSBX_WEAP_SITH && stance == JKBSBX_STANCE_REVERSE_DUAL) {
                sbx.nextHopSpinAt = bot.now + 2.20f;
                sbx.teleHopSpins++;
            } else if (weapon == JKBSBX_WEAP_SITH &&
                       (stance == JKBSBX_STANCE_BOC_DUAL || stance == JKBSBX_STANCE_ACADEMY_DUAL)) {
                sbx.nextHopSpinAt = bot.now + 2.00f;
            } else if (weapon == JKBSBX_WEAP_SINGLE || weapon == JKBSBX_WEAP_LONG) {
                sbx.nextHopSpinAt = bot.now + 1.50f;
            }
        } else {
            bot.tele.saberLight++;
            if (plan.wantSpin) {
                sbx.nextSpinAt = bot.now + 2.80f;
                sbx.teleCycloneSpins++;
            }
        }
        if (plan.overrideAxes || plan.wantSpin) {
            bot.axes[INPUT_FUNC_FORWARD] = plan.wantForward;
            bot.axes[INPUT_FUNC_SLIDE] = plan.wantSlide;
            bot.keys[INPUT_FUNC_FAST] = plan.wantFast ? 1 : 0;
            if (plan.wantDuck) bot.keys[INPUT_FUNC_DUCK] = 1;
            sbx.axisLock = 1;
            sbx.axisLockFwd = plan.wantForward;
            sbx.axisLockSlide = plan.wantSlide;
            sbx.axisLockFast = plan.wantFast ? 1 : -1;
            sbx.axisLockDuck = plan.wantDuck ? 1 : 0;
            sbx.axisLockSpin = plan.wantSpin;
        }
        bot.keys[key] = 1;
    } else if (plan.pulseSingleTick) {
        /* Staff 1-tick press + immediate release on tick 2 triggers weap_sithsaber.cog:340
         * deactivated: jkEnableSaber reset for 2-3 hits (100-150 dmg) + Blade-2 block bypass! */
        bot.keys[key] = 0;
        bot.saberTapTicks = 0;
    } else if (bot.saberTapTicks < 2) {
        bot.saberTapTicks++;
        bot.saberReleaseUntil = bot.now + plan.releaseSec;
        if (plan.overrideAxes) {
            bot.axes[INPUT_FUNC_FORWARD] = plan.wantForward;
            bot.axes[INPUT_FUNC_SLIDE] = plan.wantSlide;
            bot.keys[INPUT_FUNC_FAST] = plan.wantFast ? 1 : 0;
            if (plan.wantDuck) bot.keys[INPUT_FUNC_DUCK] = 1;
            sbx.axisLock = 1;
            sbx.axisLockFwd = plan.wantForward;
            sbx.axisLockSlide = plan.wantSlide;
            sbx.axisLockFast = plan.wantFast ? 1 : -1;
            sbx.axisLockDuck = plan.wantDuck ? 1 : 0;
        }
        bot.keys[key] = 1;
    } else {
        bot.saberTapTicks = 0;
    }
    return 1;
}

/* Helper to attempt SBX Force Push (Bin 38) with precomputed ledgeTier. */
static int Bot_SbxTryForcePush(SithThing *self, SithThing *target, int slot,
                               flex_t dist, flex_t aimError, int hasLos,
                               flex_t mana, int jediRank, int ledgeTier)
{
    if (bot.now < sbx.nextPushAt) return 0;
    if (!sithInventory_IsInventoryAvailable(self, JKBSBX_F_PUSH) ||
        sithInventory_GetInventory(self, JKBSBX_F_PUSH) < 1.0f ||
        Bot_PowerKey(JKBSBX_F_PUSH) < 0)
        return 0;
    int pushRank = (int)sithInventory_GetInventory(self, JKBSBX_F_PUSH);
    int pushAct = sithInventory_IsInventoryActivated(self, JKBSBX_F_PUSH) != 0;
    int waitReady = self->actorParams.pPlayer->aItems[JKBSBX_F_PUSH].binWait <= sithTime_g_secGameTime;
    int enemyAbs = Bot_EnemyAbsorbing(target);
    if (!jkBotSbx_PushAllowed(pushRank, pushAct, waitReady, mana, jediRank, 0,
                              dist, aimError, hasLos, enemyAbs, ledgeTier,
                              self->actorParams.health, sbx.inFormalDuel))
        return 0;
    if (!Bot_HostileForceSafe(self, target, JKBSBX_F_PUSH)) return 0;
    if (!Bot_RequestForce(self, JKBSBX_F_PUSH, 0.22f, slot)) return 0;
    sbx.nextPushAt = bot.now + (ledgeTier >= 1 ? 1.15f : 2.00f);
    sbx.telePushes++;
    if (ledgeTier >= 1) {
        sbx.telePushLedge++;
        fprintf(stderr, "BOT_SBX_PUSH name=%s tier=%d dist=%.2f air=%d mana=%.0f\n",
                bot.name, ledgeTier, (double)dist, target->attach_flags == 0 ? 1 : 0, (double)mana);
        fflush(stderr);
    } else {
        /* P3: Non-pit Force Push shoves target cleanly into saberthrowf apex! */
        sbx.lastKnockbackSlot = slot;
        sbx.lastKnockbackUntil = bot.now + 0.85f;
    }
    return 1;
}

/* Direct solid-world & static-fixture projectile clearance ray from muzzle/eye height.
 * Unlike Bot_Clear (walking clearance), open-sky FALLDEATH adjoin crossings do NOT block
 * projectile flight across Bespin / Valley / Canyon chasms! */
static flex_t Bot_SbxRayClearDistance(SithThing *self, rdVector3 dir, flex_t maxDist, flex_t radius)
{
    if (!self || !self->sector || maxDist <= 0.001f) return 0.0f;
    flex_t len = Bot_Len(dir);
    if (len < 0.001f) return 0.0f;
    dir.x /= len; dir.y /= len; dir.z /= len;
    rdVector3 origin = self->position;
    origin.x += self->actorParams.eyeOffset.x;
    origin.y += self->actorParams.eyeOffset.y;
    origin.z += self->actorParams.eyeOffset.z;
    SithSector *startSec = Bot_SectorAt(&origin, self->sector);
    if (!startSec) startSec = self->sector;
    sithCollision_SearchForCollisions(startSec, NULL, &origin, &dir, maxDist, radius,
                                      RAYCAST_200 | RAYCAST_2000);
    flex_t best = maxDist;
    SithCollision *hit;
    while ((hit = sithCollision_PopStack()) != NULL) {
        if ((hit->type & SITHCOLLISION_WORLD) ||
            ((hit->type & SITHCOLLISION_THING) && hit->pThingCollided &&
             Bot_StaticFixture(hit->pThingCollided))) {
            if (hit->distance < best) best = hit->distance;
        }
    }
    sithCollision_DecreaseStackLevel();
    return best;
}

/* Helper to attempt blast-safe Dark Side Force Destruction (Bin 33) in SBX. */
static int Bot_SbxTryForceDestruction(SithThing *self, SithThing *target, int slot,
                                      flex_t dist, flex_t aimError, int hasLos,
                                      flex_t mana, int nearVoid, flex_t manaFloorNearVoid)
{
    if (bot.now < sbx.nextDestructionAt) return 0;
    if (!sithInventory_IsInventoryAvailable(self, SITHBIN_F_DESTRUCTION) ||
        sithInventory_GetInventory(self, SITHBIN_F_DESTRUCTION) < 1.0f ||
        Bot_PowerKey(SITHBIN_F_DESTRUCTION) < 0)
        return 0;

    int destRank = (int)Bot_Clamp(sithInventory_GetInventory(self, SITHBIN_F_DESTRUCTION), 0, 4);
    int destAct = sithInventory_IsInventoryActivated(self, SITHBIN_F_DESTRUCTION) != 0;
    int waitReady = self->actorParams.pPlayer->aItems[SITHBIN_F_DESTRUCTION].binWait <= sithTime_g_secGameTime;
    int grounded = (self->attach_flags & (SITH_ATTACH_SURFACE | SITH_ATTACH_THINGFACE)) != 0;
    int underwater = (self->sector && (self->sector->flags & SITH_SECTOR_UNDERWATER)) != 0;
    int enemyAbs = Bot_EnemyAbsorbing(target);

    rdVector3 toT = Bot_Sub(target->position, self->position);
    flex_t th = Bot_Horizontal(toT);
    flex_t targetLatSpeed = 0.0f;
    if (th > 0.05f) {
        flex_t rx = -toT.y / th, ry = toT.x / th;
        targetLatSpeed = fabsf(target->physicsParams.vel.x * rx + target->physicsParams.vel.y * ry);
    }
    int targetImmobile = (target->actorParams.flags & SITH_AF_IMMOBILE) != 0;

    int shooterImmune = 0;
    flex_t effBlast = Bot_SbxDestructionTemplateInfo(destRank, &shooterImmune);

    /* Measure forward & non-floor-stabbing +-10 deg autoAimFOV cone clearance (+10R, -10L, +10U)
     * from projectile muzzle/eye height with 0.03u projectile clearance radius. */
    flex_t pitch = self->actorParams.headPYR.x / BOT_DEG;
    flex_t cp = cosf(pitch), sp = sinf(pitch);
    rdVector3 vFwd = {self->orient.lvec.x * cp + self->orient.uvec.x * sp,
                      self->orient.lvec.y * cp + self->orient.uvec.y * sp,
                      self->orient.lvec.z * cp + self->orient.uvec.z * sp};
    rdVector3 vRight = self->orient.rvec;
    rdVector3 vUp = {-self->orient.lvec.x * sp + self->orient.uvec.x * cp,
                     -self->orient.lvec.y * sp + self->orient.uvec.y * cp,
                     -self->orient.lvec.z * sp + self->orient.uvec.z * cp};
    flex_t fwdLook = Bot_SbxRayClearDistance(self, vFwd, Bot_Min(dist, 3.50f), 0.03f);
    flex_t fwdLine = Bot_SbxRayClearDistance(self, toT, dist, 0.03f);
    flex_t forwardClear = Bot_Min(fwdLook, fwdLine);
    const flex_t s10 = 0.173648f, c10 = 0.984808f;
    rdVector3 coneDirs[3] = {
        {vFwd.x * c10 + vRight.x * s10, vFwd.y * c10 + vRight.y * s10, vFwd.z * c10 + vRight.z * s10},
        {vFwd.x * c10 - vRight.x * s10, vFwd.y * c10 - vRight.y * s10, vFwd.z * c10 - vRight.z * s10},
        {vFwd.x * c10 + vUp.x * s10,    vFwd.y * c10 + vUp.y * s10,    vFwd.z * c10 + vUp.z * s10}
    };
    flex_t coneMin = fwdLook;
    flex_t coneMax = Bot_Min(dist, 3.00f);
    for (int i = 0; i < 3; i++) {
        flex_t cd = Bot_SbxRayClearDistance(self, coneDirs[i], coneMax, 0.03f);
        if (cd < coneMin) coneMin = cd;
    }

    int splashSafe = Bot_HostileForceSafe(self, target, SITHBIN_F_DESTRUCTION);
    if (!jkBotSbx_DestructionAllowed(destRank, destAct, waitReady, grounded, Bot_SbxNavJumpActive(),
                                     underwater, sbx.inFormalDuel, mana, nearVoid, manaFloorNearVoid,
                                     self->actorParams.health, target->actorParams.health,
                                     dist, targetLatSpeed, targetImmobile, aimError, hasLos,
                                     enemyAbs, effBlast, shooterImmune, splashSafe,
                                     forwardClear, coneMin))
        return 0;

    if (!Bot_RequestForce(self, SITHBIN_F_DESTRUCTION, 0.10f, slot)) return 0;
    sbx.nextDestructionAt = bot.now + 2.80f;
    fprintf(stderr, "BOT_SBX_DESTRUCTION name=%s dist=%.2f mana=%.0f blast=%.2f imm=%d near_void=%d\n",
            bot.name, (double)dist, (double)mana, (double)effBlast, shooterImmune, nearVoid);
    fflush(stderr);
    return 1;
}

/* SBX Force combat:
 *  1. Manage all 5 toggleable drains (Speed 22, Seeing 23, Persuasion 26, Absorb 28, Deadly Sight 34)
 *     - Keeps Speed ON while chasing (distance > 0.95f) unless mana < 25 or nearVoid && mana < 80!
 *  2. Ceiling-safe ascending Midair Force Flip (mflip) ONLY (descending soft-landing owned by jkBotSbxLoco.inc!)
 *  3. Urgent Force Push (Tier 2 lethal ringout or Tier 1 airborne knockoff) BEFORE Destruction / Saber Throw!
 *  3b. Blast-safe Dark Side Force Destruction (Bin 33, 2.15..6.20u disjoint from Saber Throw/Push!)
 *  4. Force Saber Throw (Bin 37 = ACTIVATE14, replaces Lightning 32 & Throw 30)
 *  5. Non-urgent Force Push (Tier 1 grounded high-ledge or Tier 0 close spacing / low-HP)
 *  All offensive casts respect the 80-mana void-edge reserve near FALLDEATH! */
static int Bot_SbxForceCombat(SithThing *self, SithThing *target, flex_t aimError)
{
    if (!Bot_SbxActive() || !bot.forceEnabled || !self || !self->actorParams.pPlayer) return 0;

    int grounded = (self->attach_flags & (SITH_ATTACH_SURFACE | SITH_ATTACH_THINGFACE)) != 0;
    if (grounded || self->physicsParams.vel.z < 0.0f)
        sbx.doneMidairFlip = 0;

    int jediRank = Bot_SbxEffectiveJediRank(self);
    flex_t mana = sithInventory_GetInventory(self, SITHBIN_FORCEMANA);
    int underwater = (self->sector && (self->sector->flags & SITH_SECTOR_UNDERWATER)) != 0;
    int nearVoid = !underwater && Bot_NearLethalDrop(self, self->position, self->sector, 1.35f);
    BotNavPhysicsProfile navProf = Bot_SbxNavPhysicsProfile();

    int hasTarget = target && Bot_EnemyAllowed(self, Bot_PlayerSlot(target));
    int targetInLos = hasTarget && sithCollision_HasLOS(self, target, 0);
    flex_t targetDist = hasTarget ? Bot_Distance(self->position, target->position) : 99.0f;
    int forceThreat = bot.now < bot.forceThreatUntil;
    int gripped = bot.now < bot.grippedUntil;
    int needsSeeing = Bot_NeedsSeeing(self);

    /* 1. Manage ALL 5 SBX toggleable mana drains (22, 28, 23, 26, 34) cleanly! */
    if (bot.now >= sbx.nextToggleOffAt && sbx.fjTapPhase == 0) {
        static const int toggleBins[5] = {
            SITHBIN_F_DEADLYSIGHT, SITHBIN_F_ABSORB, SITHBIN_F_SPEED,
            SITHBIN_F_PERSUASION, SITHBIN_F_SEEING
        };
        for (int ti = 0; ti < 5; ti++) {
            int tb = toggleBins[ti];
            if (!sithInventory_IsInventoryActivated(self, tb)) continue;
            if (!jkBotSbx_ShouldToggleOffPowerEx(tb, mana, self->actorParams.health,
                                                 hasTarget, targetInLos, targetDist,
                                                 forceThreat, gripped, needsSeeing, nearVoid))
                continue;
            int tk = Bot_PowerKey(tb);
            if (tk >= 0 && !bot.previous[tk]) {
                bot.keys[tk] = 1;
                sbx.nextToggleOffAt = bot.now + 0.65f;
                sbx.teleTogglesOff++;
                return 1;
            }
        }
    }

    /* 2. Ceiling-safe ascending Midair Force Flip (mflip) for genuine high-ground climbs ONLY. */
    if (!grounded && !underwater && sbx.fjTapPhase == 0 &&
        bot.now >= sbx.nextMidairAt && bot.now >= sbx.nextMidairFjAt && bot.forceBin < 0 &&
        jkBotSbx_VoidManaReserveAllows(mana, 20.0f, nearVoid, navProf.manaFloorNearVoid)) {
        int fjRank = (int)Bot_Clamp(sithInventory_GetInventory(self, SITHBIN_F_JUMP), 0, 4);
        flex_t tDz = target ? (target->position.z - self->position.z) : 0.0f;
        flex_t goalDz = 0.0f;
        int climbing = 0;
        if (bot.followingRoute && bot.routePos < bot.routeCount &&
            bot.route[bot.routePos] >= 0 && bot.route[bot.routePos] < bot.nNodes) {
            flex_t rDz = bot.nodes[bot.route[bot.routePos]].pos.z - self->position.z;
            if (rDz > 0.65f) { climbing = 1; goalDz = rDz; }
        }
        if (sbx.navJumpActive && bot.now < sbx.navJumpUntil) {
            flex_t nDz = sbx.navJumpTarget.z - self->position.z;
            if (nDz > 0.65f && nDz > goalDz) { climbing = 1; goalDz = nDz; }
        }
        int inUpThrust = Bot_SbxInUpwardThrust(self);
        rdVector3 cNorm = {0.0f, 0.0f, -1.0f};
        flex_t ceilH = Bot_SbxMeasureCeiling(self, self->physicsParams.vel, &cNorm);
        int midAct = jkBotSbx_PlanMidairForceJumpEx(
            grounded, underwater, inUpThrust, bot.forceEnabled, fjRank, mana,
            self->physicsParams.vel.x, self->physicsParams.vel.y, self->physicsParams.vel.z,
            tDz, target != NULL, climbing, goalDz,
            ceilH, cNorm.x, cNorm.y, cNorm.z, sbx.doneMidairFlip);
        if (midAct == JKBSBX_MIDAIR_NONE && self->physicsParams.vel.z > 0.20f && !sbx.doneMidairFlip &&
            mana >= 40.0f && !inUpThrust && fjRank >= 1 &&
            ((target != NULL && tDz > 0.55f) || (climbing && goalDz > 0.65f))) {
            sbx.teleCeilBlocked++;
        }
        int fjKey = Bot_PowerKey(SITHBIN_F_JUMP);
        if (midAct == JKBSBX_MIDAIR_FORCE_FLIP_FWD && fjKey >= 0 && !bot.previous[fjKey] &&
            !sithInventory_IsInventoryActivated(self, SITHBIN_F_JUMP)) {
            bot.axes[INPUT_FUNC_FORWARD] = 1.0f;
            bot.axes[INPUT_FUNC_SLIDE] = 0.0f;
            sbx.axisLock = 1;
            sbx.axisLockFwd = 1.0f;
            sbx.axisLockSlide = 0.0f;
            sbx.axisLockFast = 1;
            sbx.doneMidairFlip = 1;
            sbx.saberDisarmedByFlip = 1; /* force_jump.cog plays nkfrontflip.key (Marker 5)! */
            sbx.teleMidairFlips++;
            bot.keys[fjKey] = 1;
            sbx.fjTapPhase = 1;
            Bot_SbxSuppressOtherForceHotkeys(fjKey);
            sbx.nextMidairAt = bot.now + 0.22f;
            bot.nextForce = bot.now + 0.16f;
            return 1;
        }
    }

    if (!target || sbx.inFormalDuel || sbx.fjTapPhase != 0) return 0;
    int slot = Bot_PlayerSlot(target);
    if (slot < 0 || !Bot_EnemyAllowed(self, slot)) return 0;

    if (sithInventory_IsInventoryActivated(self, JKBSBX_F_SABERTHROW) ||
        bot.now < sbx.saberThrowUntil) {
        if (!bot.routeAim && sithCollision_HasLOS(self, target, 0)) {
            Bot_Aim(self, target->position, 1);
            Bot_SbxCombatAim(self, target);
        }
        return 0;
    }

    int hasLos = targetInLos;
    if (!hasLos || Bot_PeacefulNear(self, self->position, 8.0f)) return 0;

    rdVector3 delta = Bot_Sub(target->position, self->position);
    flex_t dist = Bot_Len(delta);
    rdVector3 rel = Bot_Sub(target->physicsParams.vel, self->physicsParams.vel);
    flex_t sepRate = dist > 0.01f ? Bot_Dot(rel, delta) / dist : 0.0f;
    flex_t closingSpeed = -sepRate;
    int ledgeTier = 0;
    flex_t ph = Bot_Horizontal(delta);
    if (ph > 0.05f && dist <= 1.05f) {
        rdVector3 unit = {delta.x / ph, delta.y / ph, 0.0f};
        ledgeTier = Bot_SbxPushLedgeTier(self, target, unit);
    }

    /* 3. Urgent Force Push (lethal ringout OR airborne high-ledge knockoff) beats Destruction & Saber Throw! */
    int pushUrgent = (ledgeTier >= 2) || (ledgeTier == 1 && target->attach_flags == 0);
    if (pushUrgent && !Bot_SbxVoidReserveBlocks(self, JKBSBX_F_PUSH) &&
        Bot_SbxTryForcePush(self, target, slot, dist, aimError, hasLos, mana, jediRank, ledgeTier))
        return 1;

    /* 3b. Blast-safe Dark Side Force Destruction (Bin 33, 2.15..6.20u) before Saber Throw & speedDownDry! */
    if (Bot_SbxTryForceDestruction(self, target, slot, dist, aimError, hasLos, mana,
                                   nearVoid, navProf.manaFloorNearVoid))
        return 1;

    /* 4. Plane-Gated 5-Direction SBX Force Saber Throw (Bin 37 = ACTIVATE14, P2 & P3). */
    if (bot.now >= sbx.nextSaberThrowAt && Bot_SbxHasSaberThrow(self) &&
        !Bot_SbxVoidReserveBlocks(self, JKBSBX_F_SABERTHROW)) {
        int curWep = sithInventory_GetCurrentWeapon(self);
        int curStance = Bot_SbxCurrentStance(self);
        int drawing = sithInventory_GetInventory(self, JKBSBX_BIN_DRAWINGSABER) > 0.0f;
        int stAct = sithInventory_IsInventoryActivated(self, JKBSBX_F_SABERTHROW) != 0;
        int waitReady = self->actorParams.pPlayer->aItems[JKBSBX_F_SABERTHROW].binWait <= sithTime_g_secGameTime;
        int selfAbsDown = Bot_AbsorbDown(self);
        int enemyGuard = Bot_EnemySaberGuarding(self, target);
        flex_t enemyFacingMeDot = ph > 0.01f
            ? (-delta.x * target->orient.lvec.x - delta.y * target->orient.lvec.y) / ph : 0.0f;
        int postKb = (slot == sbx.lastKnockbackSlot && bot.now < sbx.lastKnockbackUntil);
        rdVector3 midPt = {self->position.x + delta.x * 0.55f,
                           self->position.y + delta.y * 0.55f,
                           self->position.z + 0.04f};
        rdVector3 midR = {midPt.x + self->orient.rvec.x * 0.38f,
                          midPt.y + self->orient.rvec.y * 0.38f, midPt.z};
        rdVector3 midL = {midPt.x - self->orient.rvec.x * 0.38f,
                          midPt.y - self->orient.rvec.y * 0.38f, midPt.z};
        int clearRight = Bot_Clear(self, self->sector, self->position, midR, 0.04f, 1);
        int clearLeft = Bot_Clear(self, self->sector, self->position, midL, 0.04f, 1);
        jkBotSbxThrowPlan tplan;
        jkBotSbx_PlanSaberThrow(curWep, curStance, drawing, stAct, waitReady, mana, jediRank,
                                dist, aimError, hasLos, self->position.z, target->position.z,
                                target->physicsParams.vel.z, selfAbsDown, BT_ON(ABSORB_RESERVE),
                                enemyGuard, enemyFacingMeDot, target->actorParams.health,
                                closingSpeed, clearLeft, clearRight, postKb, sbx.inFormalDuel, &tplan);
        if (tplan.fire && Bot_HostileForceSafe(self, target, JKBSBX_F_SABERTHROW)) {
            int stKey = Bot_PowerKey(JKBSBX_F_SABERTHROW);
            if (stKey >= 0 && !bot.previous[stKey]) {
                bot.axes[INPUT_FUNC_FORWARD] = tplan.wantForward;
                bot.axes[INPUT_FUNC_SLIDE] = tplan.wantSlide;
                sbx.axisLock = 1;
                sbx.axisLockFwd = tplan.wantForward;
                sbx.axisLockSlide = tplan.wantSlide;
                sbx.axisLockFast = 0;
                sbx.axisLockDuck = 0;
                bot.keys[INPUT_FUNC_FIRE1] = bot.keys[INPUT_FUNC_FIRE2] = 0;
                bot.keys[stKey] = 1;
                sbx.saberDisarmedByFlip = 0;
                sbx.saberThrowStartAt = bot.now;
                sbx.saberThrowCurveSide = tplan.curveSide;
                sbx.saberThrowVsBlocker = (enemyGuard && enemyFacingMeDot >= 0.71f);
                sbx.saberThrowUntil = bot.now + 1.50f;
                sbx.nextSaberThrowAt = bot.now + 1.65f;
                bot.nextForce = bot.now + 0.35f;
                sbx.teleSaberThrows++;
                fprintf(stderr, "BOT_SBX_SABERTHROW name=%s dir=%d dist=%.2f mana=%.0f rank=%d\n",
                        bot.name, tplan.dir, (double)dist, (double)mana, jediRank);
                fflush(stderr);
                return 1;
            }
        }
    }

    /* 5. Non-urgent Force Push (grounded high-ledge knockoff, critical self-HP, or close spacing). */
    if (!pushUrgent && !Bot_SbxVoidReserveBlocks(self, JKBSBX_F_PUSH) &&
        Bot_SbxTryForcePush(self, target, slot, dist, aimError, hasLos, mana, jediRank, ledgeTier))
        return 1;

    return 0;
}

/* SBX Evasion & Mobility controller (evasion.cog Bin 142 = ACTIVATE17, 0 mana). */
static int Bot_SbxEvasionTick(SithThing *self, SithThing *target)
{
    if (!Bot_SbxActive() || !self || !self->sector || !self->actorParams.pPlayer) return 0;
    if (sbx.inFormalDuel || bot.now < sbx.nextEvadeAt) return 0;
    if (bot.forceBin >= 0 || bot.keys[INPUT_FUNC_FIRE1] || bot.keys[INPUT_FUNC_FIRE2]) return 0;
    if (sithInventory_IsInventoryActivated(self, JKBSBX_F_SABERTHROW) ||
        bot.now < sbx.saberThrowUntil)
        return 0;

    int evKey = Bot_PowerKey(JKBSBX_BIN_EVASION);
    if (evKey < 0 || bot.previous[evKey]) return 0;
    int waitReady = self->actorParams.pPlayer->aItems[JKBSBX_BIN_EVASION].binWait <= sithTime_g_secGameTime;
    if (!waitReady) return 0;

    int grounded = (self->attach_flags & (SITH_ATTACH_SURFACE | SITH_ATTACH_THINGFACE)) != 0;
    int onWaterSurf = Bot_ActuallyOnWaterSurface(self);
    int underwater = (self->sector->flags & SITH_SECTOR_UNDERWATER) != 0 && !onWaterSurf;
    int crouching = (self->physicsParams.flags & SITH_PF_CROUCHING) != 0 || bot.keys[INPUT_FUNC_DUCK];

    rdVector3 fwd = {self->orient.lvec.x, self->orient.lvec.y, 0.0f};
    rdVector3 back = {-fwd.x, -fwd.y, 0.0f};
    rdVector3 right = {self->orient.rvec.x, self->orient.rvec.y, 0.0f};
    rdVector3 left = {-right.x, -right.y, 0.0f};

    int wantClimbOrGap = 0;
    if (onWaterSurf) {
        wantClimbOrGap = 1;
    } else if (bot.followingRoute && bot.routePos < bot.routeCount &&
               bot.route[bot.routePos] >= 0 && bot.route[bot.routePos] < bot.nNodes &&
               bot.routeMode != BOT_ROUTE_JUMP && bot.routeMode != BOT_ROUTE_RUNJUMP &&
               bot.routeMode != BOT_ROUTE_WALK && bot.routeMode != BOT_ROUTE_LIFT) {
        const BotNode *wn = &bot.nodes[bot.route[bot.routePos]];
        flex_t wd = Bot_Horizontal(Bot_Sub(wn->pos, self->position));
        if (wn->pos.z > self->position.z + 0.25f && wn->pos.z <= self->position.z + 0.65f &&
            wd >= 0.35f && wd <= 1.80f)
            wantClimbOrGap = 1;
    }

    int safeFwd = Bot_SbxDirSafe(self, fwd, 0.65f, wantClimbOrGap || onWaterSurf);
    int safeBack = Bot_SbxDirSafe(self, back, 0.55f, 0);
    int safeRight = Bot_SbxDirSafe(self, right, 0.52f, 0);
    int safeLeft = Bot_SbxDirSafe(self, left, 0.52f, 0);

    flex_t dist = target ? Bot_Distance(self->position, target->position) : 99.0f;
    flex_t dz = target ? (target->position.z - self->position.z) : 0.0f;
    int enemyThreatClose = 0;
    int incomingThreat = (bot.dodgeBy > bot.now && bot.dodgeBy - bot.now < 0.70f);
    int enemyGuardFront = 0;

    if (target) {
        enemyGuardFront = Bot_EnemySaberGuarding(self, target);
        int enemySaberOn = (target->jkFlags & JKBSBX_FLAG_SABERDAMAGE) != 0;
        rdVector3 toMe = Bot_Sub(self->position, target->position);
        flex_t faceDot = dist > 0.05f ? Bot_Dot(toMe, target->orient.lvec) / dist : 1.0f;
        if (bot.now < bot.hurtUntil && dist <= 0.65f) {
            enemyThreatClose = 1;
        } else if (faceDot > 0.65f && dist <= 1.05f && enemySaberOn) {
            if (dist <= 0.54f) enemyThreatClose = 1;
            else incomingThreat = 1;
        }
    }

    int isMaw = Bot_SbxIsMawSkin(self);
    flex_t mana = sithInventory_GetInventory(self, SITHBIN_FORCEMANA);

    /* P1: High-EV Unblockable Standing Hook Kick (1421..1425, 0x40000 0.41s, up to 50 raw HP!). */
    if (target && grounded && !onWaterSurf && !underwater && !crouching && !isMaw &&
        bot.now >= sbx.nextHookKickAt && target->actorParams.health > 0.0f) {
        int tSlot = Bot_PlayerSlot(target);
        if (tSlot >= 0 && Bot_EnemyAllowed(self, tSlot)) {
            flex_t thirdDist = 99.0f;
            for (unsigned i = 0; i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; i++) {
                if ((int)i == tSlot || !Bot_EnemyAllowed(self, (int)i)) continue;
                SithThing *et = jkPlayer_playerInfos[i].pLocalPlayer;
                if (et) {
                    flex_t d3 = Bot_Distance(self->position, et->position);
                    if (d3 < thirdDist) thirdDist = d3;
                }
            }
            rdVector3 toT = Bot_Sub(target->position, self->position);
            flex_t th = Bot_Horizontal(toT);
            flex_t facingDot = th > 0.01f ? (toT.x * self->orient.lvec.x + toT.y * self->orient.lvec.y) / th : 0.0f;
            flex_t enemyFacingMeDot = th > 0.01f ? (-toT.x * target->orient.lvec.x - toT.y * target->orient.lvec.y) / th : 0.0f;
            rdVector3 relOut = Bot_Sub(target->physicsParams.vel, self->physicsParams.vel);
            flex_t radialOutVel = dist > 0.01f ? Bot_Dot(relOut, toT) / dist : 0.0f;
            flex_t closingSpd = -radialOutVel;
            int lethalBehind = 0;
            if (th > 0.05f && dist <= 0.30f) {
                rdVector3 u = {toT.x / th, toT.y / th, 0.0f};
                lethalBehind = Bot_SbxPushLedgeTier(self, target, u) >= 2;
            }
            int recBlk = (bot.now < sbx.recentlyBlockedUntil);
            flex_t staleSec = (tSlot == sbx.stalemateSlot && enemyGuardFront) ? (bot.now - sbx.stalemateSince) : 0.0f;
            int hkReason = jkBotSbx_EvalHookKick(grounded, onWaterSurf, underwater, crouching, isMaw, waitReady,
                                                 thirdDist, dist, dz, facingDot, radialOutVel, enemyFacingMeDot,
                                                 enemyGuardFront, (target->actorParams.flags & SITH_AF_IMMOBILE) != 0,
                                                 self->actorParams.health, target->actorParams.health,
                                                 mana, closingSpd, lethalBehind, recBlk, staleSec);
            if (hkReason > 0) {
                bot.axes[INPUT_FUNC_FORWARD] = 0.0f;
                bot.axes[INPUT_FUNC_SLIDE] = 0.0f;
                bot.keys[INPUT_FUNC_DUCK] = 0;
                bot.keys[INPUT_FUNC_JUMP] = 0;
                bot.keys[evKey] = 1;
                sbx.hookKickAt = bot.now;
                sbx.nextHookKickAt = bot.now + 2.20f;
                sbx.stalemateSince = bot.now;
                sbx.recentlyBlockedUntil = 0.0f;
                sbx.lastKnockbackSlot = tSlot;
                sbx.lastKnockbackUntil = bot.now + 0.85f;
                sbx.nextEvadeAt = bot.now + 0.72f;
                sbx.teleHookKicks++;
                fprintf(stderr, "BOT_SBX_HKICK name=%s reason=%d dist=%.2f hp=%.0f\n",
                        bot.name, hkReason, (double)dist, (double)target->actorParams.health);
                fflush(stderr);
                return 1;
            }
        }
    }

    /* P1: Airborne Lead-Predicted Flying Kick (1426, +0.16s lead + -0.13 Z foot offset, 0 freeze!). */
    if (target && !grounded && !onWaterSurf && !underwater && !crouching && !isMaw) {
        if (jkBotSbx_EvalFlyingKick(grounded, onWaterSurf, underwater, crouching, isMaw, waitReady,
                                    self->position.x, self->position.y, self->position.z,
                                    self->physicsParams.vel.x, self->physicsParams.vel.y, self->physicsParams.vel.z,
                                    self->orient.lvec.x, self->orient.lvec.y,
                                    target->position.x, target->position.y, target->position.z,
                                    target->physicsParams.vel.x, target->physicsParams.vel.y, target->physicsParams.vel.z)) {
            bot.axes[INPUT_FUNC_FORWARD] = 0.0f;
            bot.axes[INPUT_FUNC_SLIDE] = 0.0f;
            bot.keys[INPUT_FUNC_DUCK] = 0;
            bot.keys[INPUT_FUNC_JUMP] = 0;
            bot.keys[evKey] = 1;
            sbx.nextEvadeAt = bot.now + 0.85f;
            sbx.teleFlyingKicks++;
            return 1;
        }
    }

    /* P3: Back-Handspring whiff-punish when crowded (< 0.25) by a close swing & back is floor-safe. */
    int nearVoid120 = !underwater && !onWaterSurf &&
        Bot_NearLethalDrop(self, self->position, self->sector, 1.20f);
    if (target && grounded && !onWaterSurf && !underwater && !crouching &&
        dist < 0.25f && enemyThreatClose && safeBack &&
        jkBotSbx_EvasionAllowedNearVoid(JKBSBX_EVADE_BACK_HANDSPRING, nearVoid120) &&
        !Bot_SbxCenterlineLethalAhead(self, self->position, self->sector, back, 0.65f)) {
        bot.axes[INPUT_FUNC_FORWARD] = -1.0f;
        bot.axes[INPUT_FUNC_SLIDE] = 0.0f;
        bot.keys[INPUT_FUNC_DUCK] = 0;
        bot.keys[INPUT_FUNC_JUMP] = 0;
        bot.keys[evKey] = 1;
        sbx.nextEvadeAt = bot.now + 1.35f;
        sbx.teleBackFlips++;
        return 1;
    }

    rdVector3 evCeilNorm = {0.0f, 0.0f, -1.0f};
    flex_t evCeilH = Bot_SbxMeasureCeiling(self, self->physicsParams.vel, &evCeilNorm);

    jkBotSbxEvadePlan plan;
    jkBotSbx_PlanEvasionEx(grounded, onWaterSurf, underwater, crouching, waitReady,
                           dist, dz, self->actorParams.health, mana,
                           enemyThreatClose, incomingThreat, enemyGuardFront,
                           safeBack, safeFwd, safeLeft, safeRight,
                           wantClimbOrGap, bot.strafeSide ? bot.strafeSide : 1,
                           isMaw, 0, evCeilH, bot.routeMode, &plan);
    if (plan.move == JKBSBX_EVADE_NONE) return 0;
    if (!jkBotSbx_EvasionAllowedNearVoid(plan.move, nearVoid120)) return 0;
    if (grounded && fabsf(plan.wantForward) < 0.05f && fabsf(plan.wantSlide) < 0.05f) return 0;

    bot.axes[INPUT_FUNC_FORWARD] = plan.wantForward;
    bot.axes[INPUT_FUNC_SLIDE] = plan.wantSlide;
    bot.keys[INPUT_FUNC_DUCK] = 0;
    bot.keys[INPUT_FUNC_JUMP] = 0;
    bot.keys[evKey] = 1;

    switch (plan.move) {
        case JKBSBX_EVADE_FRONT_FLIP:
            sbx.saberDisarmedByFlip = 1; /* P0-B: nkfrontflip.key emits Marker 5 (disarms saber)! */
            sbx.nextEvadeAt = bot.now + ((wantClimbOrGap || onWaterSurf) ? 0.95f : 2.10f);
            sbx.teleFrontFlips++;
            break;
        case JKBSBX_EVADE_BACK_HANDSPRING:
            sbx.nextEvadeAt = bot.now + 1.45f;
            sbx.teleBackFlips++;
            break;
        case JKBSBX_EVADE_FLYING_KICK:
            sbx.nextEvadeAt = bot.now + 0.85f;
            sbx.teleFlyingKicks++;
            break;
        default:
            sbx.nextEvadeAt = bot.now + 1.65f;
            sbx.teleRolls++;
            break;
    }
    return 1;
}

/* Safe recovery from open ocean / water back onto the nearest dry island node in SBX. */
static int Bot_SbxWaterRecovery(SithThing *self, SithThing *target)
{
    if (!Bot_SbxActive() || !self || !self->sector || bot.nNodes < 1 || nav.waterExitUntil > 0)
        return 0;
    int grounded = (self->attach_flags & (SITH_ATTACH_SURFACE | SITH_ATTACH_THINGFACE)) != 0;
    int inWater = (self->sector->flags & SITH_SECTOR_UNDERWATER) != 0 || Bot_ActuallyOnWaterSurface(self);
    int overOpenOcean = !grounded && !inWater && !Bot_SbxHasDryFloorAt(self, self->position, self->sector);
    if (!inWater && !overOpenOcean) return 0;
    if (target && Bot_Distance(self->position, target->position) <= 0.45f &&
        target->actorParams.health <= 45.0f)
        return 0;

    rdVector3 shore;
    flex_t shoreDist = 0.0f;
    int chosen = -1;
    if (target && target->sector && !(target->sector->flags & SITH_SECTOR_UNDERWATER) &&
        !Bot_ActuallyOnWaterSurface(target)) {
        flex_t bestScore = 1e20f;
        for (int i = 0; i < bot.nNodes; i++) {
            const BotNode *nd = &bot.nodes[i];
            if (!Bot_SectorSafe(nd->sector) || (nd->sector->flags & SITH_SECTOR_UNDERWATER)) continue;
            flex_t dSelf = Bot_Distance(self->position, nd->pos);
            flex_t dTarg = Bot_Distance(target->position, nd->pos);
            if (dSelf > 6.5f) continue;
            flex_t score = dSelf + dTarg * 1.15f;
            if (score < bestScore) { bestScore = score; chosen = i; shore = nd->pos; shoreDist = dSelf; }
        }
    }
    if (chosen < 0 && Bot_SbxNearestDryNode(self, &shore, &shoreDist) < 0) return 0;
    rdVector3 toShore = Bot_Sub(shore, self->position);
    flex_t sh = Bot_Horizontal(toShore);
    if (sh <= 0.15f) return 0;

    if (inWater) {
        Bot_Aim(self, shore, 0);
        bot.axes[INPUT_FUNC_FORWARD] = 1.0f;
        bot.axes[INPUT_FUNC_SLIDE] = 0.0f;
        bot.keys[INPUT_FUNC_FAST] = 1;
        if (self->sector->flags & SITH_SECTOR_UNDERWATER) {
            bot.keys[INPUT_FUNC_JUMP] = 1;
        } else if (Bot_ActuallyOnWaterSurface(self) && bot.now >= sbx.nextEvadeAt) {
            flex_t ldot = (self->orient.lvec.x * toShore.x + self->orient.lvec.y * toShore.y) / sh;
            int evKey = Bot_PowerKey(JKBSBX_BIN_EVASION);
            if (ldot > 0.55f && evKey >= 0 && !bot.previous[evKey]) {
                bot.keys[INPUT_FUNC_JUMP] = 0;
                bot.keys[INPUT_FUNC_DUCK] = 0;
                bot.keys[evKey] = 1;
                sbx.saberDisarmedByFlip = 1;
                sbx.nextEvadeAt = bot.now + 0.95f;
                sbx.teleFrontFlips++;
            }
        }
        return 1;
    }

    rdVector3 dir = {toShore.x / sh, toShore.y / sh, 0.0f};
    bot.axes[INPUT_FUNC_FORWARD] = Bot_Clamp(dir.x * self->orient.lvec.x + dir.y * self->orient.lvec.y, -1.0f, 1.0f);
    bot.axes[INPUT_FUNC_SLIDE] = Bot_Clamp(dir.x * self->orient.rvec.x + dir.y * self->orient.rvec.y, -1.0f, 1.0f);
    return 1;
}

/* Post-movement SBX finalizer: re-applies single-tick directional swing/Saber Throw/Midair Flip/
 * Cyclone Spin axis locks, pulls out of open ocean, fires proactive SBX Nav/Combat Force Jumps,
 * and runs Evasion. */
static void Bot_SbxPostMoveTick(SithThing *self, SithThing *target)
{
    if (!Bot_SbxActive() || !self) return;
    if (sbx.axisLock) {
        bot.axes[INPUT_FUNC_FORWARD] = sbx.axisLockFwd;
        bot.axes[INPUT_FUNC_SLIDE] = sbx.axisLockSlide;
        if (sbx.axisLockFast > 0) bot.keys[INPUT_FUNC_FAST] = 1;
        else if (sbx.axisLockFast < 0) bot.keys[INPUT_FUNC_FAST] = 0;
        if (sbx.axisLockDuck > 0) bot.keys[INPUT_FUNC_DUCK] = 1;
        if (sbx.axisLockSpin != 0) {
            flex_t spinDeg = Bot_Clamp(bot.frameDt * 270.0f, 4.5f, 18.0f);
            bot.rawTurn = (flex_t)sbx.axisLockSpin * spinDeg;
        }
        Bot_SbxLevelPitch(self, target);
        return;
    }
    /* Never launch jumps/evasion while walking narrow FALLDEATH static fixtures (jhs sec 5)! */
    if (bot.hintWalkActive ||
        (self->sector && (self->sector->flags & SITH_SECTOR_FALLDEATH) &&
         (self->attach_flags & SITH_ATTACH_THINGFACE) &&
         self->attachedThing && (self->attachedThing->flags & SITH_TF_STANDABLE))) {
        Bot_SbxLevelPitch(self, target);
        return;
    }
    if (!Bot_SbxWaterRecovery(self, target) &&
        !Bot_SbxTryGroundForceJump(self, target)) {
        Bot_SbxEvasionTick(self, target);
    }
    Bot_SbxLevelPitch(self, target);
}

static void Bot_SbxLogTelemetry(SithThing *self)
{
    if (!Bot_SbxActive() || !self) return;
    const char *mesh = Bot_SbxWeaponMeshName(self);
    const char *pup = Bot_SbxPuppetName(self);
    double fastPct = sbx.teleMoveTicks > 0
        ? (100.0 * (double)sbx.teleFastTicks / (double)sbx.teleMoveTicks) : 100.0;
    fprintf(stderr,
        "BOT_SBX_TELE name=%s t=%.1f weapon=%d stance=%d pup=%s color=%d mesh=%s lit=%d second_hilt=%d "
        "mana=%.0f st_key=%d st_inv=%.0f "
        "sthrow=%d push=%d push_ledge=%d fflip=%d bflip=%d roll=%d hkick=%d fkick=%d mflip=%d mhalt=%d hopspin=%d cyclone=%d "
        "fjump=%d nav_fj=%d speed_on=%d ledge_rec=%d fast_pct=%.0f toggles_off=%d "
        "stance_taps=%d color_taps=%d soft_tap=%d ceil_blk=%d dest=%d\n",
        bot.name, (double)bot.now, sithInventory_GetCurrentWeapon(self),
        Bot_SbxCurrentStance(self), pup ? pup : "", jkBotSbx_MeshColor(mesh), mesh ? mesh : "",
        Bot_SbxIsLit(self), Bot_SbxHasSecondHilt(self),
        (double)sithInventory_GetInventory(self, SITHBIN_FORCEMANA),
        Bot_PowerKey(JKBSBX_F_SABERTHROW),
        (double)sithInventory_GetInventory(self, JKBSBX_F_SABERTHROW),
        sbx.teleSaberThrows, sbx.telePushes, sbx.telePushLedge,
        sbx.teleFrontFlips, sbx.teleBackFlips, sbx.teleRolls, sbx.teleHookKicks, sbx.teleFlyingKicks,
        sbx.teleMidairFlips, sbx.teleMidairHalts, sbx.teleHopSpins, sbx.teleCycloneSpins,
        sbx.teleForceJumps, sbx.teleNavForceJumps, sbx.teleSpeedOn, sbx.teleLedgeRec,
        fastPct, sbx.teleTogglesOff,
        sbx.teleStanceTaps, sbx.teleColorTaps, sbx.teleSoftTaps, sbx.teleCeilBlocked,
        sbx.teleDestruction);
    fflush(stderr);
}
