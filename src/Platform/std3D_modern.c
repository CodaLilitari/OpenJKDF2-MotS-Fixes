/*
 * OpenJKDF2 Modern Graphics Configuration Implementation (Phases 1, 2, 3)
 *
 * SPDX-License-Identifier: 0BSD
 */

#include "Platform/std3D_modern.h"

#include <ctype.h>
#include <limits.h>
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static std3D_modernConfig_t g_std3D_modernConfig;
static int g_std3D_modernInitialized = 0;

/* Captured CLI + env overrides so jkPlayer_ReadConf never overwrites explicit launch flags */
#define STD3D_MODERN_MAX_CLI_CAPTURE 64
static char* g_std3D_cliArgs[STD3D_MODERN_MAX_CLI_CAPTURE];
static int   g_std3D_cliArgCount = 0;
static int   g_std3D_hasProcessOverrides = 0;
static int   g_std3D_overridesDirty = 1;

static int std3D_stricmp_local(const char* a, const char* b)
{
    if (!a || !b) return (a == b) ? 0 : (a ? 1 : -1);
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        ++a;
        ++b;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static int std3D_strnicmp_local(const char* a, const char* b, size_t n)
{
    if (!a || !b) return (a == b) ? 0 : (a ? 1 : -1);
    for (size_t i = 0; i < n; ++i) {
        int ca = tolower((unsigned char)a[i]);
        int cb = tolower((unsigned char)b[i]);
        if (ca != cb) return ca - cb;
        if (ca == 0) return 0;
    }
    return 0;
}

static int std3D_clampi(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static float std3D_clampf(float v, float lo, float hi)
{
    if (isnan(v)) return lo;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int std3D_snapAnisotropy(int v)
{
    if (v <= 0) return 0;
    if (v <= 2) return 2;
    if (v <= 4) return 4;
    if (v <= 8) return 8;
    return 16;
}

static int std3D_parseBool(const char* s, int* outVal)
{
    if (!s || !outVal) return 0;
    if (std3D_stricmp_local(s, "1") == 0 || std3D_stricmp_local(s, "true") == 0 ||
        std3D_stricmp_local(s, "on") == 0 || std3D_stricmp_local(s, "yes") == 0) {
        *outVal = 1;
        return 1;
    }
    if (std3D_stricmp_local(s, "0") == 0 || std3D_stricmp_local(s, "false") == 0 ||
        std3D_stricmp_local(s, "off") == 0 || std3D_stricmp_local(s, "no") == 0) {
        *outVal = 0;
        return 1;
    }
    return 0;
}

static int std3D_parseIntStrict(const char* s, int* outVal)
{
    if (!s || !*s || !outVal) return 0;
    char* end = NULL;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (end == s || *end != '\0' || errno == ERANGE || v < INT_MIN || v > INT_MAX) return 0;
    *outVal = (int)v;
    return 1;
}

static int std3D_parseFloatStrict(const char* s, float* outVal)
{
    if (!s || !*s || !outVal) return 0;
    char* end = NULL;
    float v = strtof(s, &end);
    if (end == s || *end != '\0' || !isfinite(v)) return 0;
    *outVal = v;
    return 1;
}

void std3D_modernInitDefaults(std3D_modernConfig_t* cfg)
{
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));

    /* Classic-compatible OFF defaults across all three phases */
    cfg->preset              = STD3D_PRESET_CLASSIC;

    /* Phase 1 */
    cfg->anisotropy          = 0;
    cfg->modernFiltering8bit = 0;
    cfg->hdrPipeline         = 0;
    cfg->tonemapMode         = STD3D_TONEMAP_OFF;
    cfg->ditherOutput        = 0;
    cfg->bloomQuality        = STD3D_BLOOM_LEGACY;
    cfg->aoMode              = STD3D_AO_OFF;
    cfg->aaMode              = STD3D_AA_OFF;
    cfg->casSharpness        = 0.0f;

    /* Phase 2 */
    cfg->gpuLighting         = 0;
    cfg->shadows             = STD3D_SHADOWS_OFF;
    cfg->pbrMaterials        = 0;
    cfg->ssrMode             = 0;
    cfg->ssgiMode            = 0;
    cfg->motionVectors       = 0;

    /* Phase 3 */
    cfg->rendererBackend     = STD3D_BACKEND_OPENGL;
    cfg->rtMode              = STD3D_RT_OFF;
    cfg->rtBounces           = 2;
    cfg->rtSpp               = 1;
    cfg->rtOpacityMicromaps  = 0;
    cfg->rtSER               = 0;
    cfg->hdrDisplay          = STD3D_HDR_SDR;
    cfg->hdrPaperWhiteNits   = 200.0f;
    cfg->hdrPeakNits         = 1000.0f;
    cfg->upscaler            = STD3D_UPSCALER_OFF;
    cfg->rayReconstruction   = 0;
    cfg->frameGen            = STD3D_FRAMEGEN_OFF;
    cfg->lowLatency          = STD3D_LATENCY_OFF;
}

void std3D_modernApplyPreset(std3D_modernConfig_t* cfg, std3D_modernPreset_t preset)
{
    if (!cfg) return;
    std3D_modernInitDefaults(cfg);

    switch (preset) {
    case STD3D_PRESET_CLASSIC:
        cfg->preset = STD3D_PRESET_CLASSIC;
        break;

    case STD3D_PRESET_MODERN:
        cfg->preset              = STD3D_PRESET_MODERN;
        /* Phase 1 */
        cfg->anisotropy          = 8;
        cfg->modernFiltering8bit = 1;
        cfg->hdrPipeline         = 1;
        cfg->tonemapMode         = STD3D_TONEMAP_AGX;
        cfg->ditherOutput        = 1;
        cfg->bloomQuality        = STD3D_BLOOM_DUAL_KAWASE;
        cfg->aoMode              = STD3D_AO_GTAO;
        cfg->aaMode              = STD3D_AA_SMAA;
        cfg->casSharpness        = 0.25f;
        /* Phase 2 */
        cfg->gpuLighting         = 1;
        cfg->shadows             = STD3D_SHADOWS_PCF;
        cfg->pbrMaterials        = 1;
        cfg->ssrMode             = 0;
        cfg->ssgiMode            = 0;
        cfg->motionVectors       = 0;
        /* Phase 3 */
        cfg->rendererBackend     = STD3D_BACKEND_OPENGL;
        cfg->rtMode              = STD3D_RT_OFF;
        break;

    case STD3D_PRESET_ULTRA:
        cfg->preset              = STD3D_PRESET_ULTRA;
        /* Phase 1 */
        cfg->anisotropy          = 16;
        cfg->modernFiltering8bit = 1;
        cfg->hdrPipeline         = 1;
        cfg->tonemapMode         = STD3D_TONEMAP_AGX;
        cfg->ditherOutput        = 1;
        cfg->bloomQuality        = STD3D_BLOOM_DUAL_KAWASE;
        cfg->aoMode              = STD3D_AO_GTAO;
        cfg->aaMode              = STD3D_AA_TAA;
        cfg->casSharpness        = 0.35f;
        /* Phase 2 */
        cfg->gpuLighting         = 1;
        cfg->shadows             = STD3D_SHADOWS_PCSS;
        cfg->pbrMaterials        = 1;
        cfg->ssrMode             = 1;
        cfg->ssgiMode            = 1;
        cfg->motionVectors       = 1;
        /* Phase 3 */
        cfg->rendererBackend     = STD3D_BACKEND_OPENGL;
        cfg->rtMode              = STD3D_RT_OFF;
        break;

    case STD3D_PRESET_PATHTRACE:
        cfg->preset              = STD3D_PRESET_PATHTRACE;
        /* Phase 1 */
        cfg->anisotropy          = 16;
        cfg->modernFiltering8bit = 1;
        cfg->hdrPipeline         = 1;
        cfg->tonemapMode         = STD3D_TONEMAP_AGX;
        cfg->ditherOutput        = 1;
        cfg->bloomQuality        = STD3D_BLOOM_DUAL_KAWASE;
        cfg->aoMode              = STD3D_AO_GTAO;
        cfg->aaMode              = STD3D_AA_TAA;
        cfg->casSharpness        = 0.25f;
        /* Phase 2 */
        cfg->gpuLighting         = 1;
        cfg->shadows             = STD3D_SHADOWS_PCSS;
        cfg->pbrMaterials        = 1;
        cfg->ssrMode             = 1;
        cfg->ssgiMode            = 1;
        cfg->motionVectors       = 1;
        /* Phase 3 */
        cfg->rendererBackend     = STD3D_BACKEND_VULKAN;
        cfg->rtMode              = STD3D_RT_PATHTRACED_GI;
        cfg->rtBounces           = 3;
        cfg->rtSpp               = 2;
        cfg->rtOpacityMicromaps  = 1;
        cfg->rtSER               = 0;
        cfg->hdrDisplay          = STD3D_HDR_SDR;
        cfg->hdrPaperWhiteNits   = 200.0f;
        cfg->hdrPeakNits         = 1000.0f;
        cfg->upscaler            = STD3D_UPSCALER_OFF;
        cfg->rayReconstruction   = 0;
        cfg->frameGen            = STD3D_FRAMEGEN_OFF;
        cfg->lowLatency          = STD3D_LATENCY_OFF;
        break;

    default:
        cfg->preset = STD3D_PRESET_CLASSIC;
        break;
    }

    std3D_modernSanitize(cfg);
}

void std3D_modernSanitize(std3D_modernConfig_t* cfg)
{
    if (!cfg) return;

    cfg->preset              = std3D_clampi(cfg->preset, STD3D_PRESET_CLASSIC, STD3D_PRESET_PATHTRACE);

    /* Phase 1 */
    cfg->anisotropy          = std3D_snapAnisotropy(cfg->anisotropy);
    cfg->modernFiltering8bit = cfg->modernFiltering8bit ? 1 : 0;
    cfg->hdrPipeline         = cfg->hdrPipeline ? 1 : 0;
    cfg->tonemapMode         = std3D_clampi(cfg->tonemapMode, STD3D_TONEMAP_OFF, STD3D_TONEMAP_NEUTRAL);
    cfg->ditherOutput        = cfg->ditherOutput ? 1 : 0;
    cfg->bloomQuality        = std3D_clampi(cfg->bloomQuality, STD3D_BLOOM_LEGACY, STD3D_BLOOM_DUAL_KAWASE);
    cfg->aoMode              = std3D_clampi(cfg->aoMode, STD3D_AO_OFF, STD3D_AO_GTAO);
    cfg->aaMode              = std3D_clampi(cfg->aaMode, STD3D_AA_OFF, STD3D_AA_TAA);
    cfg->casSharpness        = std3D_clampf(cfg->casSharpness, 0.0f, 1.0f);

    /* Phase 2 */
    cfg->lightBalance        = std3D_clampi(cfg->lightBalance, 0, 2);
    cfg->gpuLighting         = cfg->gpuLighting ? 1 : 0;
    cfg->shadows             = std3D_clampi(cfg->shadows, STD3D_SHADOWS_OFF, STD3D_SHADOWS_PCSS);
    cfg->pbrMaterials        = cfg->pbrMaterials ? 1 : 0;
    cfg->ssrMode             = cfg->ssrMode ? 1 : 0;
    cfg->ssgiMode            = cfg->ssgiMode ? 1 : 0;
    cfg->motionVectors       = cfg->motionVectors ? 1 : 0;

    /* Phase 3 */
    cfg->rendererBackend     = std3D_clampi(cfg->rendererBackend, STD3D_BACKEND_OPENGL, STD3D_BACKEND_VULKAN);
    cfg->rtMode              = std3D_clampi(cfg->rtMode, STD3D_RT_OFF, STD3D_RT_PATHTRACED_GI);
    cfg->rtBounces           = std3D_clampi(cfg->rtBounces, 1, 4);
    cfg->rtSpp               = std3D_clampi(cfg->rtSpp, 1, 8);
    cfg->rtOpacityMicromaps  = cfg->rtOpacityMicromaps ? 1 : 0;
    cfg->rtSER               = cfg->rtSER ? 1 : 0;
    cfg->hdrDisplay          = std3D_clampi(cfg->hdrDisplay, STD3D_HDR_SDR, STD3D_HDR_SCRGB);
    cfg->hdrPaperWhiteNits   = std3D_clampf(cfg->hdrPaperWhiteNits, 80.0f, 400.0f);
    cfg->hdrPeakNits         = std3D_clampf(cfg->hdrPeakNits, 400.0f, 2000.0f);
    if (cfg->hdrPeakNits < cfg->hdrPaperWhiteNits) {
        cfg->hdrPeakNits = cfg->hdrPaperWhiteNits;
    }
    cfg->upscaler            = std3D_clampi(cfg->upscaler, STD3D_UPSCALER_OFF, STD3D_UPSCALER_FSR3_PERF);
    cfg->rayReconstruction   = cfg->rayReconstruction ? 1 : 0;
    cfg->frameGen            = std3D_clampi(cfg->frameGen, STD3D_FRAMEGEN_OFF, STD3D_FRAMEGEN_FSR3_FG);
    cfg->lowLatency          = std3D_clampi(cfg->lowLatency, STD3D_LATENCY_OFF, STD3D_LATENCY_ANTILAG2);
}

std3D_modernConfig_t* std3D_modernGetConfig(void)
{
    if (!g_std3D_modernInitialized) {
        std3D_modernInitDefaults(&g_std3D_modernConfig);
        g_std3D_modernInitialized = 1;
    }
    return &g_std3D_modernConfig;
}

const std3D_modernConfig_t* std3D_modernGetActiveConfig(void)
{
    const std3D_modernConfig_t* profile = std3D_modernGetConfig();
    if (!g_std3D_hasProcessOverrides) return profile;

    // Console cvars can edit the linked fields without calling SetConfig.
    // Rebuild only when those fields or the launch options change.
    static std3D_modernConfig_t previous, active;
    if (g_std3D_overridesDirty || memcmp(&previous, profile, sizeof(previous)) != 0) {
        previous = *profile;
        active = *profile;
        std3D_modernReapplyProcessOverrides(&active);
        g_std3D_overridesDirty = 0;
    }
    return &active;
}

void std3D_modernSetConfig(const std3D_modernConfig_t* cfg)
{
    std3D_modernConfig_t* dst = std3D_modernGetConfig();
    if (!cfg) {
        std3D_modernInitDefaults(dst);
        return;
    }
    *dst = *cfg;
    std3D_modernSanitize(dst);
}

int std3D_modernIsClassicDefault(const std3D_modernConfig_t* cfg)
{
    if (!cfg) cfg = std3D_modernGetActiveConfig();
    return cfg->anisotropy == 0 &&
           cfg->modernFiltering8bit == 0 &&
           cfg->hdrPipeline == 0 &&
           cfg->tonemapMode == STD3D_TONEMAP_OFF &&
           cfg->ditherOutput == 0 &&
           cfg->bloomQuality == STD3D_BLOOM_LEGACY &&
           cfg->aoMode == STD3D_AO_OFF &&
           cfg->aaMode == STD3D_AA_OFF &&
           cfg->casSharpness <= 0.0f &&
           cfg->gpuLighting == 0 &&
           cfg->shadows == STD3D_SHADOWS_OFF &&
           cfg->pbrMaterials == 0 &&
           cfg->ssrMode == 0 &&
           cfg->ssgiMode == 0 &&
           cfg->motionVectors == 0 &&
           cfg->rendererBackend == STD3D_BACKEND_OPENGL &&
           cfg->rtMode == STD3D_RT_OFF &&
           cfg->hdrDisplay == STD3D_HDR_SDR &&
           cfg->upscaler == STD3D_UPSCALER_OFF &&
           cfg->rayReconstruction == 0 &&
           cfg->frameGen == STD3D_FRAMEGEN_OFF &&
           cfg->lowLatency == STD3D_LATENCY_OFF;
}

int std3D_modernNeedsSceneCapture(const std3D_modernConfig_t* cfg)
{
    if (!cfg) cfg = std3D_modernGetActiveConfig();
    return cfg->gpuLighting != 0 ||
           cfg->shadows != STD3D_SHADOWS_OFF ||
           cfg->pbrMaterials != 0 ||
           cfg->ssrMode != 0 ||
           cfg->ssgiMode != 0 ||
           cfg->motionVectors != 0 ||
           cfg->aaMode == STD3D_AA_TAA ||
           cfg->rendererBackend == STD3D_BACKEND_VULKAN ||
           cfg->rtMode != STD3D_RT_OFF;
}

int std3D_modernNeedsMotionVectors(const std3D_modernConfig_t* cfg)
{
    if (!cfg) cfg = std3D_modernGetActiveConfig();
    return cfg->motionVectors != 0 ||
           cfg->aaMode == STD3D_AA_TAA ||
           cfg->upscaler != STD3D_UPSCALER_OFF ||
           cfg->rayReconstruction != 0 ||
           cfg->frameGen != STD3D_FRAMEGEN_OFF ||
           cfg->rtMode != STD3D_RT_OFF;
}

int std3D_modernGetMsaaSamples(const std3D_modernConfig_t* cfg)
{
    if (!cfg) cfg = std3D_modernGetActiveConfig();
    if (cfg->aaMode == STD3D_AA_MSAA_4X) return 4;
    if (cfg->aaMode == STD3D_AA_MSAA_8X) return 8;
    return 0;
}

void std3D_modernGetUpscalerScale(int upscaler, float* outScaleX, float* outScaleY)
{
    float s = 1.0f;
    switch (upscaler) {
    case STD3D_UPSCALER_DLSS_QUALITY:
    case STD3D_UPSCALER_FSR3_QUALITY:
        s = 1.0f / 1.5f;
        break;
    case STD3D_UPSCALER_DLSS_BALANCED:
    case STD3D_UPSCALER_FSR3_BALANCED:
        s = 1.0f / 1.7f;
        break;
    case STD3D_UPSCALER_DLSS_PERF:
    case STD3D_UPSCALER_FSR3_PERF:
        s = 0.5f;
        break;
    case STD3D_UPSCALER_OFF:
    case STD3D_UPSCALER_DLAA:
    case STD3D_UPSCALER_FSR3_NATIVE_AA:
    default:
        s = 1.0f;
        break;
    }
    if (outScaleX) *outScaleX = s;
    if (outScaleY) *outScaleY = s;
}

static float std3D_halton(uint32_t index, uint32_t base)
{
    float f = 1.0f;
    float r = 0.0f;
    uint32_t i = index;
    while (i > 0u) {
        f /= (float)base;
        r += f * (float)(i % base);
        i /= base;
    }
    return r;
}

void std3D_modernGetHaltonPixelOffset(uint32_t frameIndex, float* outPixelX, float* outPixelY)
{
    /* 16-sample Halton(2,3) cycle centered in [-0.5, +0.5] pixels */
    uint32_t idx = (frameIndex % 16u) + 1u;
    float jx = std3D_halton(idx, 2u) - 0.5f;
    float jy = std3D_halton(idx, 3u) - 0.5f;
    if (outPixelX) *outPixelX = jx;
    if (outPixelY) *outPixelY = jy;
}

void std3D_modernGetHaltonJitter(uint32_t frameIndex, int width, int height,
                                 float* outNdcJitterX, float* outNdcJitterY)
{
    float px = 0.0f, py = 0.0f;
    std3D_modernGetHaltonPixelOffset(frameIndex, &px, &py);
    float invW = (width > 0) ? (2.0f / (float)width) : 0.0f;
    float invH = (height > 0) ? (2.0f / (float)height) : 0.0f;
    if (outNdcJitterX) *outNdcJitterX = px * invW;
    if (outNdcJitterY) *outNdcJitterY = py * invH;
}

/* ---- String conversion tables ---- */

int std3D_modernPresetFromString(const char* s)
{
    if (!s) return -1;
    if (std3D_stricmp_local(s, "classic") == 0 || std3D_stricmp_local(s, "0") == 0) return STD3D_PRESET_CLASSIC;
    if (std3D_stricmp_local(s, "modern") == 0 || std3D_stricmp_local(s, "1") == 0) return STD3D_PRESET_MODERN;
    if (std3D_stricmp_local(s, "ultra") == 0 || std3D_stricmp_local(s, "2") == 0) return STD3D_PRESET_ULTRA;
    if (std3D_stricmp_local(s, "pathtrace") == 0 || std3D_stricmp_local(s, "pt") == 0 ||
        std3D_stricmp_local(s, "path_trace") == 0 || std3D_stricmp_local(s, "3") == 0) return STD3D_PRESET_PATHTRACE;
    return -1;
}

const char* std3D_modernPresetToString(int preset)
{
    switch (preset) {
    case STD3D_PRESET_CLASSIC:   return "classic";
    case STD3D_PRESET_MODERN:    return "modern";
    case STD3D_PRESET_ULTRA:     return "ultra";
    case STD3D_PRESET_PATHTRACE: return "pathtrace";
    default:                     return "classic";
    }
}

int std3D_modernBackendFromString(const char* s)
{
    if (!s) return -1;
    if (std3D_stricmp_local(s, "gl") == 0 || std3D_stricmp_local(s, "opengl") == 0 ||
        std3D_stricmp_local(s, "0") == 0) return STD3D_BACKEND_OPENGL;
    if (std3D_stricmp_local(s, "vk") == 0 || std3D_stricmp_local(s, "vulkan") == 0 ||
        std3D_stricmp_local(s, "1") == 0) return STD3D_BACKEND_VULKAN;
    return -1;
}

const char* std3D_modernBackendToString(int backend)
{
    return (backend == STD3D_BACKEND_VULKAN) ? "vulkan" : "gl";
}

int std3D_modernRtModeFromString(const char* s)
{
    if (!s) return -1;
    if (std3D_stricmp_local(s, "off") == 0 || std3D_stricmp_local(s, "none") == 0 ||
        std3D_stricmp_local(s, "0") == 0) return STD3D_RT_OFF;
    if (std3D_stricmp_local(s, "hybrid") == 0 || std3D_stricmp_local(s, "1") == 0) return STD3D_RT_HYBRID;
    if (std3D_stricmp_local(s, "pathtrace") == 0 || std3D_stricmp_local(s, "pathtraced") == 0 ||
        std3D_stricmp_local(s, "pathtraced_gi") == 0 || std3D_stricmp_local(s, "pt") == 0 ||
        std3D_stricmp_local(s, "gi") == 0 || std3D_stricmp_local(s, "2") == 0) return STD3D_RT_PATHTRACED_GI;
    return -1;
}

const char* std3D_modernRtModeToString(int rtMode)
{
    switch (rtMode) {
    case STD3D_RT_HYBRID:        return "hybrid";
    case STD3D_RT_PATHTRACED_GI: return "pathtrace";
    case STD3D_RT_OFF:
    default:                     return "off";
    }
}

int std3D_modernUpscalerFromString(const char* s)
{
    if (!s) return -1;
    if (std3D_stricmp_local(s, "off") == 0 || std3D_stricmp_local(s, "none") == 0 || std3D_stricmp_local(s, "0") == 0)
        return STD3D_UPSCALER_OFF;
    if (std3D_stricmp_local(s, "dlaa") == 0 || std3D_stricmp_local(s, "1") == 0)
        return STD3D_UPSCALER_DLAA;
    if (std3D_stricmp_local(s, "dlss_quality") == 0 || std3D_stricmp_local(s, "dlss-quality") == 0 ||
        std3D_stricmp_local(s, "dlssq") == 0 || std3D_stricmp_local(s, "2") == 0)
        return STD3D_UPSCALER_DLSS_QUALITY;
    if (std3D_stricmp_local(s, "dlss_balanced") == 0 || std3D_stricmp_local(s, "dlss-balanced") == 0 ||
        std3D_stricmp_local(s, "dlssb") == 0 || std3D_stricmp_local(s, "3") == 0)
        return STD3D_UPSCALER_DLSS_BALANCED;
    if (std3D_stricmp_local(s, "dlss_perf") == 0 || std3D_stricmp_local(s, "dlss-perf") == 0 ||
        std3D_stricmp_local(s, "dlss_performance") == 0 || std3D_stricmp_local(s, "dlssp") == 0 ||
        std3D_stricmp_local(s, "4") == 0)
        return STD3D_UPSCALER_DLSS_PERF;
    if (std3D_stricmp_local(s, "fsr3_native") == 0 || std3D_stricmp_local(s, "fsr3_native_aa") == 0 ||
        std3D_stricmp_local(s, "fsr3-native") == 0 || std3D_stricmp_local(s, "fsr_native") == 0 ||
        std3D_stricmp_local(s, "5") == 0)
        return STD3D_UPSCALER_FSR3_NATIVE_AA;
    if (std3D_stricmp_local(s, "fsr3_quality") == 0 || std3D_stricmp_local(s, "fsr3-quality") == 0 ||
        std3D_stricmp_local(s, "fsrq") == 0 || std3D_stricmp_local(s, "6") == 0)
        return STD3D_UPSCALER_FSR3_QUALITY;
    if (std3D_stricmp_local(s, "fsr3_balanced") == 0 || std3D_stricmp_local(s, "fsr3-balanced") == 0 ||
        std3D_stricmp_local(s, "fsrb") == 0 || std3D_stricmp_local(s, "7") == 0)
        return STD3D_UPSCALER_FSR3_BALANCED;
    if (std3D_stricmp_local(s, "fsr3_perf") == 0 || std3D_stricmp_local(s, "fsr3-perf") == 0 ||
        std3D_stricmp_local(s, "fsr3_performance") == 0 || std3D_stricmp_local(s, "fsrp") == 0 ||
        std3D_stricmp_local(s, "8") == 0)
        return STD3D_UPSCALER_FSR3_PERF;
    return -1;
}

const char* std3D_modernUpscalerToString(int upscaler)
{
    switch (upscaler) {
    case STD3D_UPSCALER_DLAA:           return "dlaa";
    case STD3D_UPSCALER_DLSS_QUALITY:   return "dlss_quality";
    case STD3D_UPSCALER_DLSS_BALANCED:  return "dlss_balanced";
    case STD3D_UPSCALER_DLSS_PERF:      return "dlss_perf";
    case STD3D_UPSCALER_FSR3_NATIVE_AA: return "fsr3_native";
    case STD3D_UPSCALER_FSR3_QUALITY:   return "fsr3_quality";
    case STD3D_UPSCALER_FSR3_BALANCED:  return "fsr3_balanced";
    case STD3D_UPSCALER_FSR3_PERF:      return "fsr3_perf";
    case STD3D_UPSCALER_OFF:
    default:                            return "off";
    }
}

int std3D_modernHdrDisplayFromString(const char* s)
{
    if (!s) return -1;
    if (std3D_stricmp_local(s, "sdr") == 0 || std3D_stricmp_local(s, "off") == 0 || std3D_stricmp_local(s, "0") == 0)
        return STD3D_HDR_SDR;
    if (std3D_stricmp_local(s, "hdr10") == 0 || std3D_stricmp_local(s, "hdr10_st2084") == 0 ||
        std3D_stricmp_local(s, "st2084") == 0 || std3D_stricmp_local(s, "pq") == 0 || std3D_stricmp_local(s, "1") == 0)
        return STD3D_HDR_HDR10_ST2084;
    if (std3D_stricmp_local(s, "scrgb") == 0 || std3D_stricmp_local(s, "linear") == 0 || std3D_stricmp_local(s, "2") == 0)
        return STD3D_HDR_SCRGB;
    return -1;
}

const char* std3D_modernHdrDisplayToString(int hdrDisplay)
{
    switch (hdrDisplay) {
    case STD3D_HDR_HDR10_ST2084: return "hdr10";
    case STD3D_HDR_SCRGB:        return "scrgb";
    case STD3D_HDR_SDR:
    default:                     return "sdr";
    }
}

int std3D_modernTonemapFromString(const char* s)
{
    if (!s) return -1;
    if (std3D_stricmp_local(s, "off") == 0 || std3D_stricmp_local(s, "none") == 0 || std3D_stricmp_local(s, "0") == 0)
        return STD3D_TONEMAP_OFF;
    if (std3D_stricmp_local(s, "agx") == 0 || std3D_stricmp_local(s, "1") == 0) return STD3D_TONEMAP_AGX;
    if (std3D_stricmp_local(s, "aces") == 0 || std3D_stricmp_local(s, "2") == 0) return STD3D_TONEMAP_ACES;
    if (std3D_stricmp_local(s, "neutral") == 0 || std3D_stricmp_local(s, "pbr_neutral") == 0 ||
        std3D_stricmp_local(s, "3") == 0) return STD3D_TONEMAP_NEUTRAL;
    return -1;
}

const char* std3D_modernTonemapToString(int tonemapMode)
{
    switch (tonemapMode) {
    case STD3D_TONEMAP_AGX:     return "agx";
    case STD3D_TONEMAP_ACES:    return "aces";
    case STD3D_TONEMAP_NEUTRAL: return "neutral";
    case STD3D_TONEMAP_OFF:
    default:                    return "off";
    }
}

int std3D_modernAoModeFromString(const char* s)
{
    if (!s) return -1;
    if (std3D_stricmp_local(s, "off") == 0 || std3D_stricmp_local(s, "0") == 0) return STD3D_AO_OFF;
    if (std3D_stricmp_local(s, "ssao") == 0 || std3D_stricmp_local(s, "legacy") == 0 ||
        std3D_stricmp_local(s, "1") == 0) return STD3D_AO_LEGACY_SSAO;
    if (std3D_stricmp_local(s, "gtao") == 0 || std3D_stricmp_local(s, "2") == 0) return STD3D_AO_GTAO;
    return -1;
}

const char* std3D_modernAoModeToString(int aoMode)
{
    switch (aoMode) {
    case STD3D_AO_LEGACY_SSAO: return "ssao";
    case STD3D_AO_GTAO:        return "gtao";
    case STD3D_AO_OFF:
    default:                   return "off";
    }
}

int std3D_modernAaModeFromString(const char* s)
{
    if (!s) return -1;
    if (std3D_stricmp_local(s, "off") == 0 || std3D_stricmp_local(s, "none") == 0 || std3D_stricmp_local(s, "0") == 0)
        return STD3D_AA_OFF;
    if (std3D_stricmp_local(s, "msaa4") == 0 || std3D_stricmp_local(s, "msaa4x") == 0 || std3D_stricmp_local(s, "1") == 0)
        return STD3D_AA_MSAA_4X;
    if (std3D_stricmp_local(s, "msaa8") == 0 || std3D_stricmp_local(s, "msaa8x") == 0 || std3D_stricmp_local(s, "2") == 0)
        return STD3D_AA_MSAA_8X;
    if (std3D_stricmp_local(s, "smaa") == 0 || std3D_stricmp_local(s, "3") == 0)
        return STD3D_AA_SMAA;
    if (std3D_stricmp_local(s, "taa") == 0 || std3D_stricmp_local(s, "4") == 0)
        return STD3D_AA_TAA;
    return -1;
}

const char* std3D_modernAaModeToString(int aaMode)
{
    switch (aaMode) {
    case STD3D_AA_MSAA_4X: return "msaa4x";
    case STD3D_AA_MSAA_8X: return "msaa8x";
    case STD3D_AA_SMAA:    return "smaa";
    case STD3D_AA_TAA:     return "taa";
    case STD3D_AA_OFF:
    default:               return "off";
    }
}

int std3D_modernShadowsFromString(const char* s)
{
    if (!s) return -1;
    if (std3D_stricmp_local(s, "off") == 0 || std3D_stricmp_local(s, "0") == 0) return STD3D_SHADOWS_OFF;
    if (std3D_stricmp_local(s, "pcf") == 0 || std3D_stricmp_local(s, "1") == 0) return STD3D_SHADOWS_PCF;
    if (std3D_stricmp_local(s, "pcss") == 0 || std3D_stricmp_local(s, "2") == 0) return STD3D_SHADOWS_PCSS;
    return -1;
}

const char* std3D_modernShadowsToString(int shadows)
{
    switch (shadows) {
    case STD3D_SHADOWS_PCF:  return "pcf";
    case STD3D_SHADOWS_PCSS: return "pcss";
    case STD3D_SHADOWS_OFF:
    default:                 return "off";
    }
}

int std3D_modernFrameGenFromString(const char* s)
{
    if (!s) return -1;
    if (std3D_stricmp_local(s, "off") == 0 || std3D_stricmp_local(s, "0") == 0) return STD3D_FRAMEGEN_OFF;
    if (std3D_stricmp_local(s, "dlss_fg") == 0 || std3D_stricmp_local(s, "dlss-fg") == 0 ||
        std3D_stricmp_local(s, "1") == 0) return STD3D_FRAMEGEN_DLSS_FG;
    if (std3D_stricmp_local(s, "dlss_mfg_2x") == 0 || std3D_stricmp_local(s, "mfg2x") == 0 ||
        std3D_stricmp_local(s, "2") == 0) return STD3D_FRAMEGEN_DLSS_MFG_2X;
    if (std3D_stricmp_local(s, "dlss_mfg_3x") == 0 || std3D_stricmp_local(s, "mfg3x") == 0 ||
        std3D_stricmp_local(s, "3") == 0) return STD3D_FRAMEGEN_DLSS_MFG_3X;
    if (std3D_stricmp_local(s, "dlss_mfg_4x") == 0 || std3D_stricmp_local(s, "mfg4x") == 0 ||
        std3D_stricmp_local(s, "4") == 0) return STD3D_FRAMEGEN_DLSS_MFG_4X;
    if (std3D_stricmp_local(s, "fsr3_fg") == 0 || std3D_stricmp_local(s, "fsr3-fg") == 0 ||
        std3D_stricmp_local(s, "5") == 0) return STD3D_FRAMEGEN_FSR3_FG;
    return -1;
}

const char* std3D_modernFrameGenToString(int frameGen)
{
    switch (frameGen) {
    case STD3D_FRAMEGEN_DLSS_FG:     return "dlss_fg";
    case STD3D_FRAMEGEN_DLSS_MFG_2X: return "dlss_mfg_2x";
    case STD3D_FRAMEGEN_DLSS_MFG_3X: return "dlss_mfg_3x";
    case STD3D_FRAMEGEN_DLSS_MFG_4X: return "dlss_mfg_4x";
    case STD3D_FRAMEGEN_FSR3_FG:     return "fsr3_fg";
    case STD3D_FRAMEGEN_OFF:
    default:                         return "off";
    }
}

int std3D_modernLowLatencyFromString(const char* s)
{
    if (!s) return -1;
    if (std3D_stricmp_local(s, "off") == 0 || std3D_stricmp_local(s, "0") == 0) return STD3D_LATENCY_OFF;
    if (std3D_stricmp_local(s, "reflex") == 0 || std3D_stricmp_local(s, "1") == 0) return STD3D_LATENCY_REFLEX;
    if (std3D_stricmp_local(s, "reflex_boost") == 0 || std3D_stricmp_local(s, "reflex-boost") == 0 ||
        std3D_stricmp_local(s, "2") == 0) return STD3D_LATENCY_REFLEX_BOOST;
    if (std3D_stricmp_local(s, "antilag2") == 0 || std3D_stricmp_local(s, "anti_lag_2") == 0 ||
        std3D_stricmp_local(s, "antilag") == 0 || std3D_stricmp_local(s, "3") == 0) return STD3D_LATENCY_ANTILAG2;
    return -1;
}

const char* std3D_modernLowLatencyToString(int lowLatency)
{
    switch (lowLatency) {
    case STD3D_LATENCY_REFLEX:       return "reflex";
    case STD3D_LATENCY_REFLEX_BOOST: return "reflex_boost";
    case STD3D_LATENCY_ANTILAG2:     return "antilag2";
    case STD3D_LATENCY_OFF:
    default:                         return "off";
    }
}

/* ---- CLI & Env parsing ---- */

static int std3D_matchFlag(const char* arg, const char* flagName,
                           const char* nextArg, const char** outVal, int* outConsumedNext)
{
    size_t len = strlen(flagName);
    if (std3D_strnicmp_local(arg, flagName, len) != 0) {
        return 0;
    }
    if (arg[len] == '=') {
        *outVal = arg + len + 1;
        *outConsumedNext = 0;
        return 1;
    }
    if (arg[len] == '\0' && nextArg && nextArg[0] != '\0' &&
        !(nextArg[0] == '-' && !isdigit((unsigned char)nextArg[1]))) {
        *outVal = nextArg;
        *outConsumedNext = 1;
        return 1;
    }
    return 0;
}

int std3D_modernParseCliArg(std3D_modernConfig_t* cfg, const char* arg,
                            const char* nextArg, int* outConsumedNext)
{
    if (outConsumedNext) *outConsumedNext = 0;
    if (!cfg || !arg || arg[0] != '-') return 0;

    /* Accept both --flag and -flag styles */
    const char* norm = (arg[0] == '-' && arg[1] == '-') ? (arg + 2) : (arg + 1);
    const char* val = NULL;
    int consumed = 0;
    int iv = 0;
    float fv = 0.0f;

    if (std3D_matchFlag(norm, "gfx-preset", nextArg, &val, &consumed)) {
        int p = std3D_modernPresetFromString(val);
        if (p >= 0) std3D_modernApplyPreset(cfg, (std3D_modernPreset_t)p);
    } else if (std3D_matchFlag(norm, "renderer", nextArg, &val, &consumed)) {
        int b = std3D_modernBackendFromString(val);
        if (b >= 0) cfg->rendererBackend = b;
    } else if (std3D_matchFlag(norm, "rt-mode", nextArg, &val, &consumed)) {
        int m = std3D_modernRtModeFromString(val);
        if (m >= 0) cfg->rtMode = m;
    } else if (std3D_matchFlag(norm, "rt-bounces", nextArg, &val, &consumed)) {
        if (std3D_parseIntStrict(val, &iv)) cfg->rtBounces = iv;
    } else if (std3D_matchFlag(norm, "rt-spp", nextArg, &val, &consumed)) {
        if (std3D_parseIntStrict(val, &iv)) cfg->rtSpp = iv;
    } else if (std3D_matchFlag(norm, "rt-omm", nextArg, &val, &consumed)) {
        if (std3D_parseBool(val, &iv)) cfg->rtOpacityMicromaps = iv;
    } else if (std3D_matchFlag(norm, "rt-ser", nextArg, &val, &consumed)) {
        if (std3D_parseBool(val, &iv)) cfg->rtSER = iv;
    } else if (std3D_matchFlag(norm, "upscaler", nextArg, &val, &consumed)) {
        int u = std3D_modernUpscalerFromString(val);
        if (u >= 0) cfg->upscaler = u;
    } else if (std3D_matchFlag(norm, "ray-reconstruction", nextArg, &val, &consumed)) {
        if (std3D_parseBool(val, &iv)) cfg->rayReconstruction = iv;
    } else if (std3D_matchFlag(norm, "frame-gen", nextArg, &val, &consumed) ||
               std3D_matchFlag(norm, "framegen", nextArg, &val, &consumed)) {
        int fg = std3D_modernFrameGenFromString(val);
        if (fg >= 0) cfg->frameGen = fg;
    } else if (std3D_matchFlag(norm, "low-latency", nextArg, &val, &consumed)) {
        int ll = std3D_modernLowLatencyFromString(val);
        if (ll >= 0) cfg->lowLatency = ll;
    } else if (std3D_matchFlag(norm, "hdr-output", nextArg, &val, &consumed)) {
        int h = std3D_modernHdrDisplayFromString(val);
        if (h >= 0) cfg->hdrDisplay = h;
    } else if (std3D_matchFlag(norm, "hdr-paper-white", nextArg, &val, &consumed)) {
        if (std3D_parseFloatStrict(val, &fv)) cfg->hdrPaperWhiteNits = fv;
    } else if (std3D_matchFlag(norm, "hdr-peak-nits", nextArg, &val, &consumed)) {
        if (std3D_parseFloatStrict(val, &fv)) cfg->hdrPeakNits = fv;
    } else if (std3D_matchFlag(norm, "anisotropy", nextArg, &val, &consumed)) {
        if (std3D_parseIntStrict(val, &iv)) cfg->anisotropy = iv;
    } else if (std3D_matchFlag(norm, "filtering-8bit", nextArg, &val, &consumed)) {
        if (std3D_parseBool(val, &iv)) cfg->modernFiltering8bit = iv;
    } else if (std3D_matchFlag(norm, "hdr-pipeline", nextArg, &val, &consumed)) {
        if (std3D_parseBool(val, &iv)) cfg->hdrPipeline = iv;
    } else if (std3D_matchFlag(norm, "tonemap", nextArg, &val, &consumed)) {
        int tm = std3D_modernTonemapFromString(val);
        if (tm >= 0) cfg->tonemapMode = tm;
    } else if (std3D_matchFlag(norm, "dither", nextArg, &val, &consumed)) {
        if (std3D_parseBool(val, &iv)) cfg->ditherOutput = iv;
    } else if (std3D_matchFlag(norm, "bloom-quality", nextArg, &val, &consumed)) {
        if (std3D_stricmp_local(val, "dual_kawase") == 0 || std3D_stricmp_local(val, "kawase") == 0 ||
            std3D_stricmp_local(val, "1") == 0) cfg->bloomQuality = STD3D_BLOOM_DUAL_KAWASE;
        else if (std3D_stricmp_local(val, "legacy") == 0 || std3D_stricmp_local(val, "0") == 0)
            cfg->bloomQuality = STD3D_BLOOM_LEGACY;
    } else if (std3D_matchFlag(norm, "ao-mode", nextArg, &val, &consumed)) {
        int ao = std3D_modernAoModeFromString(val);
        if (ao >= 0) cfg->aoMode = ao;
    } else if (std3D_matchFlag(norm, "aa-mode", nextArg, &val, &consumed)) {
        int aa = std3D_modernAaModeFromString(val);
        if (aa >= 0) cfg->aaMode = aa;
    } else if (std3D_matchFlag(norm, "cas-sharpness", nextArg, &val, &consumed)) {
        if (std3D_parseFloatStrict(val, &fv)) cfg->casSharpness = fv;
    } else if (std3D_matchFlag(norm, "gpu-lighting", nextArg, &val, &consumed)) {
        if (std3D_parseBool(val, &iv)) cfg->gpuLighting = iv;
    } else if (std3D_matchFlag(norm, "shadows", nextArg, &val, &consumed)) {
        int sh = std3D_modernShadowsFromString(val);
        if (sh >= 0) cfg->shadows = sh;
    } else if (std3D_matchFlag(norm, "pbr-materials", nextArg, &val, &consumed)) {
        if (std3D_parseBool(val, &iv)) cfg->pbrMaterials = iv;
    } else if (std3D_matchFlag(norm, "ssr", nextArg, &val, &consumed)) {
        if (std3D_parseBool(val, &iv)) cfg->ssrMode = iv;
    } else if (std3D_matchFlag(norm, "ssgi", nextArg, &val, &consumed)) {
        if (std3D_parseBool(val, &iv)) cfg->ssgiMode = iv;
    } else if (std3D_matchFlag(norm, "motion-vectors", nextArg, &val, &consumed)) {
        if (std3D_parseBool(val, &iv)) cfg->motionVectors = iv;
    } else {
        return 0;
    }

    std3D_modernSanitize(cfg);
    if (outConsumedNext) *outConsumedNext = consumed;
    return 1;
}

void std3D_modernApplyCliArgs(std3D_modernConfig_t* cfg, int argc, char** argv)
{
    if (!cfg || argc <= 0 || !argv) return;

    /* Pass 1: apply --gfx-preset first so individual flags always override the preset */
    for (int i = 1; i < argc; ++i) {
        if (!argv[i]) continue;
        const char* norm = (argv[i][0] == '-' && argv[i][1] == '-') ? (argv[i] + 2) :
                           (argv[i][0] == '-') ? (argv[i] + 1) : NULL;
        if (!norm) continue;
        const char* val = NULL;
        int consumed = 0;
        const char* next = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (std3D_matchFlag(norm, "gfx-preset", next, &val, &consumed)) {
            int p = std3D_modernPresetFromString(val);
            if (p >= 0) std3D_modernApplyPreset(cfg, (std3D_modernPreset_t)p);
            if (consumed) ++i;
        }
    }

    /* Pass 2: apply all individual CLI flags */
    for (int i = 1; i < argc; ++i) {
        if (!argv[i]) continue;
        const char* norm = (argv[i][0] == '-' && argv[i][1] == '-') ? (argv[i] + 2) :
                           (argv[i][0] == '-') ? (argv[i] + 1) : NULL;
        if (norm && std3D_strnicmp_local(norm, "gfx-preset", 10) == 0 &&
            (norm[10] == '=' || norm[10] == '\0')) {
            if (norm[10] == '\0' && i + 1 < argc && argv[i+1] && argv[i+1][0] != '-') ++i;
            continue;
        }
        int consumed = 0;
        const char* next = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (std3D_modernParseCliArg(cfg, argv[i], next, &consumed) && consumed) {
            ++i;
        }
    }

    std3D_modernSanitize(cfg);
}

static int std3D_applyEnvInternal(std3D_modernConfig_t* cfg)
{
    if (!cfg) return 0;
    int appliedAny = 0;
    const char* env = NULL;
    int iv = 0;
    float fv = 0.0f;

    /* Apply preset env first so finer-grained OPENJKDF2_* vars can override it */
    if ((env = getenv("OPENJKDF2_GFX_PRESET")) != NULL && env[0] != '\0') {
        int p = std3D_modernPresetFromString(env);
        if (p >= 0) {
            std3D_modernApplyPreset(cfg, (std3D_modernPreset_t)p);
            appliedAny = 1;
        }
    }

    if ((env = getenv("OPENJKDF2_RENDERER")) != NULL && env[0] != '\0') {
        int b = std3D_modernBackendFromString(env);
        if (b >= 0) { cfg->rendererBackend = b; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_ANISOTROPY")) != NULL && env[0] != '\0') {
        if (std3D_parseIntStrict(env, &iv)) { cfg->anisotropy = iv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_FILTERING_8BIT")) != NULL && env[0] != '\0') {
        if (std3D_parseBool(env, &iv)) { cfg->modernFiltering8bit = iv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_HDR_PIPELINE")) != NULL && env[0] != '\0') {
        if (std3D_parseBool(env, &iv)) { cfg->hdrPipeline = iv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_TONEMAP")) != NULL && env[0] != '\0') {
        int tm = std3D_modernTonemapFromString(env);
        if (tm >= 0) { cfg->tonemapMode = tm; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_DITHER")) != NULL && env[0] != '\0') {
        if (std3D_parseBool(env, &iv)) { cfg->ditherOutput = iv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_BLOOM_QUALITY")) != NULL && env[0] != '\0') {
        if (std3D_stricmp_local(env, "dual_kawase") == 0 || std3D_stricmp_local(env, "kawase") == 0 ||
            std3D_stricmp_local(env, "1") == 0) {
            cfg->bloomQuality = STD3D_BLOOM_DUAL_KAWASE; appliedAny = 1;
        } else if (std3D_stricmp_local(env, "legacy") == 0 || std3D_stricmp_local(env, "0") == 0) {
            cfg->bloomQuality = STD3D_BLOOM_LEGACY; appliedAny = 1;
        }
    }
    if ((env = getenv("OPENJKDF2_AO_MODE")) != NULL && env[0] != '\0') {
        int ao = std3D_modernAoModeFromString(env);
        if (ao >= 0) { cfg->aoMode = ao; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_AA_MODE")) != NULL && env[0] != '\0') {
        int aa = std3D_modernAaModeFromString(env);
        if (aa >= 0) { cfg->aaMode = aa; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_CAS_SHARPNESS")) != NULL && env[0] != '\0') {
        if (std3D_parseFloatStrict(env, &fv)) { cfg->casSharpness = fv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_GPU_LIGHTING")) != NULL && env[0] != '\0') {
        if (std3D_parseBool(env, &iv)) { cfg->gpuLighting = iv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_SHADOWS")) != NULL && env[0] != '\0') {
        int sh = std3D_modernShadowsFromString(env);
        if (sh >= 0) { cfg->shadows = sh; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_PBR_MATERIALS")) != NULL && env[0] != '\0') {
        if (std3D_parseBool(env, &iv)) { cfg->pbrMaterials = iv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_SSR")) != NULL && env[0] != '\0') {
        if (std3D_parseBool(env, &iv)) { cfg->ssrMode = iv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_SSGI")) != NULL && env[0] != '\0') {
        if (std3D_parseBool(env, &iv)) { cfg->ssgiMode = iv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_MOTION_VECTORS")) != NULL && env[0] != '\0') {
        if (std3D_parseBool(env, &iv)) { cfg->motionVectors = iv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_RT_MODE")) != NULL && env[0] != '\0') {
        int m = std3D_modernRtModeFromString(env);
        if (m >= 0) { cfg->rtMode = m; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_RT_BOUNCES")) != NULL && env[0] != '\0') {
        if (std3D_parseIntStrict(env, &iv)) { cfg->rtBounces = iv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_RT_SPP")) != NULL && env[0] != '\0') {
        if (std3D_parseIntStrict(env, &iv)) { cfg->rtSpp = iv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_RT_OMM")) != NULL && env[0] != '\0') {
        if (std3D_parseBool(env, &iv)) { cfg->rtOpacityMicromaps = iv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_RT_SER")) != NULL && env[0] != '\0') {
        if (std3D_parseBool(env, &iv)) { cfg->rtSER = iv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_HDR_OUTPUT")) != NULL && env[0] != '\0') {
        int h = std3D_modernHdrDisplayFromString(env);
        if (h >= 0) { cfg->hdrDisplay = h; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_HDR_PAPER_WHITE")) != NULL && env[0] != '\0') {
        if (std3D_parseFloatStrict(env, &fv)) { cfg->hdrPaperWhiteNits = fv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_HDR_PEAK_NITS")) != NULL && env[0] != '\0') {
        if (std3D_parseFloatStrict(env, &fv)) { cfg->hdrPeakNits = fv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_UPSCALER")) != NULL && env[0] != '\0') {
        int u = std3D_modernUpscalerFromString(env);
        if (u >= 0) { cfg->upscaler = u; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_RAY_RECONSTRUCTION")) != NULL && env[0] != '\0') {
        if (std3D_parseBool(env, &iv)) { cfg->rayReconstruction = iv; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_FRAME_GEN")) != NULL && env[0] != '\0') {
        int fg = std3D_modernFrameGenFromString(env);
        if (fg >= 0) { cfg->frameGen = fg; appliedAny = 1; }
    }
    if ((env = getenv("OPENJKDF2_LOW_LATENCY")) != NULL && env[0] != '\0') {
        int ll = std3D_modernLowLatencyFromString(env);
        if (ll >= 0) { cfg->lowLatency = ll; appliedAny = 1; }
    }

    if (appliedAny) {
        std3D_modernSanitize(cfg);
    }
    return appliedAny;
}

void std3D_modernApplyEnvOverrides(std3D_modernConfig_t* cfg)
{
    (void)std3D_applyEnvInternal(cfg);
}

static char* std3D_strdup_local(const char* s)
{
    if (!s) return NULL;
    size_t len = strlen(s) + 1;
    char* copy = (char*)malloc(len);
    if (copy) memcpy(copy, s, len);
    return copy;
}

void std3D_modernCaptureProcessOverrides(int argc, char** argv)
{
    for (int i = 0; i < g_std3D_cliArgCount; ++i) {
        free(g_std3D_cliArgs[i]);
        g_std3D_cliArgs[i] = NULL;
    }
    g_std3D_cliArgCount = 0;
    g_std3D_hasProcessOverrides = 0;

    std3D_modernConfig_t probe;
    std3D_modernInitDefaults(&probe);

    if (std3D_applyEnvInternal(&probe)) {
        g_std3D_hasProcessOverrides = 1;
    }

    if (argc > 1 && argv) {
        g_std3D_cliArgs[g_std3D_cliArgCount++] = std3D_strdup_local(argv[0] ? argv[0] : "openjkdf2");
        for (int i = 1; i < argc && g_std3D_cliArgCount < STD3D_MODERN_MAX_CLI_CAPTURE - 1; ++i) {
            if (!argv[i]) continue;
            int consumed = 0;
            const char* next = (i + 1 < argc) ? argv[i + 1] : NULL;
            if (std3D_modernParseCliArg(&probe, argv[i], next, &consumed)) {
                g_std3D_cliArgs[g_std3D_cliArgCount++] = std3D_strdup_local(argv[i]);
                if (consumed && next && g_std3D_cliArgCount < STD3D_MODERN_MAX_CLI_CAPTURE) {
                    g_std3D_cliArgs[g_std3D_cliArgCount++] = std3D_strdup_local(next);
                    ++i;
                }
                g_std3D_hasProcessOverrides = 1;
            }
        }
    }

    g_std3D_overridesDirty = 1;
}

void std3D_modernReapplyProcessOverrides(std3D_modernConfig_t* cfg)
{
    if (!cfg) cfg = std3D_modernGetConfig();
    std3D_applyEnvInternal(cfg);
    if (g_std3D_cliArgCount > 1) {
        std3D_modernApplyCliArgs(cfg, g_std3D_cliArgCount, g_std3D_cliArgs);
    }
    std3D_modernSanitize(cfg);
}

int std3D_modernHasProcessOverrides(void)
{
    return g_std3D_hasProcessOverrides;
}
