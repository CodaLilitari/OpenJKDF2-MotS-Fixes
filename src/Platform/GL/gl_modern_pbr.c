/*
 * OpenJKDF2 Phase 2 OpenGL GPU World-Space PBR, Dynamic RGB & Capsule Lightsabers,
 * PCF/PCSS Real-Time Soft Shadows & GL_RG16F Motion Vectors
 *
 * SPDX-License-Identifier: 0BSD
 */

#ifdef SDL2_RENDER

#include "Platform/GL/gl_modern_pbr.h"
#include "Platform/GL/gl_modern_post.h"
#include "Platform/GL/jkgm.h"
#include "stdPlatform.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef GL_DEPTH_COMPONENT24
#define GL_DEPTH_COMPONENT24 0x81A6
#endif
#ifndef GL_CLAMP_TO_BORDER
#define GL_CLAMP_TO_BORDER 0x812D
#endif
#ifndef GL_TEXTURE_BORDER_COLOR
#define GL_TEXTURE_BORDER_COLOR 0x1004
#endif

#define GLMOD_MAX_POINT_LIGHTS   64
#define GLMOD_MAX_CAPSULE_LIGHTS 16
#define GLMOD_SHADOW_MAPS        2

/* Must match layout(std140) ModernCameraUBO in modern_world_v/f.glsl */
typedef struct glModernPbr_CameraUbo_t
{
    float viewProj[16];
    float prevViewProj[16];
    float view[16];
    float cameraPos[4];
    float jitterResolution[4];
    float ambientSkyDir[4];
    float ambientSkyColor[4];
    float colorTint[4];
    float colorFilter[4];
    float colorAdd[4];
    float fogColor[4];
    float fogParams[4];
    float fogParams2[4];
    float shadowViewProj[2][16];
    float shadowParams[4];
} glModernPbr_CameraUbo_t;

typedef struct glModernPbr_PointLightStd140_t
{
    float posRadius[4];
    float colorIntensity[4];
} glModernPbr_PointLightStd140_t;

typedef struct glModernPbr_CapsuleLightStd140_t
{
    float p0Radius[4];
    float p1Range[4];
    float colorIntensity[4];
} glModernPbr_CapsuleLightStd140_t;

/* Must match layout(std140) ModernLightsUBO in modern_world_f.glsl */
typedef struct glModernPbr_LightsUbo_t
{
    float lightCounts[4];
    glModernPbr_PointLightStd140_t   pointLights[GLMOD_MAX_POINT_LIGHTS];
    glModernPbr_CapsuleLightStd140_t capsuleLights[GLMOD_MAX_CAPSULE_LIGHTS];
} glModernPbr_LightsUbo_t;

/* Interleaved vertex uploaded to GPU VBO (76 bytes/vert) */
typedef struct glModernPbr_Vertex_t
{
    float pos[3];
    float prevPos[3];
    float normal[3];
    float uv[2];
    float color[4];
    float light;
    float emissive[3];
} glModernPbr_Vertex_t;

typedef struct glModernPbr_Batch_t
{
    uint32_t firstVertex;
    uint32_t vertexCount;
    uint32_t matId;
    uint32_t surfaceFlags;
    int      bucket; /* 0 = opaque/cutout world, 1 = translucent world, 2 = POV model */
} glModernPbr_Batch_t;

static int    s_pbrAttempted = 0;
static GLuint s_progWorld    = 0;
static GLuint s_progShadow   = 0;
static GLuint s_pbrVao       = 0;
static GLuint s_pbrVbo       = 0;
static GLuint s_shadowVao    = 0;
static GLuint s_cameraUbo    = 0;
static GLuint s_lightsUbo    = 0;

/* Cached world shader uniform locations */
static GLint u_compactZ         = -1;
static GLint u_albedoTex        = -1;
static GLint u_worldPalette     = -1;
static GLint u_worldPalLights   = -1;
static GLint u_emissiveTex      = -1;
static GLint u_displacementTex  = -1;
static GLint u_normalTex        = -1;
static GLint u_roughnessTex     = -1;
static GLint u_metallicTex      = -1;
static GLint u_shadowMap0       = -1;
static GLint u_shadowMap1       = -1;
static GLint u_texMode          = -1;
static GLint u_blendMode        = -1;
static GLint u_pointShare = -1;
static GLint u_surfaceClass     = -1;
static GLint u_fogClass         = -1;
static GLint u_saberRgbEnabled  = -1;
static GLint u_saberRgbColor    = -1;
static GLint u_albedoFactor     = -1;
static GLint u_emissiveFactor   = -1;
static GLint u_dispFactor       = -1;
static GLint u_pbrFactors       = -1;

/* Cached shadow shader uniform locations */
static GLint u_shLightVP        = -1;
static GLint u_shAlbedoTex      = -1;
static GLint u_shAlphaTest      = -1;
static GLint u_shIsPaletted     = -1;

/* Shadow map FBOs */
static GLuint s_shadowFbo[GLMOD_SHADOW_MAPS] = {0, 0};
static GLuint s_shadowTex[GLMOD_SHADOW_MAPS] = {0, 0};
static int    s_shadowSize = 0;

/* Reusable CPU scratch buffers */
static glModernPbr_Vertex_t* s_cpuVerts    = NULL;
static size_t                s_cpuVertCap  = 0;
static glModernPbr_Batch_t*  s_cpuBatches  = NULL;
static size_t                s_cpuBatchCap = 0;
static uint32_t*             s_triOrder    = NULL;
static size_t                s_triOrderCap = 0;

static void pbr_vec3Sub(float out[3], const float a[3], const float b[3])
{
    out[0] = a[0] - b[0];
    out[1] = a[1] - b[1];
    out[2] = a[2] - b[2];
}

