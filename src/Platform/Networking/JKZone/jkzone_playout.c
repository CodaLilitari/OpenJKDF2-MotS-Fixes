#include "jkzone_playout.h"

#include <math.h>
#include <string.h>

void jkZonePlayout_Clear(JKZonePlayout* p)
{
    memset(p, 0, sizeof(*p));
}

static const JKZonePlayoutSample* playout_Sample(const JKZonePlayout* p, int i)
{
    return &p->aSamples[(p->first + i) % JKZONEPLAYOUT_SAMPLES];
}

const JKZonePlayoutSample* jkZonePlayout_Newest(const JKZonePlayout* p)
{
    return p->count ? playout_Sample(p, p->count - 1) : NULL;
}

double jkZonePlayout_Unwrap(const JKZonePlayout* p, uint32_t t32)
{
    const JKZonePlayoutSample* pNewest = jkZonePlayout_Newest(p);
    if (!pNewest)
        return (double)t32;
    uint32_t newest32 = (uint32_t)(int64_t)pNewest->t;
    return pNewest->t + (double)(int32_t)(t32 - newest32);
}

double jkZonePlayout_Since(double now, uint32_t t32)
{
    double whole = floor(now);
    return (now - whole) - (double)(int32_t)(t32 - (uint32_t)(int64_t)whole);
}

// The share-th smallest of n values (n <= JKZONEPLAYOUT_SAMPLES).
static double playout_Percentile(const double* pValues, int n, double share)
{
    double a[JKZONEPLAYOUT_SAMPLES];
    memcpy(a, pValues, n * sizeof(double));
    for (int i = 1; i < n; i++)
    {
        double v = a[i];
        int j = i - 1;
        while (j >= 0 && a[j] > v)
        {
            a[j + 1] = a[j];
            j--;
        }
        a[j + 1] = v;
    }
    int k = (int)ceil(share * n) - 1;
    if (k < 0)
        k = 0;
    if (k >= n)
        k = n - 1;
    return a[k];
}

static double playout_Base(const JKZonePlayout* p)
{
    return p->baseNow < p->basePrev ? p->baseNow : p->basePrev;
}

// base + J + I: the quickest trip, how much later than that updates come, and
// how far apart.
static double playout_Target(const JKZonePlayout* p)
{
    double base = playout_Base(p);
    double late = p->numOffsets ? playout_Percentile(p->aOffsets, p->numOffsets, JKZONEPLAYOUT_LATE_SHARE) - base : 0.0;
    if (late < 0.0)
        late = 0.0;
    double gap = p->numGaps ? playout_Percentile(p->aGaps, p->numGaps, JKZONEPLAYOUT_GAP_SHARE) : JKZONEPLAYOUT_GAP_FIRST_MS;
    return base + late + gap;
}

int jkZonePlayout_Add(JKZonePlayout* p, const JKZonePlayoutSample* pSample)
{
    if (!isfinite(pSample->t) || !isfinite(pSample->taken))
        return 0;

    const JKZonePlayoutSample* pNewest = jkZonePlayout_Newest(p);
    if (pNewest)
    {
        double ahead = pSample->t - pNewest->t;
        if (ahead > JKZONEPLAYOUT_RESTART_MS || ahead < -JKZONEPLAYOUT_RESTART_MS)
        {
            // Start over, keeping the counts.
            uint32_t poses = p->poses, carried = p->carried, held = p->held, restarts = p->restarts;
            jkZonePlayout_Clear(p);
            p->poses = poses;
            p->carried = carried;
            p->held = held;
            p->restarts = restarts + 1;
            pNewest = NULL;
        }
        else if (ahead <= 0.0)
        {
            return 0;
        }
    }

    if (pNewest)
    {
        double gap = pSample->t - pNewest->t;
        p->aGaps[p->nextGap] = gap < JKZONEPLAYOUT_GAP_MAX_MS ? gap : JKZONEPLAYOUT_GAP_MAX_MS;
        p->nextGap = (p->nextGap + 1) % JKZONEPLAYOUT_GAPS;
        if (p->numGaps < JKZONEPLAYOUT_GAPS)
            p->numGaps++;
    }

    if (p->count == JKZONEPLAYOUT_SAMPLES)
    {
        p->first = (p->first + 1) % JKZONEPLAYOUT_SAMPLES;
        p->count--;
    }
    p->aSamples[(p->first + p->count) % JKZONEPLAYOUT_SAMPLES] = *pSample;
    p->count++;

    double offset = pSample->taken - pSample->t;
    p->aOffsets[p->nextOffset] = offset;
    p->nextOffset = (p->nextOffset + 1) % JKZONEPLAYOUT_SAMPLES;
    if (p->numOffsets < JKZONEPLAYOUT_SAMPLES)
        p->numOffsets++;

    // After a silence both halves are stale.
    if (!p->bBase || pSample->taken - p->baseSince >= 2.0 * JKZONEPLAYOUT_BASE_MS)
    {
        p->baseNow = p->basePrev = offset;
        p->baseSince = pSample->taken;
        p->bBase = 1;
    }
    else if (pSample->taken - p->baseSince >= JKZONEPLAYOUT_BASE_MS)
    {
        p->basePrev = p->baseNow;
        p->baseNow = offset;
        p->baseSince = pSample->taken;
    }
    else if (offset < p->baseNow)
    {
        p->baseNow = offset;
    }

    p->target = playout_Target(p);
    if (!p->bDelay)
    {
        p->delay = p->target;
        p->lastNow = pSample->taken;
        p->bDelay = 1;
    }
    return 1;
}

