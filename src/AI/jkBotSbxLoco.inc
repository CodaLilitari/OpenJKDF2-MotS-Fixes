/* Copyright (c) 2026 Coda Lilitari. SPDX-License-Identifier: MIT
 *
 * Dedicated Saber Battle X (SBX-JK v3.1 + SBX Dual Sabers) locomotion module.
 * Consolidates all 4 top-level SBX locomotion seams behind Bot_SbxActive():
 *   Seam 1: Graph & Physics Profile (9.20u soft-tap drops, 2.95u Tap-FJ+mflip climbs)
 *   Seam 2: Ground Locomotion, Turn-Bounded Runway, Pit Jump-Out & Speed Hysteresis
 *   Seam 3: Aerial, Soft-Landing (9.60u probe) & Ceiling-Aware Under-Bridge Void Recovery
 *   Seam 4: FFA Pursuit Seam (INTERCEPT + 0-node/unreached sector fallback)
 *
 * Included by src/AI/jkBot.c immediately after src/AI/jkBotSbx.inc.
 * 100% inert when Bot_SbxActive() == 0.
 */

/* =========================================================================
 * SEAM 1 — Graph & Physics Profile
 * ========================================================================= */

static BotNavPhysicsProfile Bot_SbxNavPhysicsProfile(void)
{
    int softCap = (bot.forceEnabled && !sbx.inFormalDuel) ? 1 : 0;
    return jkBotSbx_NavPhysicsProfile(1, softCap);
}

/* True ONLY when sec has active non-zero thrust (m5 M5_ANTIGRAV +5.0 Z).
 * Inert USETHRUST sectors with thrust == (0,0,0) (e.g. m4 Sec 102/155 before
 * reactor trap fires) do NOT block SBX drop arcs, walkways, or Force Jumps! */
static int Bot_SbxSectorHasActiveThrust(const SithSector *sec)
{
    if (!sec || !(sec->flags & SITH_SECTOR_USETHRUST)) return 0;
    return Bot_Len(sec->thrust) >= 0.1f ? 1 : 0;
}

/* Actual immediate mana cost of casting bin in SBX (for void/landing reserve math). */
static flex_t Bot_SbxImmediateCastCost(SithThing *self, int bin)
{
    int jRank = Bot_SbxEffectiveJediRank(self);
    if (bin == SITHBIN_F_SPEED) return jkBotSbx_SpeedDrainPerSec(jRank);
    if (bin == JKBSBX_F_PUSH) return jkBotSbx_PushCost(jRank);
    if (bin == JKBSBX_F_SABERTHROW) return jkBotSbx_SaberThrowCost(jRank);
    return Bot_ForceCost(self, bin);
}

/* Seam 3 void-edge 25-mana reserve + airborne soft-landing 20-mana reserve gate. */
static int Bot_SbxVoidReserveBlocks(SithThing *self, int bin)
{
    if (!Bot_SbxActive() || !self || !self->sector || bin == SITHBIN_F_JUMP) return 0;
    flex_t mana = sithInventory_GetInventory(self, SITHBIN_FORCEMANA);
    flex_t immCost = Bot_SbxImmediateCastCost(self, bin);
    if (Bot_SbxNeedsLandingManaReserve(self) && (mana - immCost) < 20.0f)
        return 1;
    BotNavPhysicsProfile prof = Bot_SbxNavPhysicsProfile();
    if (prof.manaFloorNearVoid > 0.0f &&
        Bot_NearLethalDrop(self, self->position, self->sector, 1.35f) &&
        !jkBotSbx_VoidManaReserveAllows(mana, immCost, 1, prof.manaFloorNearVoid))
        return 1;
    return 0;
}

/* True ONLY for real SBX hazards: FALLDEATH / NOACTORENTER / SBX hazard sector / lethal trap /
 * lava surface / no safe floor within 9.60u / unsurvivable drop given post-tap SBX fall damage.
 * Explicitly respects SITH_TF_STANDABLE static fixtures inside FALLDEATH sectors (jhs sec 5 stones)! */
static int Bot_SbxDropIsTrueHazard(const SithThing *self, rdVector3 pos, SithSector *hint,
                                   flex_t *outDrop, SithSector **outFloorSec)
{
    if (outDrop) *outDrop = 99.0f;
    if (outFloorSec) *outFloorSec = NULL;
    SithSector *sec = Bot_SectorAt(&pos, hint ? hint : (self ? self->sector : NULL));
    if (!sec) return 1;

    if ((sec->flags & SITH_SECTOR_FALLDEATH) && !(sec->flags & SITH_SECTOR_NOACTORENTER)) {
        rdVector3 fProbe = {pos.x, pos.y, pos.z + 0.04f}, fStand;
        SithSector *fSec = NULL;
        int fixIdx = -1;
        if (Bot_StandingFloor(fProbe, sec, BOT_FOOT_HEIGHT + 0.30f, &fStand, &fSec, 1, &fixIdx, 0) &&
            fixIdx >= 0 && !Bot_SbxSectorHazard(fSec) &&
            !Bot_SectorLethalTrap((SithThing *)self, fStand, fSec)) {
            flex_t d = pos.z - fStand.z;
            if (d < 0.0f) d = 0.0f;
            if (outDrop) *outDrop = d;
            if (outFloorSec) *outFloorSec = fSec;
            return 0;
        }
        return 1;
    }

    if ((sec->flags & SITH_SECTOR_NOACTORENTER) || Bot_SbxSectorHazard(sec) ||
        Bot_SectorLethalTrap((SithThing *)self, pos, sec))
        return 1;

    if (sec->flags & SITH_SECTOR_UNDERWATER) {
        if (outDrop) *outDrop = 0.0f;
        if (outFloorSec) *outFloorSec = sec;
        return 0;
    }

    rdVector3 probe = {pos.x, pos.y, pos.z + 0.04f};
    rdVector3 down = {0.0f, 0.0f, -1.0f};
    int hazard = 0, hitFloor = 0, hitWater = 0;
    flex_t drop = 99.0f;
    SithSector *floorSec = NULL;

    sithCollision_SearchForCollisions(sec, NULL, &probe, &down, 9.60f + BOT_FOOT_HEIGHT + 0.04f,
                                      0.0f, RAYCAST_200 | RAYCAST_800 | RAYCAST_2000);
    SithCollision *hit;
    while ((hit = sithCollision_PopStack()) != NULL) {
        if ((hit->type & SITHCOLLISION_ADJOINCROSS) && hit->surface && hit->surface->pAdjoin) {
            SithSector *to = hit->surface->pAdjoin->sector;
            if (!to) continue;
            if ((to->flags & (SITH_SECTOR_FALLDEATH | SITH_SECTOR_NOACTORENTER)) ||
                Bot_SbxSectorHazard(to)) {
                hazard = 1;
                break;
            }
            if (to->flags & SITH_SECTOR_UNDERWATER) {
                hitFloor = 1;
                hitWater = 1;
                floorSec = to;
                drop = hit->distance - 0.04f - BOT_FOOT_HEIGHT;
                break;
            }
            continue;
        }
        if (hit->type & SITHCOLLISION_WORLD) {
            SithSurface *s = hit->surface;
            if (s && (s->flags & (SITH_SURFACE_WATER | SITH_SURFACE_VERYDEEPWATER))) {
                hitFloor = 1;
                hitWater = 1;
                floorSec = s->pSector;
                drop = hit->distance - 0.04f - BOT_FOOT_HEIGHT;
                break;
            }
            if (s && (s->flags & SITH_SURFACE_200000)) {
                hazard = 1;
                break;
            }
            if (s && s->pSector &&
                ((s->pSector->flags & (SITH_SECTOR_FALLDEATH | SITH_SECTOR_NOACTORENTER)) ||
                 Bot_SbxSectorHazard(s->pSector))) {
                hazard = 1;
                break;
            }
            drop = hit->distance - 0.04f - BOT_FOOT_HEIGHT;
            if (drop < 0.0f) drop = 0.0f;
            rdVector3 floorPos = {probe.x, probe.y, probe.z - hit->distance + BOT_FOOT_HEIGHT};
            floorSec = Bot_SectorAt(&floorPos, s ? s->pSector : sec);
            if (!floorSec ||
                (floorSec->flags & (SITH_SECTOR_FALLDEATH | SITH_SECTOR_NOACTORENTER)) ||
                Bot_SbxSectorHazard(floorSec) ||
                Bot_SectorLethalTrap((SithThing *)self, floorPos, floorSec)) {
                hazard = 1;
                break;
            }
            hitFloor = 1;
            break;
        }
        if ((hit->type & SITHCOLLISION_THING) && hit->pThingCollided) {
            SithThing *t = hit->pThingCollided;
            if (hit->hitNorm.z >= 0.55f &&
                ((t->flags & SITH_TF_STANDABLE) || Bot_StaticFixture(t) || t->moveType == SITH_MT_PATH)) {
                drop = hit->distance - 0.04f - BOT_FOOT_HEIGHT;
                if (drop < 0.0f) drop = 0.0f;
                rdVector3 floorPos = {probe.x, probe.y, probe.z - hit->distance + BOT_FOOT_HEIGHT};
                floorSec = Bot_SectorAt(&floorPos, t->sector ? t->sector : sec);
                if (floorSec &&
                    ((floorSec->flags & SITH_SECTOR_NOACTORENTER) ||
                     Bot_SbxSectorHazard(floorSec) ||
                     Bot_SectorLethalTrap((SithThing *)self, floorPos, floorSec))) {
                    hazard = 1;
                    break;
                }
                hitFloor = 1;
                break;
            }
        }
    }
    sithCollision_DecreaseStackLevel();

    if (hazard || !hitFloor) return 1;
    if (drop < 0.0f) drop = 0.0f;
    if (outDrop) *outDrop = drop;
    if (outFloorSec) *outFloorSec = floorSec;
    if (hitWater || (floorSec && (floorSec->flags & SITH_SECTOR_UNDERWATER)))
        return 0;

    BotNavPhysicsProfile prof = Bot_SbxNavPhysicsProfile();
    if (drop > prof.maxSafeFall) return 1;

    flex_t hp = self ? self->actorParams.health : 100.0f;
    int fjRank = self ? (int)Bot_Clamp(sithInventory_GetInventory((SithThing *)self, SITHBIN_F_JUMP), 0, 4) : 4;
    flex_t mana = self ? sithInventory_GetInventory((SithThing *)self, SITHBIN_FORCEMANA) : 100.0f;
    int tapsAvail = (bot.forceEnabled && !sbx.inFormalDuel && fjRank >= 1)
                    ? (mana >= 40.0f ? 2 : (mana >= 20.0f ? 1 : 0)) : 0;
    flex_t vImp = jkBotSbx_DropImpactSpeed(drop);
    flex_t vEff = vImp;
    if (tapsAvail > 0 && drop > 1.05f) {
        flex_t dv = 0.75f * (flex_t)fjRank * (flex_t)tapsAvail;
        vEff = vImp > dv ? (vImp - dv) : 0.0f;
        vEff = sqrtf(vEff * vEff + 2.0f);
    }
    flex_t postDmg = jkBotSbx_FallDamage(vEff);
    if (postDmg > 0.0f && postDmg >= hp - 12.0f) return 1;
    return 0;
}

/* SBX drop-edge traversability check for Bot_DropSafeForHealth & Dijkstra edge gating.
 * Supports 2-stage soft-tap drops up to 9.20u (m4 Sec 155->17 5.55u, Sec 162->26 8.90u). */
static int Bot_SbxDropSafeForHealth(const SithThing *self, flex_t dropDz)
{
    if (!self || self->actorParams.health <= 0.0f) return 0;
    if (dropDz <= 1.05f) return 1;
    BotNavPhysicsProfile prof = Bot_SbxNavPhysicsProfile();
    if (dropDz > prof.maxSafeFall) return 0;
    flex_t vImp = jkBotSbx_DropImpactSpeed(dropDz);
    flex_t rawDmg = jkBotSbx_FallDamage(vImp);
    if (rawDmg < self->actorParams.health - 20.0f) return 1;
    if (!bot.forceEnabled || sbx.inFormalDuel) return 0;
    int fjRank = (int)Bot_Clamp(sithInventory_GetInventory((SithThing *)self, SITHBIN_F_JUMP), 0, 4);
    flex_t mana = sithInventory_GetInventory((SithThing *)self, SITHBIN_FORCEMANA);
    flex_t reqMana = (dropDz > 4.65f) ? 40.0f : 20.0f;
    if (fjRank < 1 || mana < reqMana) return 0;
    int taps = (mana >= 40.0f && dropDz > 4.65f) ? 2 : 1;
    flex_t dv = 0.75f * (flex_t)fjRank * (flex_t)taps;
    flex_t vEff = vImp > dv ? (vImp - dv) : 0.0f;
    vEff = sqrtf(vEff * vEff + 2.0f);
    return jkBotSbx_FallDamage(vEff) < self->actorParams.health - 15.0f ? 1 : 0;
}

/* Seam 1: SBX drop arc validator (unlocks m4 Sec 102->3/0 1.99u, Sec 155->17 5.55u,
 * Sec 162->26 8.90u, and m_boss17 Sec 58->18 0.95u spawn shelves as BOT_ROUTE_DROP!). */
static int Bot_SbxDropArcClear(BotNode *a, BotNode *b, flex_t *duration)
{
    rdVector3 delta = Bot_Sub(b->pos, a->pos);
    flex_t horizontal = Bot_Horizontal(delta), gravity = bot.world->gravity;
    flex_t maxDrop = Bot_MaxDropLimit();
    if (delta.z >= -0.18f || delta.z < -maxDrop || horizontal < 0.02f || horizontal > 1.65f ||
        gravity < 0.1f || nav.jumpVelocity < 0.1f || nav.maxRunSpeed < 0.1f ||
        ((a->sector->flags | b->sector->flags) & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_NOGRAVITY)) ||
        Bot_SbxSectorHasActiveThrust(a->sector) || Bot_SbxSectorHasActiveThrust(b->sector))
        return 0;
    if (Bot_OnFloorDoor(a->pos, a->sector)) return 0;
    rdVector3 mid = Bot_Mix(a->pos, b->pos, 0.5f);
    if (Bot_InLiftShaftXY(b->pos) || (delta.z < -0.45f && Bot_InLiftShaftXY(mid))) return 0;
    rdVector3 check = b->pos, floor;
    SithSector *fsec = NULL;
    check.z += 0.03f;
    if (!Bot_Floor(check, b->sector, BOT_FOOT_HEIGHT + 0.08f, &floor, &fsec) ||
        fabsf(floor.z - b->pos.z) > 0.06f)
        return 0;
    SithThing *self = sithPlayer_g_pLocalPlayerThing;
    if (Bot_SbxDropIsTrueHazard(self, b->pos, b->sector, NULL, NULL)) return 0;

    flex_t runSpd = Bot_Max(nav.maxRunSpeed, 2.2f);
    flex_t vels[2] = {0.0f, nav.jumpVelocity * 0.35f};
    for (int vi = 0; vi < 2; vi++) {
        flex_t v0 = vels[vi];
        flex_t disc = v0 * v0 - 2.0f * gravity * delta.z;
        if (disc <= 0.0f) continue;
        flex_t flight = (v0 + sqrtf(disc)) / gravity;
        if (horizontal > runSpd * flight * 0.90f) continue;
        rdVector3 previous = a->pos;
        SithSector *sector = a->sector;
        int ok = 1;
        int segs = (delta.z < -3.0f) ? 14 : 10;
        for (int i = 1; i <= segs; i++) {
            flex_t frac = (flex_t)i / (flex_t)segs;
            flex_t t = flight * frac;
            rdVector3 next = Bot_Mix(a->pos, b->pos, frac);
            next.z = a->pos.z + v0 * t - 0.5f * gravity * t * t;
            if (!Bot_Clear(NULL, sector, previous, next, 0.055f, 1)) { ok = 0; break; }
            sector = Bot_SectorAt(&next, sector);
            if (!Bot_SectorSafe(sector) || (sector->flags & SITH_SECTOR_UNDERWATER) ||
                Bot_SbxSectorHasActiveThrust(sector)) { ok = 0; break; }
            previous = next;
        }
        if (ok) { *duration = flight; return 1; }
    }
    return 0;
}

/* Seam 1: SBX Tap-FJ + ascending mflip (1.60u < delta.z <= 2.95u) graph climb solver.
 * Integrates Tap-FJ (vz0 = 2.5 + 0.35*rank) followed by ascending mflip (+0.5*rank Z)
 * with exact swept sphere clearance and zero-damage overhead ceiling check. */
