/*
 * OpenJKDF2 Phase 3 — Runtime Vulkan Dispatch Bridge Implementation.
 *
 * SPDX-License-Identifier: 0BSD
 */
#include "vk_dispatch.h"

#include <stdio.h>
#include <string.h>

#if defined(OPENJKDF2_VULKAN_BACKEND) && (OPENJKDF2_VULKAN_BACKEND == 1)

#include "vk_backend.h"
#include "vk_rt.h"
#include "vk_upscalers.h"
#include "vk_pathtrace.h"

typedef struct vk_dispatch_state_s {
    int                  initAttempted;
    int                  initFailed;
    int                  active;
    vk_context_t         ctx;
    vk_rt_scene_t        rt;
    vk_upscalers_state_t upscalers;
    vk_pathtrace_t       pt;
    std3D_modernConfig_t lastCfg;
    char                 lastError[256];
} vk_dispatch_state_t;

static vk_dispatch_state_t g_vkDispatch;

/* Tear down partially initialized or lost targets before returning to GL.
 * Retrying a lost submission can block forever on its unsignaled fence. */
static int vk_dispatch_fail(const char* reason)
{
    char error[sizeof(g_vkDispatch.lastError)];
    snprintf(error, sizeof(error), "%s", reason);
    vk_dispatch_shutdown();
    g_vkDispatch.initAttempted = 1;
    g_vkDispatch.initFailed = 1;
    snprintf(g_vkDispatch.lastError, sizeof(g_vkDispatch.lastError), "%s", error);
    return 0;
}

int vk_dispatch_is_compiled(void)
{
    return 1;
}

/* The first scene can be captured before lazy device initialization. */
size_t vk_dispatch_texture_budget(void)
{
    return g_vkDispatch.active ? (size_t)g_vkDispatch.rt.textures.budget : vk_texture_budget();
}

int vk_dispatch_is_active(void)
{
    return (g_vkDispatch.active && g_vkDispatch.ctx.initialized && g_vkDispatch.pt.initialized) ? 1 : 0;
}

int vk_dispatch_init(int width, int height, void* sdlWindowOrNull, const std3D_modernConfig_t* cfg)
{
    if (width <= 0) width = 640;
    if (height <= 0) height = 480;

    if (g_vkDispatch.active) {
        return vk_dispatch_resize(width, height, cfg);
    }

    vk_dispatch_shutdown();
    g_vkDispatch.initAttempted = 1;

    std3D_modernConfig_t localCfg;
    if (cfg) localCfg = *cfg;
    else std3D_modernInitDefaults(&localCfg);
    g_vkDispatch.lastCfg = localCfg;

    vk_init_params_t params;
    memset(&params, 0, sizeof(params));
    params.width = (uint32_t)width;
    params.height = (uint32_t)height;
    params.headless = (sdlWindowOrNull == NULL) ? 1 : 0;
    params.sdlWindow = sdlWindowOrNull;
    params.requestedHdrMode = (vk_hdr_mode_t)localCfg.hdrDisplay;
    params.paperWhiteNits = localCfg.hdrPaperWhiteNits > 0.0f ? localCfg.hdrPaperWhiteNits : 200.0f;
    params.peakNits = localCfg.hdrPeakNits > 0.0f ? localCfg.hdrPeakNits : 1000.0f;
    params.vsync = 0;

    if (!vk_backend_init(&g_vkDispatch.ctx, &params)) {
        return vk_dispatch_fail(g_vkDispatch.ctx.lastError[0] ? g_vkDispatch.ctx.lastError : "vk_backend_init failed");
    }
    if (!vk_rt_init(&g_vkDispatch.rt, &g_vkDispatch.ctx))
        return vk_dispatch_fail("vk_rt_init failed");
    if (!vk_upscalers_init(&g_vkDispatch.upscalers, &g_vkDispatch.ctx, &localCfg,
                           g_vkDispatch.ctx.renderWidth, g_vkDispatch.ctx.renderHeight))
        return vk_dispatch_fail("vk_upscalers_init failed");
    if (!vk_pathtrace_init(&g_vkDispatch.pt, &g_vkDispatch.ctx,
                           g_vkDispatch.upscalers.status.renderWidth, g_vkDispatch.upscalers.status.renderHeight,
                           g_vkDispatch.rt.textures.layout))
        return vk_dispatch_fail("vk_pathtrace_init failed");

    g_vkDispatch.active = 1;
    g_vkDispatch.initFailed = 0;
    g_vkDispatch.lastError[0] = '\0';
    return 1;
}

