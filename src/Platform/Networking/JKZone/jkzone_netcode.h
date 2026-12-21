#ifndef _PLATFORM_NETWORKING_JKZONE_JKZONE_NETCODE_H
#define _PLATFORM_NETWORKING_JKZONE_JKZONE_NETCODE_H

// Hit what you see, the hit rules a JK Zone host can pick instead of Classic,
// as the engine calls it. The game that made an attack decides what it hit,
// by what its player saw, and the target's game checks each hit before it
// counts (jkzone_hits.c, jkzone_hitcheck.h). Between two games that both have
// it, each draws the other players from a short buffer of their time-stamped
// updates (jkzone_motion.c, jkzone_playout.h), and their swing, animation and
// sound messages wait to play until the moment drawn gets to them.
//
// Transcribed from tristamus' jkdf2mp browser build (stdComm_WSRelay.h and
// stdComm_WSRelayHits.c, ...Motion.c, 0BSD), so desktop and browser games in
// one match play by the same rules with each other: the messages, their
// layouts and the hello versions are the browser build's. What the desktop
// build leaves out: the browser's hit ledger and its ?netstats panel,
// watching a match, private duels and the scripted test player.
//
// Everything here does nothing unless JK Zone is the connection and this game
// is in a match there (stdComm_JKZone_InMatch): Valve GNS games play as
// before.

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef PLATFORM_JKZONE

// The rules a match plays by: the host's choice, on its host screen.
#define STDCOMM_JKZONE_HITS_CLASSIC (0)
#define STDCOMM_JKZONE_HITS_HWYS (1)

// How far back a claim can reach, in ms.
#define STDCOMM_JKZONE_REACH_MIN (150)
#define STDCOMM_JKZONE_REACH_MAX (500)
#define STDCOMM_JKZONE_REACH_DEFAULT (300)

// A host lists its rules in its lobby entry: guidInstance.c is this, and
// guidInstance.d the rules, with the reach in ms from bit 8. The lobby and
// older games ignore both.
#define STDCOMM_JKZONE_HITS_ENTRY_MAGIC (0x4A4B4852) // "JKHR"

// The engine message the rules' messages go in, past DSS_MAX: 'J' 'C'.
// Older engines ignore it.
#define STDCOMM_JKZONE_HITS_MSG (0x434A)

// Why a claim was turned down, past jkzone_hitcheck.h's reasons: this game
// doesn't play by claims with the sender.
#define STDCOMM_JKZONE_HITS_NOT_PLAYING (8)

// Another game's shot starts where its shooter was when this game's copy of
// the shooter is farther than this from there, in JKU.
#define STDCOMM_JKZONE_SHOT_START_SLACK (0.3)

// Kinds of hit, as claims name them.
#define STDCOMM_JKZONE_KIND_SABER (1)
#define STDCOMM_JKZONE_KIND_SHOT (2)
#define STDCOMM_JKZONE_KIND_SPLASH (3)
#define STDCOMM_JKZONE_KIND_FORCE (4)
#define STDCOMM_JKZONE_KIND_OTHER (5)

// A claim named no moment; named the moment the attacker's game drew the
// player at, and was checked there; or named one further back than the
// reach, so was checked as a claim without one.
#define STDCOMM_JKZONE_MOMENT_NONE (0)
#define STDCOMM_JKZONE_MOMENT_AT (1)
#define STDCOMM_JKZONE_MOMENT_PAST_REACH (2)

// The host's settings (jkGuiNetHost), which it plays by when it hosts on JK
// Zone: Classic unless it picks Hit what you see.
extern int stdComm_JKZone_bClassicHits;
extern int stdComm_JKZone_hitReachMs;

int stdComm_JKZone_ClampReach(int reachMs);

// This match's rules, and the reach. A new session starts Classic, until the
// host's entry or hello says otherwise.
void stdComm_JKZone_SetHitRules(int rules, int reachMs);
int stdComm_JKZone_GetHitRules(int* pReachMs);
void stdComm_JKZone_ResetHits();

// ---- The connection's side (stdComm_JKZone.cpp).

// Whether this game is in a match on JK Zone: hosting, or joined and welcomed
// into the level, with its player in it.
int stdComm_JKZone_InMatch();

// The clock all of this is on: ms, steady, this game's own.
double stdComm_JKZone_Now();

// The number the game packet being handled came with on the fast lane, if it
// did (returns 1).
int stdComm_JKZone_RecvSeq(uint32_t* pSeq);

