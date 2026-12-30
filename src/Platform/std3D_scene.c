/*
 * OpenJKDF2 World-Space Scene, Light & PBR Material Snapshot Implementation
 *
 * SPDX-License-Identifier: 0BSD
 */

#include "Platform/std3D_scene.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define STD3D_SCENE_OBJ_TABLE_CAP 2048u
#define STD3D_SCENE_MAT_HASH_CAP  4096u

typedef struct std3D_objTransformEntry_t
{
    int32_t objectId;
    uint8_t used;
    float   mat34[12];
} std3D_objTransformEntry_t;

typedef struct std3D_matHashSlot_t
{
    uint32_t hash;
    uint32_t matId;
    uint8_t  used;
} std3D_matHashSlot_t;

// Added: keep only the numeric results of the stock name and surface heuristics.
// No texture handles, surface pointers or mod overrides survive in this table.
#define STD3D_PBR_CACHE_CAP 512u
typedef struct std3D_pbrCacheEntry_t
{
    char name[sizeof(((std3D_sceneMaterial_t*)0)->matName)];
    uint32_t surfaceFlags;
    float roughness, metallic, displacement;
    uint8_t valid;
} std3D_pbrCacheEntry_t;

struct std3D_sceneInternalState_t
{
#ifdef QOL_IMPROVEMENTS
    std3D_pbrCacheEntry_t     pbrCache[STD3D_PBR_CACHE_CAP];
#endif
    std3D_objTransformEntry_t curObjs[STD3D_SCENE_OBJ_TABLE_CAP];
    std3D_objTransformEntry_t prevObjs[STD3D_SCENE_OBJ_TABLE_CAP];
    std3D_matHashSlot_t       matHash[STD3D_SCENE_MAT_HASH_CAP];
    uint32_t                  lastFrameIndex;
    int                       hasPrevFrame;
};

static std3D_sceneFrame_t g_std3D_sceneFrame;
static int g_std3D_sceneSingletonInit = 0;

static uint32_t std3D_hashU32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static uint32_t std3D_hashMaterial(const std3D_sceneMaterial_t* m)
{
    uint32_t h = 2166136261u;
    h = (h ^ m->albedoTexId) * 16777619u;
    h = (h ^ m->emissiveTexId) * 16777619u;
    h = (h ^ m->normalTexId) * 16777619u;
    h = (h ^ m->roughnessTexId) * 16777619u;
    h = (h ^ m->metallicTexId) * 16777619u;
    h = (h ^ m->displacementTexId) * 16777619u;
    h = (h ^ m->flags) * 16777619u;
    h = (h ^ (uint32_t)(uintptr_t)m->cpuAlbedoRgba) * 16777619u;
    h = (h ^ m->cpuAlbedoW ^ (m->cpuAlbedoH << 16)) * 16777619u;
    for (size_t i = 0; i < sizeof(m->matName) && m->matName[i] != '\0'; ++i) {
        h = (h ^ (uint8_t)tolower((unsigned char)m->matName[i])) * 16777619u;
    }
    return h ? h : 1u;
}

static int std3D_matEquals(const std3D_sceneMaterial_t* a, const std3D_sceneMaterial_t* b)
{
    if (a->albedoTexId != b->albedoTexId ||
        a->emissiveTexId != b->emissiveTexId ||
        a->normalTexId != b->normalTexId ||
        a->roughnessTexId != b->roughnessTexId ||
        a->metallicTexId != b->metallicTexId ||
        a->displacementTexId != b->displacementTexId ||
        a->flags != b->flags ||
        a->surfacePtr != b->surfacePtr ||
        a->cpuAlbedoRgba != b->cpuAlbedoRgba ||
        a->cpuEmissiveRgba != b->cpuEmissiveRgba ||
        a->cpuAlbedoW != b->cpuAlbedoW ||
        a->cpuAlbedoH != b->cpuAlbedoH) {
        return 0;
    }
    if (fabsf(a->roughnessFactor - b->roughnessFactor) > 1e-4f ||
        fabsf(a->metallicFactor - b->metallicFactor) > 1e-4f ||
        fabsf(a->displacementFactor - b->displacementFactor) > 1e-4f) {
        return 0;
    }
    for (int i = 0; i < 4; ++i) {
        if (fabsf(a->albedoFactor[i] - b->albedoFactor[i]) > 1e-4f) return 0;
    }
    for (int i = 0; i < 3; ++i) {
        if (fabsf(a->emissiveFactor[i] - b->emissiveFactor[i]) > 1e-4f) return 0;
    }
    return strncmp(a->matName, b->matName, sizeof(a->matName)) == 0;
}

static int std3D_strContainsCI(const char* haystack, const char* needle)
{
    if (!haystack || !needle || !*needle) return 0;
    size_t nlen = strlen(needle);
    for (const char* p = haystack; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            ++i;
        }
        if (i == nlen) return 1;
    }
    return 0;
}

static void std3D_vec3Normalize(float v[3])
{
    float lenSq = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    if (lenSq > 1e-12f) {
        float invLen = 1.0f / sqrtf(lenSq);
        v[0] *= invLen;
        v[1] *= invLen;
        v[2] *= invLen;
    }
}

void std3D_sceneMat4Identity(float out[16])
{
    if (!out) return;
    memset(out, 0, sizeof(float) * 16);
    out[0] = 1.0f;
    out[5] = 1.0f;
    out[10] = 1.0f;
    out[15] = 1.0f;
}

void std3D_sceneMat4Multiply(float out[16], const float a[16], const float b[16])
{
    float tmp[16];
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            tmp[col * 4 + row] =
                a[0 * 4 + row] * b[col * 4 + 0] +
                a[1 * 4 + row] * b[col * 4 + 1] +
                a[2 * 4 + row] * b[col * 4 + 2] +
                a[3 * 4 + row] * b[col * 4 + 3];
        }
    }
    memcpy(out, tmp, sizeof(tmp));
}

