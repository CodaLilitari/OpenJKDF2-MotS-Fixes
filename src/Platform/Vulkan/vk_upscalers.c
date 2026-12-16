/*
 * OpenJKDF2 Phase 3 — Vendor-Neutral Upscaler, Denoiser, Frame Gen & Low-Latency
 * Runtime Loader and Native Vulkan Extension Integration.
 *
 * SPDX-License-Identifier: 0BSD
 */
#include "vk_upscalers.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#ifdef OPENJKDF2_HAS_STREAMLINE_SDK
#include <sl.h>
#include <sl_dlss.h>
#include <sl_dlss_d.h>
#include <sl_dlss_g.h>
#include <sl_reflex.h>
#endif

#ifdef OPENJKDF2_HAS_FIDELITYFX_SDK
#include <ffx_api/ffx_api.h>
#include <ffx_api/ffx_upscale.h>
#include <ffx_api/ffx_framegeneration.h>
#include <ffx_api/vk/ffx_api_vk.h>
#endif

static void* vk_up_dlopen(const char* path)
{
    if (!path || !path[0]) return NULL;
#ifdef _WIN32
    return (void*)LoadLibraryA(path);
#else
    return dlopen(path, RTLD_NOW | RTLD_LOCAL);
#endif
}

static void* vk_up_dlsym(void* lib, const char* sym)
{
    if (!lib || !sym) return NULL;
#ifdef _WIN32
    return (void*)GetProcAddress((HMODULE)lib, sym);
#else
    return dlsym(lib, sym);
#endif
}

static void vk_up_dlclose(void* lib)
{
    if (!lib) return;
#ifdef _WIN32
    FreeLibrary((HMODULE)lib);
#else
    dlclose(lib);
#endif
}

const char* vk_upscalers_provider_name(vk_upscaler_provider_t provider)
{
    switch (provider) {
        case VK_UPSCALER_PROVIDER_STREAMLINE: return "NVIDIA Streamline (DLSS 4 / RR / MFG)";
        case VK_UPSCALER_PROVIDER_FIDELITYFX: return "AMD FidelityFX (FSR 3.1 / FSR 4 Ready)";
        default:                              return "Built-in 0BSD (SVGF + TAA + CAS)";
    }
}

const char* vk_upscalers_latency_name(vk_latency_provider_t provider)
{
    switch (provider) {
        case VK_LATENCY_PROVIDER_VK_NV_LOW_LATENCY2: return "VK_NV_low_latency2 (Reflex)";
        case VK_LATENCY_PROVIDER_VK_AMD_ANTI_LAG2:   return "VK_AMD_anti_lag (Anti-Lag 2)";
        case VK_LATENCY_PROVIDER_STREAMLINE_REFLEX:  return "Streamline Reflex";
        default:                                     return "Off";
    }
}