static void pbr_vec3Cross(float out[3], const float a[3], const float b[3])
{
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

static float pbr_vec3Dot(const float a[3], const float b[3])
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void pbr_vec3Normalize(float v[3])
{
    float len2 = pbr_vec3Dot(v, v);
    if (len2 > 1e-12f)
    {
        float inv = 1.0f / sqrtf(len2);
        v[0] *= inv;
        v[1] *= inv;
        v[2] *= inv;
    }
    else
    {
        v[0] = 0.0f; v[1] = 0.0f; v[2] = 1.0f;
    }
}

/* Column-major RH lookAt matrix */
static void pbr_makeLookAt(float out[16], const float eye[3], const float center[3], const float upHint[3])
{
    float f[3];
    pbr_vec3Sub(f, center, eye);
    pbr_vec3Normalize(f);

    float up[3] = { upHint[0], upHint[1], upHint[2] };
    if (fabsf(pbr_vec3Dot(f, up)) > 0.98f)
    {
        up[0] = 0.0f; up[1] = 1.0f; up[2] = 0.0f;
        if (fabsf(pbr_vec3Dot(f, up)) > 0.98f) { up[0] = 1.0f; up[1] = 0.0f; up[2] = 0.0f; }
    }

    float s[3];
    pbr_vec3Cross(s, f, up);
    pbr_vec3Normalize(s);

    float u[3];
    pbr_vec3Cross(u, s, f);

    memset(out, 0, sizeof(float) * 16);
    out[0] =  s[0]; out[4] =  s[1]; out[8]  =  s[2]; out[12] = -pbr_vec3Dot(s, eye);
    out[1] =  u[0]; out[5] =  u[1]; out[9]  =  u[2]; out[13] = -pbr_vec3Dot(u, eye);
    out[2] = -f[0]; out[6] = -f[1]; out[10] = -f[2]; out[14] =  pbr_vec3Dot(f, eye);
    out[15] = 1.0f;
}

/* Column-major OpenGL RH orthographic projection (-1..+1 NDC Z) */
static void pbr_makeOrtho(float out[16], float left, float right, float bottom, float top, float zNear, float zFar)
{
    memset(out, 0, sizeof(float) * 16);
    out[0]  = 2.0f / (right - left);
    out[5]  = 2.0f / (top - bottom);
    out[10] = -2.0f / (zFar - zNear);
    out[12] = -(right + left) / (right - left);
    out[13] = -(top + bottom) / (top - bottom);
    out[14] = -(zFar + zNear) / (zFar - zNear);
    out[15] = 1.0f;
}

static void glModernPbr_DestroyShadows(void)
{
    for (int i = 0; i < GLMOD_SHADOW_MAPS; ++i)
    {
        if (s_shadowFbo[i]) glDeleteFramebuffers(1, &s_shadowFbo[i]);
        if (s_shadowTex[i]) glDeleteTextures(1, &s_shadowTex[i]);
        s_shadowFbo[i] = 0;
        s_shadowTex[i] = 0;
    }
    s_shadowSize = 0;
}

static int glModernPbr_EnsureShadows(int size)
{
    if (size < 256) size = 256;
    if (size > 2048) size = 2048;
    if (s_shadowSize == size && s_shadowFbo[0] && s_shadowFbo[1])
        return 1;

    glModernPbr_DestroyShadows();

    GLint prevFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);

    for (int i = 0; i < GLMOD_SHADOW_MAPS; ++i)
    {
        glGenFramebuffers(1, &s_shadowFbo[i]);
        glBindFramebuffer(GL_FRAMEBUFFER, s_shadowFbo[i]);

        glGenTextures(1, &s_shadowTex[i]);
        glBindTexture(GL_TEXTURE_2D, s_shadowTex[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
#if !defined(ARCH_WASM) && !defined(TARGET_ANDROID) && !defined(TARGET_IOS)
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
        {
            const GLfloat border[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
            glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
        }
#else
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
#endif
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, s_shadowTex[i], 0);
        {
            GLenum none = GL_NONE;
            glDrawBuffers(1, &none);
            glReadBuffer(GL_NONE);
        }
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
            glModernPbr_DestroyShadows();
            return 0;
        }
    }

    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
    s_shadowSize = size;
    return 1;
}

static int glModernPbr_EnsureResources(void)
{
    if (s_pbrAttempted)
        return (s_progWorld != 0);
    s_pbrAttempted = 1;

    s_progWorld = glModern_LoadProgramVertFrag("shaders/modern_world_v.glsl", "shaders/modern_world_f.glsl");
    if (!s_progWorld)
        return 0;

    s_progShadow = glModern_LoadProgramVertFrag("shaders/shadow_depth_v.glsl", "shaders/shadow_depth_f.glsl");

    /* Bind UBO blocks */
    GLuint camBlock = glGetUniformBlockIndex(s_progWorld, "ModernCameraUBO");
    if (camBlock != GL_INVALID_INDEX)
        glUniformBlockBinding(s_progWorld, camBlock, 0);

    GLuint lightBlock = glGetUniformBlockIndex(s_progWorld, "ModernLightsUBO");
    if (lightBlock != GL_INVALID_INDEX)
        glUniformBlockBinding(s_progWorld, lightBlock, 1);

    u_compactZ        = glGetUniformLocation(s_progWorld, "jkCompactPositionZ");
    u_albedoTex       = glGetUniformLocation(s_progWorld, "u_albedoTex");
    u_worldPalette    = glGetUniformLocation(s_progWorld, "u_worldPalette");
    u_worldPalLights  = glGetUniformLocation(s_progWorld, "u_worldPaletteLights");
    u_emissiveTex     = glGetUniformLocation(s_progWorld, "u_emissiveTex");
    u_displacementTex = glGetUniformLocation(s_progWorld, "u_displacementTex");
    u_normalTex       = glGetUniformLocation(s_progWorld, "u_normalTex");
    u_roughnessTex    = glGetUniformLocation(s_progWorld, "u_roughnessTex");
    u_metallicTex     = glGetUniformLocation(s_progWorld, "u_metallicTex");
    u_shadowMap0      = glGetUniformLocation(s_progWorld, "u_shadowMap0");
    u_shadowMap1      = glGetUniformLocation(s_progWorld, "u_shadowMap1");
    u_texMode         = glGetUniformLocation(s_progWorld, "u_texMode");
    u_blendMode       = glGetUniformLocation(s_progWorld, "u_blendMode");
    u_pointShare = glGetUniformLocation(s_progWorld, "u_pointShare");
    u_surfaceClass    = glGetUniformLocation(s_progWorld, "u_surfaceClass");
    u_fogClass        = glGetUniformLocation(s_progWorld, "u_fogClass");
    u_saberRgbEnabled = glGetUniformLocation(s_progWorld, "u_saberRgbEnabled");
    u_saberRgbColor   = glGetUniformLocation(s_progWorld, "u_saberRgbColor");
    u_albedoFactor    = glGetUniformLocation(s_progWorld, "u_albedoFactor");
    u_emissiveFactor  = glGetUniformLocation(s_progWorld, "u_emissiveFactor");
    u_dispFactor      = glGetUniformLocation(s_progWorld, "u_displacementFactor");
    u_pbrFactors      = glGetUniformLocation(s_progWorld, "u_pbrFactors");

    if (s_progShadow)
    {
        u_shLightVP    = glGetUniformLocation(s_progShadow, "u_lightViewProj");
        u_shAlbedoTex  = glGetUniformLocation(s_progShadow, "u_albedoTex");
        u_shAlphaTest  = glGetUniformLocation(s_progShadow, "u_alphaTest");
        u_shIsPaletted = glGetUniformLocation(s_progShadow, "u_isPaletted");
    }

    GLint prevVao = 0;
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);

    glGenBuffers(1, &s_pbrVbo);
    glGenBuffers(1, &s_cameraUbo);
    glGenBuffers(1, &s_lightsUbo);

    glBindBuffer(GL_UNIFORM_BUFFER, s_cameraUbo);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(glModernPbr_CameraUbo_t), NULL, GL_STREAM_DRAW);
    glBindBuffer(GL_UNIFORM_BUFFER, s_lightsUbo);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(glModernPbr_LightsUbo_t), NULL, GL_STREAM_DRAW);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);

    glGenVertexArrays(1, &s_pbrVao);
    glBindVertexArray(s_pbrVao);
    glBindBuffer(GL_ARRAY_BUFFER, s_pbrVbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(glModernPbr_Vertex_t), (GLvoid*)offsetof(glModernPbr_Vertex_t, pos));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(glModernPbr_Vertex_t), (GLvoid*)offsetof(glModernPbr_Vertex_t, prevPos));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(glModernPbr_Vertex_t), (GLvoid*)offsetof(glModernPbr_Vertex_t, normal));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(glModernPbr_Vertex_t), (GLvoid*)offsetof(glModernPbr_Vertex_t, uv));
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, sizeof(glModernPbr_Vertex_t), (GLvoid*)offsetof(glModernPbr_Vertex_t, color));
    glEnableVertexAttribArray(5);
    glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, sizeof(glModernPbr_Vertex_t), (GLvoid*)offsetof(glModernPbr_Vertex_t, light));
    glEnableVertexAttribArray(6);
    glVertexAttribPointer(6, 3, GL_FLOAT, GL_FALSE, sizeof(glModernPbr_Vertex_t), (GLvoid*)offsetof(glModernPbr_Vertex_t, emissive));

    if (s_progShadow)
    {
        glGenVertexArrays(1, &s_shadowVao);
        glBindVertexArray(s_shadowVao);
        glBindBuffer(GL_ARRAY_BUFFER, s_pbrVbo);
        GLint aPos = glGetAttribLocation(s_progShadow, "a_pos");
        GLint aUv  = glGetAttribLocation(s_progShadow, "a_uv");
        if (aPos >= 0) {
            glEnableVertexAttribArray((GLuint)aPos);
            glVertexAttribPointer((GLuint)aPos, 3, GL_FLOAT, GL_FALSE, sizeof(glModernPbr_Vertex_t), (GLvoid*)offsetof(glModernPbr_Vertex_t, pos));
        }
        if (aUv >= 0) {
            glEnableVertexAttribArray((GLuint)aUv);
            glVertexAttribPointer((GLuint)aUv, 2, GL_FLOAT, GL_FALSE, sizeof(glModernPbr_Vertex_t), (GLvoid*)offsetof(glModernPbr_Vertex_t, uv));
        }
    }

    glBindVertexArray((GLuint)prevVao);
    return 1;
}

