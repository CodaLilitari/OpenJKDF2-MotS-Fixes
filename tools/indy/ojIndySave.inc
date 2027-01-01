/* SPDX-License-Identifier: AGPL-3.0-only
 * Included inside the pinned sithGamesaveExtra.c so the upstream J3EX reader
 * retains ownership of the file, version, block boundaries and error policy.
 */
#ifdef J3D_QOL_IMPROVEMENTS
#include "ojIndyAwareness.h"
#include "ojIndyCamera.h"
#include "ojIndyDynamicsIO.h"
#include "ojIndyRuntime.h"
#include "ojIndySource.h"
#include <math.h>
#include <sith/Engine/sithCamera.h>
#include <sith/Engine/sithModernCamera.h>
#include <sith/Gameplay/sithTime.h>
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
    OjView view;
    OjRates rates;
    OjSlots slots;
    bool hasAwareness, hasView, hasRates, hasSlots;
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

/* A save is written after the simulation update and before the camera
 * follows it. Apply the last interval once to the camera only. Advancing
 * the simulation a second time here also advances timers and vehicles. */
extern void ojIndy_PrimeCamera(float step);

static bool ojResume_View(OjView *out)
{
    const SithCamera *c = sithCamera_g_pCurCamera;
    const SithThing *p = sithPlayer_g_pLocalPlayerThing;
    if (!p || !c || c->pPrimaryFocusThing != p || !sithModernCamera_IsPlayerExternalCamera(c, p) ||
        c->posInterpState < 0 || c->posInterpState > 1 ||
        c->focusInterpState < 0 || c->focusInterpState > 1) return false;
    bool orbit = sithModernCamera_IsActive(c, p);
    *out = (OjView){
        .thing = (uint32_t)p->idx, .signature = p->signature,
        .flags = (orbit ? OJ_VIEW_ORBIT : 0u) |
                 (c->posInterpState ? OJ_VIEW_POSITION : 0u) |
                 (c->focusInterpState ? OJ_VIEW_FOCUS : 0u),
        .yaw = orbit ? sithModernCamera_GetYaw() : 0.0f,
        .pitch = orbit ? sithModernCamera_GetPitch() : 0.0f,
        .step = sithTime_g_frameTimeFlex, .speed = c->interpSpeed,
        .positionTime = c->secPosInterpDeltaTime, .focusTime = c->secFocusInterpDeltaTime,
        .eye = {c->lookPos.x, c->lookPos.y, c->lookPos.z},
        .position = {c->pos.x, c->pos.y, c->pos.z},
        .focus = {c->focusPos.x, c->focusPos.y, c->focusPos.z}
    };
    return ojView_Valid(out);
}

static bool ojResume_NearPlayer(const float xyz[3], const rdVector3 *player)
{
    return fabsf(xyz[0] - player->x) <= 4 && fabsf(xyz[1] - player->y) <= 4 &&
           fabsf(xyz[2] - player->z) <= 4;
}

static void ojResume_ApplyView(const OjView *v)
{
    SithCamera *c = sithCamera_g_pCurCamera;
    const SithThing *p = sithPlayer_g_pLocalPlayerThing;
    if (!p || (uint32_t)p->idx != v->thing || p->signature != v->signature ||
        !c || c->pPrimaryFocusThing != p || !sithModernCamera_IsPlayerExternalCamera(c, p) ||
        !!(v->flags & OJ_VIEW_ORBIT) != sithModernCamera_IsActive(c, p)) return;
    if (v->flags & OJ_VIEW_ORBIT) sithModernCamera_SetYawPitch(v->yaw, v->pitch);

    /* A scripted camera can move far from Indy. Leave that handoff and any
     * invalid history to the engine's normal placement and collision code. */
    c->posInterpState = c->focusInterpState = -1;
    if (!ojResume_NearPlayer(v->eye, &p->pos) || !ojResume_NearPlayer(v->position, &p->pos) ||
        !ojResume_NearPlayer(v->focus, &p->pos)) return;
    c->posInterpState = !!(v->flags & OJ_VIEW_POSITION);
    c->focusInterpState = !!(v->flags & OJ_VIEW_FOCUS);
    c->secPosInterpDeltaTime = v->positionTime;
    c->secFocusInterpDeltaTime = v->focusTime;
    c->interpSpeed = v->speed;
    c->lookPos = (rdVector3){ .x = v->eye[0], .y = v->eye[1], .z = v->eye[2] };
    c->pos = (rdVector3){ .x = v->position[0], .y = v->position[1], .z = v->position[2] };
    c->focusPos = (rdVector3){ .x = v->focus[0], .y = v->focus[1], .z = v->focus[2] };
    ojIndy_PrimeCamera(v->step);
}

