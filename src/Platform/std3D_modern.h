/*
 * OpenJKDF2 Modern Graphics Configuration (Phases 1, 2, 3)
 *
 * SPDX-License-Identifier: 0BSD
 *
 * All visual enhancements default to classic-compatible OFF so stock 1997
 * rendering and existing tests remain 100% untouched unless explicitly opted in.
 */

#ifndef OPENJKDF2_STD3D_MODERN_H
#define OPENJKDF2_STD3D_MODERN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Graphics preset tiers */
typedef enum std3D_modernPreset_t
{
    STD3D_PRESET_CLASSIC   = 0,
    STD3D_PRESET_MODERN    = 1,
    STD3D_PRESET_ULTRA     = 2,
    STD3D_PRESET_PATHTRACE = 3,
} std3D_modernPreset_t;

/* Phase 1: Tonemapper selection */
typedef enum std3D_tonemapMode_t
{
    STD3D_TONEMAP_OFF     = 0,
    STD3D_TONEMAP_AGX     = 1,
    STD3D_TONEMAP_ACES    = 2,
    STD3D_TONEMAP_NEUTRAL = 3,
} std3D_tonemapMode_t;

/* Phase 1: Bloom quality */
typedef enum std3D_bloomQuality_t
{
    STD3D_BLOOM_LEGACY      = 0,
    STD3D_BLOOM_DUAL_KAWASE = 1,
} std3D_bloomQuality_t;

/* Phase 1: Ambient occlusion mode */
typedef enum std3D_aoMode_t
{
    STD3D_AO_OFF         = 0,
    STD3D_AO_LEGACY_SSAO = 1,
    STD3D_AO_GTAO        = 2,
} std3D_aoMode_t;

/* Phase 1 / 2: Anti-aliasing mode */
typedef enum std3D_aaMode_t
{
    STD3D_AA_OFF     = 0,
    STD3D_AA_MSAA_4X = 1,
    STD3D_AA_MSAA_8X = 2,
    STD3D_AA_SMAA    = 3,
    STD3D_AA_TAA     = 4,
} std3D_aaMode_t;

/* Phase 2: Shadow map filtering mode */
typedef enum std3D_shadowMode_t
{
    STD3D_SHADOWS_OFF  = 0,
    STD3D_SHADOWS_PCF  = 1,
    STD3D_SHADOWS_PCSS = 2,
} std3D_shadowMode_t;

/* Phase 3: Renderer backend */
typedef enum std3D_rendererBackend_t
{
    STD3D_BACKEND_OPENGL = 0,
    STD3D_BACKEND_VULKAN = 1,
} std3D_rendererBackend_t;

/* Phase 3: Ray tracing / path tracing mode */
typedef enum std3D_rtMode_t
{
    STD3D_RT_OFF           = 0,
    STD3D_RT_HYBRID        = 1,
    STD3D_RT_PATHTRACED_GI = 2,
} std3D_rtMode_t;

/* Phase 3: HDR display output transfer */
typedef enum std3D_hdrDisplay_t
{
    STD3D_HDR_SDR          = 0,
    STD3D_HDR_HDR10_ST2084 = 1,
    STD3D_HDR_SCRGB        = 2,
} std3D_hdrDisplay_t;

/* Phase 3: Upscaler / AA mode (NVIDIA Streamline DLSS + AMD FidelityFX FSR 3.1/4) */
typedef enum std3D_upscalerMode_t
{
    STD3D_UPSCALER_OFF           = 0,
    STD3D_UPSCALER_DLAA          = 1,
    STD3D_UPSCALER_DLSS_QUALITY  = 2,
    STD3D_UPSCALER_DLSS_BALANCED = 3,
    STD3D_UPSCALER_DLSS_PERF     = 4,
    STD3D_UPSCALER_FSR3_NATIVE_AA = 5,
    STD3D_UPSCALER_FSR3_QUALITY  = 6,
    STD3D_UPSCALER_FSR3_BALANCED = 7,
    STD3D_UPSCALER_FSR3_PERF     = 8,
} std3D_upscalerMode_t;