static float playout_Lerp(float a, float b, double f)
{
    return (float)(a + (b - a) * f);
}

static JKZonePlayoutVec playout_LerpVec(JKZonePlayoutVec a, JKZonePlayoutVec b, double f)
{
    JKZonePlayoutVec v;
    v.x = playout_Lerp(a.x, b.x, f);
    v.y = playout_Lerp(a.y, b.y, f);
    v.z = playout_Lerp(a.z, b.z, f);
    return v;
}

// The shorter way round from a to b.
static float playout_LerpAngle(float a, float b, double f)
{
    double d = fmod((double)b - (double)a, 360.0);
    if (d >= 180.0)
        d -= 360.0;
    else if (d < -180.0)
        d += 360.0;
    return (float)(a + d * f);
}

static void playout_Take(JKZonePlayoutPose* pOut, const JKZonePlayoutSample* s)
{
    pOut->pos = s->pos;
    pOut->angles = s->angles;
    pOut->vel = s->vel;
    pOut->headPitch = s->headPitch;
    pOut->sector = s->sector;
    pOut->sectorNext = -1;
    pOut->tBefore = s->t;
    pOut->tAfter = -1.0;
    pOut->physFlags = s->physFlags;
    pOut->attachFlags = s->attachFlags;
    pOut->warp = s->warp;
    pOut->carried = 0;
}

int jkZonePlayout_At(const JKZonePlayout* p, double t, JKZonePlayoutPose* pOut)
{
    if (!p->count)
        return 0;
    memset(pOut, 0, sizeof(*pOut));
    pOut->r = t;

    // The last update at or before t.
    int i = p->count - 1;
    while (i >= 0 && playout_Sample(p, i)->t > t)
        i--;

    if (i < 0)
    {
        // Before the oldest: there, as far as this game knows.
        playout_Take(pOut, playout_Sample(p, 0));
        return 1;
    }

    const JKZonePlayoutSample* a = playout_Sample(p, i);
    playout_Take(pOut, a);
    if (i == p->count - 1)
    {
        // Past the newest: on along its velocity for a while, then still.
        double since = t - a->t;
        if (since <= 0.0)
            return 1;
        pOut->carried = since <= JKZONEPLAYOUT_CARRY_MS ? 1 : 2;
        double secs = (since < JKZONEPLAYOUT_CARRY_MS ? since : JKZONEPLAYOUT_CARRY_MS) / 1000.0;
        pOut->pos.x = (float)(a->pos.x + a->vel.x * secs);
        pOut->pos.y = (float)(a->pos.y + a->vel.y * secs);
        pOut->pos.z = (float)(a->pos.z + a->vel.z * secs);
        if (pOut->carried == 2)
            pOut->vel.x = pOut->vel.y = pOut->vel.z = 0.0f;
        return 1;
    }

    const JKZonePlayoutSample* b = playout_Sample(p, i + 1);
    pOut->sectorNext = b->sector;
    pOut->tAfter = b->t;
    // Never across a jump: there until the update after it.
    if (b->warp != a->warp)
        return 1;

    double f = (t - a->t) / (b->t - a->t);
    pOut->pos = playout_LerpVec(a->pos, b->pos, f);
    pOut->vel = playout_LerpVec(a->vel, b->vel, f);
    // Added: after a stop the next sample can have the same XY as the
    // last moving one. Let the feet stop there too. Keep exact samples,
    // starts, height changes and any actual horizontal travel intact.
    if (f > 0.0 && a->attachFlags && a->attachFlags == b->attachFlags
        && a->pos.x == b->pos.x && a->pos.y == b->pos.y
        && b->vel.x == 0.0f && b->vel.y == 0.0f)
    {
        pOut->vel.x = pOut->vel.y = 0.0f;
    }
    pOut->angles.x = playout_LerpAngle(a->angles.x, b->angles.x, f);
    pOut->angles.y = playout_LerpAngle(a->angles.y, b->angles.y, f);
    pOut->angles.z = playout_LerpAngle(a->angles.z, b->angles.z, f);
    pOut->headPitch = playout_Lerp(a->headPitch, b->headPitch, f);
    return 1;
}

