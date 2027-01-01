/*
 * OpenJKDF2 Phase 3 — Vulkan Raster PBR (rtMode=0), RT Hybrid (rtMode=1),
 * Multi-Bounce Path-Traced GI (rtMode=2), Built-in 0BSD SVGF Denoiser,
 * CAS + HDR10/scRGB/AgX/ACES Tonemapper, and 2D HUD/UI Overlay Pipeline.
 *
 * SPDX-License-Identifier: 0BSD
 */
#ifndef OPENJKDF2_VK_PATHTRACE_H
#define OPENJKDF2_VK_PATHTRACE_H

#include "vk_backend.h"
#include "vk_rt.h"
#include "vk_upscalers.h"
#include "Platform/std3D_modern.h"
#include "Platform/std3D_scene.h"

#ifdef __cplusplus
extern "C" {
#endif

/* std140 Scene Uniform Buffer. Only the two ray shaders use the final rectangle. */
typedef struct vk_scene_ubo_s {
    float    view[16];
    float    proj[16];
    float    viewProj[16];
    float    viewProjUnjittered[16];
    float    invViewProj[16];
    float    prevViewProj[16];

    float    camPos[4];          /* xyz = camPos, w = nearPlane */
    float    camForward[4];      /* xyz = camForward, w = farPlane */
    float    ambientFog0[4];     /* xyz = ambientRGB, w = fogEnabled */
    float    skyFog1[4];         /* xyz = skyColorRGB, w = fogMode */
    float    fogColorStart[4];   /* xyz = fogColorRGB, w = fogStart */
    float    fogEndDensity[4];   /* x = fogEnd, y = fogDensity, z = jitterX, w = jitterY */

    uint32_t counts[4];          /* x = triCount, y = staticTriCount, z = lightCount, w = materialCount */
    uint32_t rtParams[4];        /* x = rtMode, y = rtBounces, z = rtSpp, w = frameIndex */
    uint32_t flags[4];           /* x = width, y = height, z = hasPrevViewProj, w = canRt(1)|external(2)|hasGlowOnly(4)|needsGlowPass(8) */
    float    postParams[4];      /* x = tonemapMode, y = hdrDisplay, z = paperWhiteNits, w = peakNits */
    float    postParams2[4];     /* x = casSharpness, y = ditherOutput, z = gamma, w = hasUiOverlay */
    int32_t  glowRect[4];        /* Inclusive minimum and exclusive maximum in render pixels */
    float    fogProfile[4];      /* Max opacity, sky factor, emission attenuation, radial distance */
} vk_scene_ubo_t;

/* 2D UI overlay quad vertex (32 bytes, matches ui_overlay.vert.glsl) */
typedef struct vk_ui_vertex_s {
    float posNdc[2];
    float uv[2];
    float color[4];
} vk_ui_vertex_t;

typedef struct vk_pathtrace_stats_s {
    uint64_t framesRendered;
    int      lastRequestedRtMode;
    int      lastEffectiveRtMode;
    int      lastRtFallback;
    int      svgfPassesExecuted;
    int      allPipelinesCompiled;
    int      rtPipelinesCompiled;
    int      uiOverlayActive;
    uint32_t width;
    uint32_t height;
} vk_pathtrace_stats_t;

typedef struct vk_pathtrace_s {
    int        initialized;
    uint32_t   width;
    uint32_t   height;
    int        historySlot;
    int        historyValid;
    int        lastEffectiveMode;
    int        lastFogMode;
    int        hasUiOverlay;

    /* Uniform buffer */
    vk_buffer_t uboBuf;

    /* G-buffer & SVGF/RT images */
    vk_image_t directHdr;          /* RGBA16F */
    vk_image_t rtRaw;              /* RGBA16F */
    vk_image_t albedoMetallic;     /* RGBA16F */
    vk_image_t normalRough[2];     /* RGBA16F ping-pong history */
    vk_image_t worldPosDepth[2];   /* RGBA16F ping-pong history */
    vk_image_t motionVectors;      /* RG16F */
    vk_image_t depthImg;           /* D32_SFLOAT */
    vk_image_t svgfAccum[2];       /* RGBA16F ping-pong history */
    vk_image_t svgfMoments[2];     /* RGBA16F ping-pong history */
    vk_image_t deviceDepth;        /* R32F normalized device depth for upscalers */
    vk_image_t upscaled;           /* optional separate full-resolution RGBA16F */
    vk_image_t atrousPing;         /* RGBA16F */
    vk_image_t atrousPong;         /* RGBA16F */
    vk_image_t uiOverlayImg;       /* RGBA8 */
    vk_buffer_t uiStagingBuf;      /* Host-visible UI RGBA upload */
    vk_buffer_t uiVertBuf;         /* Dynamic 2D UI quad vertices */
    VkSampler   uiSampler;

    /* Descriptor pool */
    VkDescriptorPool descPool;
    VkDescriptorSetLayout textureLayout; /* borrowed from the level image cache */

    /* 1. G-Buffer Raster Pipeline */
    VkDescriptorSetLayout gbufferSetLayout;
    VkDescriptorSet       gbufferDescSet;
    VkPipelineLayout      gbufferPipeLayout;
    VkPipeline            gbufferPipeline;
    VkPipeline            glowOverlayPipeline;
    VkPipeline            fogLayerPipeline;

    /* 2. RT Hybrid Compute Pipeline */
    VkDescriptorSetLayout rtHybridSetLayout;
    VkDescriptorSet       rtHybridDescSet;
    VkPipelineLayout      rtHybridPipeLayout;
    VkPipeline            rtHybridPipeline;

    /* 3. Path-Traced GI Compute Pipeline */
    VkDescriptorSetLayout pathtraceSetLayout;
    VkDescriptorSet       pathtraceDescSet;
    VkPipelineLayout      pathtracePipeLayout;
    VkPipeline            pathtracePipeline;

    /* 4. SVGF Temporal Compute Pipeline */
    VkDescriptorSetLayout svgfTempSetLayout;
    VkDescriptorSet       svgfTempDescSet;
    VkPipelineLayout      svgfTempPipeLayout;
    VkPipeline            svgfTempPipeline;

    /* 5. SVGF À-Trous Compute Pipeline */
    VkDescriptorSetLayout svgfAtrousSetLayout;
    VkDescriptorSet       svgfAtrousDescSets[3];
    VkPipelineLayout      svgfAtrousPipeLayout;
    VkPipeline            svgfAtrousPipeline;

    /* 6. CAS + HDR/SDR Tonemap Compute Pipeline */
    VkDescriptorSetLayout casSetLayout;
    VkDescriptorSet       casDescSet;
    VkPipelineLayout      casPipeLayout;
    VkPipeline            casPipeline;

    /* 7. 2D UI Overlay Graphics Pipeline */
    VkDescriptorSetLayout uiSetLayout;
    VkDescriptorSet       uiDescSet;
    VkPipelineLayout      uiPipeLayout;
    VkPipeline            uiPipeline;

    vk_pathtrace_stats_t  stats;
} vk_pathtrace_t;

int  vk_pathtrace_init(vk_pathtrace_t* pt, vk_context_t* ctx, uint32_t width, uint32_t height,
                       VkDescriptorSetLayout textureLayout);
void vk_pathtrace_shutdown(vk_pathtrace_t* pt, vk_context_t* ctx);
int  vk_pathtrace_resize(vk_pathtrace_t* pt, vk_context_t* ctx, uint32_t width, uint32_t height);
void vk_pathtrace_reset_history(vk_pathtrace_t* pt);

/* Optional 2D HUD/Menu RGBA upload or GPU quad draw into uiOverlayImg */
int  vk_pathtrace_upload_ui_rgba(vk_pathtrace_t* pt, vk_context_t* ctx,
                                 const uint8_t* rgba, uint32_t width, uint32_t height);
int  vk_pathtrace_draw_ui_quads(vk_pathtrace_t* pt, vk_context_t* ctx,
                                const vk_ui_vertex_t* verts, uint32_t vertCount,
                                float paperWhiteScale, int clearFirst);
void vk_pathtrace_clear_ui(vk_pathtrace_t* pt);

/* Full Vulkan frame execution across rtMode=0 (Raster PBR), rtMode=1 (RT Hybrid), rtMode=2 (Path-Traced GI) */
int  vk_pathtrace_render_frame(vk_pathtrace_t* pt, vk_context_t* ctx,
                               vk_rt_scene_t* rt, vk_upscalers_state_t* upscalers,
                               const std3D_sceneFrame_t* scene, const std3D_modernConfig_t* cfg);

const vk_pathtrace_stats_t* vk_pathtrace_get_stats(const vk_pathtrace_t* pt);

#ifdef __cplusplus
}
#endif

#endif /* OPENJKDF2_VK_PATHTRACE_H */