int std3D_sceneMat4Invert(float out[16], const float m[16])
{
    double inv[16];
    double d[16];
    for (int i = 0; i < 16; ++i) d[i] = (double)m[i];

    inv[0] =  d[5]  * d[10] * d[15] - d[5]  * d[11] * d[14] - d[9]  * d[6]  * d[15] +
              d[9]  * d[7]  * d[14] + d[13] * d[6]  * d[11] - d[13] * d[7]  * d[10];
    inv[4] = -d[4]  * d[10] * d[15] + d[4]  * d[11] * d[14] + d[8]  * d[6]  * d[15] -
              d[8]  * d[7]  * d[14] - d[12] * d[6]  * d[11] + d[12] * d[7]  * d[10];
    inv[8] =  d[4]  * d[9]  * d[15] - d[4]  * d[11] * d[13] - d[8]  * d[5]  * d[15] +
              d[8]  * d[7]  * d[13] + d[12] * d[5]  * d[11] - d[12] * d[7]  * d[9];
    inv[12] = -d[4] * d[9]  * d[14] + d[4]  * d[10] * d[13] + d[8]  * d[5]  * d[14] -
              d[8]  * d[6]  * d[13] - d[12] * d[5]  * d[10] + d[12] * d[6]  * d[9];

    inv[1] = -d[1]  * d[10] * d[15] + d[1]  * d[11] * d[14] + d[9]  * d[2]  * d[15] -
              d[9]  * d[3]  * d[14] - d[13] * d[2]  * d[11] + d[13] * d[3]  * d[10];
    inv[5] =  d[0]  * d[10] * d[15] - d[0]  * d[11] * d[14] - d[8]  * d[2]  * d[15] +
              d[8]  * d[3]  * d[14] + d[12] * d[2]  * d[11] - d[12] * d[3]  * d[10];
    inv[9] = -d[0]  * d[9]  * d[15] + d[0]  * d[11] * d[13] + d[8]  * d[1]  * d[15] -
              d[8]  * d[3]  * d[13] - d[12] * d[1]  * d[11] + d[12] * d[3]  * d[9];
    inv[13] = d[0]  * d[9]  * d[14] - d[0]  * d[10] * d[13] - d[8]  * d[1]  * d[14] +
              d[8]  * d[2]  * d[13] + d[12] * d[1]  * d[10] - d[12] * d[2]  * d[9];

    inv[2] =  d[1]  * d[6]  * d[15] - d[1]  * d[7]  * d[14] - d[5]  * d[2]  * d[15] +
              d[5]  * d[3]  * d[14] + d[13] * d[2]  * d[7]  - d[13] * d[3]  * d[6];
    inv[6] = -d[0]  * d[6]  * d[15] + d[0]  * d[7]  * d[14] + d[4]  * d[2]  * d[15] -
              d[4]  * d[3]  * d[14] - d[12] * d[2]  * d[7]  + d[12] * d[3]  * d[6];
    inv[10] = d[0]  * d[5]  * d[15] - d[0]  * d[7]  * d[13] - d[4]  * d[1]  * d[15] +
              d[4]  * d[3]  * d[13] + d[12] * d[1]  * d[7]  - d[12] * d[3]  * d[5];
    inv[14] = -d[0] * d[5]  * d[14] + d[0]  * d[6]  * d[13] + d[4]  * d[1]  * d[14] -
              d[4]  * d[2]  * d[13] - d[12] * d[1]  * d[6]  + d[12] * d[2]  * d[5];

    inv[3] = -d[1]  * d[6]  * d[11] + d[1]  * d[7]  * d[10] + d[5]  * d[2]  * d[11] -
              d[5]  * d[3]  * d[10] - d[9]  * d[2]  * d[7]  + d[9]  * d[3]  * d[6];
    inv[7] =  d[0]  * d[6]  * d[11] - d[0]  * d[7]  * d[10] - d[4]  * d[2]  * d[11] +
              d[4]  * d[3]  * d[10] + d[8]  * d[2]  * d[7]  - d[8]  * d[3]  * d[6];
    inv[11] = -d[0] * d[5]  * d[11] + d[0]  * d[7]  * d[9]  + d[4]  * d[1]  * d[11] -
              d[4]  * d[3]  * d[9]  - d[8]  * d[1]  * d[7]  + d[8]  * d[3]  * d[5];
    inv[15] = d[0]  * d[5]  * d[10] - d[0]  * d[6]  * d[9]  - d[4]  * d[1]  * d[10] +
              d[4]  * d[2]  * d[9]  + d[8]  * d[1]  * d[6]  - d[8]  * d[2]  * d[5];

    double det = d[0] * inv[0] + d[1] * inv[4] + d[2] * inv[8] + d[3] * inv[12];
    if (fabs(det) < 1e-18) {
        std3D_sceneMat4Identity(out);
        return 0;
    }

    double invDet = 1.0 / det;
    for (int i = 0; i < 16; ++i) {
        out[i] = (float)(inv[i] * invDet);
    }
    return 1;
}

std3D_sceneFrame_t* std3D_sceneGetCurrentFrame(void)
{
    if (!g_std3D_sceneSingletonInit) {
        std3D_sceneInit(&g_std3D_sceneFrame);
        g_std3D_sceneSingletonInit = 1;
    }
    return &g_std3D_sceneFrame;
}

void std3D_sceneInit(std3D_sceneFrame_t* frame)
{
    if (!frame) return;
    memset(frame, 0, sizeof(*frame));

    std3D_sceneMat4Identity(frame->camera.view);
    std3D_sceneMat4Identity(frame->camera.proj);
    std3D_sceneMat4Identity(frame->camera.projUnjittered);
    std3D_sceneMat4Identity(frame->camera.viewProj);
    std3D_sceneMat4Identity(frame->camera.viewProjUnjittered);
    std3D_sceneMat4Identity(frame->camera.invViewProj);
    std3D_sceneMat4Identity(frame->camera.prevViewProj);

    frame->camera.camForward[1] = 1.0f;
    frame->camera.camRight[0]   = 1.0f;
    frame->camera.camUp[2]      = 1.0f;
    frame->camera.nearPlane     = 0.01f;
    frame->camera.farPlane      = 100.0f;
    frame->camera.fovY          = 1.04719755f; /* 60 deg */
    frame->camera.fovX          = 1.3962634f;
    frame->camera.aspect        = 16.0f / 9.0f;

    frame->ambientRGB[0] = 0.08f;
    frame->ambientRGB[1] = 0.08f;
    frame->ambientRGB[2] = 0.09f;
    frame->skyColorRGB[0] = 0.25f;
    frame->skyColorRGB[1] = 0.35f;
    frame->skyColorRGB[2] = 0.55f;

    frame->internal = (std3D_sceneInternalState_t*)calloc(1, sizeof(std3D_sceneInternalState_t));
}

