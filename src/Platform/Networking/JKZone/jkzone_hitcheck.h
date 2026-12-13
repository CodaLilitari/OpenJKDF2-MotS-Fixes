#ifndef _PLATFORM_NETWORKING_JKZONE_JKZONE_HITCHECK_H
#define _PLATFORM_NETWORKING_JKZONE_JKZONE_HITCHECK_H

// The check a hit claim has to pass before its damage counts, in a match
// played by Hit what you see (jkzone_hits.c). The game that made an
// attack says what it hit; the target's game checks that against its record
// of where its own player was. This file has no engine state, so it can be
// tested on its own (test/jkzone_hitcheck_test.c) and run by anything that
// has a record and a claim. Times are in ms on one clock, distances in JKU.
//
// Transcribed from tristamus' jkdf2mp browser build
// (stdComm_WSRelayHitCheck.h/.c, 0BSD), under this backend's names: browser
// and desktop games have to check claims alike.

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct JKZoneHitVec
{
    float x, y, z;
} JKZoneHitVec;

// Where the player was at the end of a frame. Each death starts a new life.
typedef struct JKZoneHitSpot
{
    double t;
    JKZoneHitVec pos;
    uint32_t life;
    int alive;
} JKZoneHitSpot;

// About 2 s, however fast the game runs (jkZoneHit_Record keeps
// spots at least 4 ms apart).
#define JKZONEHIT_RECORD_LEN (512)

typedef struct JKZoneHitRecord
{
    JKZoneHitSpot aSpots[JKZONEHIT_RECORD_LEN];
    int next;
    int count;
    double respawnAt;       // first live spot after the last death, even after it rolls out
} JKZoneHitRecord;

void jkZoneHit_ClearRecord(JKZoneHitRecord* pRecord);
void jkZoneHit_Record(JKZoneHitRecord* pRecord, double t, JKZoneHitVec pos, uint32_t life, int alive);

// The closest the player came to pos between tFrom and tTo while alive in
// life, taking the path between two frames as a straight line. -1 if the
// record has no part of that life in the window. *pAt: when.
float jkZoneHit_Closest(const JKZoneHitRecord* pRecord, double tFrom, double tTo, uint32_t life, JKZoneHitVec pos, double* pAt);

// What made the hit.
#define JKZONEHIT_SABER (1)
#define JKZONEHIT_SHOT (2)
#define JKZONEHIT_SPLASH (3)

typedef struct JKZoneHitClaim
{
    int source;             // JKZONEHIT_SABER, _SHOT or _SPLASH
    float damage;
    JKZoneHitVec target;   // where the attacker's game showed this player
    JKZoneHitVec attacker; // where the attacker was
    JKZoneHitVec blast;    // where a blast went off
} JKZoneHitClaim;

// What the target's game knows of the attack, from the attacker's swing or
// fire message.
typedef struct JKZoneHitAttack
{
    int known;              // it got that message from the claim's sender
    double at;              // when
    float maxDamage;        // the most the swing, shot or blast can do
    JKZoneHitVec from;     // a shot: where it was fired from. A swing: where
                            // this game shows the attacker now
    float bladeLength;      // a swing
    float speed;            // a shot: how fast it was fired, JKU/s
    float range;            // a shot that hits at once: how far it reaches
    float gravity;          // a shot that falls: the level's, JKU/s/s
    float blastRange;       // a blast
} JKZoneHitAttack;

// Why a claim was turned down. The receipt to the attacker says so.
#define JKZONEHIT_OK (0)
#define JKZONEHIT_DEAD (1)         // the player is dead
#define JKZONEHIT_NOT_THERE (2)    // never near there in the window
#define JKZONEHIT_LATE (3)         // nothing of this life in the window:
                                    // died since, or older than the reach
#define JKZONEHIT_UNKNOWN (4)      // no such swing or shot from the sender
#define JKZONEHIT_OUT_OF_REACH (5) // the attacker couldn't have reached
#define JKZONEHIT_REPEAT (6)       // that attack already counted
#define JKZONEHIT_BAD (7)          // nonsense numbers

// How close to the record the target has to be, and how near the attacker
// has to be to where this game shows them, for a saber.
#define JKZONEHIT_TOLERANCE (0.2f)
#define JKZONEHIT_SABER_SLACK (0.3f)
#define JKZONEHIT_ATTACKER_SLACK (1.0f)
#define JKZONEHIT_SHOT_SLACK (0.5f)
// The window starts this long before the target's update the attacker had
// on screen was sent: the frame it was made in, and the way other players'
// games steer toward each update.
#define JKZONEHIT_UPDATE_SLACK_MS (100.0)
// A shot's flight time is taken as the time between its fire message and the
// claim arriving, which jitter can stretch.
#define JKZONEHIT_FLIGHT_SLACK_MS (100.0)

