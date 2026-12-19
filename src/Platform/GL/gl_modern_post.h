/*
 * OpenJKDF2 Phase 1 & Phase 2 OpenGL Modern Post-Processing & Filtering Module
 *
 * SPDX-License-Identifier: 0BSD
 *
 * Implements:
 * - Hardware trilinear mipmaps + anisotropic filtering (0/2x/4x/8x/16x)
 * - Opt-in RGBA-expanded 8-bit MAT upload with alpha edge dilation & fullbright mask
 * - Native MSAA 4x/8x scene FBO with clean MRT resolve
 * - 5-level Dual-Kawase HDR bloom pyramid (Karis-weighted downsample + tent upsample)
 * - Horizon-based GTAO + separable depth/normal bilateral blur
 * - SMAA / luma-edge morphological anti-aliasing
 * - FidelityFX CAS contrast-adaptive sharpening
 * - Phase 2 SSR, SSGI, and motion-vector-driven TAA history management
 */

#ifndef OPENJKDF2_GL_MODERN_POST_H
#define OPENJKDF2_GL_MODERN_POST_H

#ifdef SDL2_RENDER

#include "SDL2_helper.h"
#include "Platform/std3D_modern.h"
#include "types.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct glModern_Caps_t
{
    int   initialized;
    int   glMajor;
    int   glMinor;
    int   hasAnisotropy;
    float maxAnisotropy;
    int   maxMsaaSamples;
    int   maxColorAttachments;
    int   hasFloatFbo;
    int   hasRG16F;
} glModern_Caps_t;

typedef struct glModern_PostPassInput_t
{
    GLuint windowFbo;
    int    windowW;
    int    windowH;

    GLuint sceneFbo;
    int    sceneW;
    int    sceneH;

    GLuint texColor;       /* Scene color (tex0: GL_RGBA8 or GL_RGBA16F) */
    GLuint texEmissive;    /* Scene emissive (tex1: GL_RGBA16F) */
    GLuint texPosDepth;    /* Scene compact Z or view pos (tex2) */
    GLuint texNormal;      /* Scene normal + optional roughness in .a (tex3) */
    GLuint texVelocity;    /* Phase 2 GL_RG16F motion vectors (optional, 0 if unused) */
    GLuint texTiledRand;   /* Legacy SSAO random noise texture */
    GLuint texBlank;       /* Fallback black texture */

    GLuint vboQuad;        /* Reusable quad VBO */
    GLuint iboQuad;        /* Reusable quad IBO */

    int    compactPositionZ;
    int    scalarAO;
    int    drawBloom;
    int    drawAO;
    int    inputIsLinear;  /* 1 when Phase 2 linear HDR PBR rendered texColor */
    int    useNormalTexForAO; /* 1 when texNormal carries true view-space normals */
    int    isCharPreview;  /* jkGuiBuildMulti_bRendering */

    float  gamma;          /* jkPlayer_gamma */
    float  tanHalfFovX;
    float  tanHalfFovY;
    uint32_t frameIndex;

    /* Legacy shaders for fallback when aoMode==1 or bloomQuality==0 */
    GLuint progTexFbo;
    GLuint progLegacySsao;
    GLuint progLegacyBlur;
    GLuint progLegacySsaoMix;
} glModern_PostPassInput_t;

/* Lifecycle & capability queries */
void glModern_Init(void);
void glModern_Shutdown(void);
const glModern_Caps_t* glModern_GetCaps(void);

/* Texture filtering & 8-bit RGBA expansion */
void glModern_ApplyTextureFiltering(GLenum target, int enableLinear, int generateMips, int anisotropy);
void glModern_UpdateBoundTextureFiltering(GLenum target, int enableLinear, int hasMips, int anisotropy);

/* Expand an 8-bit indexed MAT surface to tightly-packed RGBA8 (+ optional fullbright emissive RGBA8).
 * Caller must free *outRgba and (if non-NULL) *outEmissiveRgba with free().
 * Returns 1 on success, 0 if palette unavailable or allocation fails. */
int glModern_Expand8BitMatToRGBA(const uint8_t* pixels8,
                                 uint32_t width,
                                 uint32_t height,
                                 uint32_t rowPitch,
                                 const rdColormap* colormap,
                                 uint8_t** outRgba,
                                 uint8_t** outEmissiveRgba,
                                 int* outHasEmissive);

/* Native MSAA scene FBO (4x/8x) management & MRT resolve */
int    glModern_EnsureMsaaFbo(int width, int height, int requestedSamples, int isHdr,
                              int needPosNormal, int compactPositionZ, int needVelocity);
void   glModern_DestroyMsaaFbo(void);
GLuint glModern_GetMsaaFbo(void);
int    glModern_GetActiveMsaaSamples(void);
void   glModern_SetMsaaDrawBuffers(int count);
void   glModern_ResolveMsaaToScene(GLuint dstFbo, int width, int height,
                                   int hasPosNormal, int hasVelocity);

/* Reset temporal history (TAA) on level change / camera cut / settings toggle */
void glModern_ResetTemporalHistory(void);

/* Execute the unified Phase 1 / Phase 2 modern post-processing pipeline.
 * Returns 1 if handled cleanly; 0 if shaders failed to load (caller falls back to legacy). */
int glModern_ExecutePostPipeline(const glModern_PostPassInput_t* in,
                                 const std3D_modernConfig_t* cfg);

/* Helper to compile & link a vertex + fragment shader pair from embedded/disk shaders */
GLuint glModern_LoadProgramVertFrag(const char* vertPath, const char* fragPath);

/* Verify all Phase 1 + Phase 2 post-processing shaders compile and link cleanly (for tests) */
int glModern_VerifyPostShaders(void);

#ifdef __cplusplus
}
#endif

#endif /* SDL2_RENDER */
#endif /* OPENJKDF2_GL_MODERN_POST_H */