void glModernPbr_Init(void)
{
    /* Lazy GPU resource init on first Phase 2 draw so Classic mode incurs zero overhead. */
}

void glModernPbr_Shutdown(void)
{
    glModernPbr_DestroyShadows();

    if (s_progWorld)  glDeleteProgram(s_progWorld);
    if (s_progShadow) glDeleteProgram(s_progShadow);
    if (s_pbrVao)     glDeleteVertexArrays(1, &s_pbrVao);
    if (s_shadowVao)  glDeleteVertexArrays(1, &s_shadowVao);
    if (s_pbrVbo)     glDeleteBuffers(1, &s_pbrVbo);
    if (s_cameraUbo)  glDeleteBuffers(1, &s_cameraUbo);
    if (s_lightsUbo)  glDeleteBuffers(1, &s_lightsUbo);

    s_progWorld = s_progShadow = 0;
    s_pbrVao = s_shadowVao = 0;
    s_pbrVbo = s_cameraUbo = s_lightsUbo = 0;
    s_pbrAttempted = 0;

    free(s_cpuVerts);    s_cpuVerts = NULL;   s_cpuVertCap = 0;
    free(s_cpuBatches);  s_cpuBatches = NULL; s_cpuBatchCap = 0;
    free(s_triOrder);    s_triOrder = NULL;   s_triOrderCap = 0;
}

static int pbr_triBucket(uint32_t surfaceFlags)
{
    if (surfaceFlags & STD3D_SURF_FLAG_POV_MODEL)
        return 2;
    if (surfaceFlags & STD3D_SURF_FLAG_TRANSLUCENT)
        return 1;
    return 0;
}

/* A picture that only glows (JkGfxMod explosions, bolts and muzzle flashes: an albedo factor
 * without alpha) covers nothing, so it is added to the scene like any translucent face. */
static uint32_t pbr_triFlags(const std3D_sceneFrame_t* scene, const std3D_sceneTri_t* tri)
{
    uint32_t flags = tri->surfaceFlags;
    if (tri->matId < scene->materialCount && scene->materials[tri->matId].albedoFactor[3] == 0.0f)
        flags = (flags & ~STD3D_SURF_FLAG_ALPHA_TEST) | STD3D_SURF_FLAG_TRANSLUCENT;
    return flags;
}

static const std3D_sceneFrame_t* s_sortScene = NULL;
static int pbr_compareTriIndex(const void* a, const void* b)
{
    uint32_t ia = *(const uint32_t*)a;
    uint32_t ib = *(const uint32_t*)b;
    const std3D_sceneTri_t* ta = &s_sortScene->tris[ia];
    const std3D_sceneTri_t* tb = &s_sortScene->tris[ib];
    const uint32_t flagsA = pbr_triFlags(s_sortScene, ta);
    const uint32_t flagsB = pbr_triFlags(s_sortScene, tb);

    int ba = pbr_triBucket(flagsA);
    int bb = pbr_triBucket(flagsB);
    if (ba != bb) return (ba < bb) ? -1 : 1;

    /* Preserve submission order for translucent faces so alpha sorting stays intact */
    if (ba == 1)
        return (ia < ib) ? -1 : (ia > ib ? 1 : 0);

    /* Inside bucket 2 (POV weapon + first-person saber), draw opaque hilt before translucent blade */
    if (ba == 2)
    {
        int transA = (flagsA & (STD3D_SURF_FLAG_TRANSLUCENT | STD3D_SURF_FLAG_SABER_BLADE)) ? 1 : 0;
        int transB = (flagsB & (STD3D_SURF_FLAG_TRANSLUCENT | STD3D_SURF_FLAG_SABER_BLADE)) ? 1 : 0;
        if (transA != transB) return (transA < transB) ? -1 : 1;
    }

    if (ta->matId != tb->matId)
        return (ta->matId < tb->matId) ? -1 : 1;

    uint32_t fa = flagsA & (STD3D_SURF_FLAG_ALPHA_TEST | STD3D_SURF_FLAG_SKY | STD3D_SURF_FLAG_SABER_BLADE | STD3D_SURF_FLAG_TRANSLUCENT);
    uint32_t fb = flagsB & (STD3D_SURF_FLAG_ALPHA_TEST | STD3D_SURF_FLAG_SKY | STD3D_SURF_FLAG_SABER_BLADE | STD3D_SURF_FLAG_TRANSLUCENT);
    if (fa != fb) return (fa < fb) ? -1 : 1;
    return (ia < ib) ? -1 : (ia > ib ? 1 : 0);
}

