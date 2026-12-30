#include "indyWalk.h"

#include <math.h>

#define PUSH 3.504f /* units per second, every second */
#define DRAG 3.0f   /* the part of the speed that is lost in a second */
#define BEHIND 0.2f
#define ABOVE 0.065f
#define DEGREE 0.01745329252f

void ojIndy_Walk(float velocity[2], float before[2], const float way[2], int slowly, float seconds)
{
    const float length = sqrtf(way[0]*way[0] + way[1]*way[1]);
    if (!(length > 0.001f)) { /* he stops at once */
        velocity[0] = velocity[1] = before[0] = before[1] = 0.0f;
        return;
    }
    const float ahead[2] = {way[0]/length, way[1]/length};
    float speed = sqrtf(velocity[0]*velocity[0] + velocity[1]*velocity[1]);
    float kept = 1.0f - DRAG*seconds;
    if (kept < 0.0f) kept = 0.0f;
    const int turned = ahead[0]*before[0] + ahead[1]*before[1] < 0.9999f;
    for (int i = 0; i < 2; ++i) {
        if (turned) velocity[i] = ahead[i]*speed;
        velocity[i] = velocity[i]*kept + ahead[i]*PUSH*seconds;
        before[i] = ahead[i];
    }

    const float most = slowly ? OJ_INDY_WALK : OJ_INDY_RUN;
    speed = sqrtf(velocity[0]*velocity[0] + velocity[1]*velocity[1]);
    if (speed > most)
        for (int i = 0; i < 2; ++i) velocity[i] *= most/speed;
}

float ojIndy_Turn(float from, float to, float most)
{
    float turn = fmodf(to - from, 360.0f);
    if (turn > 180.0f) turn -= 360.0f;
    if (turn < -180.0f) turn += 360.0f;
    if (turn > most) turn = most;
    if (turn < -most) turn = -most;
    return from + turn;
}

float ojIndy_Yaw(float right, float forward)
{
    return right == 0.0f && forward == 0.0f ? 0.0f : atan2f(-right,forward)/DEGREE;
}

void ojIndy_Look(const float direction[3], float *pitch, float *yaw)
{
    const float flat = sqrtf(direction[0]*direction[0] + direction[1]*direction[1]);
    *yaw = ojIndy_Yaw(direction[0],direction[1]);
    *pitch = flat == 0.0f && direction[2] == 0.0f ? 0.0f : atan2f(direction[2],flat)/DEGREE;
}

void ojIndy_CameraPlace(float up, float place[3])
{
    /* It goes around the point that it looks at, and never quite to the top or below his feet. */
    const float behind = BEHIND + OJ_INDY_LOOK_AHEAD, above = ABOVE - OJ_INDY_LOOK_ABOVE;
    const float distance = sqrtf(behind*behind + above*above);
    float angle = atan2f(above,behind)/DEGREE - up;
    if (angle > 80.0f) angle = 80.0f;
    if (angle < -20.0f) angle = -20.0f;
    place[0] = 0.0f;
    place[1] = OJ_INDY_LOOK_AHEAD - distance*cosf(angle*DEGREE);
    place[2] = OJ_INDY_LOOK_ABOVE + distance*sinf(angle*DEGREE);
}

float ojIndy_CameraFollow(float seconds)
{
    return 1.0f - expf(-3.0f*seconds);
}

float ojIndy_LookFollow(float seconds)
{
    return 1.0f - expf(-6.0f*seconds);
}

float ojIndy_Fading(float distance)
{
    const float fading = (0.113f - distance)/(0.113f - 0.0975f);
    return fading < 0.0f ? 0.0f : fading > 1.0f ? 1.0f : fading;
}