void std3D_sceneShutdown(std3D_sceneFrame_t* frame)
{
    if (!frame) return;
    free(frame->tris);
    free(frame->lights);
    free(frame->materials);
    free(frame->internal);
    memset(frame, 0, sizeof(*frame));
    if (frame == &g_std3D_sceneFrame) {
        g_std3D_sceneSingletonInit = 0;
    }
}

void std3D_sceneResetHistory(std3D_sceneFrame_t* frame)
{
    if (!frame) return;
    frame->camera.hasPrevViewProj = 0;
    memcpy(frame->camera.prevViewProj, frame->camera.viewProjUnjittered, sizeof(frame->camera.prevViewProj));
    frame->camera.prevJitterXY[0] = 0.0f;
    frame->camera.prevJitterXY[1] = 0.0f;
    if (frame->internal) {
        memset(frame->internal->curObjs, 0, sizeof(frame->internal->curObjs));
        memset(frame->internal->prevObjs, 0, sizeof(frame->internal->prevObjs));
        frame->internal->hasPrevFrame = 0;
    }
}

void std3D_sceneNotifyLevelChange(std3D_sceneFrame_t* frame)
{
    if (!frame) return;
    /* Materials hold non-owning references into the departing level. */
    frame->frameValid = 0;
    frame->triCount = frame->staticTriCount = frame->dynamicTriCount = 0;
    frame->materialCount = frame->lightCount = 0;
    frame->levelRevision++;
#ifdef QOL_IMPROVEMENTS
    if (frame->internal)
        memset(frame->internal->pbrCache, 0, sizeof(frame->internal->pbrCache));
#endif
    std3D_sceneResetHistory(frame);
}

void std3D_sceneBeginFrame(std3D_sceneFrame_t* frame, uint32_t frameIndex)
{
    if (!frame) return;
    if (!frame->internal) {
        frame->internal = (std3D_sceneInternalState_t*)calloc(1, sizeof(std3D_sceneInternalState_t));
    }

    if (frame->internal) {
        if (frame->frameValid && frame->internal->hasPrevFrame &&
            frameIndex == frame->internal->lastFrameIndex + 1u) {
            memcpy(frame->camera.prevViewProj, frame->camera.viewProjUnjittered, sizeof(frame->camera.prevViewProj));
            frame->camera.prevJitterXY[0] = frame->camera.jitterXY[0];
            frame->camera.prevJitterXY[1] = frame->camera.jitterXY[1];
            frame->camera.hasPrevViewProj = 1;
            memcpy(frame->internal->prevObjs, frame->internal->curObjs, sizeof(frame->internal->prevObjs));
        } else {
            frame->camera.hasPrevViewProj = 0;
            memset(frame->internal->prevObjs, 0, sizeof(frame->internal->prevObjs));
        }

        memset(frame->internal->curObjs, 0, sizeof(frame->internal->curObjs));
        memset(frame->internal->matHash, 0, sizeof(frame->internal->matHash));
        frame->internal->lastFrameIndex = frameIndex;
        frame->internal->hasPrevFrame = 1;
    }

    frame->camera.frameIndex = frameIndex;
    frame->triCount        = 0;
    frame->staticTriCount  = 0;
    frame->dynamicTriCount = 0;
    frame->lightCount      = 0;
    frame->materialCount   = 0;
    frame->frameValid      = 0;
    frame->fogEnabled      = 0;
}

void std3D_sceneEndFrame(std3D_sceneFrame_t* frame)
{
    if (!frame) return;
    frame->sceneId++;
    frame->frameValid = 1;
    if (!frame->camera.hasPrevViewProj) {
        memcpy(frame->camera.prevViewProj, frame->camera.viewProjUnjittered, sizeof(frame->camera.prevViewProj));
    }
}

std3D_sceneFrame_t* std3D_sceneFrameForPresentation(uint32_t frameIndex)
{
    std3D_sceneFrame_t* frame = std3D_sceneGetCurrentFrame();
    if (frame->camera.frameIndex != frameIndex ||
        (!frame->triCount && !frame->lightCount))
        return NULL;
    if (!frame->frameValid)
        std3D_sceneEndFrame(frame);
    return frame;
}

