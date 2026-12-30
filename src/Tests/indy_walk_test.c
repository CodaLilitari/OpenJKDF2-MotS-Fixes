/* How Indy walks and how the camera follows, against what the game itself does.
 * The numbers were read off the original in steps of 34 milliseconds. */
#include "../Indy/indyWalk.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
#define STEP 0.034f

static int near(float a, float b, float most) { return fabsf(a - b) <= most; }

static float walked(int steps, float right, float forward, int slowly)
{
    float velocity[2] = {0}, before[2] = {0}, way[2] = {right, forward}, distance = 0.0f;
    for (int i = 0; i < steps; ++i) {
        ojIndy_Walk(velocity, before, way, slowly, STEP);
        distance += sqrtf(velocity[0]*velocity[0] + velocity[1]*velocity[1])*STEP;
    }
    return distance;
}

int main(void)
{
    /* So far he gets in so many steps. */
    static const struct { int steps; float distance; } measured[] = {
        {1, 0.004051f}, {2, 0.011741f}, {4, 0.035958f}, {8, 0.088998f}, {14, 0.168557f}, {29, 0.367459f}};
    for (unsigned i = 0; i < sizeof(measured)/sizeof(*measured); ++i) {
        CHECK(near(walked(measured[i].steps, 0.0f, 1.0f, 0), measured[i].distance, 0.00002f));
        CHECK(near(walked(measured[i].steps, -1.0f, 0.0f, 0), measured[i].distance, 0.00002f));
    }
    CHECK(near(walked(29, 0.0f, 1.0f, 1), 0.12858f, 0.001f));
    CHECK(near(walked(100, 0.7f, -0.2f, 0), walked(100, 0.0f, 1.0f, 0), 0.00002f));

    /* Short steps come to the same, and one long one doesn't throw him about. */
    float velocity[2] = {0}, before[2] = {0};
    const float ahead[2] = {0.0f, 1.0f}, back[2] = {0.0f, -1.0f}, nowhere[2] = {0.0f, 0.0f};
    float distance = 0.0f;
    for (int i = 0; i < 150; ++i) {
        ojIndy_Walk(velocity, before, ahead, 0, 1.0f/150.0f);
        distance += velocity[1]/150.0f;
        CHECK(velocity[0] == 0.0f && velocity[1] > 0.0f && velocity[1] <= OJ_INDY_RUN*1.0001f);
    }
    CHECK(near(distance, walked(29, 0.0f, 1.0f, 0), 0.02f));
    ojIndy_Walk(velocity, before, ahead, 0, 5.0f);
    CHECK(near(velocity[1], OJ_INDY_RUN, 0.00001f));
    ojIndy_Walk(velocity, before, ahead, 1, STEP);
    CHECK(near(velocity[1], OJ_INDY_WALK, 0.00001f));

    /* From full speed he goes on in another direction as fast as before, even back: 0.10608 in eight steps. */
    ojIndy_Walk(velocity, before, ahead, 0, 5.0f);
    distance = 0.0f;
    for (int i = 0; i < 8; ++i) {
        ojIndy_Walk(velocity, before, back, 0, STEP);
        distance -= velocity[1]*STEP;
    }
    CHECK(near(distance, 0.106081f, 0.00002f));
    const float aside[2] = {2.0f, -1.0f};
    ojIndy_Walk(velocity, before, aside, 0, STEP);
    CHECK(near(velocity[0]*STEP, 0.011862f, 0.00002f) && near(velocity[1]*STEP, -0.005927f, 0.00002f));

    /* A wall that he runs into at an angle takes the part of his speed that goes into it. Along the wall he gets faster
     * all the same: 0.0678 from the tenth step to the twentieth. */
    const float left[2] = {-1.0f, 0.0f}, wall[2] = {0.98f, -0.2f};
    ojIndy_Walk(velocity, before, left, 0, 5.0f);
    distance = 0.0f;
    for (int i = 0; i < 20; ++i) {
        if (i == 10) distance = 0.0f;
        ojIndy_Walk(velocity, before, left, 0, STEP);
        const float into = velocity[0]*wall[0] + velocity[1]*wall[1];
        for (int k = 0; k < 2; ++k) velocity[k] -= into*wall[k];
        distance += sqrtf(velocity[0]*velocity[0] + velocity[1]*velocity[1])*STEP;
    }
    CHECK(near(distance, 0.0678f, 0.003f));

    ojIndy_Walk(velocity, before, nowhere, 0, STEP);
    CHECK(velocity[0] == 0.0f && velocity[1] == 0.0f);

    CHECK(ojIndy_Turn(10.0f, 30.0f, 5.0f) == 15.0f && ojIndy_Turn(10.0f, 12.0f, 5.0f) == 12.0f);
    CHECK(ojIndy_Turn(10.0f, 350.0f, 5.0f) == 5.0f && ojIndy_Turn(-170.0f, 170.0f, 90.0f) == -190.0f);
    CHECK(near(ojIndy_Turn(725.0f, 0.0f, 90.0f), 720.0f, 0.001f));

    CHECK(ojIndy_Yaw(0.0f, 1.0f) == 0.0f && near(ojIndy_Yaw(-1.0f, 0.0f), 90.0f, 0.001f) && near(ojIndy_Yaw(1.0f, 1.0f), -45.0f, 0.001f));
    CHECK(near(fabsf(ojIndy_Yaw(0.0f, -1.0f)), 180.0f, 0.001f) && ojIndy_Yaw(0.0f, 0.0f) == 0.0f);
    const float look[3] = {-0.070711f, 0.070711f, -0.1f}, none[3] = {0.0f, 0.0f, 0.0f};
    float pitch, yaw;
    ojIndy_Look(look, &pitch, &yaw);
    CHECK(near(pitch, -45.0f, 0.001f) && near(yaw, 45.0f, 0.001f));
    ojIndy_Look(none, &pitch, &yaw);
    CHECK(pitch == 0.0f && yaw == 0.0f);

    /* At rest the camera is 0.2 behind and 0.065 above, and looks down by 11.56 degrees. */
    float place[3];
    ojIndy_CameraPlace(0.0f, place);
    CHECK(place[0] == 0.0f && near(place[1], -0.2f, 0.00001f) && near(place[2], 0.065f, 0.00001f));
    const float down = atan2f(place[2] - OJ_INDY_LOOK_ABOVE, OJ_INDY_LOOK_AHEAD - place[1])*57.29578f;
    CHECK(near(down, 11.56f, 0.01f));
    ojIndy_CameraPlace(down, place);
    CHECK(near(place[2], OJ_INDY_LOOK_ABOVE, 0.00001f) && place[1] < -0.2f);
    const float farthest = place[1];
    ojIndy_CameraPlace(-1000.0f, place);
    CHECK(place[1] < 0.0f && place[2] > 0.2f && place[1] > farthest);
    ojIndy_CameraPlace(1000.0f, place);
    CHECK(place[1] < -0.1f && place[2] < 0.0f);

    /* Seven steps of running, then where the camera is. */
    float camera = -4.200762f, indy = -4.000762f;
    velocity[0] = velocity[1] = 0.0f;
    for (int i = 0; i < 13; ++i) {
        ojIndy_Walk(velocity, before, ahead, 0, STEP);
        indy += velocity[1]*STEP;
        camera += (indy - 0.2f - camera)*ojIndy_CameraFollow(STEP);
        if (i == 6) CHECK(near(camera, -4.179094f, 0.0002f));
    }
    CHECK(near(camera, -4.131239f, 0.0002f));
    CHECK(ojIndy_CameraFollow(0.0f) == 0.0f && ojIndy_CameraFollow(100.0f) == 1.0f);

    /* A jump on the spot, from its 28th step to the 42nd. His height was read off at four of them. */
    static const float heights[] = {-0.736781f, -0.733582f, -0.731080f, -0.729453f, -0.728882f,
        -0.729544f, -0.731619f, -0.735286f, -0.740723f, -0.748109f,
        -0.757624f, -0.769446f, -0.783754f, -0.800727f, -0.820544f};
    static const struct { int step; float camera, look; } jump[] = {
        {0, -0.791899f, -0.777050f}, {4, -0.762747f, -0.738822f}, {8, -0.735848f, -0.724647f}, {14, -0.716667f, -0.756132f}};
    float above = jump[0].camera, seen = jump[0].look;
    for (int i = 1, k = 1; i <= 14; ++i) {
        seen += (heights[i] + OJ_INDY_LOOK_ABOVE - seen)*ojIndy_LookFollow(STEP);
        above += (seen + 0.045f - above)*ojIndy_CameraFollow(STEP);
        if (i == jump[k].step) {
            CHECK(near(seen, jump[k].look, 0.002f) && near(above, jump[k].camera, 0.001f));
            ++k;
        }
    }
    /* He comes towards the camera: solid at .114, half gone at .104, nothing left at .091. */
    CHECK(ojIndy_Fading(0.1137f) == 0.0f && ojIndy_Fading(0.0914f) == 1.0f && ojIndy_Fading(0.0f) == 1.0f);
    CHECK(near(ojIndy_Fading(0.1044f), 0.55f, 0.1f));
    /* So high he gets, with the levels' gravity of 2. */
    CHECK(near(OJ_INDY_JUMP_UP*OJ_INDY_JUMP_UP/(2.0f*2.0f), 0.1311f, 0.005f));

    puts("indy walk: PASS");
    return 0;
}