// When this game sent player toId its position update numbered seq, on
// stdComm_JKZone_Now's clock, or -1 if it doesn't know.
double stdComm_JKZone_SeqSentAt(int toId, uint32_t seq);

// Player netId's clock less this game's, in ms, NaN if unknown: measured the
// way NTP does, with the browser build's pings (netstats.js's frames), while
// this game asks for it (SyncClock).
void stdComm_JKZone_SyncClock(int netId, int bOn);
double stdComm_JKZone_ClockOffset(int netId);

// ---- Claims (jkzone_hits.c).

// A hit on player pVictim from pSource, before sithThing_DamageThing applies
// it. Returns 1 if this game leaves it to the attacker's game, which sends a
// claim for it: the hit only shows here. When this game's own attack hit
// another player, it claims the hit, and the hit shows here as before (0).
int stdComm_JKZone_ClaimHit(SithThing* pVictim, SithThing* pSource, flex_t damage, int damageType);

// Targeted Force powers: the cog message a power aimed at another player
// sends their game (SkillTarget, sithDSSCog_SendMessage). ForceMoment: the
// STDCOMM_JKZONE_FORCE_BYTES that go after it, into pOut, while this game
// draws pVictim from their timed updates in a match played by Hit what you
// see: the moment it drew them at and where (0: none). ForceTakes: whether
// one on this game's player pVictim from pSource, with those bytes, plays (1)
// or is turned down (0), by where its player was then. ForceDone: after it
// played.
#define STDCOMM_JKZONE_FORCE_BYTES (24)
int stdComm_JKZone_ForceMoment(SithThing* pVictim, uint8_t* pOut);
int stdComm_JKZone_ForceTakes(SithThing* pVictim, SithThing* pSource, const uint8_t* pData);
void stdComm_JKZone_ForceDone();

// Each saber swing a player starts (jkEnableSaber) gets a number, which the
// message that turns their blade on in the other games carries
// (DSS_JKENABLESABER), after what the original sends. Set: the number from
// that message, 0 if it had none. OwnSwingAt: when this game's own player
// last swung, on the motion clock.
void stdComm_JKZone_NewSwing(SithThing* pPlayer);
void stdComm_JKZone_SetSwing(SithThing* pPlayer, uint32_t swing);
uint32_t stdComm_JKZone_GetSwing(SithThing* pPlayer);
double stdComm_JKZone_OwnSwingAt();

void stdComm_JKZone_ResetSwings();

// The kind of a hit by pSource with damageType (STDCOMM_JKZONE_KIND_*).
int stdComm_JKZone_HitKind(SithThing* pSource, int damageType);

// What happened to a hit between players: under the Classic rules each game
// decides the hits on its own player; under Hit what you see the attacker's
// game claims them, and the target's game can turn a claim down.
#define STDCOMM_JKZONE_HIT (1)
#define STDCOMM_JKZONE_BLOCK (2)
#define STDCOMM_JKZONE_DEAD (3)
#define STDCOMM_JKZONE_TURNED_DOWN (4)

// A hit on player pVictim from pSource (a player, or their shot, explosion or
// Force power), before the victim's game applies its damage or a block. For
// a hit on this game's own player, which it decides, the attacker's game
// gets a receipt: the browser build's hit ledger (netstats.js) matches its
// player's hits with them. NoteHitBy: for a hit whose source no longer leads
// back to its attacker (a bolt a ready saber turns away is the blocker's
// from then on). NoteTurnedDown: a claim this game turned down, or found its
// player dead for, and why. NoteTargeted: a targeted Force power this game
// checked (ForceTakes), which played or was turned down.
void stdComm_JKZone_NoteHit(SithThing* pVictim, SithThing* pSource, flex_t damage, int damageType, int outcome);
void stdComm_JKZone_NoteHitBy(SithThing* pVictim, SithThing* pAttacker, SithThing* pSource, flex_t damage, int damageType, int outcome);
void stdComm_JKZone_NoteTurnedDown(int otherId, int kind, int outcome, flex_t damage, uint32_t attack, int reason, float distance, int moment, float ageMs);
void stdComm_JKZone_NoteTargeted(int otherId, int outcome, int reason, float distance, int moment, float ageMs);

