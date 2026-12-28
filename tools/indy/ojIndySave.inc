/* SPDX-License-Identifier: AGPL-3.0-only
 * Included inside the pinned sithGamesaveExtra.c so the upstream J3EX reader
 * retains ownership of the file, version, block boundaries and error policy.
 */
#ifdef J3D_QOL_IMPROVEMENTS
#include "ojIndyAwareness.h"
#include <sith/AI/sithAI.h>
#include <sith/Engine/sithPhysics.h>
#include <sith/Gameplay/sithPlayer.h>
#include <sith/World/sithThing.h>
#include <sith/World/sithWorld.h>

_Static_assert((unsigned)SITHAIUTIL_FIRE_DELAYED == OJ_FIRE_DELAYED, "AI fire flags changed");

extern bool ojIndy_CaptureAwareness(OjAwareness *a);
extern bool ojIndy_RestoreAwareness(const OjAwareness *a, unsigned *actors, unsigned *sounds);

typedef struct {
    OjAwareness awareness;
    bool hasAwareness;
    size_t count;
    OjResumeRecord entries[STD_ARRAYLEN(sithAI_g_aControlBlocks) + 1 + 256];
} OjResumeBatch;

static bool ojResume_IsCart(const SithThing *p)
{
    return p && p->moveType == SITH_MT_PHYSICS &&
           (p->moveInfo.physics.flags & SITH_PF_MINECAR) && !strcmp(p->aName, "mineplayer");
}

static bool ojResume_IsShooter(const SithThing *p, const SithAIControlBlock *ai)
{
    return p && p->type == SITH_THING_ACTOR && p->controlType == SITH_CT_AI &&
           (p->thingInfo.actorInfo.flags & SITH_AF_DELAYFIRE) &&
           ai && ai->pClass && ai->pOwner == p && p->controlInfo.aiControl.pLocal == ai;
}

/* Save only direct links to actors or the player. A projectile chain could
 * form a cycle in sithThing_GetThingParent and has no place in this record. */
static bool ojResume_IsOwner(const SithThing *p)
{
    return p && (p->type == SITH_THING_ACTOR || p->type == SITH_THING_PLAYER) &&
           !p->pParent && sithThing_CanSyncThing(p);
}

static void ojResume_Capture(OjResumeBatch *batch)
{
    batch->hasAwareness = ojIndy_CaptureAwareness(&batch->awareness);
    const SithThing *p = sithPlayer_g_pLocalPlayerThing;
    if (ojResume_IsCart(p) && sithThing_CanSyncThing(p) && p->userblock.pMinecar &&
        p->userblock.pMinecar->type == SITHMINECAR_PLAYER) {
        OjResumeRecord cart = {
            .thing = p->idx, .signature = p->signature, .kind = OJ_CART,
            .drag = p->userblock.pMinecar->state.surfDrag
        };
        if (ojResume_Valid(&cart)) batch->entries[batch->count++] = cart;
    }

    /* A restored attack keyframe can fire before the next AI decision. The
     * target and track are already in DSS, but the marker's arguments are not. */
    for (size_t i = 0; i < STD_ARRAYLEN(sithAI_g_aControlBlocks); ++i) {
        const SithAIControlBlock *ai = &sithAI_g_aControlBlocks[i];
        if (!ai->pClass || !(ai->fireFlags & SITHAIUTIL_FIRE_DELAYED)) continue;
        p = ai->pOwner;
        if (!ojResume_IsShooter(p, ai) || !sithThing_CanSyncThing(p)) continue;
        OjResumeRecord fire = {
            .thing = p->idx, .signature = p->signature,
            .flags = (uint32_t)ai->fireFlags, .weapon = (uint32_t)ai->fireWeaponNum,
            .dot = ai->fireDot, .minimum = ai->minFireDist, .maximum = ai->maxFireDist,
            .error = ai->aimError
        };
        if (ojResume_Valid(&fire)) batch->entries[batch->count++] = fire;
    }

    /* DSS writes weapon flags and ricochets but drops the shooter. A shot
     * still inside its owner can collide with that owner on the next tick. */
    const SithWorld *w = sithWorld_g_pCurrentWorld;
    if (!w) return;
    for (size_t i = 0; i < w->numThings && batch->count < STD_ARRAYLEN(batch->entries); ++i) {
        p = &w->aThings[i];
        if (p->type != SITH_THING_WEAPON || !sithThing_CanSyncThing(p)) continue;
        int owner = sithThing_GetThingIndex(p->pParent);
        if (owner < 0 || !ojResume_IsOwner(p->pParent) || p->parentSignature != p->pParent->signature)
            continue;
        OjResumeRecord shot = {
            .kind = OJ_PROJECTILE, .thing = p->idx, .signature = p->signature,
            .owner = owner, .ownerSignature = p->parentSignature
        };
        if (ojResume_Valid(&shot)) batch->entries[batch->count++] = shot;
    }
}

