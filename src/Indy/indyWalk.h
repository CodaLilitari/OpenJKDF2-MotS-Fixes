/*
 * OpenJedaii. How Indy walks and how the camera follows him, measured on the
 * game itself. Portable C, no engine.
 */
#ifndef OPENJEDAII_INDY_WALK_H
#define OPENJEDAII_INDY_WALK_H

#ifdef __cplusplus
extern "C" {
#endif

/* In units per second. He is about 0.18 units tall. */
#define OJ_INDY_RUN 0.39f
#define OJ_INDY_WALK 0.13f
#define OJ_INDY_JUMP_UP 0.72f
#define OJ_INDY_JUMP_AHEAD 0.75f /* if he runs */
#define OJ_INDY_JUMP_OFF 0.57f   /* if he slides */
#define OJ_INDY_SWIM 0.14f
#define OJ_INDY_SWIM_UNDER 0.28f /* under the surface */

/* One step on firm ground. All pairs are to the right and forward, and the way
 * is a direction: he runs diagonally as fast as straight ahead. If it is another
 * one than before, he goes on there with the speed that he has. */
void ojIndy_Walk(float velocity[2], float before[2], const float way[2], int slowly, float seconds);

/* From one direction to the other by the shorter way, at most that far. Degrees. */
float ojIndy_Turn(float from, float to, float most);

/* The yaw of a way to the right and forward, and the pitch and yaw of a look. */
float ojIndy_Yaw(float right, float forward);
void ojIndy_Look(const float direction[3], float *pitch, float *yaw);

/* Where the camera belongs: behind Indy and above him, for one who looks along
 * the y axis. up is how far the player looks up, in degrees. */
void ojIndy_CameraPlace(float up, float place[3]);

/* The point that the camera looks at, from where Indy is. */
#define OJ_INDY_LOOK_AHEAD 0.02f
#define OJ_INDY_LOOK_ABOVE 0.02f

/* At the surface of the water he floats so far below it, and the camera is higher
 * by so much than on land. A dive takes him twice as deep. */
#define OJ_INDY_FLOAT_DEPTH 0.051f
#define OJ_INDY_FLOAT_CAMERA 0.1f

/* The camera takes its time: the part of its way that it makes in one step. The
 * point that it looks at goes up and down faster than that, and it follows that
 * point's height, not Indy's own. */
float ojIndy_CameraFollow(float seconds);
float ojIndy_LookFollow(float seconds);

/* How see-through Indy is, 0 to 1, when the camera is so close to him. */
float ojIndy_Fading(float distance);

#ifdef __cplusplus
}
#endif
#endif