// While a claim's damage is applied: the kind and attack number for its
// receipt, how close the player came to where the claim showed them, how it
// named the moment (STDCOMM_JKZONE_MOMENT_*), and how far back that was (ms,
// -1 without one).
int stdComm_JKZone_ApplyingClaim(int* pKind, uint32_t* pAttack, float* pDistance, int* pMoment, float* pAgeMs);
// Whether this game claims its hits on player pPlayer, and so decides its
// blocks against them too.
int stdComm_JKZone_ClaimsTo(SithThing* pPlayer);
// Whether a hit or block on this game's player by pSource is the attacker's
// game's to decide.
int stdComm_JKZone_DecidedElsewhere(SithThing* pSource, int damageType);
// While a targeted Force power this game checked takes effect.
int stdComm_JKZone_ApplyingForce();

// The receipt itself, to player otherId's game (stdComm_JKZone.cpp): the
// browser build's netstats.js RECEIPT frame.
void stdComm_JKZone_SendReceipt(int otherId, int kind, int outcome, float damage, int flags, uint32_t attack, int why, float distance);

// What other players' games tell this one about their attacks: a swing
// (DSS_JKENABLESABER: its number, damage and blade length; noted once, so
// again is nothing), a shot (sithDSSThing_ProcessFire: where it was fired
// from, its guid, how its game scaled it, and how far along its path it
// starts, in s), and their position updates (sithDSSThing_ProcessPos), from
// player fromNetId.
void stdComm_JKZone_NoteSwing(SithThing* pPlayer, uint32_t swing, flex_t damage, flex_t bladeLength);
void stdComm_JKZone_NoteShot(SithThing* pTemplate, const rdVector3* pFirePos, int guid, flex_t scale, int scaleFlags, flex_t secsAhead);
void stdComm_JKZone_NotePos(SithThing* pThing, int fromNetId);

// An explosion made by pWeapon (sithWeapon_CreateWeaponExplosion), so a hit
// by its blast is known by the shot's guid. MakingBlast: pWeapon's blast is
// being made (NULL: no longer), and the one before, which it returns, when
// that's done. NoteBlastPart: pThing was made in turn
// (sithThing_CreateThingAtPos's creatething): if it's an explosion, it's the
// shot's blast too.
void stdComm_JKZone_NoteBlast(SithThing* pExplosion, SithThing* pWeapon);
SithThing* stdComm_JKZone_MakingBlast(SithThing* pWeapon);
void stdComm_JKZone_NoteBlastPart(SithThing* pThing);

// Whether player pBlocker's saber turning pWeapon away here is another
// game's to decide (the one that fired it), which then says so.
int stdComm_JKZone_BlockDecidedElsewhere(SithThing* pWeapon, SithThing* pBlocker);

// Whether another player is in the fire wait after their last swing, as their
// game said: until it's over, their saber turns no bolt away, as a game's own
// player's doesn't (sithWeapon_fireWait).
int stdComm_JKZone_InFireWait(SithThing* pPlayer);

// A saber turned pWeapon away (sithWeapon_HitHandler). If this game fired
// it, the others' copies follow its new path.
void stdComm_JKZone_BoltTurned(SithThing* pWeapon, SithThing* pBlocker);

// pBy sets charge pWeapon off: it goes off in fuseMs. Returns 0 if another
// game says when, which this one then hears.
int stdComm_JKZone_ArmCharge(SithThing* pWeapon, SithThing* pBy, int fuseMs);

// Where another game's shot starts here (sithDSSThing_ProcessFire), from
// where its shooter was: returns 1 with the place and its sector when this
// game's copy of the shooter is too far from there.
int stdComm_JKZone_ShotStart(SithThing* pShooter, int guid, const rdVector3* pShooterPos, rdVector3* pOutPos, SithSector** ppOutSector);

// A shot's id in every game (its guid) while another game's shot is made here
// (sithDSSThing_ProcessFire), which sithWeapon_WeaponFireProjectile gives it
// as it's made, since it can hit at once. 0 otherwise.
extern int stdComm_JKZone_fireGuid;

// A message of the rules' own (sithMessage_ProcessMessages), each frame's
// end (sithMain), and after a fire message, so claims for what a shot hit as
// it was made go after it (sithDSSThing_FireProjectile).
void stdComm_JKZone_ProcessHits(SithMessage* pMsg);
void stdComm_JKZone_HitsFrame();
void stdComm_JKZone_FlushHits();

// Whether this game and player slot's draw each other from buffers of their
// timed updates: both play Hit what you see, and both games have it (hello
// version 2 or later).
int stdComm_JKZone_MotionWith(int slot);

// The hello version this game and player slot's agreed on (the lower of the
// two), or 0 if their game hasn't said hello: a build from before Hit what
// you see, or not yet.
int stdComm_JKZone_HelloWith(int slot);