void std3D_sceneSetCamera(std3D_sceneFrame_t* frame,
                          const float camPos[3],
                          const float camRight[3],
                          const float camForward[3],
                          const float camUp[3],
                          float fovYRadians,
                          float aspect,
                          float nearPlane,
                          float farPlane,
                          int viewportWidth,
                          int viewportHeight,
                          float jitterX,
                          float jitterY)
{
    if (!frame) return;
    std3D_sceneCamera_t* c = &frame->camera;

    float r[3] = { camRight ? camRight[0] : 1.0f, camRight ? camRight[1] : 0.0f, camRight ? camRight[2] : 0.0f };
    float f[3] = { camForward ? camForward[0] : 0.0f, camForward ? camForward[1] : 1.0f, camForward ? camForward[2] : 0.0f };
    float u[3] = { camUp ? camUp[0] : 0.0f, camUp ? camUp[1] : 0.0f, camUp ? camUp[2] : 1.0f };
    float p[3] = { camPos ? camPos[0] : 0.0f, camPos ? camPos[1] : 0.0f, camPos ? camPos[2] : 0.0f };

    std3D_vec3Normalize(r);
    std3D_vec3Normalize(f);
    std3D_vec3Normalize(u);

    /* Guard against degenerate camera basis */
    if (aspect <= 1e-4f) aspect = (viewportHeight > 0) ? ((float)viewportWidth / (float)viewportHeight) : (16.0f / 9.0f);
    if (nearPlane <= 1e-5f) nearPlane = 0.005f;
    if (farPlane <= nearPlane + 0.01f) farPlane = nearPlane + 100.0f;
    if (fovYRadians < 0.05f) fovYRadians = 0.05f;
    if (fovYRadians > 3.05f) fovYRadians = 3.05f;

    memcpy(c->camPos, p, sizeof(p));
    memcpy(c->camRight, r, sizeof(r));
    memcpy(c->camForward, f, sizeof(f));
    memcpy(c->camUp, u, sizeof(u));

    c->nearPlane = nearPlane;
    c->farPlane  = farPlane;
    c->fovY      = fovYRadians;
    c->aspect    = aspect;
    c->fovX      = 2.0f * atanf(tanf(fovYRadians * 0.5f) * aspect);
    c->viewportWidth  = viewportWidth;
    c->viewportHeight = viewportHeight;
    c->jitterXY[0]    = jitterX;
    c->jitterXY[1]    = jitterY;

    /* Column-major RH view matrix: eye.x = dot(r, P-cam), eye.y = dot(u, P-cam), eye.z = -dot(f, P-cam) */
    float tx = -(r[0] * p[0] + r[1] * p[1] + r[2] * p[2]);
    float ty = -(u[0] * p[0] + u[1] * p[1] + u[2] * p[2]);
    float tz =  (f[0] * p[0] + f[1] * p[1] + f[2] * p[2]);

    c->view[0]  = r[0];  c->view[1]  = u[0];  c->view[2]  = -f[0]; c->view[3]  = 0.0f;
    c->view[4]  = r[1];  c->view[5]  = u[1];  c->view[6]  = -f[1]; c->view[7]  = 0.0f;
    c->view[8]  = r[2];  c->view[9]  = u[2];  c->view[10] = -f[2]; c->view[11] = 0.0f;
    c->view[12] = tx;    c->view[13] = ty;    c->view[14] = tz;    c->view[15] = 1.0f;

    /* Standard column-major RH perspective projection (NDC z in [-1, 1]) */
    float tanHalfFov = tanf(fovYRadians * 0.5f);
    float fy = 1.0f / tanHalfFov;
    float fx = fy / aspect;
    float nf = 1.0f / (nearPlane - farPlane);

    memset(c->projUnjittered, 0, sizeof(c->projUnjittered));
    c->projUnjittered[0]  = fx;
    c->projUnjittered[5]  = fy;
    c->projUnjittered[10] = (farPlane + nearPlane) * nf;
    c->projUnjittered[11] = -1.0f;
    c->projUnjittered[14] = (2.0f * farPlane * nearPlane) * nf;

    memcpy(c->proj, c->projUnjittered, sizeof(c->proj));
    c->proj[8] += jitterX;
    c->proj[9] += jitterY;

    std3D_sceneMat4Multiply(c->viewProjUnjittered, c->projUnjittered, c->view);
    std3D_sceneMat4Multiply(c->viewProj, c->proj, c->view);
    std3D_sceneMat4Invert(c->invViewProj, c->viewProjUnjittered);

    if (!c->hasPrevViewProj) {
        memcpy(c->prevViewProj, c->viewProjUnjittered, sizeof(c->prevViewProj));
    }
}

