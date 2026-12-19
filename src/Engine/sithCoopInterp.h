#ifndef SITH_COOP_INTERP_H
#define SITH_COOP_INTERP_H

// Presentation only. The relay sends at most one position per 200 ms per
// player, usually 208 ms apart on the 16 ms tick. No sender clock is needed.
#include <math.h>

#define COOP_TURN_MS 208.0

typedef struct CoopTurn
{
    double start;
    float from, to;
} CoopTurn;

static inline float coopTurn_Wrap(float degrees)
{
    return remainderf(degrees, 360.0f);
}

static inline float coopTurn_At(const CoopTurn* t, double now)
{
    // A steady turn stays close to constant speed. Stop on the last known
    // heading if the next packet is late, rather than invent another turn.
    float u = (float)((now - t->start) / COOP_TURN_MS);
    if (u <= 0) return t->from;
    if (u >= 1) return t->to;
    return coopTurn_Wrap(t->from + u * coopTurn_Wrap(t->to - t->from));
}

static inline void coopTurn_Start(CoopTurn* t, float yaw, double now, int reset)
{
    // Do not restart the final segment when the same heading arrives
    // again early. A stationary player must settle exactly once.
    if (!reset && t->to == yaw) return;
    t->from = reset ? yaw : coopTurn_At(t, now);
    t->to = yaw;
    t->start = now;
}

typedef struct CoopPosition
{
    double time;
    float mid[3], draw[3];
} CoopPosition;

static inline void coopPosition_Draw(CoopPosition* p, const float xyz[3], double now, int reset)
{
    double dt = now - p->time;
    p->time = now;
    float d2 = 0;
    for (int i = 0; i < 3; ++i)
    {
        float d = xyz[i] - p->draw[i];
        d2 += d * d;
    }
    if (reset || dt < 0 || dt > 100 || !(d2 < 0.30f * 0.30f))
    {
        for (int i = 0; i < 3; ++i) p->draw[i] = p->mid[i] = xyz[i];
        return;
    }
    if (dt == 0) return;

    // The simulation already predicts translation. Soften its corrections
    // over two short stages, with <= 40 ms steady-motion lag. Stay within
    // 0.09 JKU of the ordinary draw and never lead the simulation.
    float a = (float)(dt / (dt + 20.0));
    float remain = 0;
    for (int i = 0; i < 3; ++i)
    {
        p->mid[i] += a * (xyz[i] - p->mid[i]);
        p->draw[i] += a * (p->mid[i] - p->draw[i]);
        float d = p->draw[i] - xyz[i];
        remain += d * d;
    }
    if (remain > 0.09f * 0.09f)
    {
        float scale = 0.09f / sqrtf(remain);
        for (int i = 0; i < 3; ++i)
            p->draw[i] = xyz[i] + scale * (p->draw[i] - xyz[i]);
    }
}
#endif
