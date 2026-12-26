#include "Dss/sithMulti.h"
#include "Gameplay/jkRoleplayPure.h"
#include "Engine/rdPuppet.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static SithThing testPlayers[2];
static rdModel3 testModel;
static int s_cvarEnabled;
static int jkRoleplay_IsOn(void) { return s_cvarEnabled; }
static struct { int pose; } s_rp;
static SithThing* rp_get_local_player(void) { return &testPlayers[0]; }

#undef SITH_ASSERTREL
#define SITH_ASSERTREL assert
#define stdMath_Clamp(v,lo,hi) fminf(fmaxf((v),(lo)),(hi))
#include "roleplay_aim.inc"

/* Joint-angle cases adapted from JKWeb PR 188's headAim fixture. */
static int checkAim(int actorType, int roleplay, int pose, float pitch, float yaw,
                    float nx, float ny, float tx, float ty)
{
    SithThing* thing = actorType == 1 ? &testPlayers[0] : &testPlayers[1];
    thing->type = actorType == 3 ? SITH_THING_ACTOR : SITH_THING_PLAYER;
    SithPuppetClass puppet = {0};
    puppet.aJoints[JOINTTYPE_NECK] = 0;
    puppet.aJoints[JOINTTYPE_TORSO] = 1;
    puppet.aJoints[JOINTTYPE_PRIMARYWEAPJOINT] = -1;
    puppet.aJoints[JOINTTYPE_SECONDARYWEAPJOINT] = -1;
    rdVector3 joints[2] = {{0,3,0}, {0,-7,0}};
    rdVector3 aim = {pitch,yaw,0};
    thing->pPuppetClass = &puppet;
    thing->renderData.hierarchyNodes2 = joints;
    thing->renderData.type = RD_THING_MODEL3;
    thing->renderData.model3 = &testModel;
    testModel.numHNodes = 2;
    s_rp.pose = pose;
    s_cvarEnabled = roleplay;
    sithActor_SetHeadPYR(thing, &aim);
    if (joints[0].x == nx && joints[0].y == ny && joints[1].x == tx && joints[1].y == ty)
        return 1;
    fprintf(stderr, "actor=%d roleplay=%d pose=%d aim=(%.0f,%.0f) got=(%.0f,%.0f,%.0f,%.0f) expected=(%.0f,%.0f,%.0f,%.0f)\n",
            actorType,roleplay,pose,pitch,yaw,joints[0].x,joints[0].y,joints[1].x,joints[1].y,nx,ny,tx,ty);
    return 0;
}

int main(void)
{
    int count = 0;
    for (int mode = 0; mode <= 1; ++mode) {
        count += checkAim(1, mode, JKRP_POSE_NONE, 40, 60, 20, 3, 20, -7);
        count += checkAim(2, mode, JKRP_POSE_SIT, 40, 60, 20, 3, 20, -7);
        count += checkAim(3, mode, JKRP_POSE_SIT, 40, 60, 20, 3, 20, -7);
    }
    const int seats[] = { JKRP_POSE_SIT, JKRP_POSE_SITGROUND };
    for (int i = 0; i < 2; ++i) {
        count += checkAim(1, 1, seats[i], 40, 60, 20, 15, 20, 45);
        count += checkAim(1, 1, seats[i], 40, 0, 20, 0, 20, 0);
        count += checkAim(1, 0, seats[i], 40, 60, 20, 3, 20, -7);
    }
    count += checkAim(1, 1, JKRP_POSE_SLEEP, 40, 60, 12, 0, 0, 0);
    count += checkAim(1, 1, JKRP_POSE_SLEEP, -40, -60, -12, 0, 0, 0);
    printf("%d/14 roleplay joint angle cases passed\n", count);
    return count == 14 ? 0 : 1;
}
