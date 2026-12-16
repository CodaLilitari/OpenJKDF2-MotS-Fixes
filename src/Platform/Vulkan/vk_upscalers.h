/*
 * OpenJKDF2 Phase 3 — Vendor-Neutral Upscaler, Ray Reconstruction,
 * Frame Generation, and Low-Latency Abstraction.
 *
 * SPDX-License-Identifier: 0BSD
 *
 * Strictly 0BSD core:
 * - Dynamically loads NVIDIA Streamline (sl.interposer.dll/.so) and AMD FidelityFX
 *   (amd_fidelityfx_vk.dll / ffx_fsr3_x64.dll / libamd_fidelityfx_vk.so) at runtime.
 * - Optional compile-time SDK header paths gated on OPENJKDF2_HAS_STREAMLINE_SDK /
 *   OPENJKDF2_HAS_FIDELITYFX_SDK (OFF by default).
 * - Native VK_NV_low_latency2 (Reflex) and VK_AMD_anti_lag (Anti-Lag 2) work even
 *   without Streamline/FidelityFX DLLs.
 * - Always falls back cleanly to built-in 0BSD SVGF + TAA + CAS compute pipeline.
 */
#ifndef OPENJKDF2_VK_UPSCALERS_H
#define OPENJKDF2_VK_UPSCALERS_H

#include "vk_backend.h"
#include "Platform/std3D_modern.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum vk_upscaler_provider_e {
    VK_UPSCALER_PROVIDER_BUILTIN_0BSD = 0, /* Built-in 0BSD TAA + CAS + SVGF */
    VK_UPSCALER_PROVIDER_STREAMLINE   = 1, /* NVIDIA Streamline (DLSS 4 / DLAA / RR / FG / MFG) */
    VK_UPSCALER_PROVIDER_FIDELITYFX   = 2  /* AMD FidelityFX (FSR 3.1 / RDNA 4 FSR 4 driver upgrade) */
} vk_upscaler_provider_t;

typedef enum vk_latency_provider_e {
    VK_LATENCY_PROVIDER_NONE              = 0,
    VK_LATENCY_PROVIDER_VK_NV_LOW_LATENCY2 = 1, /* Native Vulkan VK_NV_low_latency2 Reflex */
    VK_LATENCY_PROVIDER_VK_AMD_ANTI_LAG2   = 2, /* Native Vulkan VK_AMD_anti_lag Anti-Lag 2 */
    VK_LATENCY_PROVIDER_STREAMLINE_REFLEX  = 3  /* Streamline Reflex interposer */
} vk_latency_provider_t;

typedef struct vk_upscaler_status_s {
    vk_upscaler_provider_t activeUpscalerProvider;
    vk_upscaler_provider_t activeDenoiserProvider;
    vk_latency_provider_t  activeLatencyProvider;

    int   streamlineDllLoaded;
    int   fidelityFxDllLoaded;
    int   dlss4TransformerSupported;
    int   rayReconstructionActive;
    int   frameGenActive;
    int   frameGenMultiplier;   /* 1 = off, 2 = FG/MFG2x, 3 = MFG3x, 4 = MFG4x */
    int   fsr4DriverUpgradeable;/* 1 on AMD RDNA 4 (RX 9000) with FSR 3.1 contract */
    int   lowLatencyActive;
    int   lowLatencyBoost;
    int   usingBuiltinFallback;

    float renderScaleX;
    float renderScaleY;
    uint32_t renderWidth;
    uint32_t renderHeight;
    uint32_t displayWidth;
    uint32_t displayHeight;

    uint64_t lastPresentId;
    uint64_t lastGpuRenderUs;
    char  statusSummary[256];
} vk_upscaler_status_t;

/* G-buffer & temporal guide images passed to DLSS RR / FSR / built-in SVGF+TAA */
typedef struct vk_upscaler_inputs_s {
    VkImage      colorHdr;
    VkImageView  colorHdrView;
    VkImage      outputHdr;
    VkImageView  outputHdrView;
    VkImage      depth;
    VkImageView  depthView;
    VkImage      motionVectors;
    VkImageView  motionVectorsView;
    VkImage      albedoMetallic;
    VkImageView  albedoMetallicView;
    VkImage      normalRoughness;
    VkImageView  normalRoughnessView;
    VkImage      worldPosDepth;
    VkImageView  worldPosDepthView;
    uint32_t     renderWidth;
    uint32_t     renderHeight;
    uint32_t     displayWidth;
    uint32_t     displayHeight;
    float        jitterX;
    float        jitterY;
    float        sharpness;
    int          resetHistory;
    uint32_t     frameIndex;
} vk_upscaler_inputs_t;