int vk_dispatch_ensure_initialized(int width, int height, void* sdlWindowOrNull, const std3D_modernConfig_t* cfg)
{
    const std3D_modernConfig_t* useCfg = cfg ? cfg : std3D_modernGetActiveConfig();
    if (!useCfg || useCfg->rendererBackend != STD3D_BACKEND_VULKAN || width <= 0 || height <= 0) {
        return 0;
    }
    if (g_vkDispatch.active) {
        if ((uint32_t)width != g_vkDispatch.ctx.renderWidth ||
            (uint32_t)height != g_vkDispatch.ctx.renderHeight) {
            return vk_dispatch_resize(width, height, useCfg);
        }
        return 1;
    }
    if (g_vkDispatch.initAttempted && g_vkDispatch.initFailed) {
        return 0;
    }
    return vk_dispatch_init(width, height, sdlWindowOrNull, useCfg);
}

int vk_dispatch_resize(int width, int height, const std3D_modernConfig_t* cfg)
{
    if (!g_vkDispatch.active || width <= 0 || height <= 0) return 0;

    std3D_modernConfig_t localCfg;
    if (cfg) localCfg = *cfg;
    else localCfg = g_vkDispatch.lastCfg;
    g_vkDispatch.lastCfg = localCfg;

    if (!vk_backend_resize(&g_vkDispatch.ctx, (uint32_t)width, (uint32_t)height,
                           (vk_hdr_mode_t)localCfg.hdrDisplay,
                           localCfg.hdrPaperWhiteNits > 0.0f ? localCfg.hdrPaperWhiteNits : 200.0f,
                           localCfg.hdrPeakNits > 0.0f ? localCfg.hdrPeakNits : 1000.0f, 0)) {
        return vk_dispatch_fail("vk_backend_resize failed");
    }
    vk_upscalers_reconfigure(&g_vkDispatch.upscalers, &g_vkDispatch.ctx, &localCfg,
                             g_vkDispatch.ctx.renderWidth, g_vkDispatch.ctx.renderHeight);
    if (!vk_pathtrace_resize(&g_vkDispatch.pt, &g_vkDispatch.ctx,
                             g_vkDispatch.upscalers.status.renderWidth, g_vkDispatch.upscalers.status.renderHeight)) {
        return vk_dispatch_fail("vk_pathtrace_resize failed");
    }
    return 1;
}

void vk_dispatch_reset_history(void)
{
    if (!g_vkDispatch.active) return;
    vk_pathtrace_reset_history(&g_vkDispatch.pt);
}

void vk_dispatch_shutdown(void)
{
    if (g_vkDispatch.ctx.initialized) {
        g_vkDispatch.ctx.fn.DeviceWaitIdle(g_vkDispatch.ctx.device);
        vk_upscalers_shutdown(&g_vkDispatch.upscalers, &g_vkDispatch.ctx);
        vk_pathtrace_shutdown(&g_vkDispatch.pt, &g_vkDispatch.ctx);
        vk_rt_shutdown(&g_vkDispatch.rt, &g_vkDispatch.ctx);
        vk_backend_shutdown(&g_vkDispatch.ctx);
    }
    memset(&g_vkDispatch, 0, sizeof(g_vkDispatch));
}

int vk_dispatch_render_frame(const std3D_sceneFrame_t* scene, const std3D_modernConfig_t* cfg)
{
    if (!g_vkDispatch.active) return 0;
    const std3D_modernConfig_t* useCfg = cfg ? cfg : std3D_modernGetActiveConfig();
    if (!useCfg) return 0;

    /* Reconfigure upscaler/latency if settings changed */
    if (memcmp(&g_vkDispatch.lastCfg, useCfg, sizeof(std3D_modernConfig_t)) != 0) {
        g_vkDispatch.lastCfg = *useCfg;
        vk_pathtrace_reset_history(&g_vkDispatch.pt);
        vk_upscalers_reconfigure(&g_vkDispatch.upscalers, &g_vkDispatch.ctx, useCfg,
                                 g_vkDispatch.ctx.renderWidth, g_vkDispatch.ctx.renderHeight);
    }

    if (!vk_rt_update_scene(&g_vkDispatch.rt, &g_vkDispatch.ctx, scene, useCfg)) {
        return 0;
    }
    if (!vk_pathtrace_render_frame(&g_vkDispatch.pt, &g_vkDispatch.ctx,
                                   &g_vkDispatch.rt, &g_vkDispatch.upscalers,
                                   scene, useCfg))
        return vk_dispatch_fail("vk_pathtrace_render_frame failed");
    return 1;
}