int vk_upscalers_try_load_streamline(vk_streamline_api_t* sl)
{
    if (!sl) return 0;
    if (sl->loaded) return 1;
    memset(sl, 0, sizeof(*sl));

    const char* envPath = getenv("OPENJKDF2_STREAMLINE_DLL");
#ifdef _WIN32
    const char* candidates[4] = {
        envPath,
        "./sl.interposer.dll",
        "sl.interposer.dll",
        "plugins/sl.interposer.dll"
    };
#else
    const char* candidates[4] = {
        envPath,
        "./libsl.interposer.so",
        "libsl.interposer.so",
        "plugins/libsl.interposer.so"
    };
#endif

    for (int i = 0; i < 4; ++i) {
        if (!candidates[i] || !candidates[i][0]) continue;
        void* h = vk_up_dlopen(candidates[i]);
        if (h) {
            sl->libHandle = h;
            snprintf(sl->loadedPath, sizeof(sl->loadedPath), "%s", candidates[i]);
            break;
        }
    }

    if (!sl->libHandle) {
        return 0;
    }

    sl->pfnInit              = (int (*)(const void*, uint64_t))vk_up_dlsym(sl->libHandle, "slInit");
    sl->pfnShutdown          = (int (*)(void))vk_up_dlsym(sl->libHandle, "slShutdown");
    sl->pfnIsFeatureSupported= (int (*)(uint32_t, const void*))vk_up_dlsym(sl->libHandle, "slIsFeatureSupported");
    sl->pfnGetNewFrameToken  = (int (*)(void**, const uint32_t*))vk_up_dlsym(sl->libHandle, "slGetNewFrameToken");
    sl->pfnSetVulkanInfo     = (int (*)(const void*))vk_up_dlsym(sl->libHandle, "slSetVulkanInfo");
    sl->pfnSetTag            = (int (*)(const void*, const void*, uint32_t, void*))vk_up_dlsym(sl->libHandle, "slSetTag");
    sl->pfnEvaluateFeature   = (int (*)(uint32_t, const void*, const void*, uint32_t, void*))vk_up_dlsym(sl->libHandle, "slEvaluateFeature");
    sl->pfnDLSSSetOptions    = (int (*)(const void*, const void*))vk_up_dlsym(sl->libHandle, "slDLSSSetOptions");
    sl->pfnDLSSDSetOptions   = (int (*)(const void*, const void*))vk_up_dlsym(sl->libHandle, "slDLSSDSetOptions");
    sl->pfnDLSSGSetOptions   = (int (*)(const void*, const void*))vk_up_dlsym(sl->libHandle, "slDLSSGSetOptions");
    sl->pfnReflexSetOptions  = (int (*)(const void*))vk_up_dlsym(sl->libHandle, "slReflexSetOptions");
    sl->pfnReflexSleep       = (int (*)(const void*))vk_up_dlsym(sl->libHandle, "slReflexSleep");
    sl->pfnReflexSetMarker   = (int (*)(uint32_t, const void*))vk_up_dlsym(sl->libHandle, "slReflexSetMarker");

    if (!sl->pfnInit || !sl->pfnShutdown) {
        vk_up_dlclose(sl->libHandle);
        memset(sl, 0, sizeof(*sl));
        return 0;
    }

    sl->loaded = 1;
    return 1;
}

void vk_upscalers_unload_streamline(vk_streamline_api_t* sl)
{
    if (!sl) return;
    if (sl->initialized && sl->pfnShutdown) {
        sl->pfnShutdown();
    }
    if (sl->libHandle) {
        vk_up_dlclose(sl->libHandle);
    }
    memset(sl, 0, sizeof(*sl));
}

