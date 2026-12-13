#include "jkzone_hitcheck.h"

#include <math.h>
#include <string.h>

void jkZoneHit_ClearRecord(JKZoneHitRecord* pRecord)
{
    memset(pRecord, 0, sizeof(*pRecord));
}

void jkZoneHit_Record(JKZoneHitRecord* pRecord, double t, JKZoneHitVec pos, uint32_t life, int alive)
{
    if (pRecord->count)
    {
        JKZoneHitSpot* pLast = &pRecord->aSpots[(pRecord->next + JKZONEHIT_RECORD_LEN - 1) % JKZONEHIT_RECORD_LEN];
        if (t < pLast->t)
            return;

        if (!pLast->alive && alive)
            pRecord->respawnAt = t;

        // While the last spot is within 4 ms of the one before it, a frame
        // moves it instead of adding one, so a fast game keeps as long a
        // record as a slow one.
        if (pRecord->count > 1)
        {
            JKZoneHitSpot* pPrev = &pRecord->aSpots[(pRecord->next + JKZONEHIT_RECORD_LEN - 2) % JKZONEHIT_RECORD_LEN];
            if (pLast->t - pPrev->t < 4.0
                && pLast->life == life && pLast->alive == !!alive && pPrev->life == life && pPrev->alive == !!alive)
            {
                pLast->t = t;
                pLast->pos = pos;
                return;
            }
        }
    }

    JKZoneHitSpot* pSpot = &pRecord->aSpots[pRecord->next];
    pSpot->t = t;
    pSpot->pos = pos;
    pSpot->life = life;
    pSpot->alive = !!alive;
    pRecord->next = (pRecord->next + 1) % JKZONEHIT_RECORD_LEN;
    if (pRecord->count < JKZONEHIT_RECORD_LEN)
        pRecord->count++;
}

static float jkzonehit_Dist(JKZoneHitVec a, JKZoneHitVec b)
{
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return sqrtf(dx*dx + dy*dy + dz*dz);
}

static JKZoneHitVec jkzonehit_Lerp(JKZoneHitVec a, JKZoneHitVec b, double f)
{
    JKZoneHitVec v;
    v.x = (float)(a.x + (b.x - a.x) * f);
    v.y = (float)(a.y + (b.y - a.y) * f);
    v.z = (float)(a.z + (b.z - a.z) * f);
    return v;
}