int vk_dispatch_upload_ui_rgba(const uint8_t* rgba, uint32_t width, uint32_t height)
{
    if (!g_vkDispatch.active) return 0;
    return vk_pathtrace_upload_ui_rgba(&g_vkDispatch.pt, &g_vkDispatch.ctx, rgba, width, height);
}

void vk_dispatch_clear_ui(void)
{
    if (!g_vkDispatch.active) return;
    vk_pathtrace_clear_ui(&g_vkDispatch.pt);
}

const uint8_t* vk_dispatch_borrow_rgba8(uint32_t* outW, uint32_t* outH)
{
    if (!g_vkDispatch.active) return NULL;
    return vk_backend_borrow_rgba8(&g_vkDispatch.ctx, outW, outH);
}

int vk_dispatch_readback_rgba8(uint8_t* outRgba, size_t outBytes, uint32_t* outW, uint32_t* outH)
{
    if (!g_vkDispatch.active) return 0;
    return vk_backend_readback_rgba8(&g_vkDispatch.ctx, outRgba, outBytes, outW, outH);
}

int vk_dispatch_readback_rgba16f(uint16_t* outRgba, size_t outBytes, uint32_t* outW, uint32_t* outH)
{
    if (!g_vkDispatch.active) return 0;
    return vk_backend_readback_rgba16f(&g_vkDispatch.ctx, outRgba, outBytes, outW, outH);
}

int vk_dispatch_readback_rgb8(uint8_t* outRgb, size_t outBytes, int flipVertical, uint32_t* outW, uint32_t* outH)
{
    if (!g_vkDispatch.active) return 0;
    return vk_backend_readback_rgb8(&g_vkDispatch.ctx, outRgb, outBytes, flipVertical, outW, outH);
}

int vk_dispatch_write_png(const char* path)
{
    if (!g_vkDispatch.active) return 0;
    return vk_backend_write_png(&g_vkDispatch.ctx, path);
}

int vk_dispatch_get_telemetry(vk_dispatch_telemetry_t* outTel)
{
    if (!outTel) return 0;
    memset(outTel, 0, sizeof(*outTel));
    outTel->compiled = 1;
    snprintf(outTel->lastError, sizeof(outTel->lastError), "%s", g_vkDispatch.lastError);

    if (!g_vkDispatch.active) {
        return 0;
    }

    const vk_gpu_caps_t* c = &g_vkDispatch.ctx.caps;
    const vk_rt_stats_t* r = vk_rt_get_stats(&g_vkDispatch.rt);
    const vk_pathtrace_stats_t* p = vk_pathtrace_get_stats(&g_vkDispatch.pt);
    const vk_upscaler_status_t* u = vk_upscalers_get_status(&g_vkDispatch.upscalers);

    outTel->initialized = 1;
    outTel->headless = g_vkDispatch.ctx.headless;
    outTel->apiVersion = c->apiVersion;
    outTel->vendorId = c->vendorId;
    outTel->deviceId = c->deviceId;
    snprintf(outTel->deviceName, sizeof(outTel->deviceName), "%s", c->deviceName);
    snprintf(outTel->vendorName, sizeof(outTel->vendorName), "%s", vk_backend_vendor_name(c->vendor));
    snprintf(outTel->archName,   sizeof(outTel->archName),   "%s", vk_backend_arch_name(c->arch));

    outTel->hasAccelStruct         = c->hasAccelStruct;
    outTel->hasRayQuery            = c->hasRayQuery;
    outTel->hasRayTracingPipeline  = c->hasRayTracingPipeline;
    outTel->hasOpacityMicromap     = c->hasOpacityMicromap;
    outTel->hasSER                 = c->hasSER;
    outTel->hasSwapchainColorspace = c->hasSwapchainColorspace;
    outTel->hasHdrMetadata         = c->hasHdrMetadata;
    outTel->hasHdr10St2084         = c->hasHdr10St2084;
    outTel->hasScRgbLinear         = c->hasScRgbLinear;
    outTel->hasNvLowLatency2       = c->hasNvLowLatency2;
    outTel->hasAmdAntiLag          = c->hasAmdAntiLag;

    if (p) {
        outTel->lastRequestedRtMode = p->lastRequestedRtMode;
        outTel->lastEffectiveRtMode = p->lastEffectiveRtMode;
        outTel->lastRtFallback      = p->lastRtFallback;
        outTel->svgfPassesExecuted  = p->svgfPassesExecuted;
        outTel->framesRendered      = p->framesRendered;
    }
    if (r) {
        outTel->tlasReady         = r->tlasReady;
        outTel->ommActive         = r->ommActive;
        outTel->serEnabled        = r->serEnabled;
        outTel->totalTriCount     = r->totalTriCount;
        outTel->staticTriCount    = r->staticTriCount;
        outTel->dynamicTriCount   = r->dynamicTriCount;
        outTel->nativeTextures     = r->nativeTextures;
        outTel->atlasTilesCached   = r->atlasTilesCached;
        outTel->nativeTextureBytes = r->nativeTextureBytes;
        outTel->staticBlasBuilds  = r->staticBlasBuilds;
        outTel->dynamicBlasBuilds = r->dynamicBlasBuilds;
        outTel->tlasBuilds        = r->tlasBuilds;
    }
    if (u) {
        outTel->usingBuiltinFallback  = u->usingBuiltinFallback;
        outTel->streamlineDllLoaded   = u->streamlineDllLoaded;
        outTel->fidelityFxDllLoaded   = u->fidelityFxDllLoaded;
        outTel->fsr4DriverUpgradeable = u->fsr4DriverUpgradeable;
        outTel->lowLatencyActive      = u->lowLatencyActive;
        outTel->frameGenMultiplier    = u->frameGenMultiplier;
        snprintf(outTel->upscalerSummary, sizeof(outTel->upscalerSummary), "%s", u->statusSummary);
    }
    outTel->renderWidth  = g_vkDispatch.pt.width;
    outTel->renderHeight = g_vkDispatch.pt.height;
    return 1;
}