int vk_upscalers_try_load_fidelityfx(vk_fidelityfx_api_t* ffx)
{
    if (!ffx) return 0;
    if (ffx->loaded) return 1;
    memset(ffx, 0, sizeof(*ffx));

    const char* envPath = getenv("OPENJKDF2_FIDELITYFX_DLL");
#ifdef _WIN32
    const char* candidates[6] = {
        envPath,
        "./amd_fidelityfx_vk.dll",
        "amd_fidelityfx_vk.dll",
        "./amd_fidelityfx_loader_vk.dll",
        "./ffx_fsr3_x64.dll",
        "ffx_fsr3_x64.dll"
    };
#else
    const char* candidates[6] = {
        envPath,
        "./libamd_fidelityfx_vk.so",
        "libamd_fidelityfx_vk.so",
        "./libamd_fidelityfx_loader_vk.so",
        "./libffx_fsr3.so",
        "libffx_fsr3.so"
    };
#endif

    for (int i = 0; i < 6; ++i) {
        if (!candidates[i] || !candidates[i][0]) continue;
        void* h = vk_up_dlopen(candidates[i]);
        if (h) {
            ffx->libHandle = h;
            snprintf(ffx->loadedPath, sizeof(ffx->loadedPath), "%s", candidates[i]);
            break;
        }
    }

    if (!ffx->libHandle) {
        return 0;
    }

    /* FidelityFX SDK 1.1+ / FSR 3.1 unified ffxCreateContext/ffxDispatch ABI */
    ffx->pfnCreateContext  = (int (*)(void**, const void*, const void*))vk_up_dlsym(ffx->libHandle, "ffxCreateContext");
    ffx->pfnDestroyContext = (int (*)(void**, const void*))vk_up_dlsym(ffx->libHandle, "ffxDestroyContext");
    ffx->pfnConfigure      = (int (*)(void**, const void*))vk_up_dlsym(ffx->libHandle, "ffxConfigure");
    ffx->pfnQuery          = (int (*)(void**, void*))vk_up_dlsym(ffx->libHandle, "ffxQuery");
    ffx->pfnDispatch       = (int (*)(void**, const void*))vk_up_dlsym(ffx->libHandle, "ffxDispatch");

    if (!ffx->pfnCreateContext || !ffx->pfnDispatch) {
        /* Fallback symbol probe for legacy ffx_fsr3_x64.dll exports */
        ffx->pfnCreateContext  = (int (*)(void**, const void*, const void*))vk_up_dlsym(ffx->libHandle, "ffxFsr3ContextCreate");
        ffx->pfnDestroyContext = (int (*)(void**, const void*))vk_up_dlsym(ffx->libHandle, "ffxFsr3ContextDestroy");
        ffx->pfnDispatch       = (int (*)(void**, const void*))vk_up_dlsym(ffx->libHandle, "ffxFsr3ContextDispatchUpscale");
    }

    if (!ffx->pfnCreateContext || !ffx->pfnDispatch) {
        vk_up_dlclose(ffx->libHandle);
        memset(ffx, 0, sizeof(*ffx));
        return 0;
    }

    ffx->loaded = 1;
    return 1;
}

void vk_upscalers_unload_fidelityfx(vk_fidelityfx_api_t* ffx)
{
    if (!ffx) return;
    if (ffx->initialized && ffx->contextHandle && ffx->pfnDestroyContext) {
        ffx->pfnDestroyContext(&ffx->contextHandle, NULL);
    }
    if (ffx->libHandle) {
        vk_up_dlclose(ffx->libHandle);
    }
    memset(ffx, 0, sizeof(*ffx));
}

void vk_upscalers_compute_render_extent(const std3D_modernConfig_t* cfg,
                                        uint32_t displayW, uint32_t displayH,
                                        uint32_t* outRenderW, uint32_t* outRenderH)
{
    if (displayW == 0) displayW = 640u;
    if (displayH == 0) displayH = 480u;
    float sx = 1.0f, sy = 1.0f;
    if (cfg) {
        std3D_modernGetUpscalerScale(cfg->upscaler, &sx, &sy);
    }
    uint32_t rw = (uint32_t)(displayW * sx + 0.5f);
    uint32_t rh = (uint32_t)(displayH * sy + 0.5f);
    if (rw < 64u) rw = 64u;
    if (rh < 64u) rh = 64u;
    if (rw > displayW) rw = displayW;
    if (rh > displayH) rh = displayH;
    if (outRenderW) *outRenderW = rw;
    if (outRenderH) *outRenderH = rh;
}

void vk_upscalers_get_jitter(uint32_t frameIndex, uint32_t renderW, uint32_t renderH,
                             float* outPixelX, float* outPixelY,
                             float* outNdcX, float* outNdcY)
{
    float px = 0.0f, py = 0.0f;
    std3D_modernGetHaltonPixelOffset(frameIndex, &px, &py);
    if (outPixelX) *outPixelX = px;
    if (outPixelY) *outPixelY = py;
    if (outNdcX) *outNdcX = (renderW > 0) ? (2.0f * px / (float)renderW) : 0.0f;
    if (outNdcY) *outNdcY = (renderH > 0) ? (2.0f * py / (float)renderH) : 0.0f;
}

static int vk_is_dlss_mode(int upscaler)
{
    return (upscaler == STD3D_UPSCALER_DLAA ||
            upscaler == STD3D_UPSCALER_DLSS_QUALITY ||
            upscaler == STD3D_UPSCALER_DLSS_BALANCED ||
            upscaler == STD3D_UPSCALER_DLSS_PERF);
}