void std3D_sceneInferPbrDefaults(const char* matName,
                                 uint32_t surfaceFlags,
                                 float* outRoughness,
                                 float* outMetallic,
                                 float* outDisplacement)
{
    float roughness    = 0.65f;
    float metallic     = 0.08f;
    float displacement = 0.0f;

    if (surfaceFlags & STD3D_SURF_FLAG_SKY) {
        roughness = 1.0f;
        metallic = 0.0f;
        displacement = 0.0f;
    } else if ((surfaceFlags & STD3D_SURF_FLAG_WATER) ||
               std3D_strContainsCI(matName, "wat") ||
               std3D_strContainsCI(matName, "slime") ||
               std3D_strContainsCI(matName, "liq") ||
               std3D_strContainsCI(matName, "pool") ||
               std3D_strContainsCI(matName, "river") ||
               std3D_strContainsCI(matName, "ocean")) {
        roughness = 0.08f;
        metallic = 0.0f;
        displacement = 0.015f;
    } else if (surfaceFlags & STD3D_SURF_FLAG_SABER_BLADE) {
        roughness = 0.15f;
        metallic = 0.0f;
        displacement = 0.0f;
    } else if (std3D_strContainsCI(matName, "chrome") ||
               std3D_strContainsCI(matName, "mirror") ||
               std3D_strContainsCI(matName, "gold") ||
               std3D_strContainsCI(matName, "brass") ||
               std3D_strContainsCI(matName, "hilt") ||
               std3D_strContainsCI(matName, "gloss")) {
        roughness = 0.18f;
        metallic = 0.90f;
        displacement = 0.005f;
    } else if (std3D_strContainsCI(matName, "saber") ||
               std3D_strContainsCI(matName, "sab")) {
        roughness = 0.15f;
        metallic = 0.0f;
        displacement = 0.0f;
    } else if (std3D_strContainsCI(matName, "glass") ||
               std3D_strContainsCI(matName, "win") ||
               std3D_strContainsCI(matName, "ice") ||
               std3D_strContainsCI(matName, "cryst") ||
               std3D_strContainsCI(matName, "visor") ||
               std3D_strContainsCI(matName, "lens") ||
               std3D_strContainsCI(matName, "scrn") ||
               std3D_strContainsCI(matName, "mon")) {
        roughness = 0.12f;
        metallic = 0.06f;
        displacement = 0.0f;
    } else if (std3D_strContainsCI(matName, "rust") ||
               std3D_strContainsCI(matName, "corrod")) {
        roughness = 0.68f;
        metallic = 0.35f;
        displacement = 0.015f;
    } else if (surfaceFlags & STD3D_SURF_FLAG_METAL) {
        /* SITH_SURFACE_METAL is authored primarily for metallic footstep audio (often on
         * dark painted ceilings & walls); keep roughness above SSR mirror cutoff (0.48)
         * so painted ceilings never project bright floor-reflection dots. */
        roughness = 0.54f;
        metallic = 0.40f;
        displacement = 0.01f;
    } else if (std3D_strContainsCI(matName, "met") ||
               std3D_strContainsCI(matName, "mtl") ||
               std3D_strContainsCI(matName, "steel") ||
               std3D_strContainsCI(matName, "iron") ||
               std3D_strContainsCI(matName, "hull") ||
               std3D_strContainsCI(matName, "imp") ||
               std3D_strContainsCI(matName, "pipe") ||
               std3D_strContainsCI(matName, "grat") ||
               std3D_strContainsCI(matName, "vent") ||
               std3D_strContainsCI(matName, "door") ||
               std3D_strContainsCI(matName, "trim") ||
               std3D_strContainsCI(matName, "plat") ||
               std3D_strContainsCI(matName, "pan") ||
               std3D_strContainsCI(matName, "rail") ||
               std3D_strContainsCI(matName, "tech") ||
               std3D_strContainsCI(matName, "comp") ||
               std3D_strContainsCI(matName, "mach") ||
               std3D_strContainsCI(matName, "drd") ||
               std3D_strContainsCI(matName, "turr") ||
               std3D_strContainsCI(matName, "ship") ||
               std3D_strContainsCI(matName, "tie") ||
               std3D_strContainsCI(matName, "atst")) {
        roughness = 0.58f;
        metallic = 0.28f;
        displacement = 0.008f;
    } else if ((surfaceFlags & STD3D_SURF_FLAG_FULLBRIGHT) ||
               std3D_strContainsCI(matName, "lit") ||
               std3D_strContainsCI(matName, "lgt") ||
               std3D_strContainsCI(matName, "light") ||
               std3D_strContainsCI(matName, "lamp") ||
               std3D_strContainsCI(matName, "glow") ||
               std3D_strContainsCI(matName, "neon") ||
               std3D_strContainsCI(matName, "cons") ||
               std3D_strContainsCI(matName, "sign") ||
               std3D_strContainsCI(matName, "lava") ||
               std3D_strContainsCI(matName, "fire")) {
        /* Keep light-fixture ("lit" / "lgt") architectural trims above SSR 0.48 cutoff
         * so painted ceilings containing light strips never mirror floor lights. */
        roughness = 0.56f;
        metallic = 0.12f;
        displacement = 0.0f;
    } else if (std3D_strContainsCI(matName, "marb")) {
        roughness = 0.38f;
        metallic = 0.04f;
        displacement = 0.01f;
    } else if (std3D_strContainsCI(matName, "tile") ||
               std3D_strContainsCI(matName, "flr") ||
               std3D_strContainsCI(matName, "floor")) {
        roughness = 0.56f;
        metallic = 0.04f;
        displacement = 0.01f;
    } else if (std3D_strContainsCI(matName, "stn") ||
               std3D_strContainsCI(matName, "stone") ||
               std3D_strContainsCI(matName, "rock") ||
               std3D_strContainsCI(matName, "rck") ||
               std3D_strContainsCI(matName, "brk") ||
               std3D_strContainsCI(matName, "brick") ||
               std3D_strContainsCI(matName, "conc") ||
               std3D_strContainsCI(matName, "wall") ||
               std3D_strContainsCI(matName, "cyn") ||
               std3D_strContainsCI(matName, "tmp") ||
               std3D_strContainsCI(matName, "ruin") ||
               std3D_strContainsCI(matName, "cave") ||
               std3D_strContainsCI(matName, "mtn")) {
        roughness = 0.82f;
        metallic = 0.0f;
        displacement = 0.025f;
    } else if (std3D_strContainsCI(matName, "wood") ||
               std3D_strContainsCI(matName, "crat") ||
               std3D_strContainsCI(matName, "plank") ||
               std3D_strContainsCI(matName, "bark") ||
               std3D_strContainsCI(matName, "tree")) {
        roughness = 0.74f;
        metallic = 0.0f;
        displacement = 0.015f;
    } else if (std3D_strContainsCI(matName, "sand") ||
               std3D_strContainsCI(matName, "dirt") ||
               std3D_strContainsCI(matName, "mud") ||
               std3D_strContainsCI(matName, "gras") ||
               std3D_strContainsCI(matName, "moss") ||
               std3D_strContainsCI(matName, "snow") ||
               std3D_strContainsCI(matName, "clth") ||
               std3D_strContainsCI(matName, "fab") ||
               std3D_strContainsCI(matName, "carp") ||
               std3D_strContainsCI(matName, "rug") ||
               std3D_strContainsCI(matName, "skin") ||
               std3D_strContainsCI(matName, "face") ||
               std3D_strContainsCI(matName, "hair")) {
        roughness = 0.88f;
        metallic = 0.0f;
        displacement = 0.008f;
    }

    if (outRoughness)    *outRoughness    = roughness;
    if (outMetallic)     *outMetallic     = metallic;
    if (outDisplacement) *outDisplacement = displacement;
}

// Added: many faces reuse the same MAT. Cache the rule result across frames,
// but still resolve the cel, palette, UV scale and textures for every face.
void std3D_sceneApplyPbrDefaults(std3D_sceneFrame_t* frame,
                                 std3D_sceneMaterial_t* mat,
                                 uint32_t surfaceFlags)
{
    if (!mat) return;
    std3D_pbrCacheEntry_t* entry = NULL;
    int hit = 0;
#ifdef QOL_IMPROVEMENTS
    if (frame && frame->internal) {
        uint32_t hash = 2166136261u;
        for (size_t i = 0; i < sizeof(mat->matName) && mat->matName[i]; ++i)
            hash = (hash ^ (uint8_t)mat->matName[i]) * 16777619u;
        const uint32_t mask = STD3D_PBR_CACHE_CAP - 1u;
        uint32_t slot = std3D_hashU32(hash ^ surfaceFlags) & mask;
        // Probe a few neighbors before replacing the first entry. A collision
        // can cause extra work but can never substitute another surface's values.
        entry = &frame->internal->pbrCache[slot];
        for (unsigned i = 0; i < 4; ++i) {
            std3D_pbrCacheEntry_t* candidate = &frame->internal->pbrCache[(slot + i) & mask];
            if (!candidate->valid) {
                entry = candidate;
                break;
            }
            if (candidate->surfaceFlags == surfaceFlags &&
                strncmp(candidate->name, mat->matName, sizeof(candidate->name)) == 0) {
                entry = candidate;
                hit = 1;
                break;
            }
        }
    }
#else
    (void)frame;
#endif

    float displacement;
    if (hit) {
        mat->roughnessFactor = entry->roughness;
        mat->metallicFactor = entry->metallic;
        displacement = entry->displacement;
    } else {
        char name[sizeof(mat->matName) + 1];
        memcpy(name, mat->matName, sizeof(mat->matName));
        name[sizeof(mat->matName)] = '\0';
        std3D_sceneInferPbrDefaults(name, surfaceFlags, &mat->roughnessFactor,
                                    &mat->metallicFactor, &displacement);
        if (entry) {
            memcpy(entry->name, mat->matName, sizeof(entry->name));
            entry->surfaceFlags = surfaceFlags;
            entry->roughness = mat->roughnessFactor;
            entry->metallic = mat->metallicFactor;
            entry->displacement = displacement;
            entry->valid = 1;
        }
    }
    if (mat->displacementFactor <= 0.0f)
        mat->displacementFactor = displacement;
    mat->flags |= STD3D_MAT_FLAG_PBR_INFERRED;
}

