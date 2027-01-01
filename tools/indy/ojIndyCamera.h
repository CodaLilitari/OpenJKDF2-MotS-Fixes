/* SPDX-License-Identifier: AGPL-3.0-only
 * OJCM retains the external camera just before a saved frame is drawn.
 * DSS already owns the camera selection, focus identifiers and FOV.
 */
#ifndef OPENJEDAII_INDY_CAMERA_H
#define OPENJEDAII_INDY_CAMERA_H

#include "ojIndyResume.h"

enum {
    OJ_VIEW_BYTES = 72, OJ_VIEW_ORBIT = 1, OJ_VIEW_POSITION = 2, OJ_VIEW_FOCUS = 4
};

typedef struct {
    uint32_t thing, signature, flags;
    float yaw, pitch, step, speed, positionTime, focusTime;
    float eye[3], position[3], focus[3];
} OjView;

static bool ojView_Valid(const OjView *v)
{
    if (v->thing > INT_MAX || v->flags & ~7u ||
        !(v->yaw >= 0 && v->yaw < 360 && v->pitch >= -35 && v->pitch <= 50) ||
        !(v->step >= 0 && v->step <= 0.201f && v->speed >= 0.001f && v->speed <= 10) ||
        !(v->positionTime >= 0 && v->positionTime <= 11 && v->focusTime >= 0 && v->focusTime <= 11))
        return false;
    for (unsigned i = 0; i < 3; ++i) {
        if (!(v->eye[i] >= -1000000 && v->eye[i] <= 1000000 &&
              v->position[i] >= -1000000 && v->position[i] <= 1000000 &&
              v->focus[i] >= -1000000 && v->focus[i] <= 1000000)) return false;
    }
    return true;
}

static size_t ojView_Encode(const OjView *v, uint8_t *out, size_t capacity)
{
    if (capacity < OJ_RECORD_HEADER + OJ_VIEW_BYTES || !ojView_Valid(v)) return 0;
    memcpy(out, "OJCM", 4);
    ojResume_Put(out + 4, OJ_VIEW_BYTES);
    uint8_t *b = out + OJ_RECORD_HEADER;
    ojResume_Put(b, v->thing);
    ojResume_Put(b + 4, v->signature);
    ojResume_Put(b + 8, v->flags);
    ojResume_PutFloat(b + 12, v->yaw);
    ojResume_PutFloat(b + 16, v->pitch);
    ojResume_PutFloat(b + 20, v->step);
    ojResume_PutFloat(b + 24, v->speed);
    ojResume_PutFloat(b + 28, v->positionTime);
    ojResume_PutFloat(b + 32, v->focusTime);
    for (unsigned i = 0; i < 3; ++i) {
        ojResume_PutFloat(b + 36 + 4*i, v->eye[i]);
        ojResume_PutFloat(b + 48 + 4*i, v->position[i]);
        ojResume_PutFloat(b + 60 + 4*i, v->focus[i]);
    }
    return OJ_RECORD_HEADER + OJ_VIEW_BYTES;
}

static bool ojView_Decode(const uint8_t *b, size_t length, OjView *out)
{
    if (length != OJ_VIEW_BYTES) return false;
    for (size_t i = 12; i < length; i += 4)
        if ((ojResume_U32(b + i) & 0x7f800000u) == 0x7f800000u) return false;
    OjView v = {
        .thing = ojResume_U32(b), .signature = ojResume_U32(b + 4), .flags = ojResume_U32(b + 8),
        .yaw = ojResume_Float(b + 12), .pitch = ojResume_Float(b + 16),
        .step = ojResume_Float(b + 20), .speed = ojResume_Float(b + 24),
        .positionTime = ojResume_Float(b + 28), .focusTime = ojResume_Float(b + 32)
    };
    for (unsigned i = 0; i < 3; ++i) {
        v.eye[i] = ojResume_Float(b + 36 + 4*i);
        v.position[i] = ojResume_Float(b + 48 + 4*i);
        v.focus[i] = ojResume_Float(b + 60 + 4*i);
    }
    if (!ojView_Valid(&v)) return false;
    *out = v;
    return true;
}

#endif