static int Bot_SbxMflipForceJump(BotNode *a, BotNode *b, int rank, flex_t *duration, flex_t *holdOut)
{
    BotNavPhysicsProfile prof = Bot_SbxNavPhysicsProfile();
    SithThing *self = sithPlayer_g_pLocalPlayerThing;
    if (!prof.allowMflipJumpEdge || rank < 1 || rank > 4 || !self ||
        !(self->moveSize >= 0.02f && self->moveSize <= 0.25f) ||
        !(self->physicsParams.airDrag >= 0.0f && self->physicsParams.airDrag < 10.0f) ||
        !(self->actorParams.maxThrust > 0.0f && bot.world->gravity > 0.0f))
        return 0;
    rdVector3 delta = Bot_Sub(b->pos, a->pos);
    flex_t length = Bot_Horizontal(delta);
    if (!(delta.z > 1.38f && delta.z <= prof.maxJumpRise && length >= 0.04f && length <= 1.45f))
        return 0;
    if (!Bot_SectorSafe(a->sector) || !Bot_SectorSafe(b->sector) ||
        ((a->sector->flags | b->sector->flags) & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_NOGRAVITY)) ||
        Bot_SbxSectorHasActiveThrust(a->sector) || Bot_SbxSectorHasActiveThrust(b->sector))
        return 0;

    flex_t dt = bot.physicsStep;
    flex_t control = Bot_Max(dt, bot.frameDt);
    flex_t steady = bot.frameSmooth > 0.0f ? bot.frameSmooth : control;
    steady = Bot_Max(steady, nav.fjBuild ? 0.04f : 0.0f);
    if (bot.physicsStep == bot.frameDt) dt = steady;
    control = Bot_Max(dt, steady);
    if (!(dt > 0.0f && dt <= 0.067f && control <= 0.10f)) return 0;

    /* Quick overhead clearance filter before integrating trajectories. */
    rdVector3 cNorm = {0.0f, 0.0f, -1.0f};
    flex_t ceilA = Bot_ProbeCeilingUp(self, a->pos, a->sector, 3.20f, &cNorm);
    if (ceilA < delta.z + 0.18f) return 0;

    flex_t dirX = delta.x / length, dirY = delta.y / length;
    flex_t decay = 1.0f - dt * self->physicsParams.airDrag;
    flex_t contact = b->pos.z - BOT_FOOT_HEIGHT + self->moveSize + 0.002f;
    flex_t vzTap = 2.5f + 0.35f * (flex_t)rank;
    flex_t dvFlip = 0.50f * (flex_t)rank;

    static const flex_t flipTimes[3] = {0.14f, 0.24f, 0.36f};
    for (int fi = 0; fi < 3; fi++) {
        rdVector3 pos = a->pos, swept = pos;
        SithSector *sector = a->sector;
        flex_t speed = 0.0f, along = 0.0f, vz = vzTap, thrust = 0.0f, nextControl = control;
        int flipped = 0, failed = 0;
        for (int i = 0; i * dt < 3.0f && !failed; i++) {
            flex_t t = (flex_t)i * dt;
            if (!flipped && t >= flipTimes[fi] && vz > 0.05f) {
                vz += dvFlip;
                flipped = 1;
            }
            if (t + 0.5f * dt >= nextControl) {
                flex_t remaining = length - along;
                thrust = remaining > 0.13f ? self->actorParams.maxThrust :
                         remaining > 0.035f ? 0.4f * self->actorParams.maxThrust : 0.0f;
                nextControl += control;
            }
            thrust *= 0.3f;
            speed = speed * decay + thrust * dt;
            vz = vz * decay - bot.world->gravity * dt;
            int lands = (vz < 0.0f && pos.z + dt * vz <= contact);
            if (lands && pos.z <= contact) { failed = 1; break; }
            flex_t step = lands ? (contact - pos.z) / vz : dt;
            along += speed * step;
            pos.x = a->pos.x + along * dirX;
            pos.y = a->pos.y + along * dirY;
            pos.z += vz * step;
            if (!lands && (i % 3 != 2)) continue;
            rdVector3 hitNorm = {0.0f, 0.0f, 0.0f};
            if (!Bot_WaterClearNorm(sector, swept, pos, self->moveSize, &hitNorm)) {
                if (!lands && vz > 0.0f && pos.z > swept.z) {
                    if (hitNorm.z < -0.5f) {
                        if (vz > 2.35f) { failed = 1; break; }
                        rdVector3 flat = {pos.x, pos.y, swept.z};
                        if (Bot_WaterClear(sector, swept, flat, self->moveSize)) {
                            pos = flat; vz = 0.0f;
                        } else { failed = 1; break; }
                    } else {
                        rdVector3 rise = {swept.x, swept.y, pos.z};
                        if (Bot_WaterClear(sector, swept, rise, self->moveSize)) {
                            pos = rise; speed = 0.0f;
                            along = Bot_Dot(Bot_Sub(pos, a->pos), (rdVector3){dirX, dirY, 0.0f});
                        } else { failed = 1; break; }
                    }
                } else if (!lands && vz < 0.0f && hitNorm.z >= 0.55f) {
                    pos = swept;
                    lands = 1;
                } else { failed = 1; break; }
            }
            swept = pos;
            sector = Bot_SectorAt(&pos, sector);
            if (!Bot_SectorSafe(sector) || (sector->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_NOGRAVITY)) ||
                Bot_SbxSectorHasActiveThrust(sector)) { failed = 1; break; }
            if (lands) {
                rdVector3 standing;
                SithSector *floor = NULL;
                rdVector3 probe = {pos.x, pos.y, pos.z + 0.06f};
                if (sector != b->sector || !Bot_Floor(probe, sector, BOT_FOOT_HEIGHT + 0.24f, &standing, &floor) ||
                    floor != b->sector || fabsf(standing.z - b->pos.z) > 0.24f) { failed = 1; break; }
                BotNode foothold = {.pos = standing, .sector = floor};
                int drop = 0;
                if (fabsf(length - along) > 0.45f ||
                    ((fabsf(length - along) > 0.001f || fabsf(standing.z - b->pos.z) > 0.035f) &&
                     (!Bot_WalkableSpan(&foothold, b, &drop, 0.001f) || drop))) { failed = 1; break; }
                if (duration) *duration = t + step;
                if (holdOut) *holdOut = 0.08f; /* SBX Tap-FJ (< 0.15s) -> max rank launch + airborne mflip */
                return 1;
            }
        }
    }
    return 0;
}

/* =========================================================================
 * SEAM 2 — Ground Locomotion, Turn-Bounded Runway, Pit Jump-Out & Speed
 * ========================================================================= */

/* True ONLY when actively fighting a close, recently visible opponent at our elevation
 * or higher while NOT following a nav route. */
static int Bot_SbxGuardHoldHighGround(const SithThing *self)
{
    if (!self || bot.followingRoute) return 0;
    if (bot.targetSlot < 0 || bot.targetSlot >= JKPLAYER_NUM_INFOS) return 0;
    if (bot.seenSlotAt[bot.targetSlot] <= 0.0f ||
        bot.now - bot.seenSlotAt[bot.targetSlot] > 0.60f)
        return 0;
    SithThing *t = jkPlayer_playerInfos[bot.targetSlot].pLocalPlayer;
    if (!t || !Bot_EnemyAllowed((SithThing *)self, bot.targetSlot)) return 0;
    if (Bot_Horizontal(Bot_Sub(t->position, self->position)) > 2.60f) return 0;
    return t->position.z >= self->position.z - 0.25f;
}

/* SBX-only safe walkable drop budget for Bot_GroundCorridor / Bot_SbxRunSafeDrop / Bot_Move.
 * Accepts non-hazard dry step-downs >= 0.95u during combat pursuit (eliminates m_boss17
 * 71,959 lip_steps chatter) while preserving Bot_SbxGuardHoldHighGround against close
 * same-tier/higher enemies and 100% FALLDEATH/unplanned-water safety. */
static flex_t Bot_SbxEffectiveWalkDrop(const SithThing *self, int allowDrop, int *sprintDropOk)
{
    if (sprintDropOk) *sprintDropOk = 0;
    if (!self) return BOT_MAX_DROP;

    if (!allowDrop && Bot_SbxGuardHoldHighGround(self)) {
        if (sprintDropOk) *sprintDropOk = 1;
        return 0.65f;
    }

    BotNavPhysicsProfile prof = Bot_SbxNavPhysicsProfile();
    int fjRank = (int)Bot_Clamp(sithInventory_GetInventory((SithThing *)self, SITHBIN_F_JUMP), 0, 4);
    flex_t mana = sithInventory_GetInventory((SithThing *)self, SITHBIN_FORCEMANA);
    flex_t hp = self->actorParams.health;
    flex_t limit;
    if (bot.forceEnabled && !sbx.inFormalDuel && fjRank >= 1 && mana >= 40.0f)
        limit = allowDrop ? prof.maxSafeFall : 5.65f;
    else if (bot.forceEnabled && !sbx.inFormalDuel && fjRank >= 1 && mana >= 20.0f)
        limit = 4.60f;
    else if (hp >= 55.0f)
        limit = 2.15f;
    else if (hp >= 30.0f)
        limit = 1.50f;
    else
        limit = prof.maxWalkDrop; /* 0.95u dry drop = 0.00 HP damage in JK1 physics! */

    if (sprintDropOk) *sprintDropOk = 1;
    return limit;
}

/* SBX-only replacement inside Bot_UnplannedCliffOrWaterDropEx. */
static int Bot_SbxUnplannedHazardDrop(SithThing *self, rdVector3 pos, SithSector *sector,
                                      rdVector3 dir, flex_t dist, int allowDrop, flex_t maxDrop)
{
    (void)maxDrop;
    if (!self || !sector || (sector->flags & SITH_SECTOR_UNDERWATER)) return 0;
    flex_t h = Bot_Horizontal(dir);
    if (h < 0.01f || dist <= 0.0f) return 0;
    flex_t ux = dir.x / h, uy = dir.y / h;
    flex_t refZ = pos.z;
    if (self->physicsParams.flags & SITH_PF_CROUCHING) {
        rdVector3 p0 = pos, flr0;
        SithSector *fsec0 = NULL;
        p0.z += 0.04f;
        if (Bot_Floor(p0, sector, 0.35f, &flr0, &fsec0)) refZ = flr0.z;
    }
    int allowWater = Bot_IntentionalWaterLeg(self);
    flex_t effMaxDrop = Bot_SbxEffectiveWalkDrop(self, allowDrop, NULL);
    int steps = (int)ceilf(dist / 0.14f);
    if (steps < 1) steps = 1;
    flex_t step = dist / (flex_t)steps;
    rdVector3 prev = pos;
    SithSector *prevSec = sector;
    for (int i = 1; i <= steps; i++) {
        rdVector3 p = {pos.x + ux * step * (flex_t)i, pos.y + uy * step * (flex_t)i, prev.z + 0.04f};
        if (!Bot_Clear(self, prevSec, prev, p, self->moveSize * 0.65f, 0)) return 0;
        SithSector *pSec = Bot_SectorAt(&p, prevSec);
        if (!allowWater && pSec && (pSec->flags & SITH_SECTOR_UNDERWATER)) return 1;
        flex_t drop = 0.0f;
        SithSector *fsec = NULL;
        if (Bot_SbxDropIsTrueHazard(self, p, pSec ? pSec : prevSec, &drop, &fsec)) return 1;
        if (!allowWater && fsec && (fsec->flags & SITH_SECTOR_UNDERWATER)) return 1;
        flex_t totalDrop = (refZ - p.z) + drop;
        if (totalDrop > effMaxDrop) return 1;
        rdVector3 flr;
        SithSector *stepSec = NULL;
        if (Bot_Floor(p, pSec ? pSec : prevSec, effMaxDrop + 0.35f, &flr, &stepSec)) {
            if (Bot_SectorLethalTrap(self, flr, stepSec)) return 1;
            if (!allowWater && stepSec && (stepSec->flags & SITH_SECTOR_UNDERWATER)) return 1;
            if (refZ - flr.z > effMaxDrop) return 1;
            prev = flr;
            prevSec = stepSec ? stepSec : (pSec ? pSec : prevSec);
        } else {
            prev = p;
            if (pSec) prevSec = pSec;
        }
    }
    return 0;
}

/* SBX combat cliff clamping: blocks ONLY true hazards (FALLDEATH/lava/unsurvivable drop),
 * unplanned ocean water, or accidental drop-off while fighting a same-level/higher opponent. */
static int Bot_SbxClampCombatMove(SithThing *self, rdVector3 d, flex_t forward, flex_t lateral,
                                  rdVector3 *moveOut)
{
    if (!self || !moveOut) return 0;
    rdVector3 cand = {d.x * forward - d.y * lateral, d.y * forward + d.x * lateral, 0.0f};
    if (Bot_Horizontal(cand) < 0.001f) {
        *moveOut = cand;
        return 1;
    }
    if (!Bot_SbxUnplannedHazardDrop(self, self->position, self->sector, cand, 0.42f, 0, 0.95f)) {
        *moveOut = cand;
        return 1;
    }
    rdVector3 blk;
    if (fabsf(lateral) > 0.001f) {
        rdVector3 flipped = {d.x * forward + d.y * lateral, d.y * forward - d.x * lateral, 0.0f};
        if (Bot_Horizontal(flipped) > 0.001f &&
            !Bot_SbxUnplannedHazardDrop(self, self->position, self->sector, flipped, 0.42f, 0, 0.95f) &&
            Bot_SafeDirection(self, flipped, 0, 0.36f, &blk)) {
            bot.strafeSide = -bot.strafeSide;
            bot.strafeUntil = bot.now + 0.9f + Bot_Unit() * 0.8f;
            *moveOut = flipped;
            return 1;
        }
    }
    if (fabsf(forward) > 0.05f) {
        rdVector3 center = {d.x * forward, d.y * forward, 0.0f};
        if (!Bot_SbxUnplannedHazardDrop(self, self->position, self->sector, center, 0.42f, 0, 0.95f) &&
            Bot_SafeDirection(self, center, 0, 0.34f, &blk)) {
            *moveOut = center;
            return 1;
        }
    }
    for (int ri = 1; ri <= 8; ri++) {
        for (int sign = -1; sign <= 1; sign += 2) {
            flex_t a = (flex_t)(sign * ri) * 0.39269908f;
            rdVector3 safeDir = {d.x * cosf(a) - d.y * sinf(a), d.x * sinf(a) + d.y * cosf(a), 0.0f};
            if (!Bot_SbxUnplannedHazardDrop(self, self->position, self->sector, safeDir, 0.26f, 0, 0.95f) &&
                Bot_SafeDirection(self, safeDir, 0, 0.20f, &blk)) {
                *moveOut = safeDir;
                return 1;
            }
        }
    }
    *moveOut = (rdVector3){0.0f, 0.0f, 0.0f};
    return 0;
}

static int Bot_SbxGuardShouldBrake(SithThing *self, rdVector3 ahead, rdVector3 floor,
                                   SithSector *sector, flex_t prevFloorZ,
                                   int allowDrop, int allowWater)
{
    if (!self) return 0;
    if (Bot_SbxDropIsTrueHazard(self, ahead, self->sector, NULL, NULL)) return 1;
    if (!sector || Bot_SectorLethalTrap(self, floor, sector)) return 1;
    if (!allowWater && (sector->flags & SITH_SECTOR_UNDERWATER)) return 1;
    flex_t effMax = Bot_SbxEffectiveWalkDrop(self, allowDrop, NULL);
    if (self->position.z - floor.z > effMax) return 1;
    if (!allowDrop && Bot_SbxGuardHoldHighGround(self) &&
        (prevFloorZ - floor.z > 0.25f) && (self->position.z - floor.z > 0.65f))
        return 1;
    return 0;
}

/* Centerline-only (0-deg straight ahead) true hazard probe for SBX bridges & catwalks. */
static int Bot_SbxCenterlineLethalAhead(SithThing *self, rdVector3 pos, SithSector *hint,
                                        rdVector3 dir, flex_t maxDist)
{
    if (!self || !hint || (hint->flags & SITH_SECTOR_UNDERWATER)) return 0;
    flex_t h = Bot_Horizontal(dir);
    if (h < 0.01f || maxDist <= 0.05f) return 0;
    flex_t ux = dir.x / h, uy = dir.y / h;
    rdVector3 prev = {pos.x, pos.y, pos.z + 0.03f};
    SithSector *curSec = hint;
    flex_t rad = Bot_Clamp(self->moveSize * 0.65f, 0.02f, 0.07f);
    for (flex_t d = 0.14f; d <= maxDist + 0.01f; d += 0.14f) {
        flex_t cur = d < maxDist ? d : maxDist;
        rdVector3 p = {pos.x + ux * cur, pos.y + uy * cur, prev.z};
        if (!Bot_Clear(self, curSec, prev, p, rad, 0)) return 0;
        SithSector *psec = Bot_SectorAt(&p, curSec);
        if (!psec) return 1;
        if (Bot_SbxDropIsTrueHazard(self, p, psec, NULL, NULL)) return 1;
        rdVector3 flr;
        SithSector *fsec = NULL;
        if (Bot_Floor(p, psec, BOT_FOOT_HEIGHT + 0.85f, &flr, &fsec)) {
            if (fsec && Bot_SbxSectorHazard(fsec)) return 1;
            prev = (rdVector3){p.x, p.y, flr.z + 0.03f};
            if (fsec) curSec = fsec;
        } else {
            prev = p;
            curSec = psec;
        }
        if (cur >= maxDist - 0.001f) break;
    }
    return 0;
}

static int Bot_SbxHasDryFloorBelow(const SithThing *self, rdVector3 pos, SithSector *hint, flex_t maxDepth)
{
    if (!self) return 0;
    rdVector3 probe = {pos.x, pos.y, pos.z + 0.04f};
    SithSector *psec = Bot_SectorAt(&probe, hint ? hint : self->sector);
    if (!psec) {
        probe = pos;
        psec = Bot_SectorAt(&probe, hint ? hint : self->sector);
    }
    if (!psec) return 0;
    if ((psec->flags & SITH_SECTOR_FALLDEATH) && !(psec->flags & SITH_SECTOR_NOACTORENTER)) {
        rdVector3 standing;
        SithSector *fsec = NULL;
        int fixIdx = -1;
        if (Bot_StandingFloor(probe, psec, BOT_FOOT_HEIGHT + 0.35f, &standing, &fsec, 1, &fixIdx, 0) &&
            fixIdx >= 0 && !Bot_SbxSectorHazard(fsec))
            return 1;
        return 0;
    }
    if (!Bot_SectorSafe(psec) || (psec->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_FALLDEATH))) return 0;
    rdVector3 standing;
    SithSector *fsec = NULL;
    if (!Bot_StandingFloor(probe, psec, maxDepth, &standing, &fsec, 1, NULL, 0)) return 0;
    return Bot_SectorSafe(fsec) && !Bot_SbxSectorHazard(fsec) &&
           !(fsec->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_NOGRAVITY | SITH_SECTOR_FALLDEATH)) &&
           !Bot_SbxSectorHasActiveThrust(fsec);
}

static int Bot_SbxHasDryFloorAt(const SithThing *self, rdVector3 pos, SithSector *hint)
{
    return Bot_SbxHasDryFloorBelow(self, pos, hint, 9.60f);
}