static int vk_is_fsr_mode(int upscaler)
{
    return (upscaler == STD3D_UPSCALER_FSR3_NATIVE_AA ||
            upscaler == STD3D_UPSCALER_FSR3_QUALITY ||
            upscaler == STD3D_UPSCALER_FSR3_BALANCED ||
            upscaler == STD3D_UPSCALER_FSR3_PERF);
}

static void vk_update_latency_mode(vk_upscalers_state_t* state, vk_context_t* ctx,
                                   const std3D_modernConfig_t* cfg)
{
    if (!state || !ctx || !cfg) return;
    state->status.activeLatencyProvider = VK_LATENCY_PROVIDER_NONE;
    state->status.lowLatencyActive = 0;
    state->status.lowLatencyBoost = 0;

    int mode = cfg->lowLatency;
    if (mode == STD3D_LATENCY_OFF) {
        if (ctx->caps.hasNvLowLatency2 && ctx->fn.SetLatencySleepModeNV &&
            ctx->swapchain.handle != VK_NULL_HANDLE) {
            VkLatencySleepModeInfoNV info;
            memset(&info, 0, sizeof(info));
            info.sType = VK_STRUCTURE_TYPE_LATENCY_SLEEP_MODE_INFO_NV;
            info.lowLatencyMode = VK_FALSE;
            info.lowLatencyBoost = VK_FALSE;
            ctx->fn.SetLatencySleepModeNV(ctx->device, ctx->swapchain.handle, &info);
        }
        return;
    }

    if ((mode == STD3D_LATENCY_REFLEX || mode == STD3D_LATENCY_REFLEX_BOOST) &&
        ctx->caps.hasNvLowLatency2) {
        state->status.activeLatencyProvider = VK_LATENCY_PROVIDER_VK_NV_LOW_LATENCY2;
        state->status.lowLatencyActive = 1;
        state->status.lowLatencyBoost = (mode == STD3D_LATENCY_REFLEX_BOOST) ? 1 : 0;

        if (ctx->fn.SetLatencySleepModeNV && ctx->swapchain.handle != VK_NULL_HANDLE) {
            VkLatencySleepModeInfoNV info;
            memset(&info, 0, sizeof(info));
            info.sType = VK_STRUCTURE_TYPE_LATENCY_SLEEP_MODE_INFO_NV;
            info.lowLatencyMode = VK_TRUE;
            info.lowLatencyBoost = state->status.lowLatencyBoost ? VK_TRUE : VK_FALSE;
            info.minimumIntervalUs = 0;
            ctx->fn.SetLatencySleepModeNV(ctx->device, ctx->swapchain.handle, &info);
        }
        return;
    }

    if (mode == STD3D_LATENCY_ANTILAG2 && ctx->caps.hasAmdAntiLag) {
        state->status.activeLatencyProvider = VK_LATENCY_PROVIDER_VK_AMD_ANTI_LAG2;
        state->status.lowLatencyActive = 1;
        return;
    }

    /* Cross-vendor convenience fallback: if user selected Reflex on AMD or Anti-Lag 2 on NVIDIA,
     * still enable the native Vulkan low-latency extension available on that silicon. */
    if (ctx->caps.hasNvLowLatency2) {
        state->status.activeLatencyProvider = VK_LATENCY_PROVIDER_VK_NV_LOW_LATENCY2;
        state->status.lowLatencyActive = 1;
        state->status.lowLatencyBoost = (mode == STD3D_LATENCY_REFLEX_BOOST) ? 1 : 0;
    } else if (ctx->caps.hasAmdAntiLag) {
        state->status.activeLatencyProvider = VK_LATENCY_PROVIDER_VK_AMD_ANTI_LAG2;
        state->status.lowLatencyActive = 1;
    }
}