static void ojResume_Capture(OjResumeBatch *batch)
{
    batch->hasAwareness = ojIndy_CaptureAwareness(&batch->awareness);
    batch->hasView = ojResume_View(&batch->view);
    batch->hasRates = ojIndy_CaptureRates(&batch->rates);
    batch->hasSlots = ojIndy_CaptureSlots(&batch->slots);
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
    _Static_assert(OJ_SLOTS_BYTES >= (int)OJ_AWARE_BYTES && OJ_SLOTS_BYTES >= OJ_RATES_BYTES,
                   "Indy save scratch must fit all records");
    uint8_t bytes[OJ_RECORD_HEADER + OJ_SLOTS_BYTES];
    if (batch->hasRates) {
        size_t n = ojRates_Encode(&batch->rates, bytes, sizeof(bytes));
        if (!n || !sithGamesaveExtra_WriteBytes(fh, bytes, n)) return false;
    }
    if (batch->hasSlots) {
        size_t n = ojSlots_Encode(&batch->slots, bytes, sizeof(bytes));
        if (!n || !sithGamesaveExtra_WriteBytes(fh, bytes, n)) return false;
    }
    if (batch->hasView) {
        size_t n = ojView_Encode(&batch->view, bytes, sizeof(bytes));
        if (!n || !sithGamesaveExtra_WriteBytes(fh, bytes, n)) return false;
    }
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
    uint8_t bytes[OJ_SLOTS_BYTES];
    if (!memcmp(tag, "OJKF", 4)) {
        if (batch->hasRates || length < 4 || length > OJ_RATES_BYTES ||
            !sithGamesaveExtra_ReadExact(fh, bytes, length) ||
            !ojRates_Decode(bytes, length, &batch->rates)) return false;
        batch->hasRates = true;
        return true;
    }
    if (!memcmp(tag, "OJSL", 4)) {
        if (batch->hasSlots || length < 4 || length > OJ_SLOTS_BYTES ||
            !sithGamesaveExtra_ReadExact(fh, bytes, length) ||
            !ojSlots_Decode(bytes, length, &batch->slots)) return false;
        batch->hasSlots = true;
        return true;
    }
    if (!memcmp(tag, "OJCM", 4)) {
        if (batch->hasView || length != OJ_VIEW_BYTES ||
            !sithGamesaveExtra_ReadExact(fh, bytes, length) ||
            !ojView_Decode(bytes, length, &batch->view)) return false;
        batch->hasView = true;
        return true;
    }
    if (!memcmp(tag, "OJAI", 4)) {
        if (batch->hasAwareness || length < OJ_AWARE_BASE || length > OJ_AWARE_BYTES ||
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
    if (batch->hasRates && ojIndy_RestoreRates(&batch->rates))
        SITHLOG_STATUS("RESTORE: shared keyframe rates=%u\n", (unsigned)batch->rates.count);
    if (batch->hasSlots && ojIndy_RestoreSlots(&batch->slots))
        SITHLOG_STATUS("RESTORE: free slot order=%u\n", (unsigned)batch->slots.count);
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
    if (batch->hasView) ojResume_ApplyView(&batch->view);
    if (restored) {
        SITHLOG_STATUS("RESTORE: simulation frame=%u actors=%u sounds=%u attacks=%u projectiles=%u cart=%u\n",
                       (unsigned)batch->awareness.frame, actors, sounds, attacks, shots, cart);
    }
}
#endif
