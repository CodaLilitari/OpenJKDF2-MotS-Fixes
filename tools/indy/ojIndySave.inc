/* SPDX-License-Identifier: AGPL-3.0-only
 * Included inside the pinned sithGamesaveExtra.c so the upstream J3EX reader
 * retains ownership of the file, version, block boundaries and error policy.
 */
#ifdef J3D_QOL_IMPROVEMENTS
#include "ojIndyResume.h"
#include <sith/AI/sithAI.h>
#include <sith/Engine/sithPhysics.h>
#include <sith/Gameplay/sithPlayer.h>
#include <sith/World/sithThing.h>
#include <sith/World/sithWorld.h>

_Static_assert((unsigned)SITHAIUTIL_FIRE_DELAYED == OJ_FIRE_DELAYED, "AI fire flags changed");

typedef struct {
    size_t count;
    OjResumeRecord entries[STD_ARRAYLEN(sithAI_g_aControlBlocks) + 1];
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

static void ojResume_Capture(OjResumeBatch *batch)
{
    const SithThing *p = sithPlayer_g_pLocalPlayerThing;
    if (ojResume_IsCart(p) && sithThing_CanSyncThing(p) && p->userblock.pMinecar &&
        p->userblock.pMinecar->type == SITHMINECAR_PLAYER) {
        OjResumeRecord cart = {
            .thing = p->idx, .signature = p->signature, .cart = true,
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
}

static bool ojResume_Write(tFileHandle fh, const OjResumeBatch *batch)
{
    uint8_t bytes[OJ_RECORD_HEADER + OJ_FIRE_BYTES];
    for (size_t i = 0; i < batch->count; ++i) {
        size_t n = ojResume_Encode(&batch->entries[i], bytes, sizeof(bytes));
        if (!n || !sithGamesaveExtra_WriteBytes(fh, bytes, n)) return false;
    }
    return true;
}

static bool ojResume_Read(tFileHandle fh, const uint8_t *tag, uint32_t length, OjResumeBatch *batch)
{
    uint8_t bytes[OJ_FIRE_BYTES];
    OjResumeRecord record;
    if (length != ojResume_Size(tag) || length > sizeof(bytes) ||
        batch->count == STD_ARRAYLEN(batch->entries) ||
        !sithGamesaveExtra_ReadExact(fh, bytes, length) ||
        !ojResume_Decode(tag, bytes, length, &record)) return false;

    for (size_t i = 0; i < batch->count; ++i) {
        const OjResumeRecord *other = &batch->entries[i];
        if (other->thing == record.thing || (other->cart && record.cart)) return false;
    }
    batch->entries[batch->count++] = record;
    return true;
}

/* Apply only after the *whole* trailer has passed validation. Indices can
 * be reused. Require the same serial and the owner's live control type. */
static void ojResume_Apply(const OjResumeBatch *batch)
{
    if (!sithWorld_g_pCurrentWorld) return;
    for (size_t i = 0; i < batch->count; ++i) {
        const OjResumeRecord *r = &batch->entries[i];
        SithThing *p = sithThing_GetThingByIndex(r->thing);
        if (!p || p->signature != r->signature) continue;
        if (r->cart) {
            if (p == sithPlayer_g_pLocalPlayerThing && ojResume_IsCart(p) &&
                sithPhysics_CreateMineCarUserBlock(p) &&
                p->userblock.pMinecar->type == SITHMINECAR_PLAYER)
                p->userblock.pMinecar->state.surfDrag = r->drag;
        } else if (p->controlType == SITH_CT_AI) {
            SithAIControlBlock *ai = p->controlInfo.aiControl.pLocal;
            if (!ojResume_IsShooter(p, ai)) continue;
            ai->fireFlags = (SithAIUtilFireFlags)r->flags;
            ai->fireWeaponNum = (int)r->weapon;
            ai->fireDot = r->dot;
            ai->minFireDist = r->minimum;
            ai->maxFireDist = r->maximum;
            ai->aimError = r->error;
        }
    }
}
#endif