int jkZonePlayout_Pose(JKZonePlayout* p, double now, JKZonePlayoutPose* pOut)
{
    if (!p->count)
        return 0;

    double elapsed = now - p->lastNow;
    if (elapsed < 0.0)
        elapsed = 0.0;
    p->lastNow = now;

    // Toward the target, unseen. One that has to shrink a lot jumps (a new,
    // quicker route).
    double off = p->target - p->delay;
    if (off > 0.0)
        p->delay += JKZONEPLAYOUT_GROW * elapsed < off ? JKZONEPLAYOUT_GROW * elapsed : off;
    else if (off <= -JKZONEPLAYOUT_JUMP_MS)
        p->delay = p->target;
    else if (off < 0.0)
        p->delay -= JKZONEPLAYOUT_SHRINK * elapsed < -off ? JKZONEPLAYOUT_SHRINK * elapsed : -off;

    // Never further past the newest update than it's carried on: the player
    // holds still there until more come, and the delay grows by as long. So
    // the moment drawn never goes back.
    double r = now - p->delay;
    double rMax = jkZonePlayout_Newest(p)->t + JKZONEPLAYOUT_CARRY_MS;
    int bHeld = 0;
    if (r > rMax)
    {
        r = rMax;
        p->delay = now - r;
        bHeld = 1;
    }

    jkZonePlayout_At(p, r, pOut);
    if (bHeld)
        pOut->carried = 2;
    p->poses++;
    if (pOut->carried == 1)
        p->carried++;
    else if (pOut->carried == 2)
        p->held++;
    return 1;
}

double jkZonePlayout_Buffer(const JKZonePlayout* p)
{
    return p->bDelay ? p->delay - playout_Base(p) : 0.0;
}

int jkZonePlayout_MustHold(const JKZonePlayoutHolds* h, double t, double r)
{
    return h->count > 0 || !(t <= r);
}

int jkZonePlayout_Hold(JKZonePlayoutHolds* h, double t, double now, const void* pData, int len)
{
    if (len < 0 || len > JKZONEPLAYOUT_HOLD_BYTES || h->count == JKZONEPLAYOUT_HOLDS)
        return 0;
    JKZonePlayoutHeld* pHeld = &h->aHeld[(h->first + h->count) % JKZONEPLAYOUT_HOLDS];
    pHeld->t = t;
    pHeld->since = now;
    pHeld->len = len;
    memcpy(pHeld->data, pData, len);
    h->count++;
    return 1;
}

int jkZonePlayout_TakeHeld(JKZonePlayoutHolds* h, double r, double now, JKZonePlayoutHeld* pOut)
{
    if (!h->count)
        return 0;
    const JKZonePlayoutHeld* pHeld = &h->aHeld[h->first];
    if (!(pHeld->t <= r) && !(now - pHeld->since >= JKZONEPLAYOUT_HOLD_MS))
        return 0;
    *pOut = *pHeld;
    h->first = (h->first + 1) % JKZONEPLAYOUT_HOLDS;
    h->count--;
    return 1;
}
