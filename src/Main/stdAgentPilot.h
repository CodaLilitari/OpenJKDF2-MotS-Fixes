#ifndef _STDAGENTPILOT_H
#define _STDAGENTPILOT_H

#include "types.h"

#define PILOT_GRID 0.05f

enum {
    PILOT_NODE_WATER = 1, PILOT_NODE_CROUCH = 2, PILOT_NODE_SURFACE = 4, PILOT_NODE_SHORE = 8,
    PILOT_NODE_NEARDEATH = 16, PILOT_NODE_PLATFORM = 32, PILOT_NODE_TRIED = 64,
};
enum {
    PILOT_LINK_DROP = 1, PILOT_LINK_JUMP, PILOT_LINK_CLIMB, PILOT_LINK_DOCK, PILOT_LINK_ENTERWATER, PILOT_LINK_EXITWATER,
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
    float cost, yaw, speed, harm;
    PilotVec land;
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
int stdAgentSurvey_Run(const char* path);
#else
static inline void stdAgentPilot_Frame(void) {}
static inline int stdAgentPilot_IsActive(void) { return 0; }
static inline int stdAgentPilot_SkipDraw(void) { return 0; }
#endif

#endif