uint32_t std3D_sceneRegisterMaterial(std3D_sceneFrame_t* frame,
                                     const std3D_sceneMaterial_t* mat)
{
    if (!frame || !mat) return 0u;

    std3D_sceneMaterial_t normalized = *mat;
    if (normalized.albedoFactor[0] == 0.0f && normalized.albedoFactor[1] == 0.0f &&
        normalized.albedoFactor[2] == 0.0f && normalized.albedoFactor[3] == 0.0f) {
        normalized.albedoFactor[0] = 1.0f;
        normalized.albedoFactor[1] = 1.0f;
        normalized.albedoFactor[2] = 1.0f;
        normalized.albedoFactor[3] = 1.0f;
    }
    if (normalized.roughnessFactor <= 0.0f) {
        uint32_t surfHint = 0u;
        if (normalized.flags & STD3D_MAT_FLAG_WATER)      surfHint |= STD3D_SURF_FLAG_WATER;
        if (normalized.flags & STD3D_MAT_FLAG_SKY)        surfHint |= STD3D_SURF_FLAG_SKY;
        if (normalized.flags & STD3D_MAT_FLAG_FULLBRIGHT) surfHint |= STD3D_SURF_FLAG_FULLBRIGHT;
        float r = 0.65f, m = 0.08f, d = 0.0f;
        std3D_sceneInferPbrDefaults(normalized.matName, surfHint, &r, &m, &d);
        normalized.roughnessFactor = r;
        if (!(normalized.flags & STD3D_MAT_FLAG_HAS_METALLIC) && normalized.metallicFactor == 0.0f) {
            normalized.metallicFactor = m;
        }
        if (!(normalized.flags & STD3D_MAT_FLAG_HAS_DISPLACEMENT) && normalized.displacementFactor == 0.0f) {
            normalized.displacementFactor = d;
        }
        normalized.flags |= STD3D_MAT_FLAG_PBR_INFERRED;
    }
    if (normalized.roughnessFactor < 0.04f) normalized.roughnessFactor = 0.04f;
    if (normalized.roughnessFactor > 1.0f)  normalized.roughnessFactor = 1.0f;
    if (normalized.metallicFactor < 0.0f)   normalized.metallicFactor  = 0.0f;
    if (normalized.metallicFactor > 1.0f)   normalized.metallicFactor  = 1.0f;

    uint32_t hash = std3D_hashMaterial(&normalized);
    if (frame->internal) {
        uint32_t mask = STD3D_SCENE_MAT_HASH_CAP - 1u;
        uint32_t slot = hash & mask;
        for (uint32_t probe = 0; probe < STD3D_SCENE_MAT_HASH_CAP; ++probe) {
            std3D_matHashSlot_t* e = &frame->internal->matHash[(slot + probe) & mask];
            if (!e->used) {
                break;
            }
            if (e->hash == hash && e->matId < frame->materialCount &&
                std3D_matEquals(&frame->materials[e->matId], &normalized)) {
                return e->matId;
            }
        }
    }

    if (frame->materialCount >= frame->materialCapacity) {
        uint32_t newCap = frame->materialCapacity ? (frame->materialCapacity * 2u) : 256u;
        std3D_sceneMaterial_t* grown = (std3D_sceneMaterial_t*)realloc(
            frame->materials, (size_t)newCap * sizeof(std3D_sceneMaterial_t));
        if (!grown) return 0u;
        frame->materials = grown;
        frame->materialCapacity = newCap;
    }

    uint32_t newId = frame->materialCount++;
    frame->materials[newId] = normalized;

    if (frame->internal) {
        uint32_t mask = STD3D_SCENE_MAT_HASH_CAP - 1u;
        uint32_t slot = hash & mask;
        for (uint32_t probe = 0; probe < STD3D_SCENE_MAT_HASH_CAP; ++probe) {
            std3D_matHashSlot_t* e = &frame->internal->matHash[(slot + probe) & mask];
            if (!e->used) {
                e->used  = 1u;
                e->hash  = hash;
                e->matId = newId;
                break;
            }
        }
    }

    return newId;
}