typedef struct JKZoneHitVerdict
{
    int result;             // JKZONEHIT_OK or why not
    float damage;           // what to apply: the claim's, at most maxDamage
    float distance;         // closest the player came to where it was shown, -1 if never
    double at;              // when
} JKZoneHitVerdict;

// The start of the window a claim is checked in: from when the target's
// update the attacker had on screen was sent (tSent, < 0 if unknown), less
// JKZONEHIT_UPDATE_SLACK_MS, and never more than reachMs back.
double jkZoneHit_WindowFrom(double now, double reachMs, double tSent);

// Checks a claim against the record, between windowFrom and now. The player
// is in their life `life`, alive or not (aliveNow). Whether the attack
// already counted is the caller's to say (jkZoneHit_Seen).
JKZoneHitVerdict jkZoneHit_Check(const JKZoneHitRecord* pRecord, uint32_t life, int aliveNow,
                                           const JKZoneHitClaim* pClaim, const JKZoneHitAttack* pAttack,
                                           double now, double windowFrom);

// As Check, between windowFrom and windowTo: a claim that names the moment
// the attacker's game drew the player at, checked between the player's
// updates it drew them from.
JKZoneHitVerdict jkZoneHit_CheckIn(const JKZoneHitRecord* pRecord, uint32_t life, int aliveNow,
                                             const JKZoneHitClaim* pClaim, const JKZoneHitAttack* pAttack,
                                             double now, double windowFrom, double windowTo);

// Only whether the player was where another game showed them (target),
// between windowFrom and windowTo in life `life`: the last of the claim's
// checks, and all there is to check of a targeted Force power, which that
// game aimed at the player where it showed them. JKZONEHIT_OK,
// JKZONEHIT_NOT_THERE, JKZONEHIT_LATE or JKZONEHIT_BAD; no damage.
JKZoneHitVerdict jkZoneHit_CheckThere(const JKZoneHitRecord* pRecord, uint32_t life, JKZoneHitVec target,
                                                double windowFrom, double windowTo);

// A claim that names a moment: the attacker's game drew the player at r (on
// the player's game's clock, as now is), between the player's updates
// beforeMs before it and afterMs after it (< 0: none, it carried them on
// past the newest). The window to check (CheckIn) is from the update before
// to the one after, or to r, with JKZONEHIT_MOMENT_SLACK_MS either side for
// rounding.
//
// JKZONEHIT_OK; JKZONEHIT_LATE when r is further back than the reach,
// which the caller checks as a claim without a moment, never further back
// than the reach (WindowFrom); or JKZONEHIT_BAD (r ahead of now by more
// than JKZONEHIT_MOMENT_AHEAD_MS, or nonsense).
#define JKZONEHIT_MOMENT_SLACK_MS (1.0)
#define JKZONEHIT_MOMENT_AHEAD_MS (50.0)
int jkZoneHit_MomentWindow(double now, double reachMs, double r, double beforeMs, double afterMs,
                                    double* pFrom, double* pTo);

// A moment past the reach can still count anywhere in the reach, but
// not if the player has since come back to life.
int jkZoneHit_CanWiden(const JKZoneHitRecord* pRecord, double r);

// Attacks that already counted on this player, by attacker, kind and number,
// for 5 s. Seen: how many times one did (a blast's explosions each can).
#define JKZONEHIT_SEEN_LEN (128)
#define JKZONEHIT_SEEN_MS (5000.0)

typedef struct JKZoneHitSeen
{
    struct
    {
        double t;
        int attacker;
        int source;
        uint32_t attack;
    } aSeen[JKZONEHIT_SEEN_LEN];
    int next;
} JKZoneHitSeen;

void jkZoneHit_ClearSeen(JKZoneHitSeen* pSeen);
int jkZoneHit_Seen(const JKZoneHitSeen* pSeen, double now, int attacker, int source, uint32_t attack);
void jkZoneHit_AddSeen(JKZoneHitSeen* pSeen, double now, int attacker, int source, uint32_t attack);

#ifdef __cplusplus
}
#endif

#endif // _PLATFORM_NETWORKING_JKZONE_JKZONE_HITCHECK_H
