/*
 * OpenJKDF2 Phase 3 — Runtime Vulkan Dispatch Bridge.
 *
 * SPDX-License-Identifier: 0BSD
 *
 * Intentionally includes NO <vulkan/vulkan.h> so std3D.c, Main.c, and tests
 * can include this header unconditionally across all platforms and smoothly
 * fall back to OpenGL if Vulkan is disabled or unavailable at runtime.
 */
#ifndef OPENJKDF2_VK_DISPATCH_H
#define OPENJKDF2_VK_DISPATCH_H

#include <stddef.h>
#include <stdint.h>

#include "Platform/std3D_modern.h"
#include "Platform/std3D_scene.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct vk_dispatch_telemetry_s {
    int      compiled;
    int      initialized;
    int      headless;
    uint32_t apiVersion;
    uint32_t vendorId;
    uint32_t deviceId;
    char     deviceName[256];
    char     vendorName[64];
    char     archName[64];

    /* Hardware feature flags */
    int      hasAccelStruct;
    int      hasRayQuery;
    int      hasRayTracingPipeline;
    int      hasOpacityMicromap;
    int      hasSER;
    int      hasSwapchainColorspace;
    int      hasHdrMetadata;
    int      hasHdr10St2084;
    int      hasScRgbLinear;
    int      hasNvLowLatency2;
    int      hasAmdAntiLag;

    /* Active runtime state */
    int      lastRequestedRtMode;
    int      lastEffectiveRtMode;
    int      lastRtFallback;
    int      tlasReady;
    int      ommActive;
    int      serEnabled;
    int      svgfPassesExecuted;
    int      usingBuiltinFallback;
    int      streamlineDllLoaded;
    int      fidelityFxDllLoaded;
    int      fsr4DriverUpgradeable;
    int      lowLatencyActive;
    int      frameGenMultiplier;

    uint32_t renderWidth;
    uint32_t renderHeight;
    uint32_t totalTriCount;
    uint32_t staticTriCount;
    uint32_t dynamicTriCount;
    uint32_t nativeTextures;
    uint32_t atlasTilesCached;
    uint64_t nativeTextureBytes;
    uint64_t staticBlasBuilds;
    uint64_t dynamicBlasBuilds;
    uint64_t tlasBuilds;
    uint64_t framesRendered;

    char     upscalerSummary[256];
    char     lastError[256];
} vk_dispatch_telemetry_t;

/* Compile-time & runtime status */
int  vk_dispatch_is_compiled(void);
int  vk_dispatch_is_active(void);
size_t vk_dispatch_texture_budget(void);

/* Initialize (or resize/reconfigure) the Vulkan backend.
 * Returns 1 if Vulkan is ready; returns 0 cleanly on failure so callers fall back to OpenGL. */
int  vk_dispatch_init(int width, int height, void* sdlWindowOrNull, const std3D_modernConfig_t* cfg);
int  vk_dispatch_ensure_initialized(int width, int height, void* sdlWindowOrNull, const std3D_modernConfig_t* cfg);
int  vk_dispatch_resize(int width, int height, const std3D_modernConfig_t* cfg);
void vk_dispatch_reset_history(void);
void vk_dispatch_shutdown(void);

/* Render one frame from std3D_sceneFrame_t (supports rtMode=0 Raster PBR, rtMode=1 RT Hybrid, rtMode=2 Path-Traced GI) */
int  vk_dispatch_render_frame(const std3D_sceneFrame_t* scene, const std3D_modernConfig_t* cfg);

/* Optional 2D HUD / UI overlay upload for compositing inside Vulkan */
int  vk_dispatch_upload_ui_rgba(const uint8_t* rgba, uint32_t width, uint32_t height);
void vk_dispatch_clear_ui(void);

/* Readback / export helpers for GL blit bridge, render probes, and automated visual QA */
/* Borrowed top-down pixels. Consume immediately on the rendering thread, before
 * any other readback, target resize or shutdown. Never free the returned pointer. */
const uint8_t* vk_dispatch_borrow_rgba8(uint32_t* outW, uint32_t* outH);
int  vk_dispatch_readback_rgba8(uint8_t* outRgba, size_t outBytes, uint32_t* outW, uint32_t* outH);
int  vk_dispatch_readback_rgba16f(uint16_t* outRgba, size_t outBytes, uint32_t* outW, uint32_t* outH);
int  vk_dispatch_readback_rgb8(uint8_t* outRgb, size_t outBytes, int flipVertical, uint32_t* outW, uint32_t* outH);
int  vk_dispatch_write_png(const char* path);

/* Telemetry & capability strings */
int  vk_dispatch_get_telemetry(vk_dispatch_telemetry_t* outTel);
int  vk_dispatch_get_caps_summary(char* outBuf, size_t outSize);

#ifdef __cplusplus
}
#endif

#endif /* OPENJKDF2_VK_DISPATCH_H */
