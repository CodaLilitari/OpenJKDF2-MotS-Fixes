#ifndef _STDAGENTPILOT_H
#define _STDAGENTPILOT_H

#include "types.h"

#define PILOT_GRID 0.05f
#define PILOT_WAY 12

enum {
    PILOT_NODE_WATER = 1, PILOT_NODE_CROUCH = 2, PILOT_NODE_SURFACE = 4, PILOT_NODE_SHORE = 8,
    PILOT_NODE_NEARDEATH = 16, PILOT_NODE_PLATFORM = 32, PILOT_NODE_TRIED = 64,
    PILOT_NODE_RIM = 128, /* on a beam so close to a wall that the body rests on it with its side */
};
enum {
    PILOT_LINK_DROP = 1, PILOT_LINK_JUMP, PILOT_LINK_CLIMB, PILOT_LINK_DOCK, PILOT_LINK_ENTERWATER, PILOT_LINK_EXITWATER,
    PILOT_LINK_RIDE, /* added while playing, from the lift scripts */
    PILOT_LINK_PUSH, /* keep walking at a low edge and roll over it */
    PILOT_LINK_SWIM, /* straight through a pipe or shaft the grid does not fit */
    PILOT_LINK_SQUEEZE, /* straight through a gap hardly wider than a player, from way[0]; runway 1 = crouched, forward over 1 = hop when held up */
    PILOT_LINK_STEPON, PILOT_LINK_STEPOFF, /* onto the roof of a lift as it goes by, and off it into an opening */
};

typedef struct PilotVec { float x, y, z; } PilotVec;

typedef struct PilotNode {
    rdVector3 p;
    int32_t ix, iy, sec, mover, frame, flags;
    int32_t nbr[8]; /* walking neighbours, clockwise from +y; six swim directions in water */
    uint8_t ledge, wall, pad[2];
} PilotNode;

typedef struct PilotLink {
    int32_t from, to, type;
    float cost, yaw;
    float runway;  /* start this far behind the take-off point */
    float forward; /* 1 walk key, 2 walk and run keys */
    float harm;
    float risk;    /* share of slightly different starts that miss */
    PilotVec land;  /* where the body comes to rest */
    PilotVec touch; /* where the feet first come down */
    PilotVec way[PILOT_WAY]; /* the body's path up to there, evenly spaced in time */
} PilotLink;

typedef struct PilotNavHeader {
    char magic[4];
    int32_t numNodes, numLinks;
    float standHeight, radius, runSpeed;
} PilotNavHeader;

#ifdef OPENJKDF2_AGENT_HOOKS
/* Called once per window update, before queued agent commands. */
void stdAgentPilot_Frame(void);
int stdAgentPilot_IsActive(void);
/* The pilot plays without drawing unless a capture is wanted. */
int stdAgentPilot_SkipDraw(void);
/* Every few frames the world is still walked through as the player sees it, so
   that "sighted" scripts run, but nothing is painted. */
int stdAgentPilot_BeginLook(void);
void stdAgentPilot_EndLook(void);
int stdAgentPilot_Looking(void);
int stdAgentSurvey_Run(const char* path);

int stdAgent_PilotKey(int scancode, int down);
int stdAgent_PilotButton(int button, int down);
int stdAgent_PilotMouse(int dx, int dy);
int stdAgent_PilotPoint(float across, float down);
void stdAgent_PilotPointer(float* x, float* y);
int stdAgent_WantsFrame(void);

extern SithThing* pilot_hitThing;
extern SithSurface* pilot_hitSurface;
void pilot_bind(void);
int pilot_feet_down(void);
float pilot_sweep(SithSector* s, const rdVector3* p, const rdVector3* dir, float dist, float radius);
int pilot_floor(SithSector* s, const rdVector3* p, float range, float* z, SithThing** thing);
int pilot_walk_line(const rdVector3* p, SithSector* s, float x, float y, int crouch, float* z);
int pilot_walk_drops(const rdVector3* p, SithSector* s, float x, float y);
#else
static inline void stdAgentPilot_Frame(void) {}
static inline int stdAgentPilot_IsActive(void) { return 0; }
static inline int stdAgentPilot_SkipDraw(void) { return 0; }
static inline int stdAgentPilot_BeginLook(void) { return 0; }
static inline void stdAgentPilot_EndLook(void) {}
static inline int stdAgentPilot_Looking(void) { return 0; }
#endif

#endif