/* Seam 2: SBX 8-dir / ±35-deg stepped lethal drop probes (extracted from jkBot.c). */
static int Bot_SbxNearLethalDropDir(SithThing *self, rdVector3 pos, SithSector *hint,
                                    rdVector3 dir, flex_t probeRadius)
{
    if (!self || !hint || (hint->flags & SITH_SECTOR_UNDERWATER)) return 0;
    flex_t h = Bot_Horizontal(dir);
    if (h < 0.01f) return 0;
    flex_t ux = dir.x / h, uy = dir.y / h;
    rdVector3 p0 = pos;
    p0.z += 0.03f;
    static const flex_t angs[3] = {0.0f, 0.61f, -0.61f};
    static const flex_t scales[3] = {1.0f, 0.85f, 0.85f};
    for (int i = 0; i < 3; i++) {
        flex_t c = cosf(angs[i]), s = sinf(angs[i]), r = probeRadius * scales[i];
        flex_t dx = ux * c - uy * s, dy = ux * s + uy * c;
        if (r > 0.45f) {
            rdVector3 prev = p0;
            for (flex_t d = 0.38f;; d += 0.38f) {
                flex_t cur = d < r ? d : r;
                rdVector3 sh = {p0.x + dx * cur, p0.y + dy * cur, p0.z};
                if (!Bot_Clear(self, hint, prev, sh, self->moveSize * 0.65f, 0)) break;
                if (Bot_SbxDropIsTrueHazard(self, sh, hint, NULL, NULL)) return 1;
                prev = sh;
                if (cur >= r - 0.001f) break;
            }
        } else {
            rdVector3 sh = {p0.x + dx * r, p0.y + dy * r, p0.z};
            if (Bot_Clear(self, hint, p0, sh, self->moveSize * 0.65f, 0) &&
                Bot_SbxDropIsTrueHazard(self, sh, hint, NULL, NULL))
                return 1;
        }
    }
    return 0;
}

static int Bot_SbxNearLethalDrop(SithThing *self, rdVector3 pos, SithSector *hint, flex_t probeRadius)
{
    if (!self || !hint || (hint->flags & SITH_SECTOR_UNDERWATER)) return 0;
    rdVector3 p0 = pos;
    p0.z += 0.03f;
    static const flex_t dirs[8][2] = {
        {1, 0}, {-1, 0}, {0, 1}, {0, -1},
        {0.7071f, 0.7071f}, {-0.7071f, 0.7071f}, {0.7071f, -0.7071f}, {-0.7071f, -0.7071f}
    };
    for (int i = 0; i < 8; i++) {
        if (probeRadius > 0.45f) {
            rdVector3 prev = p0;
            for (flex_t d = 0.38f;; d += 0.38f) {
                flex_t cur = d < probeRadius ? d : probeRadius;
                rdVector3 sh = {p0.x + dirs[i][0] * cur, p0.y + dirs[i][1] * cur, p0.z};
                if (!Bot_Clear(self, hint, prev, sh, self->moveSize * 0.65f, 0)) break;
                if (Bot_SbxDropIsTrueHazard(self, sh, hint, NULL, NULL)) return 1;
                prev = sh;
                if (cur >= probeRadius - 0.001f) break;
            }
        } else {
            rdVector3 sh = {p0.x + dirs[i][0] * probeRadius, p0.y + dirs[i][1] * probeRadius, p0.z};
            if (Bot_Clear(self, hint, p0, sh, self->moveSize * 0.65f, 0) &&
                Bot_SbxDropIsTrueHazard(self, sh, hint, NULL, NULL))
                return 1;
        }
    }
    return 0;
}

/* Seam 2: SBX ground corridor check (accepts combat 0.95u non-hazard drops & 9.20u planned drops,
 * allows inert USETHRUST & active upward thrust-tube route entry, blocks true hazards). */
static int Bot_SbxGroundCorridor(SithThing *self, rdVector3 direction, int allowDrop,
                                 flex_t lookahead, int sprint, rdVector3 *blockedAt)
{
    botGroundFailDrop = 0;
    botGroundWantDuck = 0;
    flex_t length = Bot_Horizontal(direction);
    if (length < 0.001f) return 0;
    direction.x /= length;
    direction.y /= length;
    direction.z = 0;
    rdVector3 to = self->position;
    to.x += direction.x * lookahead;
    to.y += direction.y * lookahead;
    *blockedAt = to;
    int steps = (int)ceilf(lookahead / 0.075f);
    flex_t step = lookahead / steps;
    flex_t supportedZ = self->position.z;
    if (self->physicsParams.flags & SITH_PF_CROUCHING) {
        rdVector3 p0 = self->position, flr0;
        SithSector *fsec0 = NULL;
        p0.z += 0.04f;
        if (Bot_Floor(p0, self->sector, 0.35f, &flr0, &fsec0)) supportedZ = flr0.z;
    }
    flex_t startZ = supportedZ;
    int falling = 0;
    int allowWater = Bot_IntentionalWaterLeg(self);
    int selfDry = self->sector && !(self->sector->flags & SITH_SECTOR_UNDERWATER) &&
                  !(self->physicsParams.flags & SITH_PF_ONWATERSURFACE);
    rdVector3 previous = self->position;
    SithSector *hint = self->sector;
    int sbxSprintDrop = 0;
    flex_t maxWalkDrop = Bot_SbxEffectiveWalkDrop(self, allowDrop, &sbxSprintDrop);
    flex_t floorProbe = maxWalkDrop + 0.35f;
    for (int i = 1; i <= steps; i++) {
        rdVector3 p = Bot_Mix(self->position, to, (flex_t)i / steps), floor;
        SithSector *sector;
        p.z = previous.z + 0.04f;
        int haveFloor = Bot_Floor(p, hint, floorProbe, &floor, &sector);
        rdVector3 liftFloor;
        SithSector *liftSec = NULL;
        if (Bot_StandingLiftFloor(self, p, &liftFloor, &liftSec) &&
            (!haveFloor || liftFloor.z > floor.z)) {
            floor = liftFloor;
            sector = liftSec;
            haveFloor = 1;
        }
        if (!haveFloor || p.z - floor.z > 0.035f) {
            rdVector3 brFloor;
            SithSector *brSec = NULL;
            if (Bot_DoorPocketBridge(p, hint, &brFloor, &brSec)) {
                floor = brFloor;
                sector = brSec;
                haveFloor = 1;
            }
        }
        if (!haveFloor ||
            Bot_SectorLethalTrap(self, floor, sector) ||
            (selfDry && !allowWater && sector && (sector->flags & SITH_SECTOR_UNDERWATER))) {
            botGroundFailDrop = 1;
            return 0;
        }
        if (startZ - floor.z > 0.38f &&
            Bot_SbxDropIsTrueHazard(self, p, hint, NULL, NULL)) {
            botGroundFailDrop = 1;
            return 0;
        }
        if (sector && !(self->sector->flags & SITH_SECTOR_USETHRUST) &&
            (sector->flags & SITH_SECTOR_USETHRUST) && sector->thrust.z > 0.5f &&
            !(bot.followingRoute && bot.routeMode == BOT_ROUTE_JUMP))
            return 0;
        int thrustBlock = Bot_SbxSectorHasActiveThrust(sector);
        if (sprint && (((sector->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_NOGRAVITY)) || thrustBlock) ||
            (!sbxSprintDrop && supportedZ - floor.z > step * 1.55f + 0.01f)))
            return 0;
        if (floor.z - supportedZ > Bot_Min(BOT_STEP_UP, step * 1.55f + 0.01f) ||
            floor.z - startZ > lookahead * 1.55f + 0.01f)
            return 0;
        if (startZ - floor.z > maxWalkDrop) {
            botGroundFailDrop = 1;
            return 0;
        }
        if (Bot_CeilingHeightAt(self, floor, sector, 0.32f) < 0.27f &&
            Bot_CeilingHeightAt(self, self->position, self->sector, 0.32f) >= 0.27f) {
            botGroundFailDrop = 1;
            return 0;
        }
        if (startZ - floor.z > 0.16f &&
            Bot_CeilingHeightAt(self, self->position, self->sector, 0.36f) >= 0.32f &&
            Bot_CeilingHeightAt(self, floor, sector, 0.36f) < 0.32f) {
            botGroundFailDrop = 1;
            return 0;
        }
        rdVector3 sweep = floor;
        if (supportedZ - floor.z > step * 1.55f + 0.01f) falling = 1;
        if (falling && floor.z < previous.z) sweep.z = previous.z;
        if (!Bot_Clear(self, hint, previous, sweep, self->collideSize * 0.85f, 0)) {
            if (sprint || (!(self->physicsParams.flags & SITH_PF_CROUCHING) &&
                !Bot_LowCeilingAt(self, self->position, self->sector) &&
                nav.crouchEscapeUntil <= bot.now))
                return 0;
            rdVector3 cSweep = sweep;
            cSweep.z = floor.z - BOT_FOOT_HEIGHT + self->moveSize + 0.01f;
            rdVector3 cPrev = previous;
            if (!(self->physicsParams.flags & SITH_PF_CROUCHING) && cPrev.z > cSweep.z) cPrev.z = cSweep.z;
            SithSector *cSec = Bot_SectorAt(&cPrev, hint);
            if (!cSec || !Bot_Clear(self, hint, previous, cPrev, 0.02f, 0) ||
                !Bot_Clear(self, cSec, cPrev, cSweep, self->collideSize * 0.80f, 0))
                return 0;
            botGroundWantDuck = 1;
            sweep = cSweep;
        }
        supportedZ = floor.z;
        previous = sweep;
        hint = sector;
    }
    return !sprint || Bot_Clear(self, self->sector, self->position, previous, self->moveSize, 0);
}

/* Seam 2 (P2 #11): Allow |vel.z| <= 1.10f slope skims under Force Speed in Bot_SbxRunway. */
static int Bot_SbxRunwaySkimOk(SithThing *self)
{
    if (!self || !self->sector) return 0;
    if (bot.keys[INPUT_FUNC_JUMP] || bot.keys[INPUT_FUNC_DUCK]) return 0;
    if (!jkBotSbx_SpeedSkimAllowed(self->physicsParams.vel.z)) return 0;
    flex_t hSpeed = Bot_Horizontal(self->physicsParams.vel);
    if (hSpeed <= 0.02f && fabsf(self->physicsParams.vel.z) <= 0.01f) return 0;
    rdVector3 p = self->position, flr;
    SithSector *fsec = NULL;
    p.z += 0.03f;
    if (!Bot_Floor(p, self->sector, BOT_FOOT_HEIGHT + 0.55f, &flr, &fsec)) return 0;
    if (Bot_SectorLethalTrap(self, flr, fsec) || Bot_SbxSectorHazard(fsec)) return 0;
    if (fsec && ((fsec->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_NOGRAVITY)) ||
                 Bot_SbxSectorHasActiveThrust(fsec)))
        return 0;
    return 1;
}

static flex_t Bot_SbxRunway(SithThing *self, int run, int diagonal)
{
    flex_t drag = self->physicsParams.surfDrag;
    flex_t thrust = self->actorParams.maxThrust + self->actorParams.extraSpeed;
    int grounded = (self->attach_flags & (SITH_ATTACH_SURFACE | SITH_ATTACH_THINGFACE)) != 0;
    if (!grounded && Bot_SbxRunwaySkimOk(self)) grounded = 1;
    if (!grounded && !bot.keys[INPUT_FUNC_JUMP] && !bot.keys[INPUT_FUNC_DUCK] &&
        self->physicsParams.vel.z <= 0.85f && self->physicsParams.vel.z >= -2.20f) {
        flex_t hSpeed = Bot_Horizontal(self->physicsParams.vel);
        rdVector3 p = self->position, flr;
        SithSector *fsec = NULL;
        p.z += 0.03f;
        if (fabsf(self->physicsParams.vel.z) < 0.55f &&
            Bot_Floor(p, self->sector, BOT_FOOT_HEIGHT + 0.12f, &flr, &fsec) &&
            fabsf(flr.z - self->position.z) < 0.10f &&
            (hSpeed > 0.02f || fabsf(self->physicsParams.vel.z) > 0.01f)) {
            grounded = 1;
        } else if ((hSpeed > 0.05f || fabsf(self->physicsParams.vel.z) > 0.02f) &&
                   Bot_Floor(p, self->sector, BOT_FOOT_HEIGHT + 0.45f, &flr, &fsec) &&
                   !Bot_SectorLethalTrap(self, flr, fsec) &&
                   !(fsec && ((fsec->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_NOGRAVITY)) ||
                              Bot_SbxSectorHasActiveThrust(fsec)))) {
            grounded = 1;
        }
    }
    if (!grounded || !(drag >= 1.0f) || !(thrust > 0) ||
        (self->physicsParams.flags & (SITH_PF_CROUCHING | SITH_PF_200000)) ||
        Bot_ActuallyOnWaterSurface(self) ||
        (self->actorParams.flags & SITH_AF_IMMOBILE) ||
        (self->sector->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_NOGRAVITY)) ||
        Bot_SbxSectorHasActiveThrust(self->sector) ||
        ((self->attach_flags & SITH_ATTACH_SURFACE) && self->attachedSurface &&
         (self->attachedSurface->flags & (SITH_SURFACE_WATER | SITH_SURFACE_VERYDEEPWATER |
                                          SITH_SURFACE_ICY | SITH_SURFACE_VERYICY))))
        return 0;
    flex_t top = thrust * (run ? 2.0f : 1.0f) * (diagonal ? BOT_DIAGONAL_GAIN : 1.0f) / drag;
    flex_t speed = Bot_Max(top, Bot_Horizontal(self->physicsParams.vel));
    return Bot_Clamp(0.18f + speed / drag * 0.85f, 0.35f, 1.65f);
}

/* Seam 2 (P1 #6): Pit Jump-Out for rising steps 0.25u < stepRise <= 0.65u (e.g. m4 Sec 45/52
 * 0.275u pit lip). Fires INPUT_FUNC_JUMP even if side/behind probes set onDropRim, strictly
 * verifying the elevated target corridor is walkable and NOT FALLDEATH / hazard! */
static int Bot_SbxPitJumpOut(SithThing *self, rdVector3 desired)
{
    if (!self || !self->sector || !(self->attach_flags & (SITH_ATTACH_SURFACE | SITH_ATTACH_THINGFACE)))
        return 0;
    if (bot.now < bot.nextJump || (self->sector->flags & SITH_SECTOR_UNDERWATER)) return 0;
    flex_t dh = Bot_Horizontal(desired);
    if (dh < 0.01f) return 0;
    flex_t ux = desired.x / dh, uy = desired.y / dh;
    static const flex_t dists[3] = {0.22f, 0.34f, 0.46f};
    flex_t rad = Bot_Clamp(self->collideSize * 0.78f, 0.025f, 0.06f);
    for (int i = 0; i < 3; i++) {
        rdVector3 hiCand = {self->position.x + ux * dists[i], self->position.y + uy * dists[i], self->position.z + 0.70f};
        SithSector *hiSec = Bot_SectorAt(&hiCand, self->sector);
        if (!hiSec) continue;
        rdVector3 upFlr;
        SithSector *upSec = NULL;
        if (!Bot_Floor(hiCand, hiSec, 0.75f, &upFlr, &upSec) || !upSec) continue;
        flex_t stepRise = upFlr.z - self->position.z;
        int walkable = Bot_SectorSafe(upSec) &&
            !(upSec->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_NOGRAVITY)) &&
            !Bot_SbxSectorHasActiveThrust(upSec) &&
            !Bot_SectorLethalTrap(self, upFlr, upSec) &&
            Bot_CeilingHeightAt(self, upFlr, upSec, 0.36f) >= 0.30f;
        int hazard = !walkable || Bot_SbxDropIsTrueHazard(self, upFlr, upSec, NULL, NULL);
        if (!jkBotSbx_PitJumpOutAllowed(stepRise, walkable, hazard)) continue;
        rdVector3 liftA = {self->position.x, self->position.y, upFlr.z + 0.02f};
        rdVector3 liftB = {upFlr.x, upFlr.y, upFlr.z + 0.02f};
        SithSector *liftSec = Bot_SectorAt(&liftA, self->sector);
        if (!liftSec) continue;
        if (!Bot_Clear(self, self->sector, self->position, liftA, rad, 0) ||
            !Bot_Clear(self, liftSec, liftA, liftB, rad, 0))
            continue;
        bot.keys[INPUT_FUNC_JUMP] = 1;
        bot.nextJump = bot.now + 0.85f;
        bot.keys[INPUT_FUNC_FAST] = 1;
        bot.tele.moved = 1;
        Bot_ThrustAxes(self, desired, 0);
        return 1;
    }
    return 0;
}

/* Seam 2 Top-Level Dispatch (P2 #9): Turn-bounded SBX Bot_RunSafeDrop.
 * When following a route whose active waypoint dn ahead turns away from a cliff,
 * bounds stepLethal forward probe to dn + 0.32f (kills m_boss15 3,301s & m2 802s false rno[1]!). */
