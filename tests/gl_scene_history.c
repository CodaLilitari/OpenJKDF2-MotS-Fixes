/*
 * SPDX-License-Identifier: 0BSD
 * Exercise production frame sequencing with only the GL scene boundary stubbed.
 * Linux, from the repo root with $BUILD pointing to a configured build:
 *
 * cc -std=gnu11 -fshort-wchar -DSTDSOUND_OPENAL -DSDL2_RENDER -DPLATFORM_POSIX \
 *    -DNO_JK_MMAP -DARCH_64BIT -DLINUX -DPLATFORM_LINUX -DQOL_IMPROVEMENTS \
 *    -Isrc -I"$BUILD/generated" -I/usr/include/SDL3 -I/usr/include/AL \
 *    -ffunction-sections -fdata-sections -Wl,--gc-sections \
 *    tests/gl_scene_history.c src/Raster/rdCache.c src/Platform/std3D_{scene,modern}.c \
 *    -o "$BUILD/gl_scene_history" -lm
 */
#include "Raster/rdCache.h"
#include "Platform/std3D.h"
#include "Platform/std3D_modern.h"
#include "Platform/std3D_scene.h"
#include <stdio.h>
#include <string.h>

int rdroid_frameTrue;
int rdroid_curAcceleration;
int std3D_StartScene(void) { return 1; }
int std3D_EndScene(void) { return 1; }

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "Failed: %s\n", #expr); return 1; } } while (0)

int main(void)
{
    std3D_sceneFrame_t* s = std3D_sceneGetCurrentFrame();
    std3D_modernConfig_t cfg = { .aaMode = STD3D_AA_TAA };
    std3D_modernSetConfig(&cfg);
    const float pose[12] = {1,0,0, 0,1,0, 0,0,1, 2,3,4};
    float previous[12];
    const float pos[3] = {3,5,7};
    const float rgb[3] = {1,1,1};

    rdroid_frameTrue = 7;
    rdCache_AdvanceFrame();
    std3D_sceneBeginFrame(s, 7);
    s->camera.viewProjUnjittered[12] = 3.0f;
    std3D_sceneRecordObjectTransform(s, 10, pose);
    std3D_sceneAddPointLight(s, pos, rgb, 1, 1, 0, -1, -1);
    rdCache_FinishFrame();
    CHECK(s->frameValid && s->sceneId == 1);

    rdroid_frameTrue++;
    rdCache_AdvanceFrame();
    std3D_sceneBeginFrame(s, 8);
    CHECK(s->camera.hasPrevViewProj && s->camera.prevViewProj[12] == 3.0f);
    CHECK(std3D_sceneGetPrevObjectTransform(s, 10, previous));
    CHECK(memcmp(previous, pose, sizeof pose) == 0);
    CHECK(!std3D_sceneFrameForPresentation(8));
    std3D_sceneAddPointLight(s, pos, rgb, 1, 1, 0, -1, -1);
    CHECK(std3D_sceneFrameForPresentation(8) == s);
    rdCache_FinishFrame();
    CHECK(s->sceneId == 2); /* presentation precedes rdCache_FinishFrame */

    rdroid_frameTrue++;
    rdCache_AdvanceFrame();
    CHECK(!std3D_sceneFrameForPresentation(9)); /* no capture */
    rdCache_FinishFrame();
    rdroid_frameTrue++;
    rdCache_AdvanceFrame();
    std3D_sceneBeginFrame(s, 10);
    CHECK(!s->camera.hasPrevViewProj);
    std3D_sceneAddPointLight(s, pos, rgb, 1, 1, 0, -1, -1);
    rdCache_FinishFrame();
    std3D_sceneResetHistory(s);
    std3D_sceneBeginFrame(s, 11);
    CHECK(!s->camera.hasPrevViewProj);
    std3D_sceneAddPointLight(s, pos, rgb, 1, 1, 0, -1, -1);
    CHECK(std3D_sceneFrameForPresentation(11) == s);
    std3D_sceneNotifyLevelChange(s);
    CHECK(!std3D_sceneFrameForPresentation(11));
    std3D_sceneShutdown(s);
    puts("PASS consecutive, skipped, reset, and level transition frame history");
    return 0;
}