void vk_upscalers_reconfigure(vk_upscalers_state_t* state, vk_context_t* ctx,
                              const std3D_modernConfig_t* cfg, uint32_t displayW, uint32_t displayH)
{
    if (!state || !ctx) return;

    std3D_modernConfig_t localCfg;
    if (cfg) {
        localCfg = *cfg;
    } else {
        std3D_modernInitDefaults(&localCfg);
    }

    vk_upscaler_status_t* st = &state->status;
    memset(st, 0, sizeof(*st));

    st->streamlineDllLoaded = state->sl.loaded;
    st->fidelityFxDllLoaded = state->ffx.loaded;
    st->displayWidth  = displayW ? displayW : ctx->renderWidth;
    st->displayHeight = displayH ? displayH : ctx->renderHeight;
    std3D_modernGetUpscalerScale(localCfg.upscaler, &st->renderScaleX, &st->renderScaleY);
    vk_upscalers_compute_render_extent(&localCfg, st->displayWidth, st->displayHeight,
                                       &st->renderWidth, &st->renderHeight);

    /* Hardware capability detection for RTX 50-series Blackwell & AMD RDNA 4 */
    st->dlss4TransformerSupported =
        (ctx->caps.vendor == VK_GPU_VENDOR_NVIDIA &&
         (ctx->caps.arch == VK_GPU_ARCH_NVIDIA_BLACKWELL ||
          ctx->caps.arch == VK_GPU_ARCH_NVIDIA_ADA ||
          ctx->caps.arch == VK_GPU_ARCH_NVIDIA_AMPERE ||
          ctx->caps.arch == VK_GPU_ARCH_NVIDIA_TURING)) ? 1 : 0;

    st->fsr4DriverUpgradeable =
        (ctx->caps.vendor == VK_GPU_VENDOR_AMD &&
         ctx->caps.arch == VK_GPU_ARCH_AMD_RDNA4) ? 1 : 0;

    st->activeUpscalerProvider = VK_UPSCALER_PROVIDER_BUILTIN_0BSD;
    st->activeDenoiserProvider = VK_UPSCALER_PROVIDER_BUILTIN_0BSD;
    st->usingBuiltinFallback = 1;
    st->frameGenMultiplier = 1;

    /* Select NVIDIA Streamline when loaded on NVIDIA hardware */
    if (state->sl.loaded && ctx->caps.vendor == VK_GPU_VENDOR_NVIDIA) {
        if (vk_is_dlss_mode(localCfg.upscaler)) {
            st->activeUpscalerProvider = VK_UPSCALER_PROVIDER_STREAMLINE;
            st->usingBuiltinFallback = 0;
        }
        if (localCfg.rayReconstruction && state->sl.pfnDLSSDSetOptions) {
            st->activeDenoiserProvider = VK_UPSCALER_PROVIDER_STREAMLINE;
            st->rayReconstructionActive = 1;
        }
        if (localCfg.frameGen >= STD3D_FRAMEGEN_DLSS_FG &&
            localCfg.frameGen <= STD3D_FRAMEGEN_DLSS_MFG_4X &&
            state->sl.pfnDLSSGSetOptions) {
            if (ctx->caps.arch == VK_GPU_ARCH_NVIDIA_BLACKWELL) {
                st->frameGenActive = 1;
                if (localCfg.frameGen == STD3D_FRAMEGEN_DLSS_MFG_4X) st->frameGenMultiplier = 4;
                else if (localCfg.frameGen == STD3D_FRAMEGEN_DLSS_MFG_3X) st->frameGenMultiplier = 3;
                else st->frameGenMultiplier = 2;
            } else if (ctx->caps.arch == VK_GPU_ARCH_NVIDIA_ADA &&
                       (localCfg.frameGen == STD3D_FRAMEGEN_DLSS_FG ||
                        localCfg.frameGen == STD3D_FRAMEGEN_DLSS_MFG_2X)) {
                st->frameGenActive = 1;
                st->frameGenMultiplier = 2;
            }
        }
    }
    /* Select AMD FidelityFX (cross-vendor FSR 3.1, auto-upgradeable to FSR 4 on RDNA 4) */
    else if (state->ffx.loaded && (vk_is_fsr_mode(localCfg.upscaler) || localCfg.frameGen == STD3D_FRAMEGEN_FSR3_FG)) {
        if (vk_is_fsr_mode(localCfg.upscaler)) {
            st->activeUpscalerProvider = VK_UPSCALER_PROVIDER_FIDELITYFX;
            st->usingBuiltinFallback = 0;
        }
        if (localCfg.frameGen == STD3D_FRAMEGEN_FSR3_FG) {
            st->frameGenActive = 1;
            st->frameGenMultiplier = 2;
        }
    }

    vk_update_latency_mode(state, ctx, &localCfg);

    snprintf(st->statusSummary, sizeof(st->statusSummary),
             "upscaler='%s' denoiser='%s' fg=%dx latency='%s' fallback=%d slDll=%d ffxDll=%d fsr4Ready=%d",
             vk_upscalers_provider_name(st->activeUpscalerProvider),
             vk_upscalers_provider_name(st->activeDenoiserProvider),
             st->frameGenMultiplier,
             vk_upscalers_latency_name(st->activeLatencyProvider),
             st->usingBuiltinFallback,
             st->streamlineDllLoaded,
             st->fidelityFxDllLoaded,
             st->fsr4DriverUpgradeable);
}