static int Bot_SbxRunSafeDrop(SithThing *self, rdVector3 desired, int diagonal, int allowDrop)
{
    flex_t runway = Bot_Runway(self, 1, diagonal), length = Bot_Horizontal(desired);
    bot.tele.runWhy = 0;
    if (!(runway > 0.0f) || length < 0.001f) return 0;
    if (bot.followingRoute && (bot.routeMode == BOT_ROUTE_JUMP ||
        bot.routeMode == BOT_ROUTE_RUNJUMP || bot.routeMode == BOT_ROUTE_FORCEJUMP))
        return 1;

    rdVector3 direction = {desired.x / length, desired.y / length, 0.0f}, previous = self->position;
    int allowWater = Bot_IntentionalWaterLeg(self);
    flex_t nonLethalDist = 0.26f;
    flex_t lethalCap = runway;

    if (bot.followingRoute && bot.routePos < bot.routeCount) {
        int nextN = bot.route[bot.routePos];
        if (nextN >= 0 && nextN < bot.nNodes) {
            rdVector3 toN = Bot_Sub(bot.nodes[nextN].pos, self->position);
            flex_t dn = Bot_Horizontal(toN);
            if (dn > 0.02f && (toN.x * direction.x + toN.y * direction.y) / dn > 0.50f) {
                nonLethalDist = Bot_Min(nonLethalDist, Bot_Max(0.10f, dn));
                int hasTurn = 0;
                flex_t turnCos = 1.0f;
                if (bot.routePos + 1 < bot.routeCount) {
                    int afterN = bot.route[bot.routePos + 1];
                    if (afterN >= 0 && afterN < bot.nNodes) {
                        rdVector3 leg2 = Bot_Sub(bot.nodes[afterN].pos, bot.nodes[nextN].pos);
                        flex_t l2h = Bot_Horizontal(leg2);
                        if (l2h > 0.02f) {
                            turnCos = (leg2.x * direction.x + leg2.y * direction.y) / l2h;
                            hasTurn = 1;
                        }
                    }
                } else {
                    /* Final waypoint on route: never brake for a cliff far beyond our destination. */
                    hasTurn = 1;
                    turnCos = 0.0f;
                }
                lethalCap = jkBotSbx_TurnBoundedProbeDist(runway, hasTurn, dn, turnCos);
            }
        }
    }

    if (Bot_SbxCenterlineLethalAhead(self, self->position, self->sector, direction,
                                     Bot_Min(0.42f, lethalCap))) {
        bot.tele.runWhy = 1;
        return 0;
    }

    flex_t sbxMaxDrop = Bot_SbxEffectiveWalkDrop(self, allowDrop, NULL);
    flex_t maxProbe = sbxMaxDrop + 0.35f;
    flex_t probeSpan = lethalCap;
    int steps = (int)ceilf(probeSpan / 0.075f);
    if (steps < 1) steps = 1;
    flex_t step = probeSpan / (flex_t)steps;
    flex_t slope = step * 1.55f + 0.01f, supportedZ = self->position.z, ledges = 0.0f;
    SithSector *hint = self->sector;

    for (int i = 1; i <= steps; i++) {
        flex_t distAhead = step * (flex_t)i;
        rdVector3 p = self->position, floor;
        SithSector *sector = NULL;
        p.x += direction.x * distAhead;
        p.y += direction.y * distAhead;
        p.z = previous.z + 0.02f;
        if (!Bot_Clear(self, hint, previous, p, self->collideSize * 0.85f, 0)) return 1;
        if (Bot_SbxDropIsTrueHazard(self, p, hint, NULL, NULL)) {
            bot.tele.runWhy = 1;
            return 0;
        }
        if (!Bot_Floor(p, hint, maxProbe, &floor, &sector)) {
            if (!allowDrop && distAhead <= nonLethalDist) { bot.tele.runWhy = 1; return 0; }
            return 1;
        }
        if (Bot_SectorLethalTrap(self, floor, sector)) { bot.tele.runWhy = 1; return 0; }
        if ((sector->flags & SITH_SECTOR_NOGRAVITY) ||
            (Bot_SbxSectorHasActiveThrust(sector) && !(bot.followingRoute && bot.routeMode == BOT_ROUTE_JUMP))) {
            bot.tele.runWhy = 2;
            return 0;
        }
        if (sector->flags & SITH_SECTOR_UNDERWATER) {
            if (!allowWater && distAhead <= nonLethalDist) { bot.tele.runWhy = 2; return 0; }
            return 1;
        }
        if (floor.z - supportedZ > Bot_Min(BOT_STEP_UP, slope)) return 1;
        int steppedDown = 0;
        if (supportedZ - floor.z > slope) {
            steppedDown = 1;
            ledges += supportedZ - floor.z;
            if (ledges > sbxMaxDrop && distAhead <= nonLethalDist) { bot.tele.runWhy = 3; return 0; }
        }
        if ((steppedDown || i == steps) &&
            Bot_SbxCenterlineLethalAhead(self, floor, sector, direction,
                                         Bot_Min(0.30f, Bot_Max(0.14f, lethalCap - distAhead + 0.14f)))) {
            bot.tele.runWhy = 1;
            return 0;
        }
        supportedZ = floor.z;
        previous = floor;
        hint = sector;
    }
    return 1;
}

/* Seam 2 Top-Level Dispatch: Consolidated SBX ground safety guard (replaces 12 #ifdefs in Bot_GuardGround).
 * Called after Bot_GuardGround's shared lift-dismount, edgeBrakeTicks, and lift-shaft guards! */
static void Bot_SbxGuardGround(SithThing *self)
{
    if (!self || !self->sector) return;
    if (!self->attach_flags || (self->sector->flags & SITH_SECTOR_UNDERWATER) ||
        Bot_InUpwardThrustColumn(self, NULL))
        return;

    flex_t f = bot.axes[INPUT_FUNC_FORWARD], s = bot.axes[INPUT_FUNC_SLIDE] * BOT_STRAFE_GAIN;
    if (f < 0.0f) f *= 0.5f;
    rdVector3 input = {f * self->orient.lvec.x + s * self->orient.rvec.x,
                       f * self->orient.lvec.y + s * self->orient.rvec.y, 0.0f};
    rdVector3 velocity = {self->physicsParams.vel.x, self->physicsParams.vel.y, 0.0f};
    flex_t drag = self->physicsParams.surfDrag;
    flex_t radius = self->collideSize;
    flex_t speed = Bot_Horizontal(velocity);

    int onChuteApproach = bot.followingRoute && bot.routePos >= 0 && bot.routePos < bot.routeCount &&
        (Bot_IsChuteMouthNode(bot.route[bot.routePos]) ||
         (bot.routePos + 1 < bot.routeCount && Bot_IsChuteMouthNode(bot.route[bot.routePos + 1])) ||
         (bot.routePos > 0 && Bot_IsChuteMouthNode(bot.route[bot.routePos - 1])));
    if (onChuteApproach || bot.keys[INPUT_FUNC_JUMP] || nav.jumpUntil > bot.now || nav.forceJumpPending ||
        Bot_SbxNavJumpActive() || nav.hopUntil > bot.now || nav.liftStep || nav.deadDropUntil > bot.now ||
        nav.crossingEntry || bot.routeMode == BOT_ROUTE_LIFT || bot.routeMode == BOT_ROUTE_DROP ||
        bot.routeMode == BOT_ROUTE_JUMP || bot.routeMode == BOT_ROUTE_RUNJUMP ||
        bot.routeMode == BOT_ROUTE_WATER_ENTRY || bot.routeMode == BOT_ROUTE_WATER_EXIT)
        return;

    rdVector3 pos = self->position, floor;
    SithSector *sector = NULL;
    pos.z += 0.03f;
    if (!Bot_Floor(pos, self->sector, BOT_FOOT_HEIGHT + 0.31f, &floor, &sector)) {
        rdVector3 toward = {0.0f, 0.0f, 0.0f};
        for (int i = 0; i < 8; i++) {
            flex_t angle = (flex_t)i * (flex_t)M_PI / 4.0f;
            rdVector3 dir = {cosf(angle), sinf(angle), 0.0f};
            rdVector3 foot = {pos.x + dir.x * radius * 1.35f, pos.y + dir.y * radius * 1.35f, pos.z};
            if (Bot_Floor(foot, self->sector, BOT_FOOT_HEIGHT + 0.12f, &floor, &sector) &&
                fabsf(floor.z - self->position.z) < 0.09f &&
                Bot_Clear(self, self->sector, self->position, floor, radius * 0.8f, 0)) {
                toward.x += dir.x;
                toward.y += dir.y;
            }
        }
        if (Bot_Horizontal(toward) > 0.1f) {
            Bot_ThrustAxes(self, toward, 0);
            bot.keys[INPUT_FUNC_FAST] = speed > 0.2f && Bot_Dot(toward, velocity) < 0.0f;
        }
        return;
    }

    flex_t inLen = Bot_Horizontal(input);
    rdVector3 moveRef = inLen > 0.1f ? (rdVector3){input.x / inLen, input.y / inLen, 0.0f} :
        speed > 0.1f ? (rdVector3){velocity.x / speed, velocity.y / speed, 0.0f} :
        (rdVector3){self->orient.lvec.x, self->orient.lvec.y, 0.0f};
    flex_t refLen = Bot_Horizontal(moveRef);
    flex_t curDropDz = (bot.followingRoute && bot.routePos >= 0 && bot.routePos < bot.routeCount &&
                        bot.route[bot.routePos] >= 0 && bot.route[bot.routePos] < bot.nNodes)
                       ? (self->position.z - bot.nodes[bot.route[bot.routePos]].pos.z) : 99.0f;
    int allowDrop = (bot.followingRoute && bot.routeMode == BOT_ROUTE_DROP &&
                     Bot_DropSafeForHealth(self, curDropDz));
    int allowWater = Bot_IntentionalWaterLeg(self);
    int narrowBeam = 0, nearLethal = 0, lethalAhead = 0, bridgeRunOk = 0;

    if (refLen > 0.1f) {
        rdVector3 perp = {-moveRef.y / refLen, moveRef.x / refLen, 0.0f};
        flex_t maxLook = 0.32f;
        if (self->actorParams.extraSpeed > 0.01f && drag >= 1.0f)
            maxLook += Bot_Min(0.95f, speed / drag * 0.85f);
        flex_t startLook = (self->actorParams.extraSpeed > 0.01f) ? 0.16f : 0.24f;
        flex_t lethalDist = 0.0f;
        rdVector3 prevP = pos;
        for (flex_t d = startLook; d <= maxLook + 0.01f; d += 0.12f) {
            flex_t probeD = Bot_Min(d, maxLook);
            rdVector3 fwdP = {pos.x + moveRef.x / refLen * probeD, pos.y + moveRef.y / refLen * probeD, pos.z};
            if (!Bot_Clear(self, self->sector, prevP, fwdP, radius * 0.65f, 0)) break;
            if (Bot_SbxDropIsTrueHazard(self, fwdP, self->sector, NULL, NULL)) {
                lethalAhead = 1; nearLethal = 1; narrowBeam = 1; lethalDist = probeD;
                bot.keys[INPUT_FUNC_FAST] = 0;
                break;
            }
            prevP = fwdP;
        }
        if (lethalAhead &&
            lethalDist <= (self->actorParams.extraSpeed > 0.01f ? 0.58f : 0.36f) &&
            inLen > 0.05f && Bot_Dot(input, moveRef) > 0.0f) {
            rdVector3 back = {-moveRef.x / refLen, -moveRef.y / refLen, 0.0f};
            if (speed > 0.12f && Bot_Dot(velocity, moveRef) > 0.05f) Bot_ThrustAxes(self, back, 0);
            else bot.axes[INPUT_FUNC_FORWARD] = bot.axes[INPUT_FUNC_SLIDE] = 0.0f;
            f = bot.axes[INPUT_FUNC_FORWARD]; s = bot.axes[INPUT_FUNC_SLIDE] * BOT_STRAFE_GAIN;
            if (f < 0.0f) f *= 0.5f;
            input = (rdVector3){f * self->orient.lvec.x + s * self->orient.rvec.x,
                                f * self->orient.lvec.y + s * self->orient.rvec.y, 0.0f};
            inLen = Bot_Horizontal(input);
        }
        if (self->actorParams.extraSpeed > 0.01f && speed > 0.16f) {
            rdVector3 velDir = {velocity.x / speed, velocity.y / speed, 0.0f};
            flex_t vMaxLook = 0.22f + Bot_Min(1.05f, speed / Bot_Max(drag, 1.0f) * 0.95f);
            rdVector3 vPrev = pos;
            int velLethal = 0;
            for (flex_t vd = 0.14f; vd <= vMaxLook + 0.01f; vd += 0.11f) {
                flex_t pd = Bot_Min(vd, vMaxLook);
                rdVector3 vp = {pos.x + velDir.x * pd, pos.y + velDir.y * pd, pos.z};
                if (!Bot_Clear(self, self->sector, vPrev, vp, radius * 0.65f, 0)) break;
                if (Bot_SbxDropIsTrueHazard(self, vp, self->sector, NULL, NULL)) { velLethal = 1; break; }
                vPrev = vp;
            }
            if (velLethal) {
                nearLethal = 1; narrowBeam = 1;
                bot.keys[INPUT_FUNC_FAST] = 0;
                flex_t vIn = Bot_Dot(input, velDir);
                rdVector3 braked = {input.x - velDir.x * (Bot_Max(0.0f, vIn) + 0.95f),
                                    input.y - velDir.y * (Bot_Max(0.0f, vIn) + 0.95f), 0.0f};
                if (Bot_Horizontal(braked) > 0.05f) Bot_ThrustAxes(self, braked, 0);
                else Bot_ThrustAxes(self, (rdVector3){-velDir.x, -velDir.y, 0.0f}, 0);
                f = bot.axes[INPUT_FUNC_FORWARD]; s = bot.axes[INPUT_FUNC_SLIDE] * BOT_STRAFE_GAIN;
                if (f < 0.0f) f *= 0.5f;
                input = (rdVector3){f * self->orient.lvec.x + s * self->orient.rvec.x,
                                    f * self->orient.lvec.y + s * self->orient.rvec.y, 0.0f};
                inLen = Bot_Horizontal(input);
            }
        }
        if (!lethalAhead) {
            flex_t runDist = Bot_Max(Bot_Runway(self, 1, 0), 0.55f);
            bridgeRunOk = Bot_BridgeRunAligned(self, self->position, self->sector, moveRef, runDist, 0);
            if (!bridgeRunOk &&
                !Bot_SbxCenterlineLethalAhead(self, self->position, self->sector, moveRef, 0.42f))
                bridgeRunOk = 1;
        }
        int shoulderDrops = 0;
        for (int side = -1; side <= 1; side += 2) {
            rdVector3 shoulder = {pos.x + perp.x * (flex_t)side * 0.26f, pos.y + perp.y * (flex_t)side * 0.26f, pos.z};
            if (Bot_Clear(self, self->sector, pos, shoulder, radius * 0.65f, 0)) {
                int sHaz = Bot_SbxDropIsTrueHazard(self, shoulder, self->sector, NULL, NULL);
                int sWat = !sHaz && !allowWater &&
                    (!Bot_Floor(shoulder, self->sector, BOT_FOOT_HEIGHT + 9.60f, &floor, &sector) ||
                     (sector && (sector->flags & SITH_SECTOR_UNDERWATER)));
                if (sHaz || sWat) {
                    shoulderDrops++;
                    if (sHaz) nearLethal = 1;
                }
            }
        }
        if (shoulderDrops >= 2 || nearLethal) {
            narrowBeam = 1;
            if (nearLethal && !bridgeRunOk) bot.keys[INPUT_FUNC_FAST] = 0;
        }
        int dropEdge[2] = {0, 0}, safeEdge[2] = {0, 0};
        for (int k = 0; k < 2; k++) {
            int side = k ? 1 : -1;
            rdVector3 ep = {pos.x + perp.x * (flex_t)side * 0.14f, pos.y + perp.y * (flex_t)side * 0.14f, pos.z};
            if (Bot_Clear(self, self->sector, pos, ep, radius * 0.65f, 0)) {
                int eHaz = Bot_SbxDropIsTrueHazard(self, ep, self->sector, NULL, NULL);
                int eHold = Bot_SbxGuardHoldHighGround(self);
                flex_t eDepth = eHold ? (BOT_FOOT_HEIGHT + 0.68f)
                                      : (BOT_FOOT_HEIGHT + Bot_SbxEffectiveWalkDrop(self, allowDrop, NULL) + 0.35f);
                if (!eHaz && Bot_Floor(ep, self->sector, eDepth, &floor, &sector) &&
                    (allowWater || !sector || !(sector->flags & SITH_SECTOR_UNDERWATER)) &&
                    (!eHold || self->position.z - floor.z <= 0.65f)) {
                    safeEdge[k] = 1;
                } else {
                    dropEdge[k] = 1;
                    if (eHaz) {
                        nearLethal = 1; narrowBeam = 1;
                        if (!bridgeRunOk) bot.keys[INPUT_FUNC_FAST] = 0;
                    }
                }
            }
        }
        if (dropEdge[0] && dropEdge[1]) {
            narrowBeam = 1;
            if (nearLethal && !bridgeRunOk) bot.keys[INPUT_FUNC_FAST] = 0;
        } else if (dropEdge[0] != dropEdge[1]) {
            int dropIdx = dropEdge[1] ? 1 : 0;
            flex_t outSign = dropIdx ? 1.0f : -1.0f;
            rdVector3 outward = {perp.x * outSign, perp.y * outSign, 0.0f};
            flex_t outIn = Bot_Dot(input, outward), outVel = Bot_Dot(velocity, outward);
            if (outIn > 0.0f || outVel > (nearLethal ? 0.03f : 0.05f) || (nearLethal && safeEdge[1 - dropIdx])) {
                rdVector3 fixed = input;
                if (outIn > 0.0f) { fixed.x -= outward.x * outIn; fixed.y -= outward.y * outIn; }
                if (safeEdge[1 - dropIdx]) {
                    flex_t nudge = (outVel > 0.04f || nearLethal) ? 0.85f : 0.45f;
                    fixed.x -= outward.x * nudge; fixed.y -= outward.y * nudge;
                }
                if (Bot_Horizontal(fixed) > 0.05f) {
                    int keepFast = bot.keys[INPUT_FUNC_FAST];
                    Bot_ThrustAxes(self, fixed, 0);
                    bot.keys[INPUT_FUNC_FAST] = keepFast;
                } else if (narrowBeam) {
                    bot.axes[INPUT_FUNC_FORWARD] = bot.axes[INPUT_FUNC_SLIDE] = 0.0f;
                }
                if ((nearLethal && !bridgeRunOk) || outVel > 0.30f) bot.keys[INPUT_FUNC_FAST] = 0;
                f = bot.axes[INPUT_FUNC_FORWARD]; s = bot.axes[INPUT_FUNC_SLIDE] * BOT_STRAFE_GAIN;
                if (f < 0.0f) f *= 0.5f;
                input = (rdVector3){f * self->orient.lvec.x + s * self->orient.rvec.x,
                                    f * self->orient.lvec.y + s * self->orient.rvec.y, 0.0f};
                inLen = Bot_Horizontal(input);
            }
        }
        if (nearLethal && self->actorParams.extraSpeed > 0.01f && !(bridgeRunOk && !lethalAhead)) {
            flex_t scale = Bot_PrecisionThrottle(self);
            bot.axes[INPUT_FUNC_FORWARD] *= scale;
            bot.axes[INPUT_FUNC_SLIDE] *= scale;
            if (!bridgeRunOk) bot.keys[INPUT_FUNC_FAST] = 0;
            f = bot.axes[INPUT_FUNC_FORWARD]; s = bot.axes[INPUT_FUNC_SLIDE] * BOT_STRAFE_GAIN;
            if (f < 0.0f) f *= 0.5f;
            input = (rdVector3){f * self->orient.lvec.x + s * self->orient.rvec.x,
                                f * self->orient.lvec.y + s * self->orient.rvec.y, 0.0f};
            inLen = Bot_Horizontal(input);
        }
    }
    if (drag < 1.0f) return;

    flex_t dt = Bot_Clamp(bot.frameDt, 0.01f, 0.06f);
    flex_t accel = (self->actorParams.maxThrust + self->actorParams.extraSpeed) * (bot.keys[INPUT_FUNC_FAST] ? 2.0f : 1.0f);
    rdVector3 predVel = {velocity.x + (input.x * accel - velocity.x * drag) * dt,
                         velocity.y + (input.y * accel - velocity.y * drag) * dt, 0.0f};
    rdVector3 checkVels[2] = {velocity, predVel};
    flex_t minSp = narrowBeam ? 0.08f : 0.24f;
    flex_t dropLimit = BOT_FOOT_HEIGHT + Bot_SbxEffectiveWalkDrop(self, allowDrop, NULL) + 0.35f;

    for (int vi = 0; vi < 2; vi++) {
        flex_t sp = Bot_Horizontal(checkVels[vi]);
        if (sp < minSp) continue;
        rdVector3 dir = {checkVels[vi].x / sp, checkVels[vi].y / sp, 0.0f};
        flex_t cMargin = nearLethal ? 0.18f : (narrowBeam ? 0.08f : 0.045f);
        flex_t coast = Bot_Min(0.85f, sp / drag + sp * dt + cMargin);
        rdVector3 previous = pos;
        flex_t prevFloorZ = self->position.z;
        int clearPath = 1;
        for (flex_t d = 0.0f; d < coast && clearPath;) {
            d = Bot_Min(coast, d + 0.045f);
            rdVector3 ahead = {pos.x + dir.x * d, pos.y + dir.y * d, previous.z};
            if (!Bot_Clear(self, self->sector, previous, ahead, radius * 0.8f, 0)) { clearPath = 0; break; }
            int haveAheadFloor = Bot_Floor(ahead, self->sector, dropLimit, &floor, &sector);
            if (!haveAheadFloor || ahead.z - floor.z > 0.035f) {
                rdVector3 brFloor;
                SithSector *brSec = NULL;
                if (Bot_DoorPocketBridge(ahead, self->sector, &brFloor, &brSec)) {
                    floor = brFloor; sector = brSec; haveAheadFloor = 1;
                }
            }
            int noSafeFloor = !haveAheadFloor || Bot_SectorLethalTrap(self, floor, sector);
            int unplannedWater = !noSafeFloor && !allowWater && sector && (sector->flags & SITH_SECTOR_UNDERWATER);
            int shouldBrake = noSafeFloor || Bot_SbxGuardShouldBrake(self, ahead, floor, sector, prevFloorZ, allowDrop, allowWater);
            if (shouldBrake) {
                int lAhead = Bot_SbxDropIsTrueHazard(self, ahead, self->sector, NULL, NULL);
                int sbxLeaping = bot.keys[INPUT_FUNC_JUMP] || nav.jumpUntil > bot.now || Bot_SbxNavJumpActive() ||
                    (bot.followingRoute && (bot.routeMode == BOT_ROUTE_JUMP ||
                     bot.routeMode == BOT_ROUTE_RUNJUMP || bot.routeMode == BOT_ROUTE_FORCEJUMP));
                int cliffOrRiverBrake = !sbxLeaping && (lAhead || (unplannedWater && d <= 0.35f && sp > 0.55f));
                Bot_ThrustAxes(self, (rdVector3){-dir.x, -dir.y, 0.0f}, 0);
                int onLiftNow = nav.liftStep || nav.liftWaitAt > 0 || bot.routeMode == BOT_ROUTE_LIFT ||
                    (self->attach_flags & SITH_ATTACH_THINGFACE);
                if (cliffOrRiverBrake && !onLiftNow && sp > 0.35f &&
                    (bot.edgeBrakeTicks > 0 || bot.now >= bot.nextEdgeBrake)) {
                    if (bot.edgeBrakeTicks <= 0) {
                        bot.edgeBrakeTicks = 2;
                        bot.nextEdgeBrake = bot.now + 0.70f;
                        bot.tele.edgeBrakes++;
                    }
                    bot.keys[INPUT_FUNC_DUCK] = 1;
                    bot.cbtDuckActive = 3;
                    bot.keys[INPUT_FUNC_FAST] = 0;
                } else {
                    bot.keys[INPUT_FUNC_FAST] = (sp > 0.35f && !narrowBeam && !nearLethal);
                }
                return;
            }
            prevFloorZ = floor.z;
            previous = (rdVector3){ahead.x, ahead.y, floor.z + 0.03f};
        }
    }
}

