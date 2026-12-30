/*
 * OpenJedaii. What stands in an Infernal Machine level: the part of its file
 * after the geometry. Portable C, reads only, no engine globals.
 */
#ifndef OPENJEDAII_INDY_OBJECTS_H
#define OPENJEDAII_INDY_OBJECTS_H

#include "indyLevel.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Types, ways to move, controls and shapes have Jedi Knight's numbers. A hint, a
 * sprite and a polyline are new. */
enum {
    OJ_INDY_THING_FREE = 0, /* an empty place for something that appears later */
    OJ_INDY_THING_ACTOR = 2,
    OJ_INDY_THING_WEAPON = 3,
    OJ_INDY_THING_ITEM = 5,
    OJ_INDY_THING_EXPLOSION = 6,
    OJ_INDY_THING_COG = 7,
    OJ_INDY_THING_GHOST = 8,
    OJ_INDY_THING_PLAYER = 10,
    OJ_INDY_THING_PARTICLE = 11,
    OJ_INDY_THING_HINT = 12,
    OJ_INDY_THING_SPRITE = 13,
    OJ_INDY_THING_POLYLINE = 14,
    OJ_INDY_MOVE_PHYSICS = 1,
    OJ_INDY_MOVE_PATH = 2,
    OJ_INDY_CONTROL_AI = 2,
    OJ_INDY_CONTROL_EXPLOSION = 6,
    OJ_INDY_CONTROL_PARTICLE = 7,
    OJ_INDY_LOOK_MODEL = 1,
    OJ_INDY_LOOK_SPRITE = 4
};

typedef struct ojIndyNames {
    const char *first; /* 64 bytes each */
    uint32_t count;
} ojIndyNames;

/* A list of templates or of placed objects. Only some rows have details, such as
 * how they move. Those are in tables of their own, in the same order. */
typedef struct ojIndyThings {
    const uint8_t *rows, *physics, *frameCounts, *frames, *actors, *weapons, *explosions, *particles, *minds, *points;
    uint32_t count;
} ojIndyThings;

typedef struct ojIndyObjects {
    ojIndyNames aiClasses, models, sprites, puppets, soundClasses, scripts;
    ojIndyNames cogs, cogValues; /* the script of every placed COG, and the values of all of them */
    const uint8_t *keys, *markers, *nodes, *entries;
    uint32_t keyCount;
    ojIndyThings templates, things;
    const uint8_t *pvs;
} ojIndyObjects;

typedef struct ojIndyKey {
    const char *name;
    uint32_t flags, type, frames, markers, joints, nodes;
    float fps;
} ojIndyKey;

typedef struct ojIndyKeyNode {
    const char *name;
    uint32_t joint, entries;
} ojIndyKeyNode;

/* From this frame on, where the joint is, how it is turned, and by how much both change per frame. */
typedef struct ojIndyKeyEntry {
    float frame;
    uint32_t flags; /* 1 if it moves, 2 if it turns */
    float position[3], turn[3], move[3], spin[3];
} ojIndyKeyEntry;

typedef struct ojIndyPhysics {
    uint32_t flags;
    float mass, height, airDrag, surfaceDrag, staticDrag;
    float spin[3], velocity[3];
    float maxSpin, maxVelocity, orientSpeed, buoyancy;
} ojIndyPhysics;

typedef struct ojIndyActor {
    uint32_t flags;
    const char *weapon; /* the template that he attacks with */
    float health, maxHealth, maxThrust, maxTurnThrust, jumpSpeed;
    float eyeOffset[3], minHeadPitch, maxHeadPitch;
} ojIndyActor;

/* What flies about: shots, bites and pieces of something that broke. */
typedef struct ojIndyWeapon {
    uint32_t flags, damageType;
    const char *hit; /* the template of what one sees where it hits */
    float damage, leastDamage, range;
} ojIndyWeapon;

typedef struct ojIndyExplosion {
    uint32_t flags, damageType, blastTime; /* milliseconds */
    float damage, range, force;
} ojIndyExplosion;

typedef struct ojIndyParticles {
    uint32_t flags, count;
    const char *material;
    float size, growth, least, most, pitch, yaw, rate;
} ojIndyParticles;

/* A name is empty if there is nothing to tell. An object leaves its model,
 * puppet and script to its template, and a template its puppet and script to the
 * one that it is based on. */
typedef struct ojIndyThing {
    const char *base, *name; /* in the list of objects both are the template */
    float position[3], turn[3]; /* pitch, yaw and roll in degrees */
    int32_t sector; /* -1 in a template */
    uint32_t type, flags, move, control;
    float light[4]; /* red, green, blue and how far it reaches */
    uint32_t lifetime; /* milliseconds, 0 for ever */
    uint32_t look;
    const char *picture; /* the model or the sprite */
    const char *puppet, *soundClass, *created, *script;
    uint32_t collide;
    float moveSize, collideSize;
    const uint8_t *frames; /* stops of a moving object, see ojIndy_GetFrame */
    uint32_t frameCount;
    int hasPhysics, isActor; /* the other details are there if type and control say so */
    ojIndyPhysics physics;
    ojIndyActor actor;
    ojIndyWeapon weapon;
    ojIndyExplosion explosion;
    ojIndyParticles particles;
    const char *aiClass;
    const uint8_t *points; /* where an actor goes to by himself, see ojIndy_GetPoint */
    uint32_t pointCount;
} ojIndyThing;

typedef struct ojIndyThingReader {
    const ojIndyThings *things;
    uint32_t next, physics, paths, frames, actors, weapons, explosions, particles, minds, points;
} ojIndyThingReader;

/* NULL on success. level is what ojIndy_OpenLevel said about the same bytes, and
 * they need to stay. Everything is checked that the functions below hand out. */
const char *ojIndy_OpenObjects(const uint8_t *data, size_t size, const ojIndyLevel *level, ojIndyObjects *out);

const char *ojIndy_GetName(const ojIndyNames *names, uint32_t index);

void ojIndy_GetKey(const ojIndyObjects *o, uint32_t index, ojIndyKey *out);
/* Marks, nodes and entries of all animations count on from one animation to the next. A mark says at which frame
 * something happens, such as a foot on the ground, and what. */
void ojIndy_GetKeyMarker(const ojIndyObjects *o, uint32_t index, float *frame, uint32_t *what);
void ojIndy_GetKeyNode(const ojIndyObjects *o, uint32_t index, ojIndyKeyNode *out);
void ojIndy_GetKeyEntry(const ojIndyObjects *o, uint32_t index, ojIndyKeyEntry *out);

/* Reads a list from its start: 1 and the next one, or 0 at the end. */
void ojIndy_ReadThings(const ojIndyThings *things, ojIndyThingReader *reader);
int ojIndy_NextThing(ojIndyThingReader *reader, ojIndyThing *out);
void ojIndy_GetFrame(const ojIndyThing *thing, uint32_t index, float position[3], float turn[3]);
void ojIndy_GetPoint(const ojIndyThing *thing, uint32_t index, float position[3]);

#ifdef __cplusplus
}
#endif
#endif