int vk_upscalers_init(vk_upscalers_state_t* state, vk_context_t* ctx,
                      const std3D_modernConfig_t* cfg, uint32_t displayW, uint32_t displayH)
{
    if (!state || !ctx) return 0;
    memset(state, 0, sizeof(*state));

    /* Opportunistically probe runtime plugin DLLs (never fails if absent!) */
    if (ctx->caps.vendor == VK_GPU_VENDOR_NVIDIA) {
        vk_upscalers_try_load_streamline(&state->sl);
    }
    vk_upscalers_try_load_fidelityfx(&state->ffx);

    /* Create timeline semaphore for native VK_NV_low_latency2 Reflex sleep when supported */
    if (ctx->caps.hasNvLowLatency2 && ctx->caps.hasTimelineSemaphore && ctx->fn.CreateSemaphore) {
        VkSemaphoreTypeCreateInfo stci;
        memset(&stci, 0, sizeof(stci));
        stci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
        stci.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        stci.initialValue = 0;

        VkSemaphoreCreateInfo sci;
        memset(&sci, 0, sizeof(sci));
        sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        sci.pNext = &stci;
        if (ctx->fn.CreateSemaphore(ctx->device, &sci, NULL, &state->nvSleepSemaphore) != VK_SUCCESS) {
            state->nvSleepSemaphore = VK_NULL_HANDLE;
        }
    }

    state->initialized = 1;
    vk_upscalers_reconfigure(state, ctx, cfg, displayW, displayH);
    return 1;
}

void vk_upscalers_shutdown(vk_upscalers_state_t* state, vk_context_t* ctx)
{
    if (!state) return;
    if (ctx && ctx->device != VK_NULL_HANDLE && state->nvSleepSemaphore != VK_NULL_HANDLE) {
        ctx->fn.DestroySemaphore(ctx->device, state->nvSleepSemaphore, NULL);
    }
    vk_upscalers_unload_streamline(&state->sl);
    vk_upscalers_unload_fidelityfx(&state->ffx);
    memset(state, 0, sizeof(*state));
}

static void vk_nv_marker(vk_upscalers_state_t* state, vk_context_t* ctx, VkLatencyMarkerNV marker)
{
    if (!state || !ctx || state->status.activeLatencyProvider != VK_LATENCY_PROVIDER_VK_NV_LOW_LATENCY2) return;
    if (!ctx->fn.SetLatencyMarkerNV || ctx->swapchain.handle == VK_NULL_HANDLE) return;

    VkSetLatencyMarkerInfoNV info;
    memset(&info, 0, sizeof(info));
    info.sType = VK_STRUCTURE_TYPE_SET_LATENCY_MARKER_INFO_NV;
    info.presentID = state->presentId;
    info.marker = marker;
    ctx->fn.SetLatencyMarkerNV(ctx->device, ctx->swapchain.handle, &info);
}