/* Phase 3: Frame generation mode */
typedef enum std3D_frameGenMode_t
{
    STD3D_FRAMEGEN_OFF         = 0,
    STD3D_FRAMEGEN_DLSS_FG     = 1,
    STD3D_FRAMEGEN_DLSS_MFG_2X = 2,
    STD3D_FRAMEGEN_DLSS_MFG_3X = 3,
    STD3D_FRAMEGEN_DLSS_MFG_4X = 4,
    STD3D_FRAMEGEN_FSR3_FG     = 5,
} std3D_frameGenMode_t;

/* Phase 3: Low latency technology */
typedef enum std3D_lowLatencyMode_t
{
    STD3D_LATENCY_OFF          = 0,
    STD3D_LATENCY_REFLEX       = 1,
    STD3D_LATENCY_REFLEX_BOOST = 2,
    STD3D_LATENCY_ANTILAG2     = 3,
} std3D_lowLatencyMode_t;

/* Unified Modern Graphics Configuration covering Phases 1, 2, and 3 */
typedef struct std3D_modernConfig_t
{
    /* Active preset identifier (0=Classic, 1=Modern, 2=Ultra, 3=PathTrace) */
    int preset;

    /* ---- Phase 1: OpenGL Modern Quality Pack ---- */
    int   anisotropy;          /* 0, 2, 4, 8, 16 */
    int   modernFiltering8bit; /* 0 = classic raw R8 palette, 1 = RGBA-expanded mipmaps/AF */
    int   hdrPipeline;         /* 0 = GL_RGBA8, 1 = GL_RGBA16F scene FBO */
    int   tonemapMode;         /* std3D_tonemapMode_t (0=Off, 1=AgX, 2=ACES, 3=Neutral) */
    int   ditherOutput;        /* 0/1 triangular IGN/blue-noise output dithering */
    int   bloomQuality;        /* std3D_bloomQuality_t (0=Legacy, 1=DualKawase) */
    int   aoMode;              /* std3D_aoMode_t (0=Off, 1=LegacySSAO, 2=GTAO) */
    int   aaMode;              /* std3D_aaMode_t (0=Off, 1=MSAA4x, 2=MSAA8x, 3=SMAA, 4=TAA) */
    float casSharpness;        /* 0.0 .. 1.0 */

    /* ---- Phase 2: GPU World-Space Lighting, Shadows & PBR ---- */
    int   lightBalance;        /* 0 = balanced, 1 = vertex, 2 = per pixel */
    int   gpuLighting;         /* 0/1 world-space GPU dynamic lighting + capsule sabers */
    int   shadows;             /* std3D_shadowMode_t (0=Off, 1=PCF, 2=PCSS) */
    int   pbrMaterials;        /* 0/1 JKGM PBR maps + smart stock PBR fallback */
    int   ssrMode;             /* 0/1 screen-space reflections */
    int   ssgiMode;            /* 0/1 screen-space global illumination */
    int   motionVectors;       /* 0/1 per-pixel GL_RG16F motion vectors */

    /* ---- Phase 3: Vulkan 1.3/1.4, Hardware RT/PT, HDR10, Streamline/FFX ---- */
    int   rendererBackend;     /* std3D_rendererBackend_t (0=OpenGL, 1=Vulkan) */
    int   rtMode;              /* std3D_rtMode_t (0=Off, 1=Hybrid, 2=PathTracedGI) */
    int   rtBounces;           /* 1 .. 4 */
    int   rtSpp;               /* 1 .. 8 */
    int   rtOpacityMicromaps;  /* 0/1 VK_EXT_opacity_micromap */
    int   rtSER;               /* 0/1 VK_NV_ray_tracing_invocation_reorder */
    int   hdrDisplay;          /* std3D_hdrDisplay_t (0=SDR, 1=HDR10_ST2084, 2=scRGB) */
    float hdrPaperWhiteNits;   /* 80.0 .. 400.0 */
    float hdrPeakNits;         /* 400.0 .. 2000.0 */
    int   upscaler;            /* std3D_upscalerMode_t (0..8) */
    int   rayReconstruction;   /* 0/1 DLSS Ray Reconstruction */
    int   frameGen;            /* std3D_frameGenMode_t (0..5) */
    int   lowLatency;          /* std3D_lowLatencyMode_t (0..3) */
} std3D_modernConfig_t;