static void std3D_fillTriNormalAndTangent(std3D_sceneTri_t* t)
{
    float e1[3] = {
        t->v[1].pos[0] - t->v[0].pos[0],
        t->v[1].pos[1] - t->v[0].pos[1],
        t->v[1].pos[2] - t->v[0].pos[2]
    };
    float e2[3] = {
        t->v[2].pos[0] - t->v[0].pos[0],
        t->v[2].pos[1] - t->v[0].pos[1],
        t->v[2].pos[2] - t->v[0].pos[2]
    };
    float fn[3] = {
        e1[1] * e2[2] - e1[2] * e2[1],
        e1[2] * e2[0] - e1[0] * e2[2],
        e1[0] * e2[1] - e1[1] * e2[0]
    };
    float fnLenSq = fn[0] * fn[0] + fn[1] * fn[1] + fn[2] * fn[2];
    if (fnLenSq > 1e-16f) {
        float inv = 1.0f / sqrtf(fnLenSq);
        fn[0] *= inv;
        fn[1] *= inv;
        fn[2] *= inv;
    } else {
        fn[0] = 0.0f; fn[1] = 0.0f; fn[2] = 1.0f;
    }

    float du1 = t->v[1].uv[0] - t->v[0].uv[0];
    float dv1 = t->v[1].uv[1] - t->v[0].uv[1];
    float du2 = t->v[2].uv[0] - t->v[0].uv[0];
    float dv2 = t->v[2].uv[1] - t->v[0].uv[1];
    float det = du1 * dv2 - du2 * dv1;

    float tanVec[3] = { 1.0f, 0.0f, 0.0f };
    float handedness = 1.0f;
    if (fabsf(det) > 1e-8f) {
        float invDet = 1.0f / det;
        tanVec[0] = (dv2 * e1[0] - dv1 * e2[0]) * invDet;
        tanVec[1] = (dv2 * e1[1] - dv1 * e2[1]) * invDet;
        tanVec[2] = (dv2 * e1[2] - dv1 * e2[2]) * invDet;
        float bitan[3] = {
            (-du2 * e1[0] + du1 * e2[0]) * invDet,
            (-du2 * e1[1] + du1 * e2[1]) * invDet,
            (-du2 * e1[2] + du1 * e2[2]) * invDet
        };
        std3D_vec3Normalize(tanVec);
        float c[3] = {
            fn[1] * tanVec[2] - fn[2] * tanVec[1],
            fn[2] * tanVec[0] - fn[0] * tanVec[2],
            fn[0] * tanVec[1] - fn[1] * tanVec[0]
        };
        if (c[0] * bitan[0] + c[1] * bitan[1] + c[2] * bitan[2] < 0.0f) {
            handedness = -1.0f;
        }
    } else {
        /* Fallback orthonormal tangent perpendicular to face normal */
        float ref[3] = { 0.0f, 0.0f, 1.0f };
        if (fabsf(fn[2]) > 0.9f) { ref[0] = 1.0f; ref[2] = 0.0f; }
        tanVec[0] = ref[1] * fn[2] - ref[2] * fn[1];
        tanVec[1] = ref[2] * fn[0] - ref[0] * fn[2];
        tanVec[2] = ref[0] * fn[1] - ref[1] * fn[0];
        std3D_vec3Normalize(tanVec);
    }

    for (int i = 0; i < 3; ++i) {
        float nSq = t->v[i].normal[0] * t->v[i].normal[0] +
                    t->v[i].normal[1] * t->v[i].normal[1] +
                    t->v[i].normal[2] * t->v[i].normal[2];
        if (nSq < 1e-8f) {
            t->v[i].normal[0] = fn[0];
            t->v[i].normal[1] = fn[1];
            t->v[i].normal[2] = fn[2];
        } else {
            std3D_vec3Normalize(t->v[i].normal);
        }

        float tSq = t->v[i].tangent[0] * t->v[i].tangent[0] +
                    t->v[i].tangent[1] * t->v[i].tangent[1] +
                    t->v[i].tangent[2] * t->v[i].tangent[2];
        if (tSq < 1e-8f) {
            /* Gram-Schmidt orthogonalize tangent against vertex normal */
            float* n = t->v[i].normal;
            float d = n[0] * tanVec[0] + n[1] * tanVec[1] + n[2] * tanVec[2];
            t->v[i].tangent[0] = tanVec[0] - n[0] * d;
            t->v[i].tangent[1] = tanVec[1] - n[1] * d;
            t->v[i].tangent[2] = tanVec[2] - n[2] * d;
            std3D_vec3Normalize(t->v[i].tangent);
            t->v[i].tangent[3] = handedness;
        }
    }
}

int std3D_sceneAddTriangle(std3D_sceneFrame_t* frame, const std3D_sceneTri_t* tri)
{
    if (!frame || !tri) return 0;

    if (frame->triCount >= frame->triCapacity) {
        uint32_t newCap = frame->triCapacity ? (frame->triCapacity * 2u) : 4096u;
        std3D_sceneTri_t* grown = (std3D_sceneTri_t*)realloc(
            frame->tris, (size_t)newCap * sizeof(std3D_sceneTri_t));
        if (!grown) return 0;
        frame->tris = grown;
        frame->triCapacity = newCap;
    }

    std3D_sceneTri_t* dst = &frame->tris[frame->triCount++];
    *dst = *tri;
    std3D_fillTriNormalAndTangent(dst);

    if (dst->surfaceFlags & STD3D_SURF_FLAG_DYNAMIC_3DO) {
        frame->dynamicTriCount++;
    } else {
        frame->staticTriCount++;
    }
    return 1;
}

void std3D_sceneRecordObjectTransform(std3D_sceneFrame_t* frame,
                                      int32_t objectId,
                                      const float mat34[12])
{
    if (!frame || !frame->internal || !mat34 || objectId < 0) return;

    uint32_t mask = STD3D_SCENE_OBJ_TABLE_CAP - 1u;
    uint32_t slot = std3D_hashU32((uint32_t)objectId) & mask;
    for (uint32_t probe = 0; probe < STD3D_SCENE_OBJ_TABLE_CAP; ++probe) {
        std3D_objTransformEntry_t* e = &frame->internal->curObjs[(slot + probe) & mask];
        if (!e->used || e->objectId == objectId) {
            e->used = 1u;
            e->objectId = objectId;
            memcpy(e->mat34, mat34, sizeof(e->mat34));
            return;
        }
    }
}

int std3D_sceneGetPrevObjectTransform(const std3D_sceneFrame_t* frame,
                                      int32_t objectId,
                                      float outPrevMat34[12])
{
    if (!frame || !frame->internal || !outPrevMat34 || objectId < 0) return 0;

    uint32_t mask = STD3D_SCENE_OBJ_TABLE_CAP - 1u;
    uint32_t slot = std3D_hashU32((uint32_t)objectId) & mask;
    for (uint32_t probe = 0; probe < STD3D_SCENE_OBJ_TABLE_CAP; ++probe) {
        const std3D_objTransformEntry_t* e = &frame->internal->prevObjs[(slot + probe) & mask];
        if (!e->used) return 0;
        if (e->objectId == objectId) {
            memcpy(outPrevMat34, e->mat34, sizeof(e->mat34));
            return 1;
        }
    }
    return 0;
}