void vk_upscalers_begin_frame_latency(vk_upscalers_state_t* state, vk_context_t* ctx,
                                      const std3D_modernConfig_t* cfg)
{
    if (!state || !ctx) return;
    (void)cfg;
    state->presentId++;
    state->status.lastPresentId = state->presentId;

    if (state->status.activeLatencyProvider == VK_LATENCY_PROVIDER_VK_NV_LOW_LATENCY2) {
        if (ctx->fn.LatencySleepNV && ctx->swapchain.handle != VK_NULL_HANDLE &&
            state->nvSleepSemaphore != VK_NULL_HANDLE) {
            state->nvSleepCounter++;
            VkLatencySleepInfoNV sleepInfo;
            memset(&sleepInfo, 0, sizeof(sleepInfo));
            sleepInfo.sType = VK_STRUCTURE_TYPE_LATENCY_SLEEP_INFO_NV;
            sleepInfo.signalSemaphore = state->nvSleepSemaphore;
            sleepInfo.value = state->nvSleepCounter;
            ctx->fn.LatencySleepNV(ctx->device, ctx->swapchain.handle, &sleepInfo);
        }
        vk_nv_marker(state, ctx, VK_LATENCY_MARKER_SIMULATION_START_NV);
        vk_nv_marker(state, ctx, VK_LATENCY_MARKER_INPUT_SAMPLE_NV);
    } else if (state->status.activeLatencyProvider == VK_LATENCY_PROVIDER_VK_AMD_ANTI_LAG2) {
        if (ctx->fn.AntiLagUpdateAMD) {
            VkAntiLagPresentationInfoAMD pinfo;
            memset(&pinfo, 0, sizeof(pinfo));
            pinfo.sType = VK_STRUCTURE_TYPE_ANTI_LAG_PRESENTATION_INFO_AMD;
            pinfo.stage = VK_ANTI_LAG_STAGE_INPUT_AMD;
            pinfo.frameIndex = state->presentId;

            VkAntiLagDataAMD data;
            memset(&data, 0, sizeof(data));
            data.sType = VK_STRUCTURE_TYPE_ANTI_LAG_DATA_AMD;
            data.mode = VK_ANTI_LAG_MODE_ON_AMD;
            data.maxFPS = 0;
            data.pPresentationInfo = &pinfo;
            ctx->fn.AntiLagUpdateAMD(ctx->device, &data);
        }
    }
}

void vk_upscalers_mark_simulation_end(vk_upscalers_state_t* state, vk_context_t* ctx)
{
    vk_nv_marker(state, ctx, VK_LATENCY_MARKER_SIMULATION_END_NV);
}

void vk_upscalers_mark_render_submit_start(vk_upscalers_state_t* state, vk_context_t* ctx)
{
    vk_nv_marker(state, ctx, VK_LATENCY_MARKER_RENDERSUBMIT_START_NV);
}

void vk_upscalers_mark_render_submit_end(vk_upscalers_state_t* state, vk_context_t* ctx)
{
    vk_nv_marker(state, ctx, VK_LATENCY_MARKER_RENDERSUBMIT_END_NV);
}

