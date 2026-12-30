/*
 * OpenJedaii. What a script of an Infernal Machine level lets an object do for a while: fade, grow, glide, turn, shine
 * or look at somebody.
 */
#ifndef OPENJEDAII_INDY_MOTION_H
#define OPENJEDAII_INDY_MOTION_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

// An object has at most one of each kind. A new one takes the place of the old one.
typedef enum ojIndyMotionKind
{
    OJ_INDY_MOTION_FADE,  // to: how solid it is, 0 to 1
    OJ_INDY_MOTION_SIZE,  // to: width, height and how solid a sprite is
    OJ_INDY_MOTION_LIGHT, // to: red, green and blue
    OJ_INDY_MOTION_PLACE, // to: where it goes
    OJ_INDY_MOTION_TURN,  // to: degrees around its own right, up and forward axis on top of what it is turned by now
} ojIndyMotionKind;

// Goes evenly from one to the other in so many seconds, or is there at once.
void ojIndyMotion_Start(SithThing* pThing, ojIndyMotionKind kind, const rdVector3* pFrom, const rdVector3* pTo, flex_t seconds);
void ojIndyMotion_Stop(SithThing* pThing, ojIndyMotionKind kind);
int ojIndyMotion_IsOn(const SithThing* pThing, ojIndyMotionKind kind);

// Goes on until somebody ends it. No target: ends it.
void ojIndyMotion_LookAt(SithThing* pThing, SithThing* pTarget); // with the head
void ojIndyMotion_Face(SithThing* pThing, SithThing* pTarget);   // with the whole body
void ojIndyMotion_Hang(SithThing* pThing, SithThing* pOwner, int mesh); // where this mesh of its owner is

// Turns somebody on the spot, or while he walks, until he faces this direction.
void ojIndyMotion_TurnTo(SithThing* pThing, const rdVector3* pPos);

// Turns it a little, around the axis that points up in the level.
void ojIndyMotion_Swing(SithThing* pThing, flex_t degrees);

void ojIndyMotion_Advance(flex_t seconds);
void ojIndyMotion_Close(void);

#ifdef __cplusplus
}
#endif
#endif