static inline void Bot_SbxSpeedNo(SithThing *self, int why)
{
    bot.speedWhy = why;
    if (!sithInventory_IsInventoryActivated(self, SITHBIN_F_SPEED) &&
        sithInventory_GetInventory(self, SITHBIN_F_SPEED) > 0)
        bot.tele.speedNo[why] += bot.frameDt;
}

/* Seam 2 Top-Level Dispatch (P2 #10): SBX Force Speed toggle activation hysteresis.
 * Activates at >= 60 mana roam / >= 45 mana chase, strictly preserving >= 25 mana near FALLDEATH. */
static void Bot_SbxTryMovementSpeed(SithThing *self)
{
    if (!bot.competitiveForce || !bot.forceEnabled || sbx.inFormalDuel) return;
    if (bot.now < bot.nextSpeedProbe) { Bot_SbxSpeedNo(self, bot.speedWhy); return; }
    if (bot.forceBin >= 0 || bot.forceAvoid || bot.forceCancel || bot.keys[INPUT_FUNC_NEXTSKILL] ||
        bot.now < bot.nextForce || sbx.fjTapPhase != 0) {
        Bot_SbxSpeedNo(self, 0);
        return;
    }
    if (Bot_NavigationWaiting(self) ||
        nav.waterExitUntil > 0 || nav.seekingSurface || nav.crossingEntry ||
        bot.keys[INPUT_FUNC_ACTIVATE] || !Bot_SectorSafe(self->sector) ||
        (self->sector->flags & SITH_SECTOR_NOGRAVITY) ||
        Bot_SbxSectorHasActiveThrust(self->sector) ||
        (self->physicsParams.flags & SITH_PF_CROUCHING) ||
        Bot_ActuallyOnWaterSurface(self) ||
        (self->actorParams.flags & SITH_AF_IMMOBILE) ||
        ((self->attach_flags & SITH_ATTACH_SURFACE) && self->attachedSurface &&
         (self->attachedSurface->flags & (SITH_SURFACE_WATER | SITH_SURFACE_VERYDEEPWATER))) ||
        sithInventory_IsInventoryActivated(self, SITHBIN_F_GRIP)) {
        Bot_SbxSpeedNo(self, 1);
        return;
    }
    flex_t forward = bot.axes[INPUT_FUNC_FORWARD], slide = bot.axes[INPUT_FUNC_SLIDE];
    if (forward * forward + slide * slide < 0.22f) { Bot_SbxSpeedNo(self, 2); return; }
    int swim = (self->sector->flags & SITH_SECTOR_UNDERWATER) != 0;
    if (swim && (!bot.followingRoute || bot.routeMode != BOT_ROUTE_SWIM)) { Bot_SbxSpeedNo(self, 3); return; }
    if (!swim && (!(self->attach_flags & (SITH_ATTACH_SURFACE | SITH_ATTACH_THINGFACE)) ||
                  bot.keys[INPUT_FUNC_JUMP] || bot.keys[INPUT_FUNC_DUCK])) {
        if (!Bot_SbxRunwaySkimOk(self)) { Bot_SbxSpeedNo(self, 2); return; }
    }

    int allowDropLeg = (bot.followingRoute && (bot.routeMode == BOT_ROUTE_DROP || bot.routeMode == BOT_ROUTE_JUMP) &&
                        self->actorParams.health >= 30.0f);
    if (BT_ON(SPEED_UPKEEP) && !swim) {
        int allowRunJumpSpeed = 0;
        if (bot.followingRoute && bot.routePos < bot.routeCount &&
            bot.routeMode == BOT_ROUTE_RUNJUMP && nav.runPhase == 0) {
            int rFrom = (nav.runFrom > 0 && nav.runTo == bot.route[bot.routePos] + 1) ? (nav.runFrom - 1) :
                        (bot.routePos > 0 ? bot.route[bot.routePos - 1] : -1);
            int rTo = bot.route[bot.routePos];
            if (rFrom >= 0 && rFrom < bot.nNodes && rTo >= 0 && rTo < bot.nNodes) {
                BotRunJump *rp = Bot_RunJumpPlan(self, rFrom, rTo);
                if (rp && rp->sped) allowRunJumpSpeed = 1;
            }
        }
        if ((bot.followingRoute && bot.routePos < bot.routeCount &&
             bot.routeMode != BOT_ROUTE_WALK && bot.routeMode != BOT_ROUTE_JUMP &&
             bot.routeMode != BOT_ROUTE_DROP && bot.routeMode != BOT_ROUTE_GATE &&
             bot.routeMode != BOT_ROUTE_WATER_ENTRY && !allowRunJumpSpeed) ||
            (nav.runPhase > 0 && bot.now - nav.runSeen < 0.6f)) {
            Bot_SbxSpeedNo(self, 3);
            return;
        }
        if (bot.followingRoute && bot.routePos < bot.routeCount &&
            (bot.routeMode == BOT_ROUTE_JUMP || bot.routeMode == BOT_ROUTE_DROP)) {
            int nextN = bot.route[bot.routePos];
            rdVector3 legDir = (nextN >= 0 && nextN < bot.nNodes)
                ? Bot_Sub(bot.nodes[nextN].pos, self->position) : self->orient.lvec;
            if (Bot_SbxCenterlineLethalAhead(self, self->position, self->sector, legDir, 0.42f) ||
                (nextN >= 0 && nextN < bot.nNodes && Bot_NearLethalDrop(self, bot.nodes[nextN].pos, bot.nodes[nextN].sector, 0.30f))) {
                Bot_SbxSpeedNo(self, 5);
                return;
            }
        }
    }

    int nearVoid = !swim && Bot_NearLethalDrop(self, self->position, self->sector, 1.35f);
    flex_t sbxMana = sithInventory_GetInventory(self, SITHBIN_FORCEMANA);
    if (!jkBotSbx_WantSpeedOnEx(sbxMana, self->actorParams.health, bot.targetSlot >= 0, 0, nearVoid)) {
        Bot_SbxSpeedNo(self, 4);
        return;
    }
    flex_t budget = nearVoid ? 100.0f : ((bot.targetSlot >= 0) ? 45.0f : 60.0f);
    if (!Bot_ForceReady(self, SITHBIN_F_SPEED, budget)) { Bot_SbxSpeedNo(self, 4); return; }

    if (forward < 0.0f) forward *= 0.5f;
    slide *= 0.7f;
    rdVector3 direction = {self->orient.lvec.x * forward + self->orient.rvec.x * slide,
                           self->orient.lvec.y * forward + self->orient.rvec.y * slide, 0.0f}, blocked;
    int clear = swim ? Bot_SupplySwimRunway(self) :
        (!Bot_SbxCenterlineLethalAhead(self, self->position, self->sector, direction, 0.42f) &&
         (Bot_RunSafe(self, direction, 0) ||
          Bot_GroundCorridor(self, direction, allowDropLeg, 0.34f, 0, &blocked) ||
          !Bot_SbxUnplannedHazardDrop(self, self->position, self->sector, direction, 0.34f, allowDropLeg, 0.95f)));
    if (clear) {
        bot.nextSpeedProbe = bot.now + 0.40f;
        Bot_RequestForce(self, SITHBIN_F_SPEED, 0.10f, -1);
    } else {
        bot.nextSpeedProbe = bot.now + 0.18f;
        Bot_SbxSpeedNo(self, 5);
    }
}

/* Seam 2 (P2 #11): Accurate fast_pct denominator excluding SITH_AF_IMMOBILE (0x40000),
 * close-melee (< 0.55u), crouching, water, and lift/route waits. */
static void Bot_SbxSampleMoveFast(SithThing *self, SithThing *target)
{
    if (!Bot_SbxActive() || !self || !self->sector) return;
    if ((self->actorParams.flags & SITH_AF_IMMOBILE) ||
        (self->physicsParams.flags & SITH_PF_CROUCHING) ||
        (self->sector->flags & SITH_SECTOR_UNDERWATER) ||
        Bot_ActuallyOnWaterSurface(self) ||
        Bot_NavigationWaiting(self))
        return;
    if (target && Bot_Distance(self->position, target->position) < 0.55f)
        return;
    if (fabsf(bot.axes[INPUT_FUNC_FORWARD]) + fabsf(bot.axes[INPUT_FUNC_SLIDE]) > 0.15f) {
        sbx.teleMoveTicks++;
        if (bot.keys[INPUT_FUNC_FAST]) sbx.teleFastTicks++;
    }
}

/* =========================================================================
 * SEAM 3 — Aerial, Soft-Landing & Ceiling-Aware Under-Bridge Void Recovery
 * ========================================================================= */

static int Bot_SbxShortcutFailed(int fromNode, int toNode)
{
    for (int i = 0; i < 16; i++) {
        if (sbx.failedShortcuts[i].until > bot.now &&
            sbx.failedShortcuts[i].toNode == toNode &&
            (sbx.failedShortcuts[i].fromNode == fromNode || fromNode < 0 || sbx.failedShortcuts[i].fromNode < 0))
            return 1;
    }
    return 0;
}

static void Bot_SbxRecordShortcutFail(int fromNode, int toNode)
{
    if (toNode < 0) return;
    int slot = 0;
    for (int i = 0; i < 16; i++) {
        if (sbx.failedShortcuts[i].fromNode == fromNode && sbx.failedShortcuts[i].toNode == toNode) {
            slot = i;
            break;
        }
        if (sbx.failedShortcuts[i].until < sbx.failedShortcuts[slot].until)
            slot = i;
    }
    sbx.failedShortcuts[slot].fromNode = fromNode;
    sbx.failedShortcuts[slot].toNode = toNode;
    sbx.failedShortcuts[slot].until = bot.now + 25.0f;
}

static int Bot_SbxNearestDryNode(const SithThing *self, rdVector3 *outPos, flex_t *outDist)
{
    if (!self || bot.nNodes < 1) return -1;
    int best = -1;
    flex_t bestD = 1e20f;
    for (int i = 0; i < bot.nNodes; i++) {
        const BotNode *nd = &bot.nodes[i];
        if (!Bot_SectorSafe(nd->sector) || (nd->sector->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_FALLDEATH)) ||
            Bot_SbxSectorHazard(nd->sector)) continue;
        flex_t d = Bot_Distance(self->position, nd->pos);
        if (d < bestD) { bestD = d; best = i; }
    }
    if (best >= 0) {
        if (outPos) *outPos = bot.nodes[best].pos;
        if (outDist) *outDist = bestD;
    }
    return best;
}

static void Bot_SbxTrackSafePos(SithThing *self)
{
    if (!Bot_SbxActive() || !self || !self->sector) return;
    if (sbx.shortcutTargetIdx >= 0 && sbx.shortcutTargetIdx < bot.nNodes) {
        if (Bot_Distance(self->position, bot.nodes[sbx.shortcutTargetIdx].pos) <= 0.48f) {
            sbx.shortcutTargetIdx = -1;
            sbx.shortcutFromIdx = -1;
        } else if (bot.now >= sbx.shortcutStartedAt + 2.40f) {
            Bot_SbxRecordShortcutFail(sbx.shortcutFromIdx, sbx.shortcutTargetIdx);
            sbx.shortcutTargetIdx = -1;
            sbx.shortcutFromIdx = -1;
        }
    }
    int grounded = (self->attach_flags & (SITH_ATTACH_SURFACE | SITH_ATTACH_THINGFACE)) != 0;
    if (grounded) {
        sbx.doneMidairFlip = 0;
        sbx.inLedgeRec = 0;
        if (sbx.navJumpActive && bot.now >= sbx.navJumpLaunchedAt + 0.18f &&
            self->physicsParams.vel.z <= 0.05f) {
            sbx.navJumpActive = 0;
            sbx.navJumpNeedMflip = 0;
        }
        int recentHintWalk = bot.hintWalkActive ||
            (bot.hintWalkAt > 0.0f && bot.now - bot.hintWalkAt <= 0.40f);
        SithSector *posSec = Bot_SectorAt(&self->position, self->sector);
        if (!recentHintWalk &&
            Bot_SectorSafe(self->sector) &&
            !(self->sector->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_FALLDEATH)) &&
            !Bot_SbxSectorHasActiveThrust(self->sector) &&
            (!posSec || !(posSec->flags & SITH_SECTOR_FALLDEATH)) &&
            !Bot_ActuallyOnWaterSurface(self) &&
            !Bot_SbxSectorHazard(self->sector) &&
            !Bot_SbxDropIsTrueHazard(self, self->position, self->sector, NULL, NULL)) {
            /* Never overwrite an interior anchor during a cliff-lip slide (preserves narrow catwalks too!). */
            int curInboard = !Bot_NearLethalDrop(self, self->position, self->sector, 0.45f);
            int prevInboard = sbx.hasLastSafe &&
                !Bot_NearLethalDrop(self, sbx.lastSafePos,
                                    sbx.lastSafeSec ? sbx.lastSafeSec : self->sector, 0.45f);
            if (curInboard || !prevInboard) {
                sbx.lastSafePos = self->position;
                sbx.lastSafeSec = self->sector;
                sbx.hasLastSafe = 1;
            }
        }
    } else if (self->physicsParams.vel.z < 0.0f) {
        sbx.doneMidairFlip = 0;
    }
}

static int Bot_SbxDirSafe(SithThing *self, rdVector3 dir, flex_t probeDist, int allowNarrowWaterGap)
{
    if (!self || !self->sector || Bot_Horizontal(dir) < 0.05f) return 0;
    flex_t dh = Bot_Horizontal(dir);
    rdVector3 unit = {dir.x / dh, dir.y / dh, 0.0f};
    rdVector3 blk;
    if (Bot_SbxCenterlineLethalAhead(self, self->position, self->sector, unit, probeDist)) return 0;

    if (allowNarrowWaterGap) {
        rdVector3 land1 = {self->position.x + unit.x * 0.85f,
                           self->position.y + unit.y * 0.85f,
                           self->position.z + 0.15f};
        rdVector3 land2 = {self->position.x + unit.x * 1.25f,
                           self->position.y + unit.y * 1.25f,
                           self->position.z + 0.15f};
        if (Bot_SbxHasDryFloorAt(self, land1, self->sector) ||
            Bot_SbxHasDryFloorAt(self, land2, self->sector))
            return 1;
        int inWaterNow = (self->sector->flags & SITH_SECTOR_UNDERWATER) != 0 ||
                         Bot_ActuallyOnWaterSurface(self);
        if (inWaterNow) {
            rdVector3 shore;
            if (Bot_SbxNearestDryNode(self, &shore, NULL) >= 0) {
                rdVector3 toShore = Bot_Sub(shore, self->position);
                flex_t sh = Bot_Horizontal(toShore);
                if (sh > 0.10f && (unit.x * toShore.x + unit.y * toShore.y) / sh > 0.50f)
                    return 1;
            }
        }
        return 0;
    }

    if (Bot_SbxUnplannedHazardDrop(self, self->position, self->sector, unit, probeDist, 0, 0.95f))
        return 0;
    rdVector3 land = {self->position.x + unit.x * probeDist,
                      self->position.y + unit.y * probeDist,
                      self->position.z};
    if (!Bot_SbxHasDryFloorAt(self, land, self->sector)) return 0;
    return Bot_SafeDirection(self, unit, 0, probeDist, &blk);
}