static int jkzonehit_IsFinite(JKZoneHitVec v)
{
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

// Where along a to b (0 to 1) is closest to p.
static double jkzonehit_ClosestAlong(JKZoneHitVec a, JKZoneHitVec b, JKZoneHitVec p)
{
    double ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
    double len2 = ux*ux + uy*uy + uz*uz;
    if (len2 <= 0.0)
        return 0.0;
    double f = ((p.x - a.x)*ux + (p.y - a.y)*uy + (p.z - a.z)*uz) / len2;
    return f < 0.0 ? 0.0 : f > 1.0 ? 1.0 : f;
}

float jkZoneHit_Closest(const JKZoneHitRecord* pRecord, double tFrom, double tTo, uint32_t life, JKZoneHitVec pos, double* pAt)
{
    float best = -1.0f;
    double bestAt = 0.0;
    int n = pRecord->count;
    int first = (pRecord->next + JKZONEHIT_RECORD_LEN - n) % JKZONEHIT_RECORD_LEN;

    for (int i = 0; i < n; i++)
    {
        const JKZoneHitSpot* pA = &pRecord->aSpots[(first + i) % JKZONEHIT_RECORD_LEN];
        if (!pA->alive || pA->life != life || pA->t > tTo)
            continue;

        const JKZoneHitSpot* pB = NULL;
        if (i + 1 < n)
        {
            pB = &pRecord->aSpots[(first + i + 1) % JKZONEHIT_RECORD_LEN];
            if (!pB->alive || pB->life != life || pB->t <= pA->t)
                pB = NULL;
        }

        JKZoneHitVec a = pA->pos, b = pA->pos;
        double ta = pA->t, tb = pA->t;
        if (pB)
        {
            // The part of the way to the next spot that's in the window.
            if (pB->t < tFrom)
                continue;
            double span = pB->t - pA->t;
            if (ta < tFrom)
            {
                a = jkzonehit_Lerp(pA->pos, pB->pos, (tFrom - pA->t) / span);
                ta = tFrom;
            }
            b = pB->pos;
            tb = pB->t;
            if (tb > tTo)
            {
                b = jkzonehit_Lerp(pA->pos, pB->pos, (tTo - pA->t) / span);
                tb = tTo;
            }
        }
        else if (pA->t < tFrom)
        {
            // The last spot of a life, or the newest one: the player stayed
            // there as far as this record knows, which only counts for the
            // newest.
            if (i + 1 < n)
                continue;
            ta = tb = tFrom;
        }

        double f = jkzonehit_ClosestAlong(a, b, pos);
        JKZoneHitVec p = jkzonehit_Lerp(a, b, f);
        float d = jkzonehit_Dist(p, pos);
        if (best < 0.0f || d < best)
        {
            best = d;
            bestAt = ta + (tb - ta) * f;
        }
    }

    if (pAt)
        *pAt = bestAt;
    return best;
}

double jkZoneHit_WindowFrom(double now, double reachMs, double tSent)
{
    double from = now - reachMs;
    if (tSent >= 0.0 && tSent - JKZONEHIT_UPDATE_SLACK_MS > from)
        from = tSent - JKZONEHIT_UPDATE_SLACK_MS;
    return from > now ? now : from;
}

JKZoneHitVerdict jkZoneHit_Check(const JKZoneHitRecord* pRecord, uint32_t life, int aliveNow,
                                           const JKZoneHitClaim* pClaim, const JKZoneHitAttack* pAttack,
                                           double now, double windowFrom)
{
    return jkZoneHit_CheckIn(pRecord, life, aliveNow, pClaim, pAttack, now, windowFrom, now);
}

JKZoneHitVerdict jkZoneHit_CheckIn(const JKZoneHitRecord* pRecord, uint32_t life, int aliveNow,
                                             const JKZoneHitClaim* pClaim, const JKZoneHitAttack* pAttack,
                                             double now, double windowFrom, double windowTo)
{
    JKZoneHitVerdict v;
    v.result = JKZONEHIT_OK;
    v.damage = pClaim->damage;
    v.distance = -1.0f;
    v.at = 0.0;

    if (!isfinite(pClaim->damage) || pClaim->damage <= 0.0f || pClaim->damage > 100000.0f
        || !jkzonehit_IsFinite(pClaim->target) || !jkzonehit_IsFinite(pClaim->attacker) || !jkzonehit_IsFinite(pClaim->blast)
        || (pClaim->source != JKZONEHIT_SABER && pClaim->source != JKZONEHIT_SHOT && pClaim->source != JKZONEHIT_SPLASH))
    {
        v.result = JKZONEHIT_BAD;
        return v;
    }
    if (!aliveNow)
    {
        v.result = JKZONEHIT_DEAD;
        return v;
    }
    if (!pAttack->known)
    {
        v.result = JKZONEHIT_UNKNOWN;
        return v;
    }

    // Could the attacker have made that hit?
    if (pClaim->source == JKZONEHIT_SABER)
    {
        if (jkzonehit_Dist(pClaim->attacker, pClaim->target) > pAttack->bladeLength + JKZONEHIT_SABER_SLACK
            || jkzonehit_Dist(pClaim->attacker, pAttack->from) > JKZONEHIT_ATTACKER_SLACK)
        {
            v.result = JKZONEHIT_OUT_OF_REACH;
            return v;
        }
    }
    else
    {
        // A shot gets no farther from where it was fired than its speed and
        // the level's gravity take it in the time since.
        double secs = (now - pAttack->at + JKZONEHIT_FLIGHT_SLACK_MS) / 1000.0;
        if (secs < 0.0)
            secs = 0.0;
        double reach = pAttack->range + pAttack->speed * secs + 0.5 * pAttack->gravity * secs * secs + JKZONEHIT_SHOT_SLACK;
        JKZoneHitVec at = pClaim->source == JKZONEHIT_SPLASH ? pClaim->blast : pClaim->target;
        if (jkzonehit_Dist(pAttack->from, at) > reach)
        {
            v.result = JKZONEHIT_OUT_OF_REACH;
            return v;
        }
        if (pClaim->source == JKZONEHIT_SPLASH
            && jkzonehit_Dist(pClaim->blast, pClaim->target) > pAttack->blastRange + JKZONEHIT_TOLERANCE)
        {
            v.result = JKZONEHIT_OUT_OF_REACH;
            return v;
        }
    }

    // Was the player there, as the attacker's game showed them?
    JKZoneHitVerdict there = jkZoneHit_CheckThere(pRecord, life, pClaim->target, windowFrom, windowTo);
    v.result = there.result;
    v.distance = there.distance;
    v.at = there.at;
    if (v.result != JKZONEHIT_OK)
        return v;

    if (pAttack->maxDamage > 0.0f && v.damage > pAttack->maxDamage)
        v.damage = pAttack->maxDamage;
    return v;
}

JKZoneHitVerdict jkZoneHit_CheckThere(const JKZoneHitRecord* pRecord, uint32_t life, JKZoneHitVec target,
                                                double windowFrom, double windowTo)
{
    JKZoneHitVerdict v;
    v.result = JKZONEHIT_OK;
    v.damage = 0.0f;
    v.distance = -1.0f;
    v.at = 0.0;

    if (!jkzonehit_IsFinite(target) || !isfinite(windowFrom) || !isfinite(windowTo))
    {
        v.result = JKZONEHIT_BAD;
        return v;
    }
    v.distance = jkZoneHit_Closest(pRecord, windowFrom, windowTo, life, target, &v.at);
    if (v.distance < 0.0f)
        v.result = JKZONEHIT_LATE;
    else if (v.distance > JKZONEHIT_TOLERANCE)
        v.result = JKZONEHIT_NOT_THERE;
    return v;
}

int jkZoneHit_MomentWindow(double now, double reachMs, double r, double beforeMs, double afterMs,
                                    double* pFrom, double* pTo)
{
    if (!isfinite(r) || !isfinite(beforeMs) || !isfinite(afterMs) || beforeMs < 0.0 || r > now + JKZONEHIT_MOMENT_AHEAD_MS)
        return JKZONEHIT_BAD;
    if (now - r > reachMs)
        return JKZONEHIT_LATE;
    *pFrom = r - beforeMs - JKZONEHIT_MOMENT_SLACK_MS;
    *pTo = (afterMs < 0.0 ? r : r + afterMs) + JKZONEHIT_MOMENT_SLACK_MS;
    return JKZONEHIT_OK;
}

int jkZoneHit_CanWiden(const JKZoneHitRecord* pRecord, double r)
{
    return !pRecord->respawnAt || r + JKZONEHIT_MOMENT_SLACK_MS >= pRecord->respawnAt;
}

void jkZoneHit_ClearSeen(JKZoneHitSeen* pSeen)
{
    memset(pSeen, 0, sizeof(*pSeen));
}

int jkZoneHit_Seen(const JKZoneHitSeen* pSeen, double now, int attacker, int source, uint32_t attack)
{
    int times = 0;
    for (int i = 0; i < JKZONEHIT_SEEN_LEN; i++)
    {
        if (pSeen->aSeen[i].attack == attack && pSeen->aSeen[i].attacker == attacker && pSeen->aSeen[i].source == source
            && pSeen->aSeen[i].t > 0.0 && now - pSeen->aSeen[i].t <= JKZONEHIT_SEEN_MS)
            times++;
    }
    return times;
}

void jkZoneHit_AddSeen(JKZoneHitSeen* pSeen, double now, int attacker, int source, uint32_t attack)
{
    pSeen->aSeen[pSeen->next].t = now > 0.0 ? now : 1e-3;
    pSeen->aSeen[pSeen->next].attacker = attacker;
    pSeen->aSeen[pSeen->next].source = source;
    pSeen->aSeen[pSeen->next].attack = attack;
    pSeen->next = (pSeen->next + 1) % JKZONEHIT_SEEN_LEN;
}