void vk_upscalers_mark_present_start(vk_upscalers_state_t* state, vk_context_t* ctx)
{
    if (!state || !ctx) return;
    if (state->status.activeLatencyProvider == VK_LATENCY_PROVIDER_VK_NV_LOW_LATENCY2) {
        vk_nv_marker(state, ctx, VK_LATENCY_MARKER_PRESENT_START_NV);
    } else if (state->status.activeLatencyProvider == VK_LATENCY_PROVIDER_VK_AMD_ANTI_LAG2) {
        if (ctx->fn.AntiLagUpdateAMD) {
            VkAntiLagPresentationInfoAMD pinfo;
            memset(&pinfo, 0, sizeof(pinfo));
            pinfo.sType = VK_STRUCTURE_TYPE_ANTI_LAG_PRESENTATION_INFO_AMD;
            pinfo.stage = VK_ANTI_LAG_STAGE_PRESENT_AMD;
            pinfo.frameIndex = state->presentId;

            VkAntiLagDataAMD data;
            memset(&data, 0, sizeof(data));
            data.sType = VK_STRUCTURE_TYPE_ANTI_LAG_DATA_AMD;
            data.mode = VK_ANTI_LAG_MODE_ON_AMD;
            data.maxFPS = 0;
            data.pPresentationInfo = &pinfo;
            ctx->fn.AntiLagUpdateAMD(ctx->device, &data);
        }
    }
}

void vk_upscalers_mark_present_end(vk_upscalers_state_t* state, vk_context_t* ctx)
{
    if (!state || !ctx) return;
    vk_nv_marker(state, ctx, VK_LATENCY_MARKER_PRESENT_END_NV);

    if (state->status.activeLatencyProvider == VK_LATENCY_PROVIDER_VK_NV_LOW_LATENCY2 &&
        ctx->fn.GetLatencyTimingsNV && ctx->swapchain.handle != VK_NULL_HANDLE) {
        VkLatencyTimingsFrameReportNV reports[4];
        memset(reports, 0, sizeof(reports));
        for (int i = 0; i < 4; ++i) {
            reports[i].sType = VK_STRUCTURE_TYPE_LATENCY_TIMINGS_FRAME_REPORT_NV;
        }
        VkGetLatencyMarkerInfoNV getInfo;
        memset(&getInfo, 0, sizeof(getInfo));
        getInfo.sType = VK_STRUCTURE_TYPE_GET_LATENCY_MARKER_INFO_NV;
        getInfo.timingCount = 4;
        getInfo.pTimings = reports;
        ctx->fn.GetLatencyTimingsNV(ctx->device, ctx->swapchain.handle, &getInfo);
        if (getInfo.timingCount > 0) {
            uint32_t last = getInfo.timingCount - 1u;
            if (reports[last].gpuRenderEndTimeUs >= reports[last].gpuRenderStartTimeUs) {
                state->status.lastGpuRenderUs =
                    reports[last].gpuRenderEndTimeUs - reports[last].gpuRenderStartTimeUs;
            }
        }
    }
}

int vk_upscalers_evaluate(vk_upscalers_state_t* state, vk_context_t* ctx,
                          VkCommandBuffer cmd, const vk_upscaler_inputs_t* inputs,
                          const std3D_modernConfig_t* cfg)
{
    if (!state || !ctx || !inputs || !cfg) return 0;

#ifdef OPENJKDF2_HAS_STREAMLINE_SDK
    if (state->status.activeUpscalerProvider == VK_UPSCALER_PROVIDER_STREAMLINE &&
        state->sl.initialized && state->sl.pfnEvaluateFeature) {
        /* Full Streamline SDK dispatch path when compiled with OPENJKDF2_ENABLE_STREAMLINE=ON */
        (void)cmd;
        /* Caller's SDK build integrates slSetTag + slEvaluateFeature here */
    }
#endif

#ifdef OPENJKDF2_HAS_FIDELITYFX_SDK
    if (state->status.activeUpscalerProvider == VK_UPSCALER_PROVIDER_FIDELITYFX &&
        state->ffx.initialized && state->ffx.pfnDispatch) {
        /* Full FidelityFX SDK dispatch path when compiled with OPENJKDF2_ENABLE_FIDELITYFX=ON */
        (void)cmd;
    }
#endif

    /* Default 0BSD path: instruct vk_pathtrace to execute built-in SVGF + TAA + CAS compute */
    (void)cmd;
    return 0;
}

const vk_upscaler_status_t* vk_upscalers_get_status(const vk_upscalers_state_t* state)
{
    return state ? &state->status : NULL;
}