/* Downward floor & hazard raycast for physics-exact soft-landing (up to 9.60 JKU!). */
static int Bot_SbxProbeLandingRay(SithThing *self, rdVector3 origin, SithSector *hint,
                                  flex_t *dFloorOut, rdVector3 *normOut,
                                  int *overFallDeathOut, int *overWaterOut)
{
    if (dFloorOut) *dFloorOut = -1.0f;
    if (normOut) *normOut = (rdVector3){0.0f, 0.0f, 1.0f};
    if (overFallDeathOut) *overFallDeathOut = 0;
    if (overWaterOut) *overWaterOut = 0;
    if (!self) return 0;

    SithSector *sec = Bot_SectorAt(&origin, hint ? hint : self->sector);
    if (!sec) return 0;
    if (sec->flags & SITH_SECTOR_UNDERWATER) {
        if (overWaterOut) *overWaterOut = 1;
        return 0;
    }
    int startedInFallDeath = (sec->flags & SITH_SECTOR_FALLDEATH) != 0;

    rdVector3 down = {0.0f, 0.0f, -1.0f};
    flex_t maxDist = 9.60f + BOT_FOOT_HEIGHT;
    int found = 0, overFd = 0, overWat = 0;
    flex_t dFloor = -1.0f;
    rdVector3 fNorm = {0.0f, 0.0f, 1.0f};

    sithCollision_SearchForCollisions(sec, NULL, &origin, &down, maxDist, 0.0f,
                                      RAYCAST_200 | RAYCAST_800 | RAYCAST_2000);
    SithCollision *hit;
    while ((hit = sithCollision_PopStack()) != NULL) {
        if ((hit->type & SITHCOLLISION_ADJOINCROSS) && hit->surface && hit->surface->pAdjoin) {
            SithSector *to = hit->surface->pAdjoin->sector;
            if (!to) continue;
            if (to->flags & SITH_SECTOR_FALLDEATH) { overFd = 1; break; }
            if (to->flags & SITH_SECTOR_UNDERWATER) { overWat = 1; break; }
            continue;
        }
        if (hit->type & SITHCOLLISION_WORLD) {
            SithSurface *s = hit->surface;
            if (s && (s->flags & (SITH_SURFACE_WATER | SITH_SURFACE_VERYDEEPWATER))) {
                overWat = 1;
                break;
            }
            if (startedInFallDeath || (s && s->pSector && (s->pSector->flags & SITH_SECTOR_FALLDEATH))) {
                overFd = 1;
                break;
            }
            dFloor = hit->distance - BOT_FOOT_HEIGHT;
            if (dFloor < 0.0f) dFloor = 0.0f;
            fNorm = hit->hitNorm;
            if (Bot_Len(fNorm) < 0.1f && s) fNorm = s->surfaceInfo.face.normal;
            if (Bot_Len(fNorm) < 0.1f) fNorm = (rdVector3){0.0f, 0.0f, 1.0f};
            found = 1;
            break;
        }
        if ((hit->type & SITHCOLLISION_THING) && hit->pThingCollided) {
            SithThing *t = hit->pThingCollided;
            if (hit->hitNorm.z >= 0.55f &&
                ((t->flags & SITH_TF_STANDABLE) || Bot_StaticFixture(t) || t->moveType == SITH_MT_PATH)) {
                dFloor = hit->distance - BOT_FOOT_HEIGHT;
                if (dFloor < 0.0f) dFloor = 0.0f;
                fNorm = hit->hitNorm;
                if (Bot_Len(fNorm) < 0.1f) fNorm = (rdVector3){0.0f, 0.0f, 1.0f};
                found = 1;
                break;
            }
        }
    }
    sithCollision_DecreaseStackLevel();

    if (!found && startedInFallDeath) overFd = 1;
    if (dFloorOut) *dFloorOut = dFloor;
    if (normOut) *normOut = fNorm;
    if (overFallDeathOut) *overFallDeathOut = overFd;
    if (overWaterOut) *overWaterOut = overWat;
    return found;
}

static int Bot_SbxProbeLandingFloor(SithThing *self, flex_t *dFloorOut, rdVector3 *normOut,
                                    int *overFallDeathOut, int *overWaterOut)
{
    flex_t d0 = -1.0f;
    rdVector3 n0 = {0.0f, 0.0f, 1.0f};
    int fd0 = 0, wat0 = 0;
    int ok0 = Bot_SbxProbeLandingRay(self, self->position, self->sector, &d0, &n0, &fd0, &wat0);

    if (fd0 || wat0) {
        if (dFloorOut) *dFloorOut = d0;
        if (normOut) *normOut = n0;
        if (overFallDeathOut) *overFallDeathOut = fd0;
        if (overWaterOut) *overWaterOut = wat0;
        return 0;
    }

    if (Bot_Horizontal(self->physicsParams.vel) > 0.30f) {
        rdVector3 drift = {self->position.x + self->physicsParams.vel.x * 0.12f,
                           self->position.y + self->physicsParams.vel.y * 0.12f,
                           self->position.z};
        flex_t rad = Bot_Clamp(self->moveSize * 0.65f, 0.02f, 0.07f);
        if (Bot_Clear(self, self->sector, self->position, drift, rad, 1)) {
            flex_t d1 = -1.0f;
            rdVector3 n1 = {0.0f, 0.0f, 1.0f};
            int fd1 = 0, wat1 = 0;
            int ok1 = Bot_SbxProbeLandingRay(self, drift, self->sector, &d1, &n1, &fd1, &wat1);
            if (ok1 && !fd1 && !wat1 && (!ok0 || d1 < d0)) {
                ok0 = 1; d0 = d1; n0 = n1;
            }
        }
    }

    if (dFloorOut) *dFloorOut = d0;
    if (normOut) *normOut = n0;
    if (overFallDeathOut) *overFallDeathOut = fd0;
    if (overWaterOut) *overWaterOut = wat0;
    return ok0;
}

static int Bot_SbxNeedsLandingManaReserve(SithThing *self)
{
    if (!Bot_SbxActive() || !self || !self->sector || !bot.forceEnabled) return 0;
    if ((self->attach_flags & (SITH_ATTACH_SURFACE | SITH_ATTACH_THINGFACE)) ||
        Bot_ActuallyOnWaterSurface(self) ||
        (self->sector->flags & SITH_SECTOR_UNDERWATER))
        return 0;
    int fjRank = (int)Bot_Clamp(sithInventory_GetInventory(self, SITHBIN_F_JUMP), 0, 4);
    if (fjRank < 1) return 0;
    flex_t dFloor = -1.0f;
    rdVector3 fNorm = {0.0f, 0.0f, 1.0f};
    int overFd = 0, overWat = 0;
    if (!Bot_SbxProbeLandingFloor(self, &dFloor, &fNorm, &overFd, &overWat) ||
        overFd || overWat || dFloor < 0.0f)
        return 0;
    flex_t vz = self->physicsParams.vel.z;
    flex_t vzImp = -sqrtf(vz * vz + 8.0f * dFloor);
    flex_t vnImp = -(self->physicsParams.vel.x * fNorm.x +
                     self->physicsParams.vel.y * fNorm.y + vzImp * fNorm.z);
    if (vnImp < -vzImp) vnImp = -vzImp;
    flex_t dmgPred = jkBotSbx_FallDamage(vnImp);
    return (dmgPred >= 15.0f || (dmgPred > 0.5f && dmgPred >= self->actorParams.health - 25.0f)) ? 1 : 0;
}

/* Dedicated unconditional SBX Soft-Landing Force Jump Tap controller (100% preserving v165 guarantees). */
static int Bot_SbxSoftLandingTick(SithThing *self)
{
    if (!Bot_SbxActive() || !self || !self->sector || !self->actorParams.pPlayer) return 0;
    int fjKey = Bot_PowerKey(SITHBIN_F_JUMP);
    if (fjKey < 0) return 0;

    int grounded = (self->attach_flags & (SITH_ATTACH_SURFACE | SITH_ATTACH_THINGFACE)) != 0;
    int onWaterSurf = Bot_ActuallyOnWaterSurface(self);
    int underwater = (self->sector->flags & SITH_SECTOR_UNDERWATER) != 0;

    /* Frame T+1 clean airborne release keeping curPower == SITHBIN_F_JUMP (21). */
    if (sbx.fjTapPhase == 1) {
        if (bot.previous[fjKey]) {
            bot.keys[fjKey] = 0;
            sbx.fjTapPhase = 0;
            sbx.nextMidairFjAt = bot.now + (sbx.inLedgeRec ? 0.03f : 0.05f);
            Bot_SbxSuppressOtherForceHotkeys(fjKey);
            return 1;
        }
        if (bot.keys[fjKey]) {
            Bot_SbxSuppressOtherForceHotkeys(fjKey);
            return 0;
        }
        sbx.fjTapPhase = 0;
    }

    if (grounded || onWaterSurf || underwater) return 0;

    if (bot.forceBin == SITHBIN_F_JUMP && self->physicsParams.vel.z < -0.50f) {
        bot.forceBin = -1;
        bot.forceTarget = -1;
        bot.forceCancel = 0;
        bot.keys[fjKey] = 0;
        sbx.fjTapPhase = 0;
        Bot_SbxSuppressOtherForceHotkeys(fjKey);
        return 1;
    }

    int fjAct = sithInventory_IsInventoryActivated(self, SITHBIN_F_JUMP) != 0;

    if (fjAct && bot.forceBin != SITHBIN_F_JUMP && !bot.previous[fjKey]) {
        bot.keys[fjKey] = 1;
        sbx.fjTapPhase = 1;
        Bot_SbxSuppressOtherForceHotkeys(fjKey);
        return 1;
    }

    if (!bot.forceEnabled || fjAct || bot.previous[fjKey] || bot.now < sbx.nextMidairFjAt)
        return 0;
    if (self->physicsParams.vel.z >= -2.35f) return 0;

    int fjRank = (int)Bot_Clamp(sithInventory_GetInventory(self, SITHBIN_F_JUMP), 0, 4);
    flex_t mana = sithInventory_GetInventory(self, SITHBIN_FORCEMANA);
    if (fjRank < 1 || mana < 20.0f) return 0;

    flex_t dFloor = -1.0f;
    rdVector3 fNorm = {0.0f, 0.0f, 1.0f};
    int overFallDeath = 0, overWater = 0;
    int hasFloor = Bot_SbxProbeLandingFloor(self, &dFloor, &fNorm, &overFallDeath, &overWater);
    if (!hasFloor) return 0;

    rdVector3 cNorm = {0.0f, 0.0f, -1.0f};
    flex_t ceilH = Bot_SbxMeasureCeiling(self, self->physicsParams.vel, &cNorm);

    int tapMode = jkBotSbx_PlanSoftLandingTap(
        self->physicsParams.vel.x, self->physicsParams.vel.y, self->physicsParams.vel.z,
        fNorm.x, fNorm.y, fNorm.z,
        dFloor, ceilH, mana, self->actorParams.health, fjRank, bot.frameDt,
        overFallDeath, overWater);
    if (tapMode == JKBSBX_SOFT_TAP_NONE) return 0;

    if (bot.forceBin >= 0 && bot.forceBin != SITHBIN_F_SPEED) {
        bot.forceBin = -1;
        bot.forceTarget = -1;
        bot.forceCancel = 0;
    }
    bot.keys[fjKey] = 1;
    sbx.fjTapPhase = 1;
    Bot_SbxSuppressOtherForceHotkeys(fjKey);
    sbx.teleSoftTaps++;
    sbx.teleMidairHalts++;
    return 1;
}

static int Bot_SbxIsOverVoid(const SithThing *self, rdVector3 pos, SithSector *hint)
{
    if (!self) return 0;
    SithSector *sec = Bot_SectorAt(&pos, hint ? hint : self->sector);
    if (!sec) return 0;
    return Bot_SbxDropIsTrueHazard(self, pos, sec, NULL, NULL);
}

static int Bot_SbxBestRecoveryTarget(const SithThing *self, rdVector3 *outPos)
{
    if (!self || !outPos) return 0;
    int found = 0;
    flex_t bestScore = 1e20f;
    rdVector3 bestPos = {0, 0, 0};
    SithSector *bestSec = NULL;

    if (sbx.hasLastSafe && (!sbx.lastSafeSec || !(sbx.lastSafeSec->flags & SITH_SECTOR_FALLDEATH))) {
        rdVector3 d = Bot_Sub(sbx.lastSafePos, self->position);
        flex_t hd = Bot_Horizontal(d);
        if (hd <= 9.0f) {
            flex_t zPen = d.z > 0.0f ? d.z * 1.85f
                        : (d.z < -1.80f ? (-d.z - 1.80f) * 3.50f : -d.z * 0.15f);
            SithSector *lSec = sbx.lastSafeSec ? sbx.lastSafeSec : self->sector;
            flex_t lipPen = Bot_NearLethalDrop((SithThing *)self, sbx.lastSafePos, lSec, 0.40f) ? 0.75f : 0.0f;
            bestScore = hd + zPen + lipPen - 0.35f;
            bestPos = sbx.lastSafePos;
            bestSec = lSec;
            found = 1;
        }
    }
    for (int i = 0; i < bot.nNodes; i++) {
        const BotNode *nd = &bot.nodes[i];
        if (!Bot_SectorSafe(nd->sector) ||
            (nd->sector->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_FALLDEATH)) ||
            Bot_SbxSectorHasActiveThrust(nd->sector) ||
            Bot_SbxSectorHazard(nd->sector))
            continue;
        rdVector3 d = Bot_Sub(nd->pos, self->position);
        flex_t hd = Bot_Horizontal(d);
        if (hd > 9.0f) continue;
        flex_t zPen = d.z > 0.0f ? d.z * 1.85f
                    : (d.z < -1.80f ? (-d.z - 1.80f) * 3.50f : -d.z * 0.15f);
        flex_t lipPen = Bot_NearLethalDrop((SithThing *)self, nd->pos, nd->sector, 0.40f) ? 0.75f : 0.0f;
        flex_t score = hd + zPen + lipPen;
        if (score >= bestScore) continue;
        if (!Bot_SbxHasDryFloorAt(self, nd->pos, nd->sector)) continue;
        bestScore = score;
        bestPos = nd->pos;
        bestSec = nd->sector;
        found = 1;
    }
    /* If winning recovery target still sits on the cliff lip (<=0.40u), nudge +0.45u inboard! */
    if (found) {
        SithSector *refSec = bestSec ? bestSec : self->sector;
        if (Bot_NearLethalDrop((SithThing *)self, bestPos, refSec, 0.40f)) {
            rdVector3 inDir = Bot_Sub(bestPos, self->position);
            flex_t ih = Bot_Horizontal(inDir);
            if (ih > 0.05f) {
                rdVector3 nudged = {bestPos.x + (inDir.x / ih) * 0.45f,
                                    bestPos.y + (inDir.y / ih) * 0.45f,
                                    bestPos.z};
                SithSector *nSec = Bot_SectorAt(&nudged, refSec);
                if (nSec &&
                    Bot_Clear((SithThing *)self, refSec, bestPos, nudged, self->moveSize * 0.65f, 0) &&
                    Bot_SbxHasDryFloorAt(self, nudged, nSec) &&
                    !Bot_SbxDropIsTrueHazard(self, nudged, nSec, NULL, NULL)) {
                    bestPos = nudged;
                }
            }
        }
        *outPos = bestPos;
    }
    return found;
}

/* Seam 3 (P0 #5): Ceiling-aware lateral swing + Tap-FJ -> mflip (~3.1u) Void Recovery
 * + nav Force Jump mflip chaining (1.60-2.95u climbs). */
