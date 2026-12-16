/*
 * OpenJKDF2 Phase 2 OpenGL GPU World-Space PBR, Dynamic RGB & Capsule Lightsabers,
 * PCF/PCSS Real-Time Soft Shadows & GL_RG16F Motion Vectors
 *
 * SPDX-License-Identifier: 0BSD
 */

#ifndef OPENJKDF2_GL_MODERN_PBR_H
#define OPENJKDF2_GL_MODERN_PBR_H

#ifdef SDL2_RENDER

#include "SDL2_helper.h"
#include "Platform/std3D_modern.h"
#include "Platform/std3D_scene.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct glModernPbr_RenderContext_t
{
    GLuint targetFbo;      /* Active scene FBO (or MSAA FBO) with MRT 0..4 */
    int    targetW;
    int    targetH;
    int    hasVelocityMrt; /* 1 if GL_COLOR_ATTACHMENT4 (RG16F) is attached */
    int    compactPositionZ;
    int    isMsaa;

    GLuint worldPaletteTex;
    GLuint worldPaletteLightsTex;
    GLuint blankTex;
    GLuint blankWhiteTex;

    float  colorTint[3];
    float  colorFilter[3];
    float  colorFade;
    float  colorAdd[3];

    float  saberRgb[3];
    int    saberRgbOverride;

    /* Optional callback to query whether a GL texture ID is an RGBA-expanded 8-bit MAT */
    int  (*isExpanded8BitFn)(uint32_t texId, uint32_t* outEmissTexId);
} glModernPbr_RenderContext_t;

void glModernPbr_Init(void);
void glModernPbr_Shutdown(void);

/* Render the captured world-space std3D_sceneFrame_t with GPU PBR lighting,
 * analytical capsule lightsabers, PCF/PCSS shadows, and per-pixel motion vectors.
 * Returns 1 if rendered cleanly, 0 if fallback to Phase 1 default shader should be used. */
int glModernPbr_RenderScene(const std3D_sceneFrame_t* scene,
                            const std3D_modernConfig_t* cfg,
                            const glModernPbr_RenderContext_t* ctx);

/* Verify Phase 2 world PBR + shadow shaders compile and link cleanly (for tests) */
int glModernPbr_VerifyShaders(void);

#ifdef __cplusplus
}
#endif

#endif /* SDL2_RENDER */
#endif /* OPENJKDF2_GL_MODERN_PBR_H */