static bool ojResume_Write(tFileHandle fh, const OjResumeBatch *batch)
{
    uint8_t bytes[OJ_RECORD_HEADER + OJ_AWARE_BYTES];
    if (batch->hasAwareness) {
        size_t n = ojAware_Encode(&batch->awareness, bytes, sizeof(bytes));
        if (!n || !sithGamesaveExtra_WriteBytes(fh, bytes, n)) return false;
    }
    for (size_t i = 0; i < batch->count; ++i) {
        size_t n = ojResume_Encode(&batch->entries[i], bytes, sizeof(bytes));
        if (!n || !sithGamesaveExtra_WriteBytes(fh, bytes, n)) return false;
    }
    return true;
}

static bool ojResume_Read(tFileHandle fh, const uint8_t *tag, uint32_t length, OjResumeBatch *batch)
{
    uint8_t bytes[OJ_AWARE_BYTES];
    if (!memcmp(tag, "OJAI", 4)) {
        if (batch->hasAwareness || length < OJ_AWARE_BASE || length > sizeof(bytes) ||
            !sithGamesaveExtra_ReadExact(fh, bytes, length) ||
            !ojAware_Decode(bytes, length, &batch->awareness)) return false;
        batch->hasAwareness = true;
        return true;
    }
    OjResumeRecord record;
    if (length != ojResume_Size(tag) || length > sizeof(bytes) ||
        batch->count == STD_ARRAYLEN(batch->entries) ||
        !sithGamesaveExtra_ReadExact(fh, bytes, length) ||
        !ojResume_Decode(tag, bytes, length, &record)) return false;

    for (size_t i = 0; i < batch->count; ++i) {
        const OjResumeRecord *other = &batch->entries[i];
        if (other->thing == record.thing || (other->kind == OJ_CART && record.kind == OJ_CART)) return false;
    }
    batch->entries[batch->count++] = record;
    return true;
}

/* Apply only after the *whole* trailer has passed validation. Indices can
 * be reused. Require the same serial and the owner's live control type. */
static void ojResume_Apply(const OjResumeBatch *batch)
{
    if (!sithWorld_g_pCurrentWorld) return;
    unsigned actors = 0, sounds = 0, shots = 0, attacks = 0, cart = 0;
    bool restored = batch->hasAwareness && ojIndy_RestoreAwareness(&batch->awareness, &actors, &sounds);
    for (size_t i = 0; i < batch->count; ++i) {
        const OjResumeRecord *r = &batch->entries[i];
        SithThing *p = sithThing_GetThingByIndex(r->thing);
        if (!p || p->signature != r->signature) continue;
        if (r->kind == OJ_PROJECTILE) {
            SithThing *owner = sithThing_GetThingByIndex(r->owner);
            if (p->type != SITH_THING_WEAPON || p->pParent || !sithThing_CanSyncThing(p) ||
                !ojResume_IsOwner(owner) || owner->signature != r->ownerSignature) continue;
            p->pParent = owner;
            p->parentSignature = r->ownerSignature;
            ++shots;
        } else if (r->kind == OJ_CART) {
            if (p == sithPlayer_g_pLocalPlayerThing && ojResume_IsCart(p) &&
                sithPhysics_CreateMineCarUserBlock(p) &&
                p->userblock.pMinecar->type == SITHMINECAR_PLAYER) {
                p->userblock.pMinecar->state.surfDrag = r->drag;
                cart = 1;
            }
        } else if (p->controlType == SITH_CT_AI) {
            SithAIControlBlock *ai = p->controlInfo.aiControl.pLocal;
            if (!ojResume_IsShooter(p, ai)) continue;
            ai->fireFlags = (SithAIUtilFireFlags)r->flags;
            ai->fireWeaponNum = (int)r->weapon;
            ai->fireDot = r->dot;
            ai->minFireDist = r->minimum;
            ai->maxFireDist = r->maximum;
            ai->aimError = r->error;
            ++attacks;
        }
    }
    if (restored) {
        SITHLOG_STATUS("RESTORE: simulation frame=%u actors=%u sounds=%u attacks=%u projectiles=%u cart=%u\n",
                       (unsigned)batch->awareness.frame, actors, sounds, attacks, shots, cart);
    }
}
#endif