static int Bot_SbxLedgeRecovery(SithThing *self)
{
    if (!Bot_SbxActive() || !self || !self->sector || !self->actorParams.pPlayer) return 0;
    int recentHintWalk = bot.hintWalkActive ||
        (bot.hintWalkAt > 0.0f && bot.now - bot.hintWalkAt <= 0.40f);
    if (recentHintWalk && self->position.z > -0.15f && self->physicsParams.vel.z > -0.90f)
        return 0;
    int grounded = (self->attach_flags & (SITH_ATTACH_SURFACE | SITH_ATTACH_THINGFACE)) != 0;
    int onWaterSurf = Bot_ActuallyOnWaterSurface(self);
    int underwater = (self->sector->flags & SITH_SECTOR_UNDERWATER) != 0;
    if (grounded || onWaterSurf || underwater) return 0;

    /* Never yank off-axis while supported directly above a SITH_TF_STANDABLE bridge stone (jhs sec 5). */
    {
        rdVector3 sp = {self->position.x, self->position.y, self->position.z + 0.04f}, stFlr;
        SithSector *stSec = NULL;
        int stFix = -1;
        if (Bot_StandingFloor(sp, self->sector, BOT_FOOT_HEIGHT + 0.35f, &stFlr, &stSec, 1, &stFix, 0) &&
            stFix >= 0) {
            return 0;
        }
    }

    int navLeap = sbx.navJumpActive && bot.now < sbx.navJumpUntil &&
        self->position.z >= Bot_Min(sbx.navJumpStartZ, sbx.navJumpTarget.z) - 0.85f;

    int overVoidNow = Bot_SbxIsOverVoid(self, self->position, self->sector);
    int overVoid = overVoidNow;
    if (!overVoid) {
        flex_t vh = Bot_Horizontal(self->physicsParams.vel);
        if (vh > 0.75f && (self->physicsParams.vel.z <= 0.45f || vh > 1.20f)) {
            static const flex_t horizons[2] = { 0.20f, 0.42f };
            flex_t rad = Bot_Clamp(self->moveSize * 0.65f, 0.02f, 0.07f);
            for (int hi = 0; hi < 2; hi++) {
                rdVector3 future = {self->position.x + self->physicsParams.vel.x * horizons[hi],
                                    self->position.y + self->physicsParams.vel.y * horizons[hi],
                                    self->position.z};
                if (Bot_Clear(self, self->sector, self->position, future, rad, 1) &&
                    Bot_SbxIsOverVoid(self, future, self->sector)) {
                    overVoid = 1;
                    break;
                }
            }
        }
    }

    rdVector3 recoverPos = {0, 0, 0};
    int haveRecoverPos = 0;
    /* Airborne lip latch: once inLedgeRec is active, stay in recovery until clearly inboard above deck! */
    if (!navLeap && !overVoid && sbx.inLedgeRec) {
        if (Bot_SbxBestRecoveryTarget(self, &recoverPos)) {
            haveRecoverPos = 1;
            int safelyInboard = Bot_SbxHasDryFloorAt(self, self->position, self->sector) &&
                !Bot_NearLethalDrop(self, self->position, self->sector, 0.25f) &&
                self->position.z >= recoverPos.z - 0.10f;
            if (!safelyInboard) overVoid = 1;
        }
    }

    int modeNavChain = 0;
    if (navLeap) {
        rdVector3 dn = Bot_Sub(sbx.navJumpTarget, self->position);
        if (Bot_Horizontal(dn) <= 0.25f && fabsf(dn.z) <= 0.35f) {
            sbx.navJumpActive = 0;
            sbx.navJumpNeedMflip = 0;
            return 0;
        }
        recoverPos = sbx.navJumpTarget;
        modeNavChain = 1;
    } else if (overVoid) {
        if (!haveRecoverPos && !Bot_SbxBestRecoveryTarget(self, &recoverPos)) return 0;
        if (!overVoidNow && !sbx.inLedgeRec &&
            Bot_Horizontal(Bot_Sub(recoverPos, self->position)) < 0.22f)
            return 0;
    } else {
        return 0;
    }

    if (bot.forceBin >= 0 && bot.forceBin != SITHBIN_F_SPEED) {
        bot.forceBin = -1;
        bot.forceTarget = -1;
    }
    if (self->physicsParams.vel.z < 0.0f) sbx.doneMidairFlip = 0;

    if (!modeNavChain && !sbx.inLedgeRec) {
        sbx.inLedgeRec = 1;
        sbx.teleLedgeRec++;
        fprintf(stderr, "BOT_SBX_LEDGE_REC name=%s pos=%.2f,%.2f,%.2f vz=%.2f target=%.2f,%.2f,%.2f mana=%.0f\n",
                bot.name, (double)self->position.x, (double)self->position.y, (double)self->position.z,
                (double)self->physicsParams.vel.z,
                (double)recoverPos.x, (double)recoverPos.y, (double)recoverPos.z,
                (double)sithInventory_GetInventory(self, SITHBIN_FORCEMANA));
        fflush(stderr);
    }

    flex_t mana = sithInventory_GetInventory(self, SITHBIN_FORCEMANA);
    int inUpThrust = Bot_SbxInUpwardThrust(self);
    int fjRank = (int)Bot_Clamp(sithInventory_GetInventory(self, SITHBIN_F_JUMP), 0, 4);
    int fjAct = sithInventory_IsInventoryActivated(self, SITHBIN_F_JUMP) != 0;
    int fjKey = Bot_PowerKey(SITHBIN_F_JUMP);

    /* Probe overhead ceiling BEFORE firing SITHBIN_F_JUMP to detect bridge undersides
     * (m_boss15 15c4x47/15c4x50/landpad) and sloped arches! */
    rdVector3 upNorm = {0.0f, 0.0f, -1.0f};
    flex_t directCeilH = Bot_ProbeCeilingUp(self, self->position, self->sector, 2.20f, &upNorm);
    rdVector3 cNorm = upNorm;
    flex_t ceilH = directCeilH;
    if (directCeilH >= 2.15f) {
        ceilH = Bot_SbxMeasureCeiling(self, self->physicsParams.vel, &cNorm);
    }

    flex_t horizToSafe = Bot_Horizontal(Bot_Sub(recoverPos, self->position));
    flex_t dzToSafeNow = recoverPos.z - self->position.z;
    int overheadBlocked = (dzToSafeNow > 0.15f && ceilH < dzToSafeNow + 0.25f && ceilH < 2.15f);

    int voidAct = JKBSBX_VOIDREC_NONE;
    if (!modeNavChain) {
        voidAct = jkBotSbx_PlanVoidRecoveryEx(bot.forceEnabled && !sbx.inFormalDuel,
                                              fjRank, mana, fjAct, inUpThrust,
                                              self->physicsParams.vel.x, self->physicsParams.vel.y,
                                              self->physicsParams.vel.z,
                                              self->position.z, recoverPos.z,
                                              ceilH, cNorm.x, cNorm.y, cNorm.z,
                                              sbx.doneMidairFlip, horizToSafe);
    }

    /* 1. Yaw snap + air-control steering (preserve lateral sky-steer on under-bridge hover-halt ticks!). */
    rdVector3 steerTarget = recoverPos;
    if (!modeNavChain && (voidAct == JKBSBX_VOIDREC_SWING_LATERAL || overheadBlocked)) {
        rdVector3 toRec = Bot_Sub(recoverPos, self->position);
        flex_t rh = Bot_Horizontal(toRec);
        rdVector3 fwdU = rh > 0.05f ? (rdVector3){toRec.x / rh, toRec.y / rh, 0.0f}
                                    : (rdVector3){self->orient.lvec.x, self->orient.lvec.y, 0.0f};
        rdVector3 perpU = {-fwdU.y, fwdU.x, 0.0f};
        rdVector3 candDirs[6] = {
            perpU,
            {-perpU.x, -perpU.y, 0.0f},
            {-fwdU.x, -fwdU.y, 0.0f},
            {perpU.x * 0.7071f - fwdU.x * 0.7071f, perpU.y * 0.7071f - fwdU.y * 0.7071f, 0.0f},
            {-perpU.x * 0.7071f - fwdU.x * 0.7071f, -perpU.y * 0.7071f - fwdU.y * 0.7071f, 0.0f},
            {perpU.x * 0.7071f + fwdU.x * 0.7071f, perpU.y * 0.7071f + fwdU.y * 0.7071f, 0.0f}
        };
        flex_t dzNeed = Bot_Max(0.25f, recoverPos.z - self->position.z + 0.25f);
        flex_t bestOpen = directCeilH;
        rdVector3 bestDir = {-fwdU.x, -fwdU.y, 0.0f};
        int foundSky = 0;
        flex_t rad = Bot_Clamp(self->moveSize * 0.65f, 0.02f, 0.07f);
        for (int ci = 0; ci < 6; ci++) {
            static const flex_t probeD[2] = {0.60f, 1.05f};
            for (int di = 0; di < 2; di++) {
                rdVector3 pt = {self->position.x + candDirs[ci].x * probeD[di],
                                self->position.y + candDirs[ci].y * probeD[di],
                                self->position.z};
                if (!Bot_Clear(self, self->sector, self->position, pt, rad, 1)) break;
                SithSector *pSec = Bot_SectorAt(&pt, self->sector);
                if (!pSec) break;
                flex_t openH = Bot_ProbeCeilingUp(self, pt, pSec, 2.20f, NULL);
                if (openH > bestOpen + 0.08f) {
                    bestOpen = openH;
                    bestDir = candDirs[ci];
                    if (openH >= dzNeed) foundSky = 1;
                }
                if (foundSky) break;
            }
            if (foundSky) break;
        }
        steerTarget = (rdVector3){self->position.x + bestDir.x * 1.50f,
                                  self->position.y + bestDir.y * 1.50f,
                                  self->position.z};
    }

    bot.kiteAirUntil = Bot_Max(bot.kiteAirUntil, bot.now + 0.35f);
    Bot_Aim(self, steerTarget, 0);
    bot.axes[INPUT_FUNC_FORWARD] = 1.0f;
    bot.axes[INPUT_FUNC_SLIDE] = 0.0f;
    bot.keys[INPUT_FUNC_FAST] = 1;
    bot.keys[INPUT_FUNC_DUCK] = 0;
    bot.keys[INPUT_FUNC_JUMP] = 0;

    /* 2. Midair Force Jump: ceiling-safe mflip (modeNavChain & void) + void-only mhalt.
     *    Strict 2-frame airborne ACTIVATE0 press/release + curPower == 21 hotkey lock! */
    int tappedFJ = 0;
    if (bot.forceEnabled && !sbx.inFormalDuel && sbx.fjTapPhase == 0 &&
        bot.now >= sbx.nextMidairAt && bot.now >= sbx.nextMidairFjAt) {
        int midAct = JKBSBX_MIDAIR_NONE;
        if (modeNavChain) {
            flex_t dzRem = recoverPos.z - self->position.z;
            flex_t minMana = sbx.navJumpNeedMflip ? 20.0f : 40.0f;
            flex_t maxVzFlip = sbx.navJumpNeedMflip ? 2.75f : 1.85f;
            if (self->physicsParams.vel.z > 0.05f && self->physicsParams.vel.z <= maxVzFlip &&
                !sbx.doneMidairFlip && !inUpThrust && dzRem > 0.10f &&
                mana >= minMana && !fjAct && fjRank >= 1) {
                flex_t vzNew = self->physicsParams.vel.z + 0.50f * (flex_t)fjRank;
                if (jkBotSbx_CeilingSafeForImpulse(self->physicsParams.vel.x, self->physicsParams.vel.y,
                                                   vzNew, ceilH, cNorm.x, cNorm.y, cNorm.z, 0.0f)) {
                    midAct = JKBSBX_MIDAIR_FORCE_FLIP_FWD;
                } else {
                    sbx.teleCeilBlocked++;
                }
            }
        } else {
            if (voidAct == JKBSBX_VOIDREC_MHALTTAP)
                midAct = JKBSBX_MIDAIR_FORCE_HALT;
            else if (voidAct == JKBSBX_VOIDREC_MFLIP)
                midAct = JKBSBX_MIDAIR_FORCE_FLIP_FWD;
        }
        if (midAct != JKBSBX_MIDAIR_NONE && fjKey >= 0 && !bot.previous[fjKey]) {
            bot.keys[fjKey] = 1;
            sbx.fjTapPhase = 1;
            Bot_SbxSuppressOtherForceHotkeys(fjKey);
            sbx.nextMidairAt = bot.now + (modeNavChain ? 0.22f : 0.10f);
            tappedFJ = 1;
            if (midAct == JKBSBX_MIDAIR_FORCE_FLIP_FWD) {
                bot.axes[INPUT_FUNC_FORWARD] = 1.0f;
                bot.axes[INPUT_FUNC_SLIDE] = 0.0f;
                sbx.doneMidairFlip = 1;
                sbx.navJumpNeedMflip = 0;
                sbx.saberDisarmedByFlip = 1;
                sbx.teleMidairFlips++;
            } else if (midAct == JKBSBX_MIDAIR_FORCE_HALT) {
                sbx.teleMidairHalts++;
            }
        }
    }

    /* 2b. Shut off active mana-draining toggles during void recovery (never on an ACTIVATE0 frame!). */
    int toggledDrainOff = 0;
    if (!modeNavChain && !tappedFJ && sbx.fjTapPhase == 0 &&
        bot.forceEnabled && !sbx.inFormalDuel && bot.now >= sbx.nextToggleOffAt) {
        int gripped = bot.now < bot.grippedUntil;
        static const int voidToggleBins[5] = {
            SITHBIN_F_DEADLYSIGHT, SITHBIN_F_SPEED, SITHBIN_F_PERSUASION,
            SITHBIN_F_SEEING, SITHBIN_F_ABSORB
        };
        for (int ti = 0; ti < 5; ti++) {
            int tb = voidToggleBins[ti];
            if (!sithInventory_IsInventoryActivated(self, tb)) continue;
            if (!jkBotSbx_ShouldToggleOffInVoidRecovery(tb, mana, gripped)) continue;
            int tk = Bot_PowerKey(tb);
            if (tk >= 0 && !bot.previous[tk]) {
                bot.keys[tk] = 1;
                sbx.nextToggleOffAt = bot.now + 0.12f;
                sbx.teleTogglesOff++;
                toggledDrainOff = 1;
                break;
            }
        }
    }

    /* 3. Emergency Force Speed ON (only at >= 140 mana and never on an ACTIVATE0 / toggle-off tick!). */
    if (!toggledDrainOff && !tappedFJ && sbx.fjTapPhase == 0 && bot.forceEnabled && !sbx.inFormalDuel &&
        jkBotSbx_WantSpeedOnEx(mana, self->actorParams.health, 1, 1, 1) &&
        !sithInventory_IsInventoryActivated(self, SITHBIN_F_SPEED) &&
        sithInventory_GetInventory(self, SITHBIN_F_SPEED) >= 1.0f &&
        bot.now >= sbx.nextSpeedOnAt) {
        int spKey = Bot_PowerKey(SITHBIN_F_SPEED);
        if (spKey >= 0 && !bot.previous[spKey]) {
            bot.keys[spKey] = 1;
            sbx.nextSpeedOnAt = bot.now + 0.50f;
            sbx.teleSpeedOn++;
        }
    }

    /* 4. 0-Mana Midair Roll toward steerTarget (true void emergency recovery ONLY). */
    if (!modeNavChain && !tappedFJ && sbx.fjTapPhase == 0 && !sbx.inFormalDuel && bot.now >= sbx.nextEvadeAt) {
        int evKey = Bot_PowerKey(JKBSBX_BIN_EVASION);
        int waitReady = self->actorParams.pPlayer->aItems[JKBSBX_BIN_EVASION].binWait <= sithTime_g_secGameTime;
        rdVector3 toLedge = Bot_Sub(steerTarget, self->position);
        flex_t lh = Bot_Horizontal(toLedge);
        if (evKey >= 0 && !bot.previous[evKey] && waitReady && lh > 0.18f) {
            flex_t ux = toLedge.x / lh, uy = toLedge.y / lh;
            flex_t dotL = ux * self->orient.lvec.x + uy * self->orient.lvec.y;
            flex_t dotR = ux * self->orient.rvec.x + uy * self->orient.rvec.y;
            flex_t velR = self->physicsParams.vel.x * self->orient.rvec.x +
                          self->physicsParams.vel.y * self->orient.rvec.y;
            flex_t rFwd = 0.0f, rSlide = 1.0f;
            jkBotSbx_PlanLedgeRecoveryRoll(dotL, dotR, velR, &rFwd, &rSlide);
            bot.axes[INPUT_FUNC_FORWARD] = rFwd;
            bot.axes[INPUT_FUNC_SLIDE] = rSlide;
            bot.keys[evKey] = 1;
            sbx.nextEvadeAt = bot.now + 0.52f;
            sbx.teleRolls++;
        }
    }

    return 1;
}

/* Proactive SBX Ground Force Jump for Verified Dijkstra Shortcuts (up to 2.95u w/ mflip!)
 * & Elevated Combat Targets. */