static void pbr_renderShadowMap(int mapIdx,
                                const float lightVP[16],
                                const std3D_sceneFrame_t* scene,
                                const glModernPbr_RenderContext_t* ctx,
                                size_t batchCount)
{
    if (!s_progShadow || !s_shadowFbo[mapIdx] || !s_shadowVao)
        return;

    glBindFramebuffer(GL_FRAMEBUFFER, s_shadowFbo[mapIdx]);
    glViewport(0, 0, s_shadowSize, s_shadowSize);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.0f, 4.0f);
    glClear(GL_DEPTH_BUFFER_BIT);

    glUseProgram(s_progShadow);
    glBindVertexArray(s_shadowVao);
    if (u_shLightVP >= 0)
        glUniformMatrix4fv(u_shLightVP, 1, GL_FALSE, lightVP);
    if (u_shAlbedoTex >= 0)
        glUniform1i(u_shAlbedoTex, 0);

    glActiveTexture(GL_TEXTURE0);

    for (size_t bi = 0; bi < batchCount; ++bi)
    {
        const glModernPbr_Batch_t* b = &s_cpuBatches[bi];
        if (b->bucket != 0)
            continue; /* Only opaque/cutout world geometry casts shadows */
        if (b->surfaceFlags & (STD3D_SURF_FLAG_SKY | STD3D_SURF_FLAG_SABER_BLADE))
            continue;

        const std3D_sceneMaterial_t* mat = (b->matId < scene->materialCount) ? &scene->materials[b->matId] : NULL;
        int alphaTest = (b->surfaceFlags & STD3D_SURF_FLAG_ALPHA_TEST) != 0;
        int isPal = 0;
        GLuint albedoTex = ctx->blankWhiteTex;
        if (mat && mat->albedoTexId)
        {
            albedoTex = (GLuint)mat->albedoTexId;
            int expanded = ctx->isExpanded8BitFn ? ctx->isExpanded8BitFn(mat->albedoTexId, NULL) : 0;
            isPal = (!expanded && (mat->flags & STD3D_MAT_FLAG_PALETTIZED_8BIT)) ? 1 : 0;
        }
        glBindTexture(GL_TEXTURE_2D, albedoTex);
        if (u_shAlphaTest >= 0)  glUniform1i(u_shAlphaTest, alphaTest);
        if (u_shIsPaletted >= 0) glUniform1i(u_shIsPaletted, isPal);

        glDrawArrays(GL_TRIANGLES, (GLint)b->firstVertex, (GLsizei)b->vertexCount);
    }

    glDisable(GL_POLYGON_OFFSET_FILL);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