void std3D_sceneComputePrevPos(const std3D_sceneFrame_t* frame,
                               int32_t objectId,
                               const float localPos[3],
                               const float curWorldPos[3],
                               float outPrevWorldPos[3])
{
    if (!outPrevWorldPos) return;
    if (!curWorldPos) {
        outPrevWorldPos[0] = outPrevWorldPos[1] = outPrevWorldPos[2] = 0.0f;
        return;
    }

    float prevMat[12];
    if (localPos && objectId >= 0 && std3D_sceneGetPrevObjectTransform(frame, objectId, prevMat)) {
        /* rdMatrix34 convention: world = rvec*x + lvec*y + uvec*z + scale */
        float lx = localPos[0];
        float ly = localPos[1];
        float lz = localPos[2];
        outPrevWorldPos[0] = prevMat[0] * lx + prevMat[3] * ly + prevMat[6] * lz + prevMat[9];
        outPrevWorldPos[1] = prevMat[1] * lx + prevMat[4] * ly + prevMat[7] * lz + prevMat[10];
        outPrevWorldPos[2] = prevMat[2] * lx + prevMat[5] * ly + prevMat[8] * lz + prevMat[11];
    } else {
        outPrevWorldPos[0] = curWorldPos[0];
        outPrevWorldPos[1] = curWorldPos[1];
        outPrevWorldPos[2] = curWorldPos[2];
    }
}

int std3D_sceneAddLight(std3D_sceneFrame_t* frame, const std3D_sceneLight_t* light)
{
    if (!frame || !light) return 0;
    if (light->intensity <= 0.0f) return 0;

    if (frame->lightCount >= frame->lightCapacity) {
        uint32_t newCap = frame->lightCapacity ? (frame->lightCapacity * 2u) : 128u;
        std3D_sceneLight_t* grown = (std3D_sceneLight_t*)realloc(
            frame->lights, (size_t)newCap * sizeof(std3D_sceneLight_t));
        if (!grown) return 0;
        frame->lights = grown;
        frame->lightCapacity = newCap;
    }

    std3D_sceneLight_t* dst = &frame->lights[frame->lightCount++];
    *dst = *light;
    if (dst->type == STD3D_LIGHT_DIRECTIONAL_SKY) {
        std3D_vec3Normalize(dst->posA);
    }
    return 1;
}

int std3D_sceneAddPointLight(std3D_sceneFrame_t* frame,
                             const float pos[3],
                             const float colorRGB[3],
                             float intensity,
                             float radius,
                             int castShadows,
                             int32_t ownerThingId,
                             int32_t sectorId)
{
    if (!frame || !pos || !colorRGB) return 0;
    std3D_sceneLight_t l;
    memset(&l, 0, sizeof(l));
    l.type          = STD3D_LIGHT_POINT;
    l.posA[0]       = pos[0]; l.posA[1] = pos[1]; l.posA[2] = pos[2];
    l.posB[0]       = pos[0]; l.posB[1] = pos[1]; l.posB[2] = pos[2];
    l.colorRGB[0]   = colorRGB[0]; l.colorRGB[1] = colorRGB[1]; l.colorRGB[2] = colorRGB[2];
    l.intensity     = intensity;
    l.radius        = (radius > 0.001f) ? radius : 0.5f;
    l.capsuleRadius = 0.02f;
    l.castShadows   = castShadows ? 1 : 0;
    l.ownerThingId  = ownerThingId;
    l.sectorId      = sectorId;
    return std3D_sceneAddLight(frame, &l);
}

int std3D_sceneAddCapsuleSaberLight(std3D_sceneFrame_t* frame,
                                    const float hiltPos[3],
                                    const float tipPos[3],
                                    const float colorRGB[3],
                                    float intensity,
                                    float radius,
                                    float capsuleRadius,
                                    int castShadows,
                                    int32_t ownerThingId,
                                    int32_t sectorId)
{
    if (!frame || !hiltPos || !tipPos || !colorRGB) return 0;
    std3D_sceneLight_t l;
    memset(&l, 0, sizeof(l));
    l.type          = STD3D_LIGHT_CAPSULE_SABER;
    l.posA[0]       = hiltPos[0]; l.posA[1] = hiltPos[1]; l.posA[2] = hiltPos[2];
    l.posB[0]       = tipPos[0];  l.posB[1] = tipPos[1];  l.posB[2] = tipPos[2];
    l.colorRGB[0]   = colorRGB[0]; l.colorRGB[1] = colorRGB[1]; l.colorRGB[2] = colorRGB[2];
    l.intensity     = intensity;
    l.radius        = (radius > 0.05f) ? radius : 1.2f;
    l.capsuleRadius = (capsuleRadius > 0.001f) ? capsuleRadius : 0.015f;
    l.castShadows   = castShadows ? 1 : 0;
    l.ownerThingId  = ownerThingId;
    l.sectorId      = sectorId;
    return std3D_sceneAddLight(frame, &l);
}

int std3D_sceneAddDirectionalSkyLight(std3D_sceneFrame_t* frame,
                                      const float dirToLight[3],
                                      const float colorRGB[3],
                                      float intensity,
                                      int castShadows)
{
    if (!frame || !dirToLight || !colorRGB) return 0;
    std3D_sceneLight_t l;
    memset(&l, 0, sizeof(l));
    l.type          = STD3D_LIGHT_DIRECTIONAL_SKY;
    l.posA[0]       = dirToLight[0]; l.posA[1] = dirToLight[1]; l.posA[2] = dirToLight[2];
    l.colorRGB[0]   = colorRGB[0];   l.colorRGB[1] = colorRGB[1]; l.colorRGB[2] = colorRGB[2];
    l.intensity     = intensity;
    l.radius        = 1000.0f;
    l.capsuleRadius = 0.0f;
    l.castShadows   = castShadows ? 1 : 0;
    l.ownerThingId  = -1;
    l.sectorId      = -1;
    return std3D_sceneAddLight(frame, &l);
}