/* Runtime-loaded opaque Streamline function pointers (0BSD clean ABI declarations) */
typedef struct vk_streamline_api_s {
    void* libHandle;
    int   loaded;
    int   initialized;
    int   (*pfnInit)(const void* pref, uint64_t sdkVersion);
    int   (*pfnShutdown)(void);
    int   (*pfnIsFeatureSupported)(uint32_t feature, const void* adapterInfo);
    int   (*pfnGetNewFrameToken)(void** outToken, const uint32_t* frameIndex);
    int   (*pfnSetVulkanInfo)(const void* vkInfo);
    int   (*pfnSetTag)(const void* viewport, const void* tags, uint32_t numTags, void* cmdBuffer);
    int   (*pfnEvaluateFeature)(uint32_t feature, const void* frameToken, const void* inputs, uint32_t numInputs, void* cmdBuffer);
    int   (*pfnDLSSSetOptions)(const void* viewport, const void* options);
    int   (*pfnDLSSDSetOptions)(const void* viewport, const void* options);
    int   (*pfnDLSSGSetOptions)(const void* viewport, const void* options);
    int   (*pfnReflexSetOptions)(const void* options);
    int   (*pfnReflexSleep)(const void* frameToken);
    int   (*pfnReflexSetMarker)(uint32_t marker, const void* frameToken);
    char  loadedPath[256];
} vk_streamline_api_t;

/* Runtime-loaded opaque AMD FidelityFX function pointers (0BSD clean ABI declarations) */
typedef struct vk_fidelityfx_api_s {
    void* libHandle;
    int   loaded;
    int   initialized;
    int   (*pfnCreateContext)(void** outContext, const void* desc, const void* allocCallbacks);
    int   (*pfnDestroyContext)(void** context, const void* allocCallbacks);
    int   (*pfnConfigure)(void** context, const void* desc);
    int   (*pfnQuery)(void** context, void* desc);
    int   (*pfnDispatch)(void** context, const void* desc);
    void* contextHandle;
    char  loadedPath[256];
} vk_fidelityfx_api_t;

typedef struct vk_upscalers_state_s {
    int                   initialized;
    vk_streamline_api_t   sl;
    vk_fidelityfx_api_t   ffx;
    vk_upscaler_status_t  status;
    VkSemaphore           nvSleepSemaphore;
    uint64_t              nvSleepCounter;
    uint64_t              presentId;
} vk_upscalers_state_t;

/* Lifecycle */
int  vk_upscalers_init(vk_upscalers_state_t* state, vk_context_t* ctx,
                       const std3D_modernConfig_t* cfg, uint32_t displayW, uint32_t displayH);
void vk_upscalers_shutdown(vk_upscalers_state_t* state, vk_context_t* ctx);
void vk_upscalers_reconfigure(vk_upscalers_state_t* state, vk_context_t* ctx,
                              const std3D_modernConfig_t* cfg, uint32_t displayW, uint32_t displayH);

/* Dynamic loader probes (safe to call independently in unit tests) */
int  vk_upscalers_try_load_streamline(vk_streamline_api_t* sl);
void vk_upscalers_unload_streamline(vk_streamline_api_t* sl);
int  vk_upscalers_try_load_fidelityfx(vk_fidelityfx_api_t* ffx);
void vk_upscalers_unload_fidelityfx(vk_fidelityfx_api_t* ffx);

/* Compute recommended internal render dimensions & Halton jitter */
void vk_upscalers_compute_render_extent(const std3D_modernConfig_t* cfg,
                                        uint32_t displayW, uint32_t displayH,
                                        uint32_t* outRenderW, uint32_t* outRenderH);
void vk_upscalers_get_jitter(uint32_t frameIndex, uint32_t renderW, uint32_t renderH,
                             float* outPixelX, float* outPixelY,
                             float* outNdcX, float* outNdcY);

/* Low-latency per-frame hooks (native VK_NV_low_latency2 Reflex / VK_AMD_anti_lag Anti-Lag 2) */
void vk_upscalers_begin_frame_latency(vk_upscalers_state_t* state, vk_context_t* ctx,
                                      const std3D_modernConfig_t* cfg);
void vk_upscalers_mark_simulation_end(vk_upscalers_state_t* state, vk_context_t* ctx);
void vk_upscalers_mark_render_submit_start(vk_upscalers_state_t* state, vk_context_t* ctx);
void vk_upscalers_mark_render_submit_end(vk_upscalers_state_t* state, vk_context_t* ctx);
void vk_upscalers_mark_present_start(vk_upscalers_state_t* state, vk_context_t* ctx);
void vk_upscalers_mark_present_end(vk_upscalers_state_t* state, vk_context_t* ctx);

/* Evaluate external upscaler if loaded & active; returns 1 if external SDK wrote outputHdr,
 * or 0 to instruct vk_pathtrace to run the built-in 0BSD SVGF + TAA + CAS fallback. */
int  vk_upscalers_evaluate(vk_upscalers_state_t* state, vk_context_t* ctx,
                           VkCommandBuffer cmd, const vk_upscaler_inputs_t* inputs,
                           const std3D_modernConfig_t* cfg);

/* Telemetry & status */
const vk_upscaler_status_t* vk_upscalers_get_status(const vk_upscalers_state_t* state);
const char* vk_upscalers_provider_name(vk_upscaler_provider_t provider);
const char* vk_upscalers_latency_name(vk_latency_provider_t provider);

#ifdef __cplusplus
}
#endif

#endif /* OPENJKDF2_VK_UPSCALERS_H */