/* Lifecycle & global active config access */
void std3D_modernInitDefaults(std3D_modernConfig_t* cfg);
void std3D_modernApplyPreset(std3D_modernConfig_t* cfg, std3D_modernPreset_t preset);
void std3D_modernSanitize(std3D_modernConfig_t* cfg);

// The editable profile backs the local cvars. The renderer reads the
// effective settings including temporary CLI and environment overrides.
std3D_modernConfig_t* std3D_modernGetConfig(void);
const std3D_modernConfig_t* std3D_modernGetActiveConfig(void);
void std3D_modernSetConfig(const std3D_modernConfig_t* cfg);

/* Capability / fast-path predicates */
int std3D_modernIsClassicDefault(const std3D_modernConfig_t* cfg);
int std3D_modernNeedsSceneCapture(const std3D_modernConfig_t* cfg);
int std3D_modernNeedsMotionVectors(const std3D_modernConfig_t* cfg);
int std3D_modernGetMsaaSamples(const std3D_modernConfig_t* cfg);
void std3D_modernGetUpscalerScale(int upscaler, float* outScaleX, float* outScaleY);

/* Deterministic Halton(2,3) subpixel jitter helpers for TAA / DLSS / FSR3 / SVGF */
void std3D_modernGetHaltonPixelOffset(uint32_t frameIndex, float* outPixelX, float* outPixelY);
void std3D_modernGetHaltonJitter(uint32_t frameIndex, int width, int height,
                                 float* outNdcJitterX, float* outNdcJitterY);

/* CLI & Environment variable parsing */
int  std3D_modernParseCliArg(std3D_modernConfig_t* cfg, const char* arg,
                             const char* nextArg, int* outConsumedNext);
void std3D_modernApplyCliArgs(std3D_modernConfig_t* cfg, int argc, char** argv);
void std3D_modernApplyEnvOverrides(std3D_modernConfig_t* cfg);

/* Process-level CLI+Env override capture so player config loading never clobbers explicit flags */
void std3D_modernCaptureProcessOverrides(int argc, char** argv);
void std3D_modernReapplyProcessOverrides(std3D_modernConfig_t* cfg);
int  std3D_modernHasProcessOverrides(void);

/* String conversions (case-insensitive parsers, return -1 on invalid input) */
int std3D_modernPresetFromString(const char* s);
const char* std3D_modernPresetToString(int preset);
int std3D_modernBackendFromString(const char* s);
const char* std3D_modernBackendToString(int backend);
int std3D_modernRtModeFromString(const char* s);
const char* std3D_modernRtModeToString(int rtMode);
int std3D_modernUpscalerFromString(const char* s);
const char* std3D_modernUpscalerToString(int upscaler);
int std3D_modernHdrDisplayFromString(const char* s);
const char* std3D_modernHdrDisplayToString(int hdrDisplay);
int std3D_modernTonemapFromString(const char* s);
const char* std3D_modernTonemapToString(int tonemapMode);
int std3D_modernAoModeFromString(const char* s);
const char* std3D_modernAoModeToString(int aoMode);
int std3D_modernAaModeFromString(const char* s);
const char* std3D_modernAaModeToString(int aaMode);
int std3D_modernShadowsFromString(const char* s);
const char* std3D_modernShadowsToString(int shadows);
int std3D_modernFrameGenFromString(const char* s);
const char* std3D_modernFrameGenToString(int frameGen);
int std3D_modernLowLatencyFromString(const char* s);
const char* std3D_modernLowLatencyToString(int lowLatency);

#ifdef __cplusplus
}
#endif

#endif /* OPENJKDF2_STD3D_MODERN_H */