static int Bot_SbxTryGroundForceJump(SithThing *self, SithThing *target)
{
    if (!Bot_SbxActive() || sbx.inFormalDuel || !bot.forceEnabled || !self || !self->sector) return 0;
    if (sbx.fjTapPhase != 0 || bot.hintWalkActive) return 0;
    if (Bot_SbxInUpwardThrust(self)) return 0;
    if (bot.now < sbx.nextGroundJumpAt || bot.now < bot.nextJump || bot.now < bot.nextForce) return 0;
    if (bot.forceBin >= 0 || bot.keys[INPUT_FUNC_FIRE1] || bot.keys[INPUT_FUNC_FIRE2]) return 0;
    if (sithInventory_IsInventoryActivated(self, JKBSBX_F_SABERTHROW) ||
        bot.now < sbx.saberThrowUntil || sithInventory_IsInventoryActivated(self, SITHBIN_F_JUMP))
        return 0;

    int grounded = (self->attach_flags & (SITH_ATTACH_SURFACE | SITH_ATTACH_THINGFACE)) != 0;
    int underwater = (self->sector->flags & SITH_SECTOR_UNDERWATER) != 0 || Bot_ActuallyOnWaterSurface(self);
    int crouching = (self->physicsParams.flags & SITH_PF_CROUCHING) != 0 || bot.keys[INPUT_FUNC_DUCK];
    if (!grounded || underwater || crouching) return 0;

    int fjRank = (int)Bot_Clamp(sithInventory_GetInventory(self, SITHBIN_F_JUMP), 0, 4);
    if (fjRank < 1) return 0;
    flex_t mana = sithInventory_GetInventory(self, SITHBIN_FORCEMANA);
    flex_t minMana = (self->actorParams.health < 65.0f) ? 45.0f : 40.0f;
    if (mana < minMana) return 0;

    rdVector3 ceilNorm = {0.0f, 0.0f, -1.0f};
    flex_t ceilH = Bot_SbxMeasureCeiling(self, self->physicsParams.vel, &ceilNorm);
    if (ceilH < 1.05f) return 0;
    flex_t safeHold = Bot_SafeMaxForceJumpHold(self, ceilH, ceilNorm, 0);
    BotNavPhysicsProfile prof = Bot_SbxNavPhysicsProfile();

    /* A. Verified Dijkstra-Path Shortcut Scanner (supports up to prof.maxJumpRise = 2.95u!). */
    if (bot.followingRoute && bot.routePos < bot.routeCount && bot.nNodes > 0) {
        int curNode = (bot.routePos > 0 && bot.route[bot.routePos - 1] >= 0 &&
                       bot.route[bot.routePos - 1] < bot.nNodes)
                    ? bot.route[bot.routePos - 1] : -1;
        int bestNode = -1;
        flex_t bestSavings = 2.2f;
        flex_t bestHold = 0.0f, bestDur = 0.0f;
        int bestNeedMflip = 0;

        BotNode hereNode;
        memset(&hereNode, 0, sizeof(hereNode));
        hereNode.pos = self->position;
        hereNode.sector = self->sector;

        flex_t cumPathDist = 0.0f;
        rdVector3 prevPos = self->position;
        int endIdx = bot.routePos + 8;
        if (endIdx >= bot.routeCount) endIdx = bot.routeCount - 1;
        for (int ri = bot.routePos; ri <= endIdx; ri++) {
            int ni = bot.route[ri];
            if (ni < 0 || ni >= bot.nNodes) break;
            BotNode *nd = &bot.nodes[ni];
            cumPathDist += Bot_Distance(prevPos, nd->pos);
            prevPos = nd->pos;
            if (ri == bot.routePos) continue;
            if (!Bot_SectorSafe(nd->sector) ||
                (nd->sector->flags & (SITH_SECTOR_UNDERWATER | SITH_SECTOR_FALLDEATH)) ||
                Bot_SbxSectorHasActiveThrust(nd->sector) ||
                Bot_SbxSectorHazard(nd->sector) || nav.liftForNode[ni])
                continue;
            if (Bot_SbxShortcutFailed(curNode, ni)) continue;
            rdVector3 d = Bot_Sub(nd->pos, self->position);
            flex_t hd = Bot_Horizontal(d);
            if (d.z < 0.35f || d.z > prof.maxJumpRise || hd < 0.20f || hd > 1.40f) continue;
            if (d.z > 1.60f && mana < 60.0f) continue; /* Need 20 FJ + 20 mflip + 20 reserve */
            flex_t arcDist = Bot_Len(d);
            flex_t savings = cumPathDist - arcDist;
            if (savings <= bestSavings) continue;
            if (Bot_CeilingHeightAt(self, nd->pos, nd->sector, 0.36f) < 0.32f) continue;
            if (Bot_SbxDropIsTrueHazard(self, nd->pos, nd->sector, NULL, NULL)) continue;
            {
                static const flex_t padOff[4][2] = {{0.18f, 0.0f}, {-0.18f, 0.0f}, {0.0f, 0.18f}, {0.0f, -0.18f}};
                int padBad = 0;
                for (int pi = 0; pi < 4; pi++) {
                    rdVector3 pp = {nd->pos.x + padOff[pi][0], nd->pos.y + padOff[pi][1], nd->pos.z + 0.03f};
                    if (Bot_Clear(self, nd->sector, nd->pos, pp, self->moveSize * 0.55f, 0) &&
                        Bot_SbxDropIsTrueHazard(self, pp, nd->sector, NULL, NULL)) {
                        padBad = 1;
                        break;
                    }
                }
                if (padBad) continue;
            }
            flex_t dur = 0.0f, solveHold = 0.0f;
            if (!Bot_ForceJumpProfile(&hereNode, nd, fjRank, &dur, &solveHold)) continue;
            flex_t vzLaunch = (solveHold < 0.15f) ? (2.5f + 0.35f * (flex_t)fjRank) : (2.5f + solveHold);
            if (!jkBotSbx_CeilingSafeForImpulse(self->physicsParams.vel.x, self->physicsParams.vel.y,
                                                vzLaunch, ceilH, ceilNorm.x, ceilNorm.y, ceilNorm.z, 0.0f)) {
                sbx.teleCeilBlocked++;
                continue;
            }
            bestSavings = savings;
            bestNode = ni;
            bestHold = solveHold;
            bestDur = dur;
            bestNeedMflip = (d.z > 1.45f) ? 1 : 0;
        }

        if (bestNode >= 0) {
            rdVector3 landPos = bot.nodes[bestNode].pos;
            if (Bot_RequestForce(self, SITHBIN_F_JUMP, bestHold, -1)) {
                Bot_Aim(self, landPos, 0);
                bot.axes[INPUT_FUNC_FORWARD] = 0.0f;
                bot.axes[INPUT_FUNC_SLIDE] = 0.0f;
                bot.keys[INPUT_FUNC_JUMP] = 0;
                sbx.shortcutFromIdx = curNode;
                sbx.shortcutTargetIdx = bestNode;
                sbx.shortcutStartedAt = bot.now;
                sbx.navJumpActive = 1;
                sbx.navJumpNeedMflip = bestNeedMflip;
                sbx.navJumpTarget = landPos;
                sbx.navJumpStartZ = self->position.z;
                sbx.navJumpLaunchedAt = bot.now + bestHold;
                sbx.navJumpGraceUntil = bot.now + bestHold + 0.18f;
                sbx.navJumpUntil = bot.now + bestHold + Bot_Min(1.65f, Bot_Max(0.80f, bestDur + 0.35f));
                sbx.nextGroundJumpAt = bot.now + 1.50f;
                bot.nextJump = bot.now + 0.95f;
                sbx.teleForceJumps++;
                sbx.teleNavForceJumps++;
                return 1;
            }
        }
    }

    /* B. Genuine High-Ground Combat Target Climb via pure jkBotSbx_PlanGroundForceJumpEx. */
    int hasT = target && Bot_EnemyAllowed(self, Bot_PlayerSlot(target)) && sithCollision_HasLOS(self, target, 0);
    flex_t tDist = hasT ? Bot_Distance(self->position, target->position) : 99.0f;
    flex_t tDz = hasT ? (target->position.z - self->position.z) : 0.0f;
    int routeElev = 0;
    flex_t routeD = 99.0f;
    rdVector3 jumpAim = hasT ? target->position : self->position;
    if (bot.followingRoute && bot.routePos < bot.routeCount &&
        bot.route[bot.routePos] >= 0 && bot.route[bot.routePos] < bot.nNodes) {
        const BotNode *wn = &bot.nodes[bot.route[bot.routePos]];
        routeD = Bot_Horizontal(Bot_Sub(wn->pos, self->position));
        if (wn->pos.z > self->position.z + 0.45f &&
            bot.routeMode != BOT_ROUTE_WALK && bot.routeMode != BOT_ROUTE_LIFT &&
            bot.routeMode != BOT_ROUTE_SWIM && bot.routeMode != BOT_ROUTE_WATER_EXIT) {
            routeElev = 1;
            if (!hasT || tDz < 0.65f) jumpAim = wn->pos;
        }
    }
    int incomingThreat = (bot.dodgeBy > bot.now && bot.dodgeBy - bot.now < 0.70f);
    int safeLand = 0;
    if (hasT && tDz >= 0.65f) {
        rdVector3 d = Bot_Sub(target->position, self->position);
        flex_t dh = Bot_Horizontal(d);
        if (dh > 0.10f) {
            flex_t ux = d.x / dh, uy = d.y / dh;
            rdVector3 probe1 = {self->position.x + ux * Bot_Min(dh, 1.40f),
                                self->position.y + uy * Bot_Min(dh, 1.40f),
                                Bot_Max(self->position.z, target->position.z) + 0.10f};
            rdVector3 probe2 = {target->position.x, target->position.y, target->position.z + 0.10f};
            rdVector3 highFrom = {self->position.x, self->position.y,
                                  self->position.z + Bot_Min(ceilH - 0.15f, 0.90f)};
            SithSector *highSec = Bot_SectorAt(&highFrom, self->sector);
            int arcClear = highSec &&
                Bot_Clear(self, highSec, highFrom, probe2, self->moveSize * 0.65f, 1);
            safeLand = arcClear &&
                       (Bot_SbxHasDryFloorAt(self, probe1, self->sector) ||
                        Bot_SbxHasDryFloorAt(self, probe2, target->sector)) &&
                       !Bot_SbxDropIsTrueHazard(self, probe2, target->sector, NULL, NULL);
        }
    }

    flex_t hold = 0.0f;
    int fjReason = jkBotSbx_PlanGroundForceJumpEx(
        grounded, underwater, crouching, 0, bot.forceEnabled, fjRank, mana, self->actorParams.health,
        hasT, tDist, tDz, routeElev, bot.routeMode, routeD, incomingThreat, ceilH,
        self->physicsParams.vel.x, self->physicsParams.vel.y, ceilNorm.x, ceilNorm.y, ceilNorm.z,
        safeHold, safeLand, &hold);
    if (fjReason > 0) {
        rdVector3 jDir = Bot_Sub(jumpAim, self->position);
        jDir.z = 0.0f;
        flex_t jh = Bot_Horizontal(jDir);
        flex_t ux = 0.0f, uy = 0.0f;
        if (jh > 0.05f) {
            ux = jDir.x / jh; uy = jDir.y / jh;
        } else {
            rdVector3 lv = {self->orient.lvec.x, self->orient.lvec.y, 0.0f};
            flex_t lh = Bot_Horizontal(lv);
            if (lh > 0.05f) { ux = lv.x / lh; uy = lv.y / lh; }
        }
        if (ux != 0.0f || uy != 0.0f) {
            static const flex_t sDists[3] = {0.60f, 1.20f, 1.80f};
            flex_t maxRise = ceilH > 0.30f ? (ceilH - 0.15f) : 0.15f;
            flex_t sampleZ = self->position.z + Bot_Clamp(Bot_Max(0.15f, jumpAim.z - self->position.z + 0.10f), 0.15f, maxRise);
            rdVector3 prevPt = {self->position.x, self->position.y, sampleZ};
            SithSector *prevSec = Bot_SectorAt(&prevPt, self->sector);
            if (!prevSec) { prevPt = (rdVector3){self->position.x, self->position.y, self->position.z + 0.12f}; prevSec = self->sector; }
            for (int si = 0; si < 3; si++) {
                rdVector3 pt = {self->position.x + ux * sDists[si], self->position.y + uy * sDists[si], prevPt.z};
                if (!Bot_Clear(self, prevSec, prevPt, pt, self->moveSize * 0.55f, 1)) break;
                SithSector *pSec = Bot_SectorAt(&pt, prevSec);
                if (!pSec) break;
                if (Bot_SbxDropIsTrueHazard(self, pt, pSec, NULL, NULL))
                    return 0;
                prevPt = pt;
                prevSec = pSec;
            }
        }
    }
    if (fjReason > 0 && Bot_RequestForce(self, SITHBIN_F_JUMP, hold, -1)) {
        Bot_Aim(self, jumpAim, 0);
        bot.axes[INPUT_FUNC_FORWARD] = 1.0f;
        bot.axes[INPUT_FUNC_SLIDE] = 0.0f;
        bot.keys[INPUT_FUNC_FAST] = 1;
        bot.keys[INPUT_FUNC_JUMP] = 0;
        sbx.axisLock = 1;
        sbx.axisLockFwd = 1.0f;
        sbx.axisLockSlide = 0.0f;
        sbx.axisLockFast = 1;
        sbx.navJumpActive = 1;
        sbx.navJumpNeedMflip = (jumpAim.z - self->position.z > 1.45f) ? 1 : 0;
        sbx.navJumpTarget = jumpAim;
        sbx.navJumpStartZ = self->position.z;
        sbx.navJumpLaunchedAt = bot.now + hold;
        sbx.navJumpGraceUntil = bot.now + hold + 0.18f;
        sbx.navJumpUntil = bot.now + hold + 1.45f;
        sbx.teleNavForceJumps++;
        sbx.nextGroundJumpAt = bot.now + 1.35f;
        bot.nextJump = bot.now + 0.90f;
        sbx.teleForceJumps++;
        return 1;
    }
    return 0;
}

/* Seam 2 (v167): Smoothly level stuck headPYR.x (e.g. -80 deg after drops/traps/objectives)
 * back toward 0 deg when roaming dry ground with no target, no routeAim, and no pitch input. */
static void Bot_SbxLevelPitch(SithThing *self, SithThing *target)
{
    if (!Bot_SbxActive() || !self || !self->sector) return;
    int underwater = (self->sector->flags & SITH_SECTOR_UNDERWATER) != 0;
    flex_t delta = jkBotSbx_ComputeLevelPitch(target != NULL, bot.routeAim, underwater,
                                              bot.rawPitch, bot.axes[INPUT_FUNC_PITCH],
                                              self->actorParams.headPYR.x, bot.frameDt);
    if (fabsf(delta) < 0.001f) return;
    if (BT(TURN_RATE) > 0.0f) {
        bot.rawPitch = delta;
        bot.axes[INPUT_FUNC_PITCH] = 0.0f;
    } else {
        bot.axes[INPUT_FUNC_PITCH] = Bot_Clamp(-self->actorParams.headPYR.x * 4.0f / 90.0f, -0.8f, 0.8f);
    }
}

/* Seam 3 Top-Level Entry: unconditional aerial safety tick (soft-landing + release lock). */
static void Bot_SbxAerialTick(SithThing *self)
{
    if (!Bot_SbxActive() || !self) return;
    Bot_SbxSoftLandingTick(self);
}

/* =========================================================================
 * SEAM 4 — FFA Pursuit Seam (BOT_OBJECTIVE_INTERCEPT + 0-node Fallback)
 * ========================================================================= */

static void Bot_SbxNoteCombat(SithThing *self, SithThing *target)
{
    if (!Bot_SbxActive() || !self) return;
    if (target || bot.now < bot.hurtUntil)
        sbx.lastCombatAt = bot.now;
}

/* Seam 4 (P0 #4): Enable BOT_OBJECTIVE_INTERCEPT in SBX FFA whenever
 * bot.now - sbx.lastCombatAt > 6.0f OR bot.nNodes >= 650 (sprawling maps like m4/m5/jhs). */
static int Bot_SbxSelectObjective(SithThing *self)
{
    if (!Bot_SbxActive() || nav.ctf || !self || self->actorParams.health < 40.0f ||
        bot.targetSlot >= 0)
        return 0;
    if (companion.policy.mode == CP_RESOURCE || companion.policy.mode == CP_RECOVER)
        return 0;
    int staleCombat = (bot.now - sbx.lastCombatAt > 6.0f);
    int largeMap = (bot.nNodes >= 650);
    if (!staleCombat && !largeMap) return 0;

    int sightOn = sithInventory_IsInventoryActivated(self, SITHBIN_F_SEEING);
    SithThing *bestEnemy = NULL;
    rdVector3 bestPos = {0.0f, 0.0f, 0.0f};
    SithSector *bestSec = NULL;
    flex_t bestScore = 1e20f;

    for (unsigned i = 0; i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; i++) {
        if (!Bot_EnemyBase(self, (int)i) || Bot_IsPeaceful(self, (int)i)) continue;
        SithThing *et = jkPlayer_playerInfos[i].pLocalPlayer;
        if (!et || et == self || (et->flags & SITH_TF_DEAD) || et->actorParams.health <= 0.0f ||
            !et->sector || !Bot_SectorSafe(et->sector) ||
            (et->sector->flags & SITH_SECTOR_UNDERWATER) ||
            Bot_SbxSectorHasActiveThrust(et->sector) ||
            Bot_SectorIsSealedThrustCap(et->sector, NULL))
            continue;
        int freshSeen = (bot.seenSlotAt[i] > 0.0f && bot.now - bot.seenSlotAt[i] < 10.0f);
        if (bot.fairPerception && !sightOn && !freshSeen) continue;
        rdVector3 ePos = freshSeen ? bot.seenSlotPos[i] : et->position;
        SithSector *eSec = freshSeen ? Bot_SectorAt(&ePos, et->sector) : et->sector;
        if (!eSec || !Bot_SectorSafe(eSec)) continue;
        flex_t d = Bot_Distance(self->position, ePos);
        if (et->actorParams.health < 55.0f) d *= 0.65f;
        if (freshSeen) d *= 0.75f;
        if (d < bestScore) {
            bestScore = d;
            bestEnemy = et;
            bestPos = ePos;
            bestSec = eSec;
        }
    }
    if (bestEnemy && bestSec) {
        Bot_ObjectiveSet(BOT_OBJECTIVE_INTERCEPT, bestEnemy, bestPos, bestSec);
        return 1;
    }
    return 0;
}

/* Seam 4 (P0 #4): Nearest reachable graph node within 3.5u horiz / 2.5u vert when
 * an INTERCEPT objective stands in a 0-node or unreached sector. */
static int Bot_SbxObjectiveFallbackNode(SithThing *self, const flex_t *distance)
{
    (void)self;
    if (!Bot_SbxActive() || nav.objective != BOT_OBJECTIVE_INTERCEPT || !nav.objectiveValid)
        return -1;
    int best = -1;
    flex_t bestScore = 1e20f;
    for (int i = 0; i < bot.nNodes; i++) {
        const BotNode *n = &bot.nodes[i];
        if (distance[i] >= 1e19f || n->avoidUntil > bot.now || nav.liftForNode[i]) continue;
        rdVector3 delta = Bot_Sub(n->pos, nav.objectivePos);
        flex_t dh = Bot_Horizontal(delta);
        flex_t dz = fabsf(delta.z);
        if (dh > 3.5f || dz > 2.5f) continue;
        flex_t score = dh + dz * 1.5f + distance[i] * 0.25f;
        if (score < bestScore) {
            bestScore = score;
            best = i;
        }
    }
    return best;
}

/* Seam 4 (P0 #4): Nearest reachable graph node within 3.5u horiz / 2.5u vert of a living
 * opponent standing in a 0-node or unreached sector for Bot_ElitePursuit. */
static int Bot_SbxPursuitFallbackNode(SithThing *self, int start, const flex_t *distance, int *slotOut)
{
    if (!Bot_SbxActive() || !self) return -1;
    int sightOn = sithInventory_IsInventoryActivated(self, SITHBIN_F_SEEING);
    int best = -1;
    flex_t lowest = 1e20f;
    for (unsigned i = 0; i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; i++) {
        if (!Bot_EnemyBase(self, (int)i) || Bot_IsPeaceful(self, (int)i)) continue;
        SithThing *t = jkPlayer_playerInfos[i].pLocalPlayer;
        if (!t || t->actorParams.health <= 0.0f) continue;
        rdVector3 targetPos = t->position;
        if (bot.fairPerception && !sightOn) {
            if (bot.seenSlotAt[i] <= 0.0f || bot.now - bot.seenSlotAt[i] > 6.0f) continue;
            targetPos = bot.seenSlotPos[i];
        }
        for (int j = 0; j < bot.nNodes; j++) {
            const BotNode *n = &bot.nodes[j];
            if (j == start || n->avoidUntil > bot.now || nav.liftForNode[j] || distance[j] >= 1e19f)
                continue;
            rdVector3 delta = Bot_Sub(n->pos, targetPos);
            flex_t dh = Bot_Horizontal(delta);
            flex_t dz = fabsf(delta.z);
            if (dh > 3.5f || dz > 2.5f) continue;
            flex_t cost = distance[j] + (dh + dz * 1.5f) * 2.0f;
            if (cost < lowest) {
                lowest = cost;
                best = j;
                if (slotOut) *slotOut = (int)i;
            }
        }
    }
    return best;
}