// Where this game's player is at t on the motion clock, for the record
// claims are checked against: each physics step, and each frame's end.
void stdComm_JKZone_RecordOwn(double t);

// ---- Smooth, time-stamped motion (jkzone_motion.c).

// The motion clock: the time of the physics state this game is at, in ms on
// stdComm_JKZone_Now's clock.
double stdComm_JKZone_MotionNow();
void stdComm_JKZone_ResetMotion();

// Each frame, before its physics steps, and each step, before things move
// (sithMain).
void stdComm_JKZone_MotionFrame(int numSteps);
void stdComm_JKZone_MotionStep();

// This game's own position update, built in sithComm_netMsgTmp
// (sithDSSThing_Pos): returns 1 if it sent it, with its time to the games
// that read it. 0: the caller sends it as before.
int stdComm_JKZone_SendOwnPos(SithThing* pThing, int toID, int dpFlags);

// Another player's position update (sithDSSThing_ProcessPos): returns 1 if it
// went to the buffer they're drawn from, or isn't needed because of it.
int stdComm_JKZone_TakeMotion(SithThing* pThing, SithMessage* pMsg);

// The 8 bytes after this game's own position update in its copy for the
// room's feed (stdComm_JKZone_FeedCopy): the time it stands for on the
// motion clock (u32 ms) and how many jumps (u16), as a timed update has them
// (stdComm_JKZone_SendOwnPos), then STDCOMM_JKZONE_FEED_TIMED (u16), so the
// page watching can tell it from another thing's update of the same length.
// 0 while the motion clock isn't running.
#ifndef STDCOMM_JKZONE_FEED_TIMED
#define STDCOMM_JKZONE_FEED_TIMED (0x4654)
#endif
int stdComm_JKZone_MotionFeedTail(uint8_t* pOut);

// Whether another player is drawn from the buffer this step: their own
// physics and movement are skipped (sithThing_TickAll).
int stdComm_JKZone_MotionDrawn(SithThing* pThing);

// The moment a player drawn from the buffer was drawn at this step, on their
// game's clock, with the times of their updates before and after it (-1 if
// none after), and whether they were carried on past the newest (1) or held
// still (2). 0 if they're not drawn from the buffer.
int stdComm_JKZone_MotionMoment(SithThing* pThing, double* pR, double* pBefore, double* pAfter, int* pCarried);

// Swing, animation, sound and saber-on messages about this game's own
// player (PLAYKEY, PLAYKEYMODE, STOPKEY, PLAYSOUND following them,
// PLAYSOUNDMODE, JKENABLESABER, JKSETWEAPONMESH) carry the time (u32 ms after
// the original's fields) while other games draw it from its timed updates,
// and those play them when the moment they draw it at gets there (at most
// JKZONEPLAYOUT_HOLD_MS later); a shot's fire message carries it too
// (stdComm_JKZone_ShotCatchUp). TimelineTime: whether to add the time for
// pThing, and the time.
int stdComm_JKZone_TimelineTime(SithThing* pThing, uint32_t* pTime);

// A new appearance snapshot supersedes pending mesh changes from that owner.
void stdComm_JKZone_ReplacePendingMesh(SithThing* pThing, int from);

// A message just in (sithMessage_ProcessMessages): 1 if it waits to play on
// the timeline the player it's about is drawn on, and isn't to be handled
// now. What a saber-on message means for hits is noted at once. A sound stop
// from their game waits behind what does, and their death plays it all
// first.
int stdComm_JKZone_HoldForTimeline(SithMessage* pMsg);

// Another game's shot (sithDSSThing_ProcessFire), fired at fire32 (u32 ms on
// its game's motion clock): how far along its path it really is by now on
// this game's clock, from the two clocks' offset, in s, at most 0.25. 0 if
// unknown.
flex_t stdComm_JKZone_ShotCatchUp(SithThing* pShooter, uint32_t fire32);

// Moves a shot on along its path for secs, a physics step at a time, as its
// game moved it.
void stdComm_JKZone_MoveShotOn(SithThing* pShot, flex_t secs);

// The console's "jkzone": one line about Hit what you see in this match.
void stdComm_JKZone_DescribeHits(char* pOut, int maxLen);

#endif // PLATFORM_JKZONE

#ifdef __cplusplus
}
#endif

#endif // _PLATFORM_NETWORKING_JKZONE_JKZONE_NETCODE_H