int vk_dispatch_get_caps_summary(char* outBuf, size_t outSize)
{
    if (!outBuf || outSize == 0) return 0;
    if (!g_vkDispatch.active) {
        return snprintf(outBuf, outSize, "Vulkan inactive (lastError='%s')", g_vkDispatch.lastError);
    }
    return vk_backend_format_caps(&g_vkDispatch.ctx.caps, outBuf, outSize);
}

#else /* OPENJKDF2_VULKAN_BACKEND == 0 graceful OpenGL fallback stub */

int  vk_dispatch_is_compiled(void) { return 0; }
int  vk_dispatch_is_active(void) { return 0; }
size_t vk_dispatch_texture_budget(void) { return 0; }
int  vk_dispatch_init(int w, int h, void* win, const std3D_modernConfig_t* cfg) { (void)w; (void)h; (void)win; (void)cfg; return 0; }
int  vk_dispatch_ensure_initialized(int w, int h, void* win, const std3D_modernConfig_t* cfg) { (void)w; (void)h; (void)win; (void)cfg; return 0; }
int  vk_dispatch_resize(int w, int h, const std3D_modernConfig_t* cfg) { (void)w; (void)h; (void)cfg; return 0; }
void vk_dispatch_reset_history(void) {}
void vk_dispatch_shutdown(void) {}
int  vk_dispatch_render_frame(const std3D_sceneFrame_t* scene, const std3D_modernConfig_t* cfg) { (void)scene; (void)cfg; return 0; }
int  vk_dispatch_upload_ui_rgba(const uint8_t* rgba, uint32_t w, uint32_t h) { (void)rgba; (void)w; (void)h; return 0; }
void vk_dispatch_clear_ui(void) {}
const uint8_t* vk_dispatch_borrow_rgba8(uint32_t* w, uint32_t* h) { (void)w; (void)h; return NULL; }
int  vk_dispatch_readback_rgba8(uint8_t* outRgba, size_t outBytes, uint32_t* outW, uint32_t* outH) { (void)outRgba; (void)outBytes; (void)outW; (void)outH; return 0; }
int  vk_dispatch_readback_rgba16f(uint16_t* outRgba, size_t outBytes, uint32_t* outW, uint32_t* outH) { (void)outRgba; (void)outBytes; (void)outW; (void)outH; return 0; }
int  vk_dispatch_readback_rgb8(uint8_t* outRgb, size_t outBytes, int flipVertical, uint32_t* outW, uint32_t* outH) { (void)outRgb; (void)outBytes; (void)flipVertical; (void)outW; (void)outH; return 0; }
int  vk_dispatch_write_png(const char* path) { (void)path; return 0; }
int  vk_dispatch_get_telemetry(vk_dispatch_telemetry_t* outTel) { if (!outTel) return 0; memset(outTel, 0, sizeof(*outTel)); return 0; }
int  vk_dispatch_get_caps_summary(char* outBuf, size_t outSize) { if (!outBuf || outSize == 0) return 0; return snprintf(outBuf, outSize, "Vulkan backend disabled at build time"); }

#endif /* OPENJKDF2_VULKAN_BACKEND */
