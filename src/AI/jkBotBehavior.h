/* Copyright (c) 2026 Coda Lilitari. SPDX-License-Identifier: MIT */
#ifndef JKBOT_BEHAVIOR_H
#define JKBOT_BEHAVIOR_H
typedef struct BotPeer {
    uint32_t netId, guid, signature;
    int weapon, seenWeapon, swaps;
    uint32_t pullThingIdx;
    int pullPendingWeapon, pullWeapon;
    flex_t pullRetryAt, pullRetryDelay;
    flex_t hostileUntil, swapWindow, blockSince, lastBlock;
    flex_t absorbUntil, protectUntil, blindImmuneUntil, lastForceHitAt;
    flex_t saberGuardDropAt;
    int saberLastGuard, gripNoDmgHits, knownBlinder, knownDark;
    flex_t gripLastHp;
} BotPeer;
#endif