int glModernPbr_RenderScene(const std3D_sceneFrame_t* scene,
                            const std3D_modernConfig_t* cfg,
                            const glModernPbr_RenderContext_t* ctx)
{
    if (!scene || !cfg || !ctx || !scene->frameValid || scene->triCount == 0)
        return 0;

    if (!glModernPbr_EnsureResources())
        return 0;

    uint32_t triCount = scene->triCount;
    size_t vertTotal = (size_t)triCount * 3;
    if (vertTotal > s_cpuVertCap)
    {
        glModernPbr_Vertex_t* nv = (glModernPbr_Vertex_t*)realloc(s_cpuVerts, vertTotal * sizeof(glModernPbr_Vertex_t));
        if (!nv) return 0;
        s_cpuVerts = nv;
        s_cpuVertCap = vertTotal;
    }
    if ((size_t)triCount > s_triOrderCap)
    {
        uint32_t* no = (uint32_t*)realloc(s_triOrder, (size_t)triCount * sizeof(uint32_t));
        if (!no) return 0;
        s_triOrder = no;
        s_triOrderCap = (size_t)triCount;
    }
    if ((size_t)triCount > s_cpuBatchCap)
    {
        glModernPbr_Batch_t* nb = (glModernPbr_Batch_t*)realloc(s_cpuBatches, (size_t)triCount * sizeof(glModernPbr_Batch_t));
        if (!nb) return 0;
        s_cpuBatches = nb;
        s_cpuBatchCap = (size_t)triCount;
    }

    for (uint32_t i = 0; i < triCount; ++i)
        s_triOrder[i] = i;

    s_sortScene = scene;
    qsort(s_triOrder, triCount, sizeof(uint32_t), pbr_compareTriIndex);

    /* Pack sorted vertices & build merged state batches */
    size_t batchCount = 0;
    uint32_t curVert = 0;
    const uint32_t stateMask = STD3D_SURF_FLAG_ALPHA_TEST | STD3D_SURF_FLAG_TRANSLUCENT |
                               STD3D_SURF_FLAG_SKY | STD3D_SURF_FLAG_SABER_BLADE |
                               STD3D_SURF_FLAG_POV_MODEL | STD3D_SURF_FLAG_WATER |
                               STD3D_SURF_FLAG_METAL | STD3D_SURF_FLAG_FULLBRIGHT |
                               STD3D_SURF_FLAG_LIGHT_BLEND | STD3D_SURF_FLAG_LIGHT_VERTEX |
                               STD3D_SURF_FLAG_FOG_SKY | STD3D_SURF_FLAG_FOG_EXEMPT;

    for (uint32_t i = 0; i < triCount; ++i)
    {
        const std3D_sceneTri_t* tri = &scene->tris[s_triOrder[i]];
        const uint32_t triFlags = pbr_triFlags(scene, tri);
        int bucket = pbr_triBucket(triFlags);
        uint32_t keyFlags = triFlags & stateMask;

        if (batchCount == 0 ||
            s_cpuBatches[batchCount - 1].bucket != bucket ||
            s_cpuBatches[batchCount - 1].matId != tri->matId ||
            s_cpuBatches[batchCount - 1].surfaceFlags != keyFlags)
        {
            s_cpuBatches[batchCount].firstVertex  = curVert;
            s_cpuBatches[batchCount].vertexCount  = 0;
            s_cpuBatches[batchCount].matId        = tri->matId;
            s_cpuBatches[batchCount].surfaceFlags = keyFlags;
            s_cpuBatches[batchCount].bucket       = bucket;
            batchCount++;
        }

        for (int k = 0; k < 3; ++k)
        {
            const std3D_sceneVertex_t* sv = &tri->v[k];
            glModernPbr_Vertex_t* dv = &s_cpuVerts[curVert++];
            memcpy(dv->pos,      sv->pos,         sizeof(float) * 3);
            memcpy(dv->prevPos,  sv->prevPos,     sizeof(float) * 3);
            memcpy(dv->normal,   sv->normal,      sizeof(float) * 3);
            memcpy(dv->uv,       sv->uv,          sizeof(float) * 2);
            memcpy(dv->color,    sv->colorRGBA,   sizeof(float) * 4);
            dv->light = 0.2126f * sv->colorRGBA[0] + 0.7152f * sv->colorRGBA[1] + 0.0722f * sv->colorRGBA[2];
            memcpy(dv->emissive, sv->emissiveRGB, sizeof(float) * 3);
        }
        s_cpuBatches[batchCount - 1].vertexCount += 3;
    }

    /* Save caller VAO and upload packed scene geometry */
    GLint prevVao = 0;
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);

    glBindBuffer(GL_ARRAY_BUFFER, s_pbrVbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(vertTotal * sizeof(glModernPbr_Vertex_t)), s_cpuVerts, GL_STREAM_DRAW);

    /* Gather dynamic lights into LightsUBO */
    glModernPbr_LightsUbo_t lightsUbo;
    memset(&lightsUbo, 0, sizeof(lightsUbo));
    int numPoints = 0;
    int numCapsules = 0;

    float skyDir[3]   = { 0.35f, 0.25f, 0.90f };
    float skyColor[3] = { 0.0f, 0.0f, 0.0f };
    int   skyCastsShadows = 0;

    int   primaryLightIsCapsule = 0;
    float primaryLightPos[3] = { 0.0f, 0.0f, 0.0f };
    float primaryLightRadius = 8.0f;
    int   hasPrimaryShadowLight = 0;

    for (uint32_t i = 0; i < scene->lightCount; ++i)
    {
        const std3D_sceneLight_t* l = &scene->lights[i];
        if (l->type == STD3D_LIGHT_DIRECTIONAL_SKY)
        {
            memcpy(skyDir, l->posA, sizeof(float) * 3);
            pbr_vec3Normalize(skyDir);
            skyColor[0] = l->colorRGB[0] * l->intensity;
            skyColor[1] = l->colorRGB[1] * l->intensity;
            skyColor[2] = l->colorRGB[2] * l->intensity;
            skyCastsShadows = l->castShadows;
        }
        else if (l->type == STD3D_LIGHT_CAPSULE_SABER && numCapsules < GLMOD_MAX_CAPSULE_LIGHTS)
        {
            glModernPbr_CapsuleLightStd140_t* dst = &lightsUbo.capsuleLights[numCapsules];
            dst->p0Radius[0] = l->posA[0];
            dst->p0Radius[1] = l->posA[1];
            dst->p0Radius[2] = l->posA[2];
            dst->p0Radius[3] = (l->capsuleRadius > 0.005f) ? l->capsuleRadius : 0.02f;
            dst->p1Range[0]  = l->posB[0];
            dst->p1Range[1]  = l->posB[1];
            dst->p1Range[2]  = l->posB[2];
            dst->p1Range[3]  = (l->radius > 0.25f) ? l->radius : 6.0f;
            dst->colorIntensity[0] = l->colorRGB[0];
            dst->colorIntensity[1] = l->colorRGB[1];
            dst->colorIntensity[2] = l->colorRGB[2];
            dst->colorIntensity[3] = (l->intensity > 0.0f) ? l->intensity : 2.5f;

            if (!hasPrimaryShadowLight && l->castShadows)
            {
                primaryLightPos[0] = 0.5f * (l->posA[0] + l->posB[0]);
                primaryLightPos[1] = 0.5f * (l->posA[1] + l->posB[1]);
                primaryLightPos[2] = 0.5f * (l->posA[2] + l->posB[2]);
                primaryLightRadius = dst->p1Range[3];
                /* One-based indices reserve zero for "no shadow caster" in each list. */
                lightsUbo.lightCounts[3] = (float)(numCapsules + 1);
                primaryLightIsCapsule = 1;
                hasPrimaryShadowLight = 1;
            }
            numCapsules++;
        }
        else if (l->type == STD3D_LIGHT_POINT && numPoints < GLMOD_MAX_POINT_LIGHTS)
        {
            /* A dim light can have a very short radius. Never promote it to
             * a room-sized source, or turn a switched-off light back on. */
            if (!(l->radius > 0.0f && l->intensity > 0.0f)) continue;
            glModernPbr_PointLightStd140_t* dst = &lightsUbo.pointLights[numPoints];
            dst->posRadius[0] = l->posA[0];
            dst->posRadius[1] = l->posA[1];
            dst->posRadius[2] = l->posA[2];
            dst->posRadius[3] = l->radius;
            dst->colorIntensity[0] = l->colorRGB[0];
            dst->colorIntensity[1] = l->colorRGB[1];
            dst->colorIntensity[2] = l->colorRGB[2];
            dst->colorIntensity[3] = l->intensity;

            if (!hasPrimaryShadowLight && l->castShadows)
            {
                memcpy(primaryLightPos, l->posA, sizeof(float) * 3);
                primaryLightRadius = dst->posRadius[3];
                lightsUbo.lightCounts[2] = (float)(numPoints + 1);
                primaryLightIsCapsule = 0;
                hasPrimaryShadowLight = 1;
            }
            numPoints++;
        }
    }

    lightsUbo.lightCounts[0] = (float)numPoints;
    lightsUbo.lightCounts[1] = (float)numCapsules;

    glBindBuffer(GL_UNIFORM_BUFFER, s_lightsUbo);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(lightsUbo), &lightsUbo);

    /* ---- Build shadow matrices & render PCF/PCSS shadow maps ---- */
    glModernPbr_CameraUbo_t camUbo;
    memset(&camUbo, 0, sizeof(camUbo));
    std3D_sceneMat4Identity(camUbo.shadowViewProj[0]);
    std3D_sceneMat4Identity(camUbo.shadowViewProj[1]);

    int shadowMode = cfg->shadows;
    int activeShadowMaps = 0;
    if (shadowMode != STD3D_SHADOWS_OFF && s_progShadow && (hasPrimaryShadowLight || skyCastsShadows))
    {
        if (glModernPbr_EnsureShadows(1024))
        {
            const float upZ[3] = { 0.0f, 0.0f, 1.0f };
            float focus[3] = {
                scene->camera.camPos[0] + scene->camera.camForward[0] * 4.0f,
                scene->camera.camPos[1] + scene->camera.camForward[1] * 4.0f,
                scene->camera.camPos[2] + scene->camera.camForward[2] * 4.0f
            };

            if (hasPrimaryShadowLight)
            {
                float eye[3] = { primaryLightPos[0], primaryLightPos[1], primaryLightPos[2] };
                float target[3] = { focus[0], focus[1], focus[2] };
                if (primaryLightIsCapsule)
                {
                    /* Back up slightly behind saber so nearby walls & actors cast clean shadows */
                    eye[0] -= scene->camera.camForward[0] * 0.45f;
                    eye[1] -= scene->camera.camForward[1] * 0.45f;
                    eye[2] -= scene->camera.camForward[2] * 0.45f;
                }
                float lView[16], lProj[16];
                float extent = (primaryLightRadius > 3.0f) ? (primaryLightRadius * 0.85f) : 4.5f;
                if (extent > 18.0f) extent = 18.0f;
                pbr_makeLookAt(lView, eye, target, upZ);
                pbr_makeOrtho(lProj, -extent, extent, -extent, extent, 0.05f, extent * 2.5f);
                std3D_sceneMat4Multiply(camUbo.shadowViewProj[0], lProj, lView);
                pbr_renderShadowMap(0, camUbo.shadowViewProj[0], scene, ctx, batchCount);
                activeShadowMaps = 1;
            }

            if (skyCastsShadows)
            {
                float skyCenter[3] = {
                    scene->camera.camPos[0] + scene->camera.camForward[0] * 10.0f,
                    scene->camera.camPos[1] + scene->camera.camForward[1] * 10.0f,
                    scene->camera.camPos[2] + scene->camera.camForward[2] * 10.0f
                };
                float skyEye[3] = {
                    skyCenter[0] + skyDir[0] * 28.0f,
                    skyCenter[1] + skyDir[1] * 28.0f,
                    skyCenter[2] + skyDir[2] * 28.0f
                };
                float sView[16], sProj[16];
                pbr_makeLookAt(sView, skyEye, skyCenter, upZ);
                pbr_makeOrtho(sProj, -22.0f, 22.0f, -22.0f, 22.0f, 0.5f, 64.0f);
                std3D_sceneMat4Multiply(camUbo.shadowViewProj[1], sProj, sView);
                pbr_renderShadowMap(1, camUbo.shadowViewProj[1], scene, ctx, batchCount);
                activeShadowMaps = 2;
            }
        }
    }

    /* ---- Upload CameraUBO ---- */
    memcpy(camUbo.viewProj,     scene->camera.viewProjUnjittered, sizeof(float) * 16);
    memcpy(camUbo.prevViewProj, scene->camera.hasPrevViewProj ? scene->camera.prevViewProj : scene->camera.viewProjUnjittered, sizeof(float) * 16);
    memcpy(camUbo.view,         scene->camera.view, sizeof(float) * 16);

    camUbo.cameraPos[0] = scene->camera.camPos[0];
    camUbo.cameraPos[1] = scene->camera.camPos[1];
    camUbo.cameraPos[2] = scene->camera.camPos[2];
    camUbo.cameraPos[3] = (scene->camera.farPlane > 1.0f) ? scene->camera.farPlane : 64.0f;

    camUbo.jitterResolution[0] = (ctx->hasVelocityMrt && cfg->aaMode == STD3D_AA_TAA) ? scene->camera.jitterXY[0] : 0.0f;
    camUbo.jitterResolution[1] = (ctx->hasVelocityMrt && cfg->aaMode == STD3D_AA_TAA) ? scene->camera.jitterXY[1] : 0.0f;
    camUbo.jitterResolution[2] = (float)ctx->targetW;
    camUbo.jitterResolution[3] = (float)ctx->targetH;

    camUbo.ambientSkyDir[0] = skyDir[0];
    camUbo.ambientSkyDir[1] = skyDir[1];
    camUbo.ambientSkyDir[2] = skyDir[2];
    camUbo.ambientSkyDir[3] = (float)shadowMode;

    camUbo.ambientSkyColor[0] = skyColor[0];
    camUbo.ambientSkyColor[1] = skyColor[1];
    camUbo.ambientSkyColor[2] = skyColor[2];
    camUbo.ambientSkyColor[3] = 1.0f; /* Preserve JK baked sector light mood */

    /* rdCache tints the world and fog in display RGB. The separate glow
     * pass in default_f.glsl normalizes its tint and lets filtered channels
     * through at quarter strength. Convert both gains once per frame. */
    const float* tint = ctx->colorTint;
    const int tinted = tint[0] > 0.0f || tint[1] > 0.0f || tint[2] > 0.0f;
    const float fade = fminf(fmaxf(ctx->colorFade, 0.0f), 1.0f);
    float glow[3] = { 1.0f + tint[0], 1.0f + tint[1], 1.0f + tint[2] };
    const float glowScale = sqrtf(3.0f / fmaxf(pbr_vec3Dot(glow, glow), 1e-12f));
    for (int i = 0; i < 3; ++i)
    {
        float gain = 1.0f;
        if (tinted)
            gain += tint[i] - 0.5f * (tint[(i + 1) % 3] + tint[(i + 2) % 3]);
        if (ctx->colorFilter[i] < 1.0f) gain = 0.0f;
        camUbo.colorTint[i] = powf(fmaxf(gain * fade, 0.0f), 2.2f);
        camUbo.colorFilter[i] = powf(fmaxf(glow[i] * glowScale * ctx->colorFilter[i] * fade, 0.0f), 2.2f);
    }
    camUbo.colorTint[3] = fade;
    camUbo.colorFilter[3] = cfg->gpuLighting ? 1.0f : 0.0f;

    camUbo.colorAdd[0]    = ctx->colorAdd[0];
    camUbo.colorAdd[1]    = ctx->colorAdd[1];
    camUbo.colorAdd[2]    = ctx->colorAdd[2];
    camUbo.colorAdd[3]    = cfg->hdrPipeline ? 1.15f : 1.0f;

    camUbo.fogColor[0]    = scene->fogColorRGB[0];
    camUbo.fogColor[1]    = scene->fogColorRGB[1];
    camUbo.fogColor[2]    = scene->fogColorRGB[2];
    camUbo.fogColor[3]    = scene->fogEnabled ? (float)scene->fogMode : 0.0f;

    float fogRange = scene->fogEnd - scene->fogStart;
    camUbo.fogParams[0]   = scene->fogStart;
    camUbo.fogParams[1]   = (scene->fogMode == 1)
        ? (1.0f / (fogRange > 1e-4f ? fogRange : 1e-4f))
        : scene->fogDensity;
    /* The rest of the level's fog file, as the Classic shader gets it (docs/level-fog.md). */
    camUbo.fogParams[2]   = scene->fogMaxOpacity;
    camUbo.fogParams[3]   = scene->fogSkyFactor;
    camUbo.fogParams2[0]  = scene->fogRadial ? 1.0f : 0.0f;
    camUbo.fogParams2[1]  = scene->fogEmissiveAttenuation;

    camUbo.shadowParams[0] = (s_shadowSize > 0) ? (1.0f / (float)s_shadowSize) : (1.0f / 1024.0f);
    camUbo.shadowParams[1] = 0.0018f;
    camUbo.shadowParams[2] = 0.018f;
    camUbo.shadowParams[3] = (float)activeShadowMaps;

    glBindBuffer(GL_UNIFORM_BUFFER, s_cameraUbo);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(camUbo), &camUbo);

    /* ---- Main World PBR Pass into Scene FBO MRTs ---- */
    glBindFramebuffer(GL_FRAMEBUFFER, ctx->targetFbo);
    glViewport(0, 0, ctx->targetW, ctx->targetH);

    {
        static const GLenum bufs[5] = {
            GL_COLOR_ATTACHMENT0,
            GL_COLOR_ATTACHMENT1,
            GL_COLOR_ATTACHMENT2,
            GL_COLOR_ATTACHMENT3,
            GL_COLOR_ATTACHMENT4
        };
        int mrtCount = ctx->hasVelocityMrt ? 5 : 4;
        if (ctx->isMsaa)
            glModern_SetMsaaDrawBuffers(mrtCount);
        else
            glDrawBuffers(mrtCount, bufs);
    }

    glDepthMask(GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    glUseProgram(s_progWorld);
    glBindVertexArray(s_pbrVao);

    glBindBufferBase(GL_UNIFORM_BUFFER, 0, s_cameraUbo);
    glBindBufferBase(GL_UNIFORM_BUFFER, 1, s_lightsUbo);

    if (u_compactZ >= 0)       glUniform1i(u_compactZ, ctx->compactPositionZ ? 1 : 0);
    if (u_albedoTex >= 0)      glUniform1i(u_albedoTex, 0);
    if (u_worldPalette >= 0)   glUniform1i(u_worldPalette, 1);
    if (u_worldPalLights >= 0) glUniform1i(u_worldPalLights, 2);
    if (u_emissiveTex >= 0)    glUniform1i(u_emissiveTex, 3);
    if (u_displacementTex >= 0) glUniform1i(u_displacementTex, 4);
    if (u_normalTex >= 0)      glUniform1i(u_normalTex, 5);
    if (u_roughnessTex >= 0)   glUniform1i(u_roughnessTex, 6);
    if (u_metallicTex >= 0)    glUniform1i(u_metallicTex, 7);
    if (u_shadowMap0 >= 0)     glUniform1i(u_shadowMap0, 8);
    if (u_shadowMap1 >= 0)     glUniform1i(u_shadowMap1, 9);

    glActiveTexture(GL_TEXTURE0 + 1); glBindTexture(GL_TEXTURE_2D, ctx->worldPaletteTex);
    glActiveTexture(GL_TEXTURE0 + 2); glBindTexture(GL_TEXTURE_2D, ctx->worldPaletteLightsTex);
    glActiveTexture(GL_TEXTURE0 + 8); glBindTexture(GL_TEXTURE_2D, s_shadowTex[0] ? s_shadowTex[0] : ctx->blankWhiteTex);
    glActiveTexture(GL_TEXTURE0 + 9); glBindTexture(GL_TEXTURE_2D, s_shadowTex[1] ? s_shadowTex[1] : ctx->blankWhiteTex);

    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glBlendEquation(GL_FUNC_ADD);

    int prevBucket = -1;

    for (size_t bi = 0; bi < batchCount; ++bi)
    {
        const glModernPbr_Batch_t* b = &s_cpuBatches[bi];
        if (b->bucket != prevBucket)
        {
            if (b->bucket == 0)
            {
                glDisable(GL_BLEND);
                glDepthMask(GL_TRUE);
            }
            else if (b->bucket == 1)
            {
                glEnable(GL_BLEND);
                glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                glDepthMask(GL_FALSE);
            }
            else /* bucket == 2: POV weapon / first-person lightsaber */
            {
                /* glClear honors the depth write mask left by translucent geometry. */
                glDepthMask(GL_TRUE);
                glClear(GL_DEPTH_BUFFER_BIT);
                glEnable(GL_BLEND);
                glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            }
            prevBucket = b->bucket;
        }

        if (b->bucket == 2)
        {
            if (b->surfaceFlags & (STD3D_SURF_FLAG_TRANSLUCENT | STD3D_SURF_FLAG_SABER_BLADE))
            {
                glEnable(GL_BLEND);
                glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                glDepthMask(GL_FALSE);
            }
            else
            {
                glEnable(GL_BLEND);
                glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                glDepthMask(GL_TRUE);
            }
        }

        const std3D_sceneMaterial_t* mat = (b->matId < scene->materialCount) ? &scene->materials[b->matId] : NULL;

        GLuint albedoTex   = ctx->blankWhiteTex;
        GLuint emissTex    = ctx->blankTex;
        GLuint dispTex     = ctx->blankTex;
        GLuint normalTex   = ctx->blankTex;
        GLuint roughTex    = ctx->blankTex;
        GLuint metalTex    = ctx->blankTex;

        int   texMode      = 0;
        int   mapMask      = 0;
        float roughness    = 0.72f;
        float metallic     = 0.0f;
        float dispFactor   = 0.0f;
        float albedoFac[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        float emissFac[3]  = { 0.0f, 0.0f, 0.0f };

        if (mat)
        {
            memcpy(albedoFac, mat->albedoFactor, sizeof(float) * 4);
            memcpy(emissFac,  mat->emissiveFactor, sizeof(float) * 3);
            roughness  = (mat->roughnessFactor >= 0.04f) ? mat->roughnessFactor : 0.72f;
            metallic   = mat->metallicFactor;
            dispFactor = mat->displacementFactor;

            if (mat->albedoTexId)
            {
                albedoTex = (GLuint)mat->albedoTexId;
                uint32_t expandedEmiss = 0;
                int isExpanded = ctx->isExpanded8BitFn ? ctx->isExpanded8BitFn(mat->albedoTexId, &expandedEmiss) : 0;
                if (isExpanded)
                {
                    texMode = 3;
                    if (expandedEmiss)
                    {
                        emissTex = (GLuint)expandedEmiss;
                        mapMask |= 8;
                    }
                }
                else if (mat->flags & STD3D_MAT_FLAG_PALETTIZED_8BIT)
                {
                    texMode = 1;
                }
                else
                {
                    texMode = 2;
                }
            }

            if (mat->emissiveTexId) { emissTex = (GLuint)mat->emissiveTexId; mapMask |= 8; }
            if (mat->displacementTexId) { dispTex = (GLuint)mat->displacementTexId; mapMask |= 16; }
            if (mat->normalTexId) { normalTex = (GLuint)mat->normalTexId; mapMask |= 1; }
            if (mat->roughnessTexId) { roughTex = (GLuint)mat->roughnessTexId; mapMask |= 2; }
            if (mat->metallicTexId) { metalTex = (GLuint)mat->metallicTexId; mapMask |= 4; }

#ifdef TARGET_CAN_JKGM
            /* Augment with Phase 2 JKGM PBR side-table maps & factors when loaded */
            if (cfg->pbrMaterials)
            {
                jkgm_pbr_material_t jkgmPbr;
                int foundPbr = 0;
                if (mat->surfacePtr)
                    foundPbr = jkgm_get_pbr_material((const rdDDrawSurface*)mat->surfacePtr, &jkgmPbr);
                if (!foundPbr && mat->albedoTexId)
                    foundPbr = jkgm_get_pbr_material_by_texid(mat->albedoTexId, &jkgmPbr);

                if (foundPbr)
                {
                    if (!(mapMask & 1) && jkgmPbr.has_normal_map && jkgmPbr.normal_texture_id) {
                        normalTex = jkgmPbr.normal_texture_id; mapMask |= 1;
                    }
                    if (!(mapMask & 2) && jkgmPbr.has_roughness_map && jkgmPbr.roughness_texture_id) {
                        roughTex = jkgmPbr.roughness_texture_id; mapMask |= 2;
                    }
                    if (!(mapMask & 4) && jkgmPbr.has_metallic_map && jkgmPbr.metallic_texture_id) {
                        metalTex = jkgmPbr.metallic_texture_id; mapMask |= 4;
                    }
                    if (jkgmPbr.has_pbr_factors) {
                        roughness = jkgmPbr.roughness_factor;
                        metallic  = jkgmPbr.metallic_factor;
                    }
                }
                else if (!(mat->flags & STD3D_MAT_FLAG_PBR_INFERRED))
                {
                    float infR = roughness, infM = metallic, infD = dispFactor;
                    std3D_sceneInferPbrDefaults(mat->matName, b->surfaceFlags, &infR, &infM, &infD);
                    roughness = infR;
                    metallic  = infM;
                }
            }
#endif
        }
        else if (cfg->pbrMaterials)
        {
            float infD = 0.0f;
            std3D_sceneInferPbrDefaults("", b->surfaceFlags, &roughness, &metallic, &infD);
        }

        if (!cfg->pbrMaterials)
        {
            mapMask &= ~(1 | 2 | 4);
            roughness = 0.85f;
            metallic  = 0.0f;
        }

        int blendMode = 2;
        if (b->surfaceFlags & STD3D_SURF_FLAG_TRANSLUCENT)
            blendMode = 6;
        else if (b->surfaceFlags & STD3D_SURF_FLAG_ALPHA_TEST)
            blendMode = 5;

        int surfaceClass = (b->surfaceFlags & STD3D_SURF_FLAG_SKY) ? 1 : 0;
        /* A material that the fog file lists as sky or as exempt changes the fog on its faces and
         * nothing else, so it has a class of its own. Exclusion wins, and the first-person model
         * stays clear, as in the Classic renderer. */
        int fogClass = surfaceClass;
        if (b->surfaceFlags & (STD3D_SURF_FLAG_FOG_EXEMPT | STD3D_SURF_FLAG_POV_MODEL))
            fogClass = 2;
        else if (b->surfaceFlags & STD3D_SURF_FLAG_FOG_SKY)
            fogClass = 1;
        int isSaber = (b->surfaceFlags & STD3D_SURF_FLAG_SABER_BLADE) ? 1 : 0;
        float saberCol[3] = { albedoFac[0], albedoFac[1], albedoFac[2] };
        if (isSaber && ctx->saberRgbOverride && (b->surfaceFlags & STD3D_SURF_FLAG_POV_MODEL))
        {
            saberCol[0] = ctx->saberRgb[0];
            saberCol[1] = ctx->saberRgb[1];
            saberCol[2] = ctx->saberRgb[2];
        }

        glActiveTexture(GL_TEXTURE0 + 0); glBindTexture(GL_TEXTURE_2D, albedoTex);
        glActiveTexture(GL_TEXTURE0 + 3); glBindTexture(GL_TEXTURE_2D, emissTex);
        glActiveTexture(GL_TEXTURE0 + 4); glBindTexture(GL_TEXTURE_2D, dispTex);
        glActiveTexture(GL_TEXTURE0 + 5); glBindTexture(GL_TEXTURE_2D, normalTex);
        glActiveTexture(GL_TEXTURE0 + 6); glBindTexture(GL_TEXTURE_2D, roughTex);
        glActiveTexture(GL_TEXTURE0 + 7); glBindTexture(GL_TEXTURE_2D, metalTex);

        if (u_texMode >= 0)         glUniform1i(u_texMode, texMode);
        if (u_blendMode >= 0)       glUniform1i(u_blendMode, blendMode);
        if (u_pointShare >= 0)
            glUniform1f(u_pointShare, (b->surfaceFlags & STD3D_SURF_FLAG_LIGHT_VERTEX) ? 0.0f :
                                     (b->surfaceFlags & STD3D_SURF_FLAG_LIGHT_BLEND) ? 0.30f : 1.0f);
        if (u_surfaceClass >= 0)    glUniform1i(u_surfaceClass, surfaceClass);
        if (u_fogClass >= 0)        glUniform1i(u_fogClass, fogClass);
        if (u_saberRgbEnabled >= 0) glUniform1i(u_saberRgbEnabled, isSaber);
        if (u_saberRgbColor >= 0)   glUniform3f(u_saberRgbColor, saberCol[0], saberCol[1], saberCol[2]);
        if (u_albedoFactor >= 0)    glUniform4f(u_albedoFactor, albedoFac[0], albedoFac[1], albedoFac[2], albedoFac[3]);
        if (u_emissiveFactor >= 0)  glUniform3f(u_emissiveFactor, emissFac[0], emissFac[1], emissFac[2]);
        if (u_dispFactor >= 0)      glUniform1f(u_dispFactor, dispFactor);
        if (u_pbrFactors >= 0)      glUniform4f(u_pbrFactors, roughness, metallic, 1.0f, (float)mapMask);

        glDrawArrays(GL_TRIANGLES, (GLint)b->firstVertex, (GLsizei)b->vertexCount);
    }

    /* Cleanly restore GL state */
    glActiveTexture(GL_TEXTURE0);
    glDepthMask(GL_TRUE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_FRONT);
    glBindVertexArray((GLuint)prevVao);

    return 1;
}

int glModernPbr_VerifyShaders(void)
{
    int ok = glModernPbr_EnsureResources();
    return (ok && s_progWorld != 0 && s_progShadow != 0) ? 1 : 0;
}

#endif /* SDL2_RENDER */
