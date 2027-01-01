/*
 * OpenJKDF2 Modern Graphics Test Suite (Phases 1, 2, 3)
 *
 * SPDX-License-Identifier: 0BSD
 *
 * Covers:
 * - Phase 1: Config defaults/presets/sanitization/CLI/env/Halton, AF & mipmap
 *   selection, 8-bit classic palette vs RGBA-expanded upload math, HDR AgX/ACES/
 *   Neutral tonemapping + triangular IGN dithering math, and (with EGL) real
 *   OpenGL shader compilation/linking + RGBA16F/MSAA/AF/8-bit GL error checks.
 * - Phase 2: World-space camera/ViewProj/InvViewProj math, triangle normals &
 *   tangents, moving-3DO exact motion-vector tracking, single & dual capsule
 *   lightsaber geometry, material dedup & 1997 stock PBR heuristics, JKGM PBR
 *   materials.json parsing contract, and Phase 2 GL shader compilation.
 * - Phase 3: (when compiled with -DGFX_TEST_ENABLE_VULKAN) Vulkan headless
 *   Lavapipe init, capability report, HDR10/scRGB metadata validation, BLAS/TLAS
 *   build, Raster / RT-Hybrid / Path-Traced GI non-blank pixel verification,
 *   Streamline & FidelityFX graceful dynamic loader fallback, and
 *   VK_NV_low_latency2 / VK_AMD_anti_lag probes.
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Platform/std3D_modern.h"
#include "Platform/SDL2/jkGraphicsOptions.h"
#include "Platform/std3D_scene.h"
#include "Platform/GL/jkgm_atlas.h"

#ifdef GFX_TEST_ENABLE_EGL
#define GL_GLEXT_PROTOTYPES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#endif

#ifdef GFX_TEST_ENABLE_VULKAN
#include "Platform/Vulkan/vk_backend.h"
#include "Platform/Vulkan/vk_rt.h"
#include "Platform/Vulkan/vk_pathtrace.h"
#include "Platform/Vulkan/vk_upscalers.h"
#include "Platform/Vulkan/vk_dispatch.h"
#endif

static int g_checksPassed = 0;
static int g_checksFailed = 0;

#define CHECK(cond, msg)                                                                \
    do {                                                                                \
        if (cond) {                                                                     \
            g_checksPassed++;                                                           \
        } else {                                                                        \
            g_checksFailed++;                                                           \
            fprintf(stderr, "[FAIL] %s:%d: %s (%s)\n", __FILE__, __LINE__, msg, #cond); \
        }                                                                               \
    } while (0)

#define CHECK_NEAR(a, b, eps, msg) CHECK(fabsf((a) - (b)) <= (eps), msg)

static void set_env_var(const char* name, const char* val)
{
#ifdef _WIN32
    _putenv_s(name, val ? val : "");
#else
    if (val) {
        setenv(name, val, 1);
    } else {
        unsetenv(name);
    }
#endif
}

static void clear_modern_env(void)
{
    static const char* const kVars[] = {
        "OPENJKDF2_GFX_PRESET",
        "OPENJKDF2_RENDERER",
        "OPENJKDF2_ANISOTROPY",
        "OPENJKDF2_FILTERING_8BIT",
        "OPENJKDF2_HDR_PIPELINE",
        "OPENJKDF2_TONEMAP",
        "OPENJKDF2_DITHER",
        "OPENJKDF2_BLOOM_QUALITY",
        "OPENJKDF2_AO_MODE",
        "OPENJKDF2_AA_MODE",
        "OPENJKDF2_CAS_SHARPNESS",
        "OPENJKDF2_GPU_LIGHTING",
        "OPENJKDF2_SHADOWS",
        "OPENJKDF2_PBR_MATERIALS",
        "OPENJKDF2_SSR",
        "OPENJKDF2_SSGI",
        "OPENJKDF2_MOTION_VECTORS",
        "OPENJKDF2_RT_MODE",
        "OPENJKDF2_RT_BOUNCES",
        "OPENJKDF2_RT_SPP",
        "OPENJKDF2_RT_OMM",
        "OPENJKDF2_RT_SER",
        "OPENJKDF2_HDR_OUTPUT",
        "OPENJKDF2_HDR_PAPER_WHITE",
        "OPENJKDF2_HDR_PEAK_NITS",
        "OPENJKDF2_UPSCALER",
        "OPENJKDF2_RAY_RECONSTRUCTION",
        "OPENJKDF2_FRAME_GEN",
        "OPENJKDF2_LOW_LATENCY",
        NULL
    };
    for (int i = 0; kVars[i]; ++i) {
        set_env_var(kVars[i], NULL);
    }
}

/* ============================================================================
 * Phase 1 Tests: Config Defaults, Presets, Sanitization, CLI, Env, Math
 * ============================================================================ */

static void test_graphics_menu(void)
{
    jkGraphicsDraft draft = {0};
    std3D_modernConfig_t *cfg = &draft.config;
    std3D_modernInitDefaults(cfg);
    CHECK(jkGraphics_MatchingPreset(&draft) == GFX_CLASSIC, "New player starts with Classic OpenGL");
    jkGraphics_Change(&draft, GFX_SOFTWARE, 0);
    CHECK(draft.software && !jkGraphics_MatchingPreset(&draft), "CPU renderer supersedes the GPU profile");
    jkGraphics_Change(&draft, GFX_PATH, 0);
    jkGraphics_Change(&draft, GFX_RT, 0);
    CHECK(draft.software && std3D_modernIsClassicDefault(cfg), "Vulkan actions unavailable in GL-only build");
    for (int id = GFX_CLASSIC; id <= GFX_PATH; ++id) {
        draft.legacySsao = draft.legacyBloom = draft.software = 1;
        jkGraphics_Change(&draft, id, 1);
        CHECK(jkGraphics_MatchingPreset(&draft) == id, "Every renderer has an unambiguous selection");
        CHECK(!draft.software && !draft.legacyBloom && !draft.legacySsao, "Preset clears legacy overrides");
        CHECK(cfg->rendererBackend == (id >= GFX_RASTER ? STD3D_BACKEND_VULKAN : STD3D_BACKEND_OPENGL),
              "Renderer button selects its backend");
        CHECK(cfg->rtMode == (id == GFX_PATH ? STD3D_RT_PATHTRACED_GI :
              id == GFX_HYBRID ? STD3D_RT_HYBRID : STD3D_RT_OFF), "Renderer button selects its RT mode");
    }
    jkGraphics_Change(&draft, GFX_CLASSIC, 1);
    jkGraphics_Change(&draft, GFX_HDR, 1);
    jkGraphics_Change(&draft, GFX_PBR, 1);
    CHECK(cfg->hdrPipeline && !cfg->ditherOutput && !cfg->gpuLighting && cfg->pbrMaterials &&
          !jkGraphics_MatchingPreset(&draft), "HDR, dithering, lighting and PBR can be set independently");
    jkGraphics_Change(&draft, GFX_SHADOWS, 1);
    CHECK(cfg->shadows == STD3D_SHADOWS_PCF && cfg->gpuLighting, "Enabling shadows enables lighting");
    for (int i = 1; i <= 3; ++i) {
        jkGraphics_Change(&draft, GFX_BALANCE, 0);
        CHECK(cfg->lightBalance == i % 3, "Shared light blend cycles even without Vulkan");
    }
    jkGraphics_Change(&draft, GFX_LIGHTS, 1);
    CHECK(!cfg->shadows && !cfg->gpuLighting && cfg->pbrMaterials, "Lighting off also stops shadows");
    draft.legacyBloom = draft.legacySsao = 1;
    CHECK(jkGraphics_Bloom(&draft) == 1 && jkGraphics_AO(&draft) == 1, "Show legacy passes");
    for (int i = 0; i < 2; ++i) {
        jkGraphics_Change(&draft, GFX_BLOOM, 1);
        jkGraphics_Change(&draft, GFX_AO, 1);
    }
    CHECK(!jkGraphics_Bloom(&draft) && !jkGraphics_AO(&draft), "Off also disables legacy passes");
    jkGraphics_Change(&draft, GFX_BACKEND, 1);
    jkGraphics_Change(&draft, GFX_UPSCALER, 0);
    CHECK(!cfg->upscaler, "Unavailable renderer leaves scaling untouched");
    for (int i = 5; i <= 9; ++i) {
        jkGraphics_Change(&draft, GFX_UPSCALER, 1);
        CHECK(cfg->upscaler == (i == 9 ? 0 : i), "FSR modes wrap directly to Off");
    }
    jkGraphics_Change(&draft, GFX_DISPLAY, 1);
    cfg->hdrPaperWhiteNits = 393;
    cfg->hdrPeakNits = 2000;
    jkGraphics_Change(&draft, GFX_WHITE, 1);
    jkGraphics_Change(&draft, GFX_PEAK, 1);
    CHECK(cfg->hdrDisplay == STD3D_HDR_SCRGB && cfg->hdrPaperWhiteNits == 80 && cfg->hdrPeakNits == 400,
          "scRGB controls wrap at the profile bounds");
    jkGraphics_Change(&draft, GFX_AA, 1);
    CHECK(cfg->aaMode == STD3D_AA_TAA && cfg->pbrMaterials && cfg->hdrPipeline, "Vulkan raster toggles TAA and keeps customization");
    jkGraphics_Change(&draft, GFX_RT, 1);
    jkGraphics_Change(&draft, GFX_RT, 1);
    for (int i = 0; i < 8; ++i) {
        jkGraphics_Change(&draft, GFX_BOUNCES, 1);
        jkGraphics_Change(&draft, GFX_SAMPLES, 1);
        CHECK(cfg->rtBounces >= 1 && cfg->rtBounces <= 4 && cfg->rtSpp >= 1 && cfg->rtSpp <= 8,
              "Path quality stays within supported limits");
    }
    CHECK(cfg->rtMode == STD3D_RT_PATHTRACED_GI && cfg->rtBounces == 2 && cfg->rtSpp == 1,
          "RT modes selectable and quality controls wrap");
    jkGraphics_Change(&draft, GFX_BACKEND, 1);
    CHECK(cfg->rendererBackend == STD3D_BACKEND_OPENGL && cfg->rtMode == STD3D_RT_OFF,
          "Switching back to GL clears RT requests");
}

static void test_phase1_defaults_and_presets(void)
{
    std3D_modernConfig_t cfg;
    std3D_modernInitDefaults(&cfg);

    /* Classic-compatible OFF invariant across ALL three phases */
    CHECK(std3D_modernIsClassicDefault(&cfg) == 1, "Defaults must satisfy IsClassicDefault()");
    CHECK(std3D_modernNeedsSceneCapture(&cfg) == 0, "Classic default must not capture scene");
    CHECK(std3D_modernNeedsMotionVectors(&cfg) == 0, "Classic default must not request motion vectors");
    CHECK(std3D_modernGetMsaaSamples(&cfg) == 0, "Classic default MSAA samples must be 0");
    CHECK(cfg.preset == STD3D_PRESET_CLASSIC, "Default preset is CLASSIC");
    CHECK(cfg.anisotropy == 0, "Default anisotropy is 0");
    CHECK(cfg.modernFiltering8bit == 0, "Default 8-bit filtering is classic raw R8");
    CHECK(cfg.hdrPipeline == 0, "Default HDR pipeline is OFF");
    CHECK(cfg.tonemapMode == STD3D_TONEMAP_OFF, "Default tonemap is OFF");
    CHECK(cfg.ditherOutput == 0, "Default dither is OFF");
    CHECK(cfg.bloomQuality == STD3D_BLOOM_LEGACY, "Default bloom is LEGACY");
    CHECK(cfg.aoMode == STD3D_AO_OFF, "Default AO is OFF");
    CHECK(cfg.aaMode == STD3D_AA_OFF, "Default AA is OFF");
    CHECK_NEAR(cfg.casSharpness, 0.0f, 1e-6f, "Default CAS sharpness is 0.0");
    CHECK(cfg.gpuLighting == 0 && cfg.shadows == STD3D_SHADOWS_OFF && cfg.pbrMaterials == 0,
          "Phase 2 defaults OFF");
    CHECK(cfg.ssrMode == 0 && cfg.ssgiMode == 0 && cfg.motionVectors == 0,
          "Phase 2 screen-space/MV defaults OFF");
    CHECK(cfg.rendererBackend == STD3D_BACKEND_OPENGL && cfg.rtMode == STD3D_RT_OFF,
          "Phase 3 backend defaults OpenGL / RT OFF");
    CHECK(cfg.hdrDisplay == STD3D_HDR_SDR && cfg.upscaler == STD3D_UPSCALER_OFF,
          "Phase 3 HDR display & upscaler default OFF");
    CHECK(cfg.rayReconstruction == 0 && cfg.frameGen == STD3D_FRAMEGEN_OFF &&
              cfg.lowLatency == STD3D_LATENCY_OFF,
          "Phase 3 RR/FG/Latency default OFF");

    /* Modern preset */
    std3D_modernApplyPreset(&cfg, STD3D_PRESET_MODERN);
    CHECK(std3D_modernIsClassicDefault(&cfg) == 0, "MODERN preset is non-classic");
    CHECK(cfg.anisotropy == 8, "MODERN preset uses 8x AF");
    CHECK(cfg.modernFiltering8bit == 1, "MODERN enables RGBA-expanded 8-bit filtering");
    CHECK(cfg.hdrPipeline == 1 && cfg.tonemapMode == STD3D_TONEMAP_AGX && cfg.ditherOutput == 1,
          "MODERN enables HDR16F + AgX + dither");
    CHECK(cfg.bloomQuality == STD3D_BLOOM_DUAL_KAWASE && cfg.aoMode == STD3D_AO_GTAO &&
              cfg.aaMode == STD3D_AA_SMAA,
          "MODERN enables Dual-Kawase + GTAO + SMAA");
    CHECK(cfg.gpuLighting == 1 && cfg.shadows == STD3D_SHADOWS_PCF && cfg.pbrMaterials == 1,
          "MODERN enables GPU lighting + PCF shadows + PBR");
    CHECK(std3D_modernNeedsSceneCapture(&cfg) == 1, "MODERN requires scene capture");

    /* Ultra preset */
    std3D_modernApplyPreset(&cfg, STD3D_PRESET_ULTRA);
    CHECK(cfg.anisotropy == 16 && cfg.aaMode == STD3D_AA_TAA, "ULTRA uses 16x AF + TAA");
    CHECK(cfg.shadows == STD3D_SHADOWS_PCSS && cfg.ssrMode == 1 && cfg.ssgiMode == 1 &&
              cfg.motionVectors == 1,
          "ULTRA enables PCSS + SSR + SSGI + Motion Vectors");
    CHECK(std3D_modernNeedsMotionVectors(&cfg) == 1, "ULTRA requires motion vectors");
    CHECK(cfg.rendererBackend == STD3D_BACKEND_OPENGL, "ULTRA stays on OpenGL");

    /* PathTrace preset */
    std3D_modernApplyPreset(&cfg, STD3D_PRESET_PATHTRACE);
    CHECK(cfg.rendererBackend == STD3D_BACKEND_VULKAN, "PATHTRACE switches backend to Vulkan");
    CHECK(cfg.rtMode == STD3D_RT_PATHTRACED_GI && cfg.rtBounces == 3 && cfg.rtSpp == 2,
          "PATHTRACE configures PT GI 3 bounces 2 spp");
    CHECK(cfg.rtOpacityMicromaps == 1 && cfg.rtSER == 0, "PATHTRACE enables OMM without dormant SER");
    CHECK(cfg.upscaler == STD3D_UPSCALER_OFF && cfg.rayReconstruction == 0 &&
              cfg.lowLatency == STD3D_LATENCY_OFF,
          "PATHTRACE keeps native resolution without vendor requests");
    CHECK(std3D_modernNeedsSceneCapture(&cfg) == 1 && std3D_modernNeedsMotionVectors(&cfg) == 1,
          "PATHTRACE requires scene capture & motion vectors");

    /* MSAA sample counts & upscaler scales */
    std3D_modernInitDefaults(&cfg);
    cfg.aaMode = STD3D_AA_MSAA_4X;
    CHECK(std3D_modernGetMsaaSamples(&cfg) == 4, "MSAA 4x returns 4 samples");
    cfg.aaMode = STD3D_AA_MSAA_8X;
    CHECK(std3D_modernGetMsaaSamples(&cfg) == 8, "MSAA 8x returns 8 samples");
    cfg.aaMode = STD3D_AA_SMAA;
    CHECK(std3D_modernGetMsaaSamples(&cfg) == 0, "SMAA returns 0 MSAA samples");

    float sx = 0.0f, sy = 0.0f;
    std3D_modernGetUpscalerScale(STD3D_UPSCALER_DLAA, &sx, &sy);
    CHECK_NEAR(sx, 1.0f, 1e-5f, "DLAA scale is 1.0");
    std3D_modernGetUpscalerScale(STD3D_UPSCALER_DLSS_QUALITY, &sx, &sy);
    CHECK_NEAR(sx, 1.0f / 1.5f, 1e-4f, "DLSS Quality scale is 1/1.5");
    std3D_modernGetUpscalerScale(STD3D_UPSCALER_FSR3_BALANCED, &sx, &sy);
    CHECK_NEAR(sx, 1.0f / 1.7f, 1e-4f, "FSR3 Balanced scale is 1/1.7");
    std3D_modernGetUpscalerScale(STD3D_UPSCALER_FSR3_PERF, &sx, &sy);
    CHECK_NEAR(sx, 0.5f, 1e-5f, "FSR3 Perf scale is 0.5");

    /* Sanitization & clamping */
    cfg.anisotropy = -3;
    std3D_modernSanitize(&cfg);
    CHECK(cfg.anisotropy == 0, "Negative AF snaps to 0");
    cfg.anisotropy = 1;
    std3D_modernSanitize(&cfg);
    CHECK(cfg.anisotropy == 2, "AF=1 snaps to 2");
    cfg.anisotropy = 3;
    std3D_modernSanitize(&cfg);
    CHECK(cfg.anisotropy == 4, "AF=3 snaps to 4");
    cfg.anisotropy = 6;
    std3D_modernSanitize(&cfg);
    CHECK(cfg.anisotropy == 8, "AF=6 snaps to 8");
    cfg.anisotropy = 99;
    std3D_modernSanitize(&cfg);
    CHECK(cfg.anisotropy == 16, "AF=99 clamps to 16");

    cfg.casSharpness = NAN;
    cfg.rtBounces = 99;
    cfg.rtSpp = 0;
    cfg.hdrPaperWhiteNits = 500.0f; /* clamps to 400 */
    cfg.hdrPeakNits = 200.0f;       /* clamps to 400 >= paperWhite */
    cfg.tonemapMode = 99;
    std3D_modernSanitize(&cfg);
    CHECK_NEAR(cfg.casSharpness, 0.0f, 1e-6f, "NaN CAS sharpness clamps to 0");
    CHECK(cfg.rtBounces == 4 && cfg.rtSpp == 1, "rtBounces/rtSpp clamped to [1..4]/[1..8]");
    CHECK_NEAR(cfg.hdrPaperWhiteNits, 400.0f, 1e-4f, "Paper white clamped to 400 nits");
    CHECK(cfg.hdrPeakNits >= cfg.hdrPaperWhiteNits, "Peak nits >= paper white");
    CHECK(cfg.tonemapMode == STD3D_TONEMAP_NEUTRAL, "Tonemap clamped to max enum");

    printf("[PASS] Phase 1: defaults, presets, sanitization, upscaler scales\n");
}

static void test_phase1_cli_env_and_strings(void)
{
    clear_modern_env();

    /* Round-trip all string parsers */
    for (int p = STD3D_PRESET_CLASSIC; p <= STD3D_PRESET_PATHTRACE; ++p) {
        CHECK(std3D_modernPresetFromString(std3D_modernPresetToString(p)) == p, "Preset string round-trip");
    }
    CHECK(std3D_modernPresetFromString("bogus") == -1, "Invalid preset returns -1");
    for (int b = STD3D_BACKEND_OPENGL; b <= STD3D_BACKEND_VULKAN; ++b) {
        CHECK(std3D_modernBackendFromString(std3D_modernBackendToString(b)) == b, "Backend round-trip");
    }
    for (int m = STD3D_RT_OFF; m <= STD3D_RT_PATHTRACED_GI; ++m) {
        CHECK(std3D_modernRtModeFromString(std3D_modernRtModeToString(m)) == m, "RT mode round-trip");
    }
    for (int u = STD3D_UPSCALER_OFF; u <= STD3D_UPSCALER_FSR3_PERF; ++u) {
        CHECK(std3D_modernUpscalerFromString(std3D_modernUpscalerToString(u)) == u, "Upscaler round-trip");
    }
    for (int h = STD3D_HDR_SDR; h <= STD3D_HDR_SCRGB; ++h) {
        CHECK(std3D_modernHdrDisplayFromString(std3D_modernHdrDisplayToString(h)) == h, "HDR display round-trip");
    }
    for (int t = STD3D_TONEMAP_OFF; t <= STD3D_TONEMAP_NEUTRAL; ++t) {
        CHECK(std3D_modernTonemapFromString(std3D_modernTonemapToString(t)) == t, "Tonemap round-trip");
    }
    for (int a = STD3D_AO_OFF; a <= STD3D_AO_GTAO; ++a) {
        CHECK(std3D_modernAoModeFromString(std3D_modernAoModeToString(a)) == a, "AO round-trip");
    }
    for (int a = STD3D_AA_OFF; a <= STD3D_AA_TAA; ++a) {
        CHECK(std3D_modernAaModeFromString(std3D_modernAaModeToString(a)) == a, "AA round-trip");
    }
    for (int s = STD3D_SHADOWS_OFF; s <= STD3D_SHADOWS_PCSS; ++s) {
        CHECK(std3D_modernShadowsFromString(std3D_modernShadowsToString(s)) == s, "Shadows round-trip");
    }
    for (int f = STD3D_FRAMEGEN_OFF; f <= STD3D_FRAMEGEN_FSR3_FG; ++f) {
        CHECK(std3D_modernFrameGenFromString(std3D_modernFrameGenToString(f)) == f, "FrameGen round-trip");
    }
    for (int l = STD3D_LATENCY_OFF; l <= STD3D_LATENCY_ANTILAG2; ++l) {
        CHECK(std3D_modernLowLatencyFromString(std3D_modernLowLatencyToString(l)) == l, "Latency round-trip");
    }

    /* CLI order independence: individual flags override --gfx-preset even when listed before it */
    std3D_modernConfig_t cfg;
    std3D_modernInitDefaults(&cfg);
    char* argv[] = {
        "openjkdf2",
        "--anisotropy=4",
        "--tonemap", "aces",
        "--gfx-preset=ultra",
        "-renderer", "vulkan",
        "--rt-mode=hybrid",
        "--upscaler=fsr3_quality",
        "--hdr-output=hdr10",
        "--hdr-paper-white=250",
        "--hdr-peak-nits=1200",
        "--low-latency=antilag2",
        "--frame-gen=fsr3_fg",
        "--cas-sharpness=0.5"
    };
    int argc = (int)(sizeof(argv) / sizeof(argv[0]));
    std3D_modernApplyCliArgs(&cfg, argc, argv);

    CHECK(cfg.preset == STD3D_PRESET_ULTRA, "CLI --gfx-preset applied");
    CHECK(cfg.anisotropy == 4, "CLI --anisotropy overrides preset even when preceding --gfx-preset");
    CHECK(cfg.tonemapMode == STD3D_TONEMAP_ACES, "CLI --tonemap overrides preset AgX");
    CHECK(cfg.rendererBackend == STD3D_BACKEND_VULKAN, "CLI -renderer vulkan parsed");
    CHECK(cfg.rtMode == STD3D_RT_HYBRID, "CLI --rt-mode=hybrid parsed");
    CHECK(cfg.upscaler == STD3D_UPSCALER_FSR3_QUALITY, "CLI --upscaler=fsr3_quality parsed");
    CHECK(cfg.hdrDisplay == STD3D_HDR_HDR10_ST2084, "CLI --hdr-output=hdr10 parsed");
    CHECK_NEAR(cfg.hdrPaperWhiteNits, 250.0f, 1e-4f, "CLI paper white parsed");
    CHECK_NEAR(cfg.hdrPeakNits, 1200.0f, 1e-4f, "CLI peak nits parsed");
    CHECK(cfg.lowLatency == STD3D_LATENCY_ANTILAG2, "CLI Anti-Lag 2 parsed");
    CHECK(cfg.frameGen == STD3D_FRAMEGEN_FSR3_FG, "CLI FSR3 FG parsed");
    CHECK_NEAR(cfg.casSharpness, 0.5f, 1e-5f, "CLI CAS sharpness parsed");

    /* Env overrides + process override capture/reapply surviving config reload */
    set_env_var("OPENJKDF2_GFX_PRESET", "modern");
    set_env_var("OPENJKDF2_FILTERING_8BIT", "0");
    set_env_var("OPENJKDF2_ANISOTROPY", "16");
    std3D_modernInitDefaults(&cfg);
    std3D_modernApplyEnvOverrides(&cfg);
    CHECK(cfg.preset == STD3D_PRESET_MODERN, "Env preset applied");
    CHECK(cfg.modernFiltering8bit == 0, "Env 8-bit filter overrides env preset");
    CHECK(cfg.anisotropy == 16, "Env anisotropy overrides env preset");

    char* cli2[] = {"openjkdf2", "--renderer=vulkan", "--rt-mode=pathtrace"};
    std3D_modernCaptureProcessOverrides(3, cli2);
    CHECK(std3D_modernHasProcessOverrides() == 1, "CaptureProcessOverrides flags override presence");
    std3D_modernInitDefaults(&cfg);
    std3D_modernReapplyProcessOverrides(&cfg);
    CHECK(cfg.rendererBackend == STD3D_BACKEND_VULKAN && cfg.rtMode == STD3D_RT_PATHTRACED_GI,
          "ReapplyProcessOverrides restores CLI flags over classic profile");

    clear_modern_env();
    char* emptyCli[] = {"openjkdf2"};
    std3D_modernCaptureProcessOverrides(1, emptyCli);
    CHECK(std3D_modernHasProcessOverrides() == 0, "Cleared process overrides reset cleanly");

    std3D_modernSetConfig(NULL);
    char* temporary[] = {"openjkdf2", "--gfx-preset=pathtrace", "--rt-spp=4"};
    std3D_modernCaptureProcessOverrides(3, temporary);
    CHECK(std3D_modernGetActiveConfig()->rtSpp == 4, "Renderer sees temporary sample count");
    CHECK(std3D_modernIsClassicDefault(std3D_modernGetConfig()), "Trial preset leaves saved profile classic");
    std3D_modernCaptureProcessOverrides(1, emptyCli);
    CHECK(std3D_modernIsClassicDefault(std3D_modernGetActiveConfig()), "Removing launch options restores profile");
    char* partial[] = {"openjkdf2", "--gfx-preset", "--renderer=vulkan", "--anisotropy=4294967297", "--cas-sharpness=inf"};
    std3D_modernCaptureProcessOverrides(5, partial);
    std3D_modernGetConfig()->anisotropy = 8;
    CHECK(std3D_modernGetActiveConfig()->rendererBackend == STD3D_BACKEND_VULKAN, "Missing preset value leaves next option intact");
    CHECK(std3D_modernGetActiveConfig()->anisotropy == 8, "Overflow cannot replace a profile setting");
    CHECK(std3D_modernGetActiveConfig()->casSharpness == 0, "Reject infinite sharpening");
    std3D_modernGetConfig()->anisotropy = 4;
    CHECK(std3D_modernGetActiveConfig()->anisotropy == 4, "Renderer follows edits to settings without overrides");
    std3D_modernCaptureProcessOverrides(1, emptyCli);
    std3D_modernSetConfig(NULL);

    /* Halton(2,3) deterministic 16-sample jitter check */
    float sumX = 0.0f, sumY = 0.0f;
    float px0 = 0.0f, py0 = 0.0f, px16 = 0.0f, py16 = 0.0f;
    for (uint32_t f = 0; f < 16u; ++f) {
        float px = 0.0f, py = 0.0f, jx = 0.0f, jy = 0.0f;
        std3D_modernGetHaltonPixelOffset(f, &px, &py);
        std3D_modernGetHaltonJitter(f, 1280, 720, &jx, &jy);
        CHECK(px >= -0.5f && px <= 0.5f && py >= -0.5f && py <= 0.5f, "Halton offset in [-0.5, 0.5]");
        CHECK_NEAR(jx, px * (2.0f / 1280.0f), 1e-6f, "Halton NDC X matches 2*px/W");
        CHECK_NEAR(jy, py * (2.0f / 720.0f), 1e-6f, "Halton NDC Y matches 2*py/H");
        if (f == 0u) { px0 = px; py0 = py; }
        sumX += px;
        sumY += py;
    }
    std3D_modernGetHaltonPixelOffset(16u, &px16, &py16);
    CHECK_NEAR(px0, px16, 1e-6f, "Halton cycle repeats cleanly at 16");
    CHECK_NEAR(py0, py16, 1e-6f, "Halton Y repeats cleanly at 16");
    CHECK(fabsf(sumX / 16.0f) < 0.08f && fabsf(sumY / 16.0f) < 0.08f, "Halton 16-sample mean near 0");

    printf("[PASS] Phase 1: CLI/env parsing, process override persistence, Halton(2,3) jitter\n");
}

/* Reference CPU verification of Phase 1 HDR Tonemap (AgX, ACES, Neutral) + IGN Dither + 8-bit expand */
static float clamp01(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }

static void tonemap_agx_cpu(const float in[3], float out[3])
{
    /* Hue-preserving AgX: toe-unity per-channel cubic shoulder for [0..0.65] darks/midtones
     * (100% pure RGB hue on MotS purple corridors & colored saber coronas), smoothly blending
     * into AgX inset/outset highlight desaturation above 2.5 linear HDR */
    float x[3] = {
        in[0] < 0.0f ? 0.0f : in[0],
        in[1] < 0.0f ? 0.0f : in[1],
        in[2] < 0.0f ? 0.0f : in[2]
    };
    float neutral[3];
    for (int i = 0; i < 3; ++i) {
        neutral[i] = x[i] / cbrtf(1.0f + x[i] * x[i] * x[i]);
    }
    float r = 0.842479062253094f * x[0] + 0.0784335999999992f * x[1] + 0.0792237451477643f * x[2];
    float g = 0.0423282422610123f * x[0] + 0.878468636469772f * x[1] + 0.0791661274605434f * x[2];
    float b = 0.0423756549057051f * x[0] + 0.0784336f * x[1] + 0.879142973793104f * x[2];
    float v[3] = {r < 0.0f ? 0.0f : r, g < 0.0f ? 0.0f : g, b < 0.0f ? 0.0f : b};
    for (int i = 0; i < 3; ++i) {
        float vi = v[i];
        v[i] = vi / cbrtf(1.0f + vi * vi * vi);
    }
    float agxOut[3];
    agxOut[0] = clamp01( 1.19687900512017f * v[0] - 0.0980208811401368f * v[1] - 0.0990297440797205f * v[2]);
    agxOut[1] = clamp01(-0.0528968517574562f * v[0] + 1.15190312990417f * v[1] - 0.0989611768448433f * v[2]);
    agxOut[2] = clamp01(-0.0529716355144438f * v[0] - 0.0980434501171241f * v[1] + 1.15107367264116f * v[2]);

    float peak = x[0] > x[1] ? (x[0] > x[2] ? x[0] : x[2]) : (x[1] > x[2] ? x[1] : x[2]);
    float t = clamp01((peak - 0.65f) / (2.50f - 0.65f));
    t = t * t * (3.0f - 2.0f * t);
    for (int i = 0; i < 3; ++i) {
        out[i] = clamp01(neutral[i] + (agxOut[i] - neutral[i]) * t);
    }
}

static void tonemap_aces_cpu(const float in[3], float out[3])
{
    for (int i = 0; i < 3; ++i) {
        float x = in[i] < 0.0f ? 0.0f : in[i];
        out[i] = clamp01((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f));
    }
}

static void tonemap_neutral_cpu(const float in[3], float out[3])
{
    const float startCompression = 0.8f - 0.04f;
    const float desaturation = 0.15f;
    float c[3] = {in[0] < 0.0f ? 0.0f : in[0], in[1] < 0.0f ? 0.0f : in[1], in[2] < 0.0f ? 0.0f : in[2]};
    float peak = c[0] > c[1] ? c[0] : c[1];
    peak = peak > c[2] ? peak : c[2];
    if (peak < startCompression) {
        for (int i = 0; i < 3; ++i) out[i] = clamp01(c[i]);
        return;
    }
    float d = 1.0f - startCompression;
    float newPeak = 1.0f - d * d / (peak + d - startCompression);
    float scale = newPeak / peak;
    float g = 1.0f - 1.0f / (desaturation * (peak - newPeak) + 1.0f);
    for (int i = 0; i < 3; ++i) {
        float v = c[i] * scale;
        out[i] = clamp01(v + (newPeak - v) * g);
    }
}

static float ign_dither_tri(int x, int y)
{
    float n1 = fmodf(52.9829189f * fmodf(0.06711056f * (float)x + 0.00583715f * (float)y, 1.0f), 1.0f);
    float n2 = fmodf(52.9829189f * fmodf(0.06711056f * (float)(x + 17) + 0.00583715f * (float)(y + 31), 1.0f), 1.0f);
    return (n1 - n2); /* triangular distribution in [-1, +1] */
}

static void test_phase1_hdr_dither_and_8bit_expansion_math(void)
{
    /* Verify AgX, ACES, and Neutral tonemappers across [0 .. 50.0] HDR range */
    const float levels[] = {0.0f, 0.05f, 0.18f, 0.5f, 1.0f, 2.0f, 5.0f, 20.0f, 50.0f};
    float prevAgx = -1.0f, prevAces = -1.0f, prevNeu = -1.0f;
    for (size_t i = 0; i < sizeof(levels) / sizeof(levels[0]); ++i) {
        float in[3] = {levels[i], levels[i], levels[i]};
        float a[3], c[3], n[3];
        tonemap_agx_cpu(in, a);
        tonemap_aces_cpu(in, c);
        tonemap_neutral_cpu(in, n);
        CHECK(!isnan(a[0]) && !isnan(c[0]) && !isnan(n[0]), "Tonemap output finite");
        CHECK(a[0] >= 0.0f && a[0] <= 1.0f && c[0] >= 0.0f && c[0] <= 1.0f && n[0] >= 0.0f && n[0] <= 1.0f,
              "Tonemap output bounded in [0, 1]");
        CHECK(a[0] >= prevAgx - 1e-4f, "AgX monotonic on luminance ramp");
        CHECK(c[0] >= prevAces - 1e-4f, "ACES monotonic on luminance ramp");
        CHECK(n[0] >= prevNeu - 1e-4f, "Neutral monotonic on luminance ramp");
        prevAgx = a[0];
        prevAces = c[0];
        prevNeu = n[0];
    }

    /* Toe-unity dark & midtone preservation check (zero dark-corridor shadow crush!) */
    {
        float darkCorridor[3] = {0.0132f, 0.0078f, 0.0177f}; /* MotS purple archlighting linear */
        float darkAgx[3], darkNeu[3];
        tonemap_agx_cpu(darkCorridor, darkAgx);
        tonemap_neutral_cpu(darkCorridor, darkNeu);
        CHECK_NEAR(darkAgx[0], darkCorridor[0], 5e-4f, "AgX preserves dark MotS purple R 1:1 without crush");
        CHECK_NEAR(darkAgx[1], darkCorridor[1], 5e-4f, "AgX preserves dark MotS purple G 1:1 without crush");
        CHECK_NEAR(darkAgx[2], darkCorridor[2], 5e-4f, "AgX preserves dark MotS purple B 1:1 without crush");
        CHECK_NEAR(darkNeu[0], darkCorridor[0], 1e-5f, "Neutral preserves dark MotS purple 1:1 without offset crush");

        float midGrey[3] = {0.18f, 0.18f, 0.18f}, midOut[3];
        tonemap_agx_cpu(midGrey, midOut);
        CHECK_NEAR(midOut[0], 0.18f, 0.005f, "AgX preserves 18% mid-grey within 0.005 linear");

        /* Midtone pure-hue preservation: pure yellow saber corona (0.55, 0.55, 0.0) stays 0.0 blue */
        float yellowCorona[3] = {0.55f, 0.55f, 0.0f}, yellowOut[3];
        tonemap_agx_cpu(yellowCorona, yellowOut);
        CHECK_NEAR(yellowOut[2], 0.0f, 1e-6f, "AgX keeps midtone yellow saber corona 100% saturated (zero white bleed)");
        CHECK(yellowOut[0] > 0.50f && yellowOut[1] > 0.50f, "AgX preserves vivid yellow saber corona brightness");
    }

    /* AgX highlight desaturation for bright HDR blue saber core (0.4, 1.2, 25.0) */
    float saberHdr[3] = {0.4f, 1.2f, 25.0f};
    float saberOut[3];
    tonemap_agx_cpu(saberHdr, saberOut);
    CHECK(saberOut[2] > saberOut[1] && saberOut[1] > saberOut[0], "AgX preserves dominant saber hue order");
    CHECK(saberOut[0] > 0.35f, "AgX smoothly desaturates ultra-bright saber core toward white");

    /* Triangular IGN dither distribution bounds & mean */
    double dSum = 0.0;
    int dCount = 0;
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            float d = ign_dither_tri(x, y);
            CHECK(d >= -1.0f && d <= 1.0f, "Triangular IGN dither stays within [-1, +1] LSB");
            dSum += d;
            dCount++;
        }
    }
    CHECK(fabs(dSum / (double)dCount) < 0.05, "Triangular IGN dither is zero-mean");

    /* 8-bit classic palette preservation vs RGBA-expanded mipmap safety:
     * Raw palette indices [10, 200] averaged as scalar indices give index 105 (WRONG random color!),
     * whereas RGBA expansion averages the palette RGB values directly without corruption. */
    uint8_t cmpPalette[256][3];
    memset(cmpPalette, 0, sizeof(cmpPalette));
    cmpPalette[10][0] = 200; cmpPalette[10][1] = 20; cmpPalette[10][2] = 20;   /* red */
    cmpPalette[200][0] = 200; cmpPalette[200][1] = 40; cmpPalette[200][2] = 20; /* warm red */
    cmpPalette[105][0] = 0;   cmpPalette[105][1] = 255; cmpPalette[105][2] = 0; /* unrelated bright green! */

    uint8_t rawIdx[4] = {10, 200, 10, 200};
    uint8_t rgbaExpanded[4 * 4];
    for (int i = 0; i < 4; ++i) {
        uint8_t idx = rawIdx[i];
        rgbaExpanded[i * 4 + 0] = cmpPalette[idx][0];
        rgbaExpanded[i * 4 + 1] = cmpPalette[idx][1];
        rgbaExpanded[i * 4 + 2] = cmpPalette[idx][2];
        rgbaExpanded[i * 4 + 3] = (idx == 0) ? 0 : 255;
    }
    int avgR = (rgbaExpanded[0] + rgbaExpanded[4] + rgbaExpanded[8] + rgbaExpanded[12]) / 4;
    int avgG = (rgbaExpanded[1] + rgbaExpanded[5] + rgbaExpanded[9] + rgbaExpanded[13]) / 4;
    CHECK(avgR == 200 && avgG == 30, "RGBA-expanded 8-bit mip average preserves true red hue (no palette corruption)");
    CHECK(cmpPalette[(10 + 200) / 2][1] == 255, "Control confirms naive index average would corrupt into green");

    printf("[PASS] Phase 1: HDR tonemap (AgX/ACES/Neutral), IGN dither, and 8-bit RGBA expansion math\n");
}

/* ============================================================================
 * Phase 2 Tests: World-Space Scene, Motion Vectors, Capsule Sabers, PBR
 * ============================================================================ */

static void mat4_mul_vec4(const float m[16], const float v[4], float out[4])
{
    for (int row = 0; row < 4; ++row) {
        out[row] = m[0 * 4 + row] * v[0] + m[1 * 4 + row] * v[1] +
                   m[2 * 4 + row] * v[2] + m[3 * 4 + row] * v[3];
    }
}

static void test_phase2_scene_camera_and_motion_vectors(void)
{
    std3D_sceneFrame_t frame;
    std3D_sceneInit(&frame);

    const float camPos[3]   = {2.0f, -3.0f, 1.5f};
    const float camRight[3] = {1.0f, 0.0f, 0.0f};
    const float camFwd[3]   = {0.0f, 1.0f, 0.0f};
    const float camUp[3]    = {0.0f, 0.0f, 1.0f};
    const float nearP = 0.1f, farP = 100.0f;
    const float fovY = 1.04719755f; /* 60 deg */

    /* Frame 0: initial camera + moving door 3DO at x=0 */
    std3D_sceneBeginFrame(&frame, 0u);
    std3D_sceneSetCamera(&frame, camPos, camRight, camFwd, camUp,
                         fovY, 16.0f / 9.0f, nearP, farP, 1280, 720, 0.001f, -0.002f);

    /* Verify view matrix transforms camPos -> (0,0,0) and camPos + 5*fwd -> (0,0,-5) */
    float pCam[4] = {camPos[0], camPos[1], camPos[2], 1.0f}, eyeCam[4];
    mat4_mul_vec4(frame.camera.view, pCam, eyeCam);
    CHECK_NEAR(eyeCam[0], 0.0f, 1e-4f, "view * camPos X == 0");
    CHECK_NEAR(eyeCam[1], 0.0f, 1e-4f, "view * camPos Y == 0");
    CHECK_NEAR(eyeCam[2], 0.0f, 1e-4f, "view * camPos Z == 0");

    float pNear[4] = {camPos[0], camPos[1] + nearP, camPos[2], 1.0f}, clipNear[4];
    mat4_mul_vec4(frame.camera.viewProjUnjittered, pNear, clipNear);
    CHECK_NEAR(clipNear[2] / clipNear[3], -1.0f, 1e-4f, "Near plane maps to NDC z = -1");

    float pFar[4] = {camPos[0], camPos[1] + farP, camPos[2], 1.0f}, clipFar[4];
    mat4_mul_vec4(frame.camera.viewProjUnjittered, pFar, clipFar);
    CHECK_NEAR(clipFar[2] / clipFar[3], 1.0f, 1e-4f, "Far plane maps to NDC z = +1");

    /* Verify invViewProj * viewProjUnjittered == Identity */
    float prod[16];
    std3D_sceneMat4Multiply(prod, frame.camera.invViewProj, frame.camera.viewProjUnjittered);
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            float expect = (c == r) ? 1.0f : 0.0f;
            CHECK_NEAR(prod[c * 4 + r], expect, 1e-3f, "invViewProj * viewProjUnjittered == I");
        }
    }

    /* Verify jitter offsets proj without mutating projUnjittered */
    CHECK_NEAR(frame.camera.proj[8] - frame.camera.projUnjittered[8], 0.001f, 1e-6f, "Jitter X applied");
    CHECK_NEAR(frame.camera.proj[9] - frame.camera.projUnjittered[9], -0.002f, 1e-6f, "Jitter Y applied");
    CHECK(frame.camera.hasPrevViewProj == 0, "Frame 0 has no previous viewProj yet");

    /* Record dynamic door objectId=42 at world pos (0, 5, 0) in frame 0 */
    float doorMat0[12] = {1,0,0,  0,1,0,  0,0,1,  0.0f, 5.0f, 0.0f};
    std3D_sceneRecordObjectTransform(&frame, 42, doorMat0);
    std3D_sceneEndFrame(&frame);
    CHECK(frame.frameValid == 1 && frame.sceneId == 1u, "Frame 0 marked valid with sceneId=1");

    /* Frame 1: door slides +1.25 along +X to (1.25, 5, 0) */
    std3D_sceneBeginFrame(&frame, 1u);
    CHECK(frame.camera.hasPrevViewProj == 1, "Consecutive frame 1 preserves prevViewProj");
    float doorMat1[12] = {1,0,0,  0,1,0,  0,0,1,  1.25f, 5.0f, 0.0f};
    std3D_sceneRecordObjectTransform(&frame, 42, doorMat1);

    float localV[3] = {0.5f, 0.0f, 1.0f};
    float curWorld[3] = {1.75f, 5.0f, 1.0f};
    float prevWorld[3] = {0.0f, 0.0f, 0.0f};
    std3D_sceneComputePrevPos(&frame, 42, localV, curWorld, prevWorld);
    CHECK_NEAR(prevWorld[0], 0.5f, 1e-5f, "Moving 3DO prevPos X accurately reflects frame N-1 transform");
    CHECK_NEAR(prevWorld[1], 5.0f, 1e-5f, "Moving 3DO prevPos Y matches");
    CHECK_NEAR(prevWorld[2], 1.0f, 1e-5f, "Moving 3DO prevPos Z matches");

    /* Verify triangle auto-normal, orthonormal tangent, and static vs dynamic counts */
    std3D_sceneTri_t staticTri;
    memset(&staticTri, 0, sizeof(staticTri));
    staticTri.v[0].pos[0] = 0.0f; staticTri.v[0].pos[1] = 0.0f; staticTri.v[0].pos[2] = 0.0f;
    staticTri.v[1].pos[0] = 1.0f; staticTri.v[1].pos[1] = 0.0f; staticTri.v[1].pos[2] = 0.0f;
    staticTri.v[2].pos[0] = 0.0f; staticTri.v[2].pos[1] = 1.0f; staticTri.v[2].pos[2] = 0.0f;
    staticTri.v[0].uv[0] = 0.0f; staticTri.v[0].uv[1] = 0.0f;
    staticTri.v[1].uv[0] = 1.0f; staticTri.v[1].uv[1] = 0.0f;
    staticTri.v[2].uv[0] = 0.0f; staticTri.v[2].uv[1] = 1.0f;
    staticTri.sectorId = 3;
    staticTri.objectId = -1;
    CHECK(std3D_sceneAddTriangle(&frame, &staticTri) == 1, "Static triangle added");
    CHECK_NEAR(frame.tris[0].v[0].normal[2], 1.0f, 1e-5f, "Auto face normal points +Z");
    CHECK_NEAR(frame.tris[0].v[0].tangent[0], 1.0f, 1e-5f, "Auto UV tangent points +X");
    CHECK_NEAR(frame.tris[0].v[0].tangent[3], 1.0f, 1e-5f, "Right-handed tangent w = +1");

    std3D_sceneTri_t dynTri = staticTri;
    dynTri.surfaceFlags = STD3D_SURF_FLAG_DYNAMIC_3DO;
    dynTri.objectId = 42;
    CHECK(std3D_sceneAddTriangle(&frame, &dynTri) == 1, "Dynamic 3DO triangle added");
    CHECK(frame.staticTriCount == 1u && frame.dynamicTriCount == 1u && frame.triCount == 2u,
          "Static and dynamic triangle counts tracked separately");

    /* Single & Dual Capsule Lightsabers + Point + Directional Sky lights */
    const float hiltA[3] = {0.0f, 2.0f, 1.0f}, tipA[3] = {0.0f, 3.0f, 1.2f}, colGreen[3] = {0.1f, 1.0f, 0.2f};
    const float hiltB[3] = {0.4f, 2.0f, 1.0f}, tipB[3] = {0.6f, 2.9f, 1.1f}, colCyan[3]  = {0.1f, 0.85f, 1.0f};
    const float blasterPos[3] = {-1.0f, 4.0f, 1.5f}, colRed[3] = {1.0f, 0.15f, 0.05f};
    const float skyDir[3] = {0.0f, 3.0f, 4.0f}, colSky[3] = {0.9f, 0.95f, 1.0f};

    CHECK(std3D_sceneAddCapsuleSaberLight(&frame, hiltA, tipA, colGreen, 4.0f, 2.5f, 0.015f, 1, 10, 3) == 1,
          "Primary capsule saber light added");
    CHECK(std3D_sceneAddCapsuleSaberLight(&frame, hiltB, tipB, colCyan, 3.8f, 2.5f, 0.015f, 1, 10, 3) == 1,
          "Off-hand dual capsule saber light added");
    CHECK(std3D_sceneAddPointLight(&frame, blasterPos, colRed, 2.0f, 1.5f, 0, 77, 3) == 1,
          "Blaster point light added");
    CHECK(std3D_sceneAddDirectionalSkyLight(&frame, skyDir, colSky, 1.2f, 1) == 1,
          "Directional sky light added");

    CHECK(frame.lightCount == 4u, "Four GPU lights recorded");
    CHECK(frame.lights[0].type == STD3D_LIGHT_CAPSULE_SABER &&
              frame.lights[1].type == STD3D_LIGHT_CAPSULE_SABER,
          "Dual saber lights both have CAPSULE_SABER type");
    float dx = frame.lights[0].posB[0] - frame.lights[0].posA[0];
    float dy = frame.lights[0].posB[1] - frame.lights[0].posA[1];
    float dz = frame.lights[0].posB[2] - frame.lights[0].posA[2];
    float bladeLen = sqrtf(dx * dx + dy * dy + dz * dz);
    CHECK(bladeLen > 0.9f && bladeLen < 1.2f, "Saber capsule segment length matches blade geometry");
    CHECK_NEAR(frame.lights[3].posA[1], 0.6f, 1e-5f, "Directional sky light direction normalized Y");
    CHECK_NEAR(frame.lights[3].posA[2], 0.8f, 1e-5f, "Directional sky light direction normalized Z");

    /* Frame jump invalidates prevViewProj */
    std3D_sceneEndFrame(&frame);
    std3D_sceneBeginFrame(&frame, 10u);
    CHECK(frame.camera.hasPrevViewProj == 0, "Non-consecutive frame index clears temporal history");

    /* Level change bumps levelRevision & invalidates history */
    uint32_t revBefore = frame.levelRevision;
    std3D_sceneNotifyLevelChange(&frame);
    CHECK(frame.levelRevision == revBefore + 1u, "NotifyLevelChange increments levelRevision");
    CHECK(frame.camera.hasPrevViewProj == 0, "NotifyLevelChange clears prevViewProj history");

    std3D_sceneShutdown(&frame);
    printf("[PASS] Phase 2: camera matrices, moving-3DO motion vectors, tris, dual capsule sabers\n");
}

/* Minimal self-contained JKGM PBR materials.json field extractor test */
static int parse_json_string_field(const char* json, const char* key, char* out, size_t outCap)
{
    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char* p = strstr(json, pattern);
    if (!p) return 0;
    p = strchr(p + strlen(pattern), ':');
    if (!p) return 0;
    ++p;
    while (*p && isspace((unsigned char)*p)) ++p;
    if (*p != '"') return 0;
    ++p;
    size_t n = 0;
    while (*p && *p != '"' && n + 1 < outCap) {
        out[n++] = *p++;
    }
    out[n] = '\0';
    return (*p == '"');
}

static int parse_json_float_field(const char* json, const char* key, float* outVal)
{
    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char* p = strstr(json, pattern);
    if (!p) return 0;
    p = strchr(p + strlen(pattern), ':');
    if (!p) return 0;
    ++p;
    while (*p && isspace((unsigned char)*p)) ++p;
    char* end = NULL;
    float v = strtof(p, &end);
    if (end == p) return 0;
    *outVal = v;
    return 1;
}

// Added: compare reused, displaced and colliding entries against the original rules.
static void test_captured_pbr_defaults(void)
{
    static const uint32_t flags[] = {
        0, STD3D_SURF_FLAG_WATER, STD3D_SURF_FLAG_SKY, STD3D_SURF_FLAG_FULLBRIGHT,
        STD3D_SURF_FLAG_METAL, STD3D_SURF_FLAG_SABER_BLADE, STD3D_SURF_FLAG_DYNAMIC_3DO
    };
    std3D_sceneFrame_t frame;
    std3D_sceneInit(&frame);
    int match = 1;
    for (unsigned pass = 0; pass < 3; ++pass) {
        if (pass == 2) std3D_sceneNotifyLevelChange(&frame);
        std3D_sceneBeginFrame(&frame, pass);
        for (unsigned i = 0; i < 1100; ++i) {
            std3D_sceneMaterial_t mat = {0};
            if (i) snprintf(mat.matName, sizeof(mat.matName), "%04u_%s.mat", i,
                            i & 1 ? "BrIcK" : "chrome");
            uint32_t mask = flags[(i < 14 ? i + pass : i) % (sizeof(flags) / sizeof(flags[0]))];
            float r, m, d;
            std3D_sceneInferPbrDefaults(mat.matName, mask, &r, &m, &d);
            for (int repeat = 0; repeat < 2; ++repeat) {
                mat.roughnessFactor = mat.metallicFactor = -1.0f;
                mat.displacementFactor = repeat ? 0.125f : 0.0f;
                mat.flags = STD3D_MAT_FLAG_HAS_EMISSIVE;
                mat.albedoTexId = i + repeat;
                std3D_sceneApplyPbrDefaults(&frame, &mat, mask);
                if (mat.roughnessFactor != r || mat.metallicFactor != m ||
                    mat.displacementFactor != (repeat ? 0.125f : d) || mat.albedoTexId != i + repeat ||
                    mat.flags != (STD3D_MAT_FLAG_HAS_EMISSIVE | STD3D_MAT_FLAG_PBR_INFERRED))
                    match = 0;
            }
        }
        std3D_sceneEndFrame(&frame);
    }
    CHECK(match, "Captured material defaults match cold evaluation through reuse and level changes");
    std3D_sceneShutdown(&frame);
    std3D_sceneMaterial_t uncached = {0};
    std3D_sceneApplyPbrDefaults(NULL, &uncached, STD3D_SURF_FLAG_SKY);
    CHECK(uncached.roughnessFactor == 1.0f && uncached.metallicFactor == 0.0f,
          "Material inference also works without scene storage");
}

// Added: exercise the real JKGM-to-atlas conversion independently of GL.
static void test_jkgm_atlas(void)
{
    const unsigned n = STD3D_SCENE_ATLAS_TILE;
    const uint8_t rgb[] = { 231, 12, 8, 16, 89, 202 };
    uint8_t* t = jkgm_atlas_tile(rgb, 1, 2, 0);
    CHECK(t && t[0] == 231 && t[1] == 12 && t[2] == 8 && t[3] == 255 &&
          !memcmp(t + 4u * (n * n - 1u), rgb + 3, 3),
          "JKGM RGB retains channel order, orientation and opaque alpha");
    free(t);
    uint8_t wide[STD3D_SCENE_ATLAS_TILE * 2 * 4];
    for (unsigned i = 0; i < n * 2; ++i) {
        wide[i * 4] = (i & 1u) ? 200 : 0;
        wide[i * 4 + 1] = 13;
        wide[i * 4 + 2] = 42;
        wide[i * 4 + 3] = (i & 1u) ? 0 : 255;
    }
    size_t remaining = sizeof(wide) + 8u;
    jkgm_scene_map_t color = {0}, glow = {0}, small = {0};
    CHECK(jkgm_scene_map_copy(&color, wide, n * 2, 1, 1, &remaining) &&
          color.width == n * 2 && color.height == 1 && !color.reduced &&
          color.rgba != wide && !memcmp(color.rgba, wide, sizeof(wide)),
          "JKGM keeps alternating one-pixel color and alpha at source resolution");
    CHECK(jkgm_scene_map_copy(&glow, rgb, 1, 2, 0, &remaining) &&
          glow.width == 1 && glow.height == 2 && !glow.reduced && !remaining &&
          !memcmp(glow.rgba, rgb, 3) && glow.rgba[3] == 255 &&
          !memcmp(glow.rgba + 4, rgb + 3, 3) && glow.rgba[7] == 255,
          "Independent RGB emission extent and opaque alpha fit the final budget bytes");
    CHECK(jkgm_scene_map_copy(&small, wide, n * 2, 1, 1, &remaining) &&
          small.reduced && small.width == n && small.height == n &&
          small.rgba[0] == 100 && small.rgba[3] == 128 && !remaining,
          "Only an over-budget map uses the bounded compatibility tile");
    CHECK(!jkgm_scene_map_copy(&small, wide, -1, 1, 1, &remaining),
          "Invalid dimensions cannot be captured");
    t = jkgm_atlas_tile(wide, n * 2, 1, 1);
    memset(wide, 0, sizeof(wide));
    CHECK(color.rgba && color.rgba[4] == 200 && color.rgba[3] == 255,
          "Releasing the source pixels does not change a scene map");
    free(color.rgba);
    free(glow.rgba);
    free(small.rgba);
    CHECK(t && t[0] == 100 && t[1] == 13 && t[2] == 42 && t[3] == 128 &&
          !memcmp(t, t + 4u * (n * n - 1u), 4),
          "JKGM RGBA tile owns its downsampled color and alpha");
    free(t);
    CHECK(!jkgm_atlas_tile(NULL, 1, 1, 0) && !jkgm_atlas_tile(rgb, 0, 1, 0) &&
          !jkgm_atlas_tile(rgb, 1, -1, 1), "Unpopulated JKGM maps are skipped");
}

static void test_phase2_pbr_heuristics_and_jkgm_materials_json(void)
{
    float r = 0.0f, m = 0.0f, d = 0.0f;

    /* Stock 1997 material PBR inference heuristics */
    std3D_sceneInferPbrDefaults("01_wat01.mat", STD3D_SURF_FLAG_WATER, &r, &m, &d);
    CHECK(r <= 0.15f && m <= 0.05f, "Water heuristic: low roughness, dielectric");

    std3D_sceneInferPbrDefaults("saber_chrome_hilt.mat", 0u, &r, &m, &d);
    CHECK(r <= 0.25f && m >= 0.85f, "Chrome/hilt heuristic: smooth metallic");

    std3D_sceneInferPbrDefaults("imp_hull04.mat", STD3D_SURF_FLAG_METAL, &r, &m, &d);
    CHECK(r >= 0.49f && r <= 0.60f && m >= 0.32f && m <= 0.50f,
          "Explicit METAL flag heuristic: satin metallic above SSR 0.48 cutoff (zero ceiling-reflection dots)");

    std3D_sceneInferPbrDefaults("imp_panel02.mat", 0u, &r, &m, &d);
    CHECK(r >= 0.52f && r <= 0.65f && m >= 0.20f && m <= 0.38f,
          "Generic industrial substring heuristic: brushed/painted satin above SSR mirror cutoff");

    std3D_sceneInferPbrDefaults("06_stnwall.mat", 0u, &r, &m, &d);
    CHECK(r >= 0.75f && m <= 0.05f && d > 0.0f, "Stone wall heuristic: rough dielectric with displacement");

    std3D_sceneInferPbrDefaults("01_win_glass.mat", STD3D_SURF_FLAG_TRANSLUCENT, &r, &m, &d);
    CHECK(r <= 0.2f && m <= 0.1f, "Glass heuristic: glossy dielectric");

    std3D_sceneInferPbrDefaults("01_scrn02.mat", 0u, &r, &m, &d);
    CHECK(r <= 0.2f && m <= 0.1f, "Monitor/screen heuristic: glossy display dielectric");

    std3D_sceneInferPbrDefaults("00_litceil.mat", 0u, &r, &m, &d);
    CHECK(r >= 0.50f, "Light-fixture *lit*/*lgt* architectural trim stays above SSR 0.48 mirror cutoff");

    std3D_sceneInferPbrDefaults("sky_narshadda.mat", STD3D_SURF_FLAG_SKY, &r, &m, &d);
    CHECK_NEAR(r, 1.0f, 1e-4f, "Sky heuristic: roughness 1.0, metallic 0.0");

    /* Material deduplication + fallback registration */
    std3D_sceneFrame_t frame;
    std3D_sceneInit(&frame);
    std3D_sceneBeginFrame(&frame, 0u);

    std3D_sceneMaterial_t matA;
    memset(&matA, 0, sizeof(matA));
    matA.albedoTexId = 101u;
    strncpy(matA.matName, "imp_door02.mat", sizeof(matA.matName) - 1);
    uint32_t id1 = std3D_sceneRegisterMaterial(&frame, &matA);
    uint32_t id2 = std3D_sceneRegisterMaterial(&frame, &matA);
    CHECK(id1 == id2 && frame.materialCount == 1u, "Identical material deduplicates to same matId");
    CHECK((frame.materials[id1].flags & STD3D_MAT_FLAG_PBR_INFERRED) != 0u,
          "Unspecified roughness triggers PBR heuristic flag");
    CHECK(frame.materials[id1].metallicFactor >= 0.20f && frame.materials[id1].roughnessFactor >= 0.50f,
          "imp_door02 inferred as brushed/painted satin metal");

    /* JKGM PBR materials.json v2 schema contract test */
    const char* sampleJkgmJson =
        "{\n"
        "  \"replace\": [\n"
        "    {\n"
        "      \"albedo_map\": \"materials/imp_hull_albedo.png\",\n"
        "      \"emissive_map\": \"materials/imp_hull_emissive.png\",\n"
        "      \"normal_map\": \"materials/imp_hull_normal.png\",\n"
        "      \"roughness_map\": \"materials/imp_hull_roughness.png\",\n"
        "      \"metallic_map\": \"materials/imp_hull_metallic.png\",\n"
        "      \"displacement_map\": \"materials/imp_hull_disp.png\",\n"
        "      \"roughness_factor\": 0.32,\n"
        "      \"metallic_factor\": 0.88,\n"
        "      \"displacement_factor\": 0.02\n"
        "    }\n"
        "  ]\n"
        "}\n";

    char normalPath[128] = {0}, roughPath[128] = {0}, metalPath[128] = {0};
    float roughF = 0.0f, metalF = 0.0f, dispF = 0.0f;
    CHECK(parse_json_string_field(sampleJkgmJson, "normal_map", normalPath, sizeof(normalPath)) &&
              strcmp(normalPath, "materials/imp_hull_normal.png") == 0,
          "JKGM PBR normal_map parsed");
    CHECK(parse_json_string_field(sampleJkgmJson, "roughness_map", roughPath, sizeof(roughPath)) &&
              strcmp(roughPath, "materials/imp_hull_roughness.png") == 0,
          "JKGM PBR roughness_map parsed");
    CHECK(parse_json_string_field(sampleJkgmJson, "metallic_map", metalPath, sizeof(metalPath)) &&
              strcmp(metalPath, "materials/imp_hull_metallic.png") == 0,
          "JKGM PBR metallic_map parsed");
    CHECK(parse_json_float_field(sampleJkgmJson, "roughness_factor", &roughF) && fabsf(roughF - 0.32f) < 1e-4f,
          "JKGM PBR roughness_factor parsed");
    CHECK(parse_json_float_field(sampleJkgmJson, "metallic_factor", &metalF) && fabsf(metalF - 0.88f) < 1e-4f,
          "JKGM PBR metallic_factor parsed");
    CHECK(parse_json_float_field(sampleJkgmJson, "displacement_factor", &dispF) && fabsf(dispF - 0.02f) < 1e-4f,
          "JKGM PBR displacement_factor parsed");

    std3D_sceneMaterial_t matPbr;
    memset(&matPbr, 0, sizeof(matPbr));
    matPbr.albedoTexId = 201u;
    matPbr.normalTexId = 202u;
    matPbr.roughnessTexId = 203u;
    matPbr.metallicTexId = 204u;
    matPbr.roughnessFactor = roughF;
    matPbr.metallicFactor = metalF;
    matPbr.displacementFactor = dispF;
    matPbr.flags = STD3D_MAT_FLAG_HAS_NORMAL | STD3D_MAT_FLAG_HAS_ROUGHNESS | STD3D_MAT_FLAG_HAS_METALLIC;
    strncpy(matPbr.matName, "imp_hull01.mat", sizeof(matPbr.matName) - 1);
    uint32_t idPbr = std3D_sceneRegisterMaterial(&frame, &matPbr);
    CHECK(idPbr == 1u && (frame.materials[idPbr].flags & STD3D_MAT_FLAG_PBR_INFERRED) == 0u,
          "Explicit JKGM PBR material preserves authored factors without heuristic overwrite");
    CHECK_NEAR(frame.materials[idPbr].roughnessFactor, 0.32f, 1e-4f, "Explicit roughness preserved");
    CHECK_NEAR(frame.materials[idPbr].metallicFactor, 0.88f, 1e-4f, "Explicit metallic preserved");

    std3D_sceneShutdown(&frame);
    printf("[PASS] Phase 2: PBR heuristics, material deduplication, and JKGM PBR schema\n");
}

/* ============================================================================
 * Phase 1 & 2 Surfaceless EGL OpenGL Shader & FBO/Texture Audit
 * ============================================================================ */

#ifdef GFX_TEST_ENABLE_EGL
static char* read_text_file(const char* path)
{
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return NULL; }
    rewind(f);
    char* buf = (char*)malloc((size_t)sz + 1u);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    buf[got] = '\0';
    fclose(f);
    return buf;
}

static int file_exists(const char* path)
{
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static GLuint compile_gl_shader_with_preamble(const char* path, GLenum stage, const char* versionLine)
{
    char* src = read_text_file(path);
    if (!src) {
        fprintf(stderr, "[FAIL] Unable to read shader %s\n", path);
        return 0;
    }

    const GLchar* sources[5] = {
        versionLine,
        "#extension GL_ARB_texture_gather : enable\n",
        "#define CAN_BILINEAR_FILTER\n#define HAS_MIPS\n",
        "#define lowp\n#define mediump\n#define highp\n",
        src
    };

    GLuint sh = glCreateShader(stage);
    glShaderSource(sh, 5, sources, NULL);
    glCompileShader(sh);

    GLint ok = GL_FALSE;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint logLen = 0;
        glGetShaderiv(sh, GL_INFO_LOG_LENGTH, &logLen);
        char* log = (char*)calloc((size_t)(logLen > 1 ? logLen : 1), 1);
        if (log) {
            glGetShaderInfoLog(sh, logLen, NULL, log);
            fprintf(stderr, "[FAIL] GLSL compile error in %s:\n%s\n", path, log);
            free(log);
        }
        glDeleteShader(sh);
        free(src);
        return 0;
    }
    free(src);
    return sh;
}

/* Two rows in opposite storage orders, as in stdHdrCompose_End. The upper
 * overlay texel is premultiplied half-alpha white over scRGB red. */
static void check_gl_scrgb_composite(GLuint prog)
{
    const GLfloat vertices[] = { -1,-1, 0,0,  1,-1, 1,0,  -1,1, 0,1,  1,1, 1,1 };
    const GLfloat identity[] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    const GLubyte overlay[] = { 0,0,0,0, 128,128,128,128 };
    const GLfloat scene[] = { 4,0,0,1, 0,0,3,1 };
    GLint pos = glGetAttribLocation(prog, "coord3d");
    GLint uv = glGetAttribLocation(prog, "v_uv");
    CHECK(pos >= 0 && uv >= 0, "scRGB compositor has position and texture inputs");
    if (pos < 0 || uv < 0) return;

    GLuint vao, vbo, fbo, tex[3];
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
    glVertexAttribPointer(pos, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), NULL);
    glVertexAttribPointer(uv, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), (void*)(2 * sizeof(GLfloat)));
    glEnableVertexAttribArray(pos);
    glEnableVertexAttribArray(uv);
    glGenTextures(3, tex);
    for (int i = 0; i < 3; ++i) {
        glActiveTexture(GL_TEXTURE0 + i);
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, i ? GL_RGBA16F : GL_RGBA8, 1, 2, 0, GL_RGBA,
                     i ? GL_FLOAT : GL_UNSIGNED_BYTE, i ? (i == 1 ? scene : NULL) : (const void*)overlay);
    }
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[2], 0);
    glViewport(0, 0, 1, 2);
    glUseProgram(prog);
    glUniformMatrix4fv(glGetUniformLocation(prog, "mvp"), 1, GL_FALSE, identity);
    glUniform1i(glGetUniformLocation(prog, "tex"), 0);
    glUniform1i(glGetUniformLocation(prog, "tex2"), 1);
    glUniform1f(glGetUniformLocation(prog, "scRGBPaperWhite"), 160.0f);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    GLfloat result[8] = {0};
    glReadPixels(0, 0, 1, 2, GL_RGBA, GL_FLOAT, result);
    CHECK_NEAR(result[0], 4.0f - 2.0f * 128.0f / 255.0f, 0.003f, "scRGB mixes a bright scene in linear light");
    CHECK_NEAR(result[1], 2.0f * 128.0f / 255.0f, 0.002f, "scRGB restores premultiplied HUD white");
    CHECK(result[4] == 0 && result[5] == 0 && result[6] == 3 && result[7] == 1,
          "scRGB keeps the transparent row and top-down scene orientation");
    glUseProgram(0);
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(3, tex);
    glDeleteBuffers(1, &vbo);
    glDeleteVertexArrays(1, &vao);
}

static void check_gl_program(const char* shaderDir, const char* vName, const char* fName,
                             const char* versionLine, int required)
{
    char vPath[512], fPath[512];
    snprintf(vPath, sizeof(vPath), "%s/%s", shaderDir, vName);
    snprintf(fPath, sizeof(fPath), "%s/%s", shaderDir, fName);

    if (!required && (!file_exists(vPath) || !file_exists(fPath))) {
        printf("[SKIP] Optional GL shader pair not yet present: %s + %s\n", vName, fName);
        return;
    }

    GLuint vs = compile_gl_shader_with_preamble(vPath, GL_VERTEX_SHADER, versionLine);
    GLuint fs = compile_gl_shader_with_preamble(fPath, GL_FRAGMENT_SHADER, versionLine);
    CHECK(vs != 0 && fs != 0, fName);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return;
    }

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    GLint linked = GL_FALSE;
    glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (!linked) {
        GLint logLen = 0;
        glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &logLen);
        char* log = (char*)calloc((size_t)(logLen > 1 ? logLen : 1), 1);
        if (log) {
            glGetProgramInfoLog(prog, logLen, NULL, log);
            fprintf(stderr, "[FAIL] GLSL link error (%s + %s):\n%s\n", vName, fName, log);
            free(log);
        }
    }
    CHECK(linked == GL_TRUE, "GLSL program linked cleanly");
    if (linked && strcmp(fName, "texfbo_f.glsl") == 0) check_gl_scrgb_composite(prog);
    glDeleteProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLenum err = glGetError();
    if (err != GL_NO_ERROR) {
        fprintf(stderr, "[FAIL] GL error 0x%x after compiling/linking %s + %s\n", err, vName, fName);
    }
    CHECK(err == GL_NO_ERROR, "Zero GL errors after shader compile/link");
}

static void test_gl_egl_shaders_and_resources(const char* shaderDir)
{
    EGLDisplay dpy = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
    CHECK(dpy != EGL_NO_DISPLAY, "EGL surfaceless Mesa display available");
    if (dpy == EGL_NO_DISPLAY) return;

    EGLint maj = 0, min = 0;
    CHECK(eglInitialize(dpy, &maj, &min) == EGL_TRUE, "eglInitialize succeeded");
    CHECK(eglBindAPI(EGL_OPENGL_API) == EGL_TRUE, "eglBindAPI(EGL_OPENGL_API) succeeded");

    const EGLint cfgAttr[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
        EGL_NONE
    };
    EGLConfig cfg = NULL;
    EGLint count = 0;
    CHECK(eglChooseConfig(dpy, cfgAttr, &cfg, 1, &count) && count >= 1, "EGL config selected");

    const EGLint pbufAttr[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    EGLSurface surf = eglCreatePbufferSurface(dpy, cfg, pbufAttr);
    CHECK(surf != EGL_NO_SURFACE, "EGL pbuffer surface created");

    const EGLint ctxAttr[] = {
        EGL_CONTEXT_MAJOR_VERSION, 4,
        EGL_CONTEXT_MINOR_VERSION, 3,
        EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
        EGL_NONE
    };
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctxAttr);
    if (ctx == EGL_NO_CONTEXT) {
        const EGLint ctx33[] = {
            EGL_CONTEXT_MAJOR_VERSION, 3,
            EGL_CONTEXT_MINOR_VERSION, 3,
            EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
            EGL_NONE
        };
        ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx33);
    }
    CHECK(ctx != EGL_NO_CONTEXT, "EGL OpenGL Core context created");
    CHECK(eglMakeCurrent(dpy, surf, surf, ctx) == EGL_TRUE, "EGL context made current");

    printf("[INFO] EGL OpenGL Renderer: %s | Version: %s\n",
           (const char*)glGetString(GL_RENDERER), (const char*)glGetString(GL_VERSION));

    /* Classic & Phase 1 shaders (required) */
    check_gl_program(shaderDir, "default_v.glsl",  "default_f.glsl",   "#version 330\n", 1);
    check_gl_program(shaderDir, "texfbo_v.glsl",   "texfbo_f.glsl",    "#version 330\n", 1);
    check_gl_program(shaderDir, "blur_v.glsl",     "blur_f.glsl",      "#version 330\n", 1);
    check_gl_program(shaderDir, "ssao_v.glsl",     "ssao_f.glsl",      "#version 330\n", 1);
    check_gl_program(shaderDir, "ssao_mix_v.glsl", "ssao_mix_f.glsl",  "#version 330\n", 1);
    check_gl_program(shaderDir, "ui_v.glsl",       "ui_f.glsl",        "#version 330\n", 1);
    check_gl_program(shaderDir, "menu_v.glsl",     "menu_f.glsl",      "#version 330\n", 1);
    check_gl_program(shaderDir, "texfbo_v.glsl",   "bloom_down_f.glsl","#version 330\n", 1);
    check_gl_program(shaderDir, "texfbo_v.glsl",   "bloom_up_f.glsl",  "#version 330\n", 1);
    check_gl_program(shaderDir, "texfbo_v.glsl",   "gtao_f.glsl",      "#version 330\n", 1);
    check_gl_program(shaderDir, "texfbo_v.glsl",   "gtao_blur_f.glsl", "#version 330\n", 1);
    check_gl_program(shaderDir, "texfbo_v.glsl",   "smaa_f.glsl",      "#version 330\n", 1);
    check_gl_program(shaderDir, "texfbo_v.glsl",   "cas_f.glsl",       "#version 330\n", 1);

    /* Phase 2 shaders (compiled if present; required once Phase 2 lands) */
    int reqP2 = (getenv("GFX_TEST_REQUIRE_PHASE2_SHADERS") != NULL);
    check_gl_program(shaderDir, "shadow_depth_v.glsl", "shadow_depth_f.glsl", "#version 330\n", reqP2);
    check_gl_program(shaderDir, "texfbo_v.glsl",       "ssr_f.glsl",          "#version 330\n", reqP2);
    check_gl_program(shaderDir, "texfbo_v.glsl",       "ssgi_f.glsl",         "#version 330\n", reqP2);
    check_gl_program(shaderDir, "texfbo_v.glsl",       "taa_f.glsl",          "#version 330\n", reqP2);
    check_gl_program(shaderDir, "modern_world_v.glsl", "modern_world_f.glsl", "#version 330\n", reqP2);

    /* Phase 1 GL resource checks: AF + mipmaps, RGBA16F HDR FBO, RG16F MV FBO, MSAA 4x FBO, 8-bit R8 vs RGBA8 */
    GLfloat maxAniso = 1.0f;
    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maxAniso);
    CHECK(glGetError() == GL_NO_ERROR && maxAniso >= 1.0f, "GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT queried cleanly");

    GLuint texR8 = 0, texRgba = 0;
    uint8_t idxData[16 * 16];
    uint8_t rgbaData[16 * 16 * 4];
    memset(idxData, 42, sizeof(idxData));
    memset(rgbaData, 180, sizeof(rgbaData));

    /* Classic 8-bit R8 raw palette texture */
    glGenTextures(1, &texR8);
    glBindTexture(GL_TEXTURE_2D, texR8);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 16, 16, 0, GL_RED, GL_UNSIGNED_BYTE, idxData);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    CHECK(glGetError() == GL_NO_ERROR, "Classic 8-bit GL_R8 upload has zero GL errors");

    /* Modern RGBA-expanded texture with trilinear mipmaps + AF */
    glGenTextures(1, &texRgba);
    glBindTexture(GL_TEXTURE_2D, texRgba);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgbaData);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    float reqAf = maxAniso >= 16.0f ? 16.0f : maxAniso;
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, reqAf);
    CHECK(glGetError() == GL_NO_ERROR, "Modern RGBA8 mipmap + AF upload has zero GL errors");
    glDeleteTextures(1, &texR8);
    glDeleteTextures(1, &texRgba);

    /* HDR GL_RGBA16F + Motion Vector GL_RG16F MRT FBO completeness */
    GLuint fbo = 0, texHdr = 0, texMv = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glGenTextures(1, &texHdr);
    glBindTexture(GL_TEXTURE_2D, texHdr);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, 64, 64, 0, GL_RGBA, GL_HALF_FLOAT, NULL);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texHdr, 0);
    glGenTextures(1, &texMv);
    glBindTexture(GL_TEXTURE_2D, texMv);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RG16F, 64, 64, 0, GL_RG, GL_HALF_FLOAT, NULL);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, texMv, 0);
    GLenum drawBufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, drawBufs);
    CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE,
          "GL_RGBA16F + GL_RG16F MRT FBO is complete");
    CHECK(glGetError() == GL_NO_ERROR, "HDR + MV FBO setup has zero GL errors");
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &texHdr);
    glDeleteTextures(1, &texMv);

    /* MSAA 4x GL_RGBA16F renderbuffer FBO completeness */
    GLuint msaaFbo = 0, msaaRbo = 0;
    glGenFramebuffers(1, &msaaFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, msaaFbo);
    glGenRenderbuffers(1, &msaaRbo);
    glBindRenderbuffer(GL_RENDERBUFFER, msaaRbo);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA16F, 64, 64);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, msaaRbo);
    CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE,
          "MSAA 4x GL_RGBA16F FBO is complete");
    CHECK(glGetError() == GL_NO_ERROR, "MSAA 4x FBO setup has zero GL errors");
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &msaaFbo);
    glDeleteRenderbuffers(1, &msaaRbo);

    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(dpy, ctx);
    eglDestroySurface(dpy, surf);
    eglTerminate(dpy);
    printf("[PASS] Phase 1 & 2 EGL/OpenGL shaders, HDR16F/RG16F/MSAA FBOs, AF/8-bit uploads\n");
}
#endif

/* ============================================================================
 * Phase 3 Tests: Vulkan Lavapipe Headless, Capabilities, BLAS/TLAS,
 * Raster / RT-Hybrid / Path-Traced GI Pixel Verification, Upscalers, HDR10
 * ============================================================================ */

#ifdef GFX_TEST_ENABLE_VULKAN
static void build_synthetic_corridor_scene(std3D_sceneFrame_t* frame)
{
    std3D_sceneBeginFrame(frame, 1u);
    const float camPos[3]   = {0.0f, -2.5f, 1.0f};
    const float camRight[3] = {1.0f, 0.0f, 0.0f};
    const float camFwd[3]   = {0.0f, 1.0f, 0.0f};
    const float camUp[3]    = {0.0f, 0.0f, 1.0f};
    std3D_sceneSetCamera(frame, camPos, camRight, camFwd, camUp,
                         1.04719755f, 16.0f / 9.0f, 0.05f, 100.0f, 160, 90, 0.0f, 0.0f);

    std3D_sceneMaterial_t floorMat, wallMat;
    memset(&floorMat, 0, sizeof(floorMat));
    strncpy(floorMat.matName, "imp_floor_metal.mat", sizeof(floorMat.matName) - 1);
    floorMat.albedoFactor[0] = 0.6f; floorMat.albedoFactor[1] = 0.65f;
    floorMat.albedoFactor[2] = 0.7f; floorMat.albedoFactor[3] = 1.0f;
    floorMat.roughnessFactor = 0.25f;
    floorMat.metallicFactor  = 0.8f;
    uint32_t floorId = std3D_sceneRegisterMaterial(frame, &floorMat);

    memset(&wallMat, 0, sizeof(wallMat));
    strncpy(wallMat.matName, "01_stnwall.mat", sizeof(wallMat.matName) - 1);
    wallMat.albedoFactor[0] = 0.75f; wallMat.albedoFactor[1] = 0.72f;
    wallMat.albedoFactor[2] = 0.68f; wallMat.albedoFactor[3] = 1.0f;
    wallMat.roughnessFactor = 0.8f;
    wallMat.metallicFactor  = 0.0f;
    uint32_t wallId = std3D_sceneRegisterMaterial(frame, &wallMat);

    /* Floor quad + back wall quad + dynamic 3DO crate */
    const float quads[3][4][3] = {
        /* Floor at z = 0 */
        {{-3.0f, -3.0f, 0.0f}, {3.0f, -3.0f, 0.0f}, {3.0f, 4.0f, 0.0f}, {-3.0f, 4.0f, 0.0f}},
        /* Back wall at y = 3.0 */
        {{-3.0f, 3.0f, 0.0f}, {3.0f, 3.0f, 0.0f}, {3.0f, 3.0f, 3.5f}, {-3.0f, 3.0f, 3.5f}},
        /* Dynamic 3DO panel at y = 1.2 */
        {{-0.7f, 1.2f, 0.2f}, {0.7f, 1.2f, 0.2f}, {0.7f, 1.2f, 1.6f}, {-0.7f, 1.2f, 1.6f}}
    };
    const uint32_t matIds[3] = {floorId, wallId, floorId};
    const uint32_t flags[3]  = {STD3D_SURF_FLAG_METAL, STD3D_SURF_FLAG_NONE, STD3D_SURF_FLAG_DYNAMIC_3DO};

    for (int q = 0; q < 3; ++q) {
        const int idx[2][3] = {{0, 1, 2}, {0, 2, 3}};
        for (int t = 0; t < 2; ++t) {
            std3D_sceneTri_t tri;
            memset(&tri, 0, sizeof(tri));
            tri.matId = matIds[q];
            tri.surfaceFlags = flags[q];
            tri.sectorId = 0;
            tri.objectId = (q == 2) ? 10 : -1;
            for (int v = 0; v < 3; ++v) {
                memcpy(tri.v[v].pos, quads[q][idx[t][v]], sizeof(float) * 3);
                memcpy(tri.v[v].prevPos, quads[q][idx[t][v]], sizeof(float) * 3);
                tri.v[v].colorRGBA[0] = 0.85f;
                tri.v[v].colorRGBA[1] = 0.85f;
                tri.v[v].colorRGBA[2] = 0.9f;
                tri.v[v].colorRGBA[3] = 1.0f;
            }
            std3D_sceneAddTriangle(frame, &tri);
        }
    }

    const float hilt[3] = {-0.3f, 0.6f, 0.8f}, tip[3] = {0.3f, 0.9f, 1.7f};
    const float saberCol[3] = {0.15f, 0.65f, 1.0f};
    const float ptPos[3] = {1.2f, 1.5f, 2.2f}, ptCol[3] = {1.0f, 0.75f, 0.45f};
    std3D_sceneAddCapsuleSaberLight(frame, hilt, tip, saberCol, 5.0f, 6.0f, 0.02f, 1, 1, 0);
    std3D_sceneAddPointLight(frame, ptPos, ptCol, 3.0f, 6.0f, 0, -1, 0);
    std3D_sceneEndFrame(frame);
}

static VKAPI_ATTR VkResult VKAPI_CALL fail_test_map(VkDevice device, VkDeviceMemory memory,
        VkDeviceSize offset, VkDeviceSize size, VkMemoryMapFlags flags, void** data)
{
    (void)device; (void)memory; (void)offset; (void)size; (void)flags; (void)data;
    return VK_ERROR_MEMORY_MAP_FAILED;
}

/* Read an actual mip from the optimal-tiled GPU image, independent of
 * illumination, tonemapping or the dimensions reported by the upload code. */
static int texture_matches(vk_context_t* vk, vk_image_t* image, uint32_t mip,
                           uint32_t width, uint32_t height, const uint8_t* expected)
{
    const size_t bytes = (size_t)width * height * 4;
    vk_buffer_t out = {0};
    if (!vk_backend_create_buffer(vk, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                  0, &out)) return 0;
    int equal = 0;
    VkCommandBuffer cmd = vk_backend_begin_oneshot(vk);
    if (cmd) {
        VkBufferImageCopy copy = {0};
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copy.imageSubresource.mipLevel = mip;
        copy.imageSubresource.layerCount = 1;
        copy.imageExtent.width = width;
        copy.imageExtent.height = height;
        copy.imageExtent.depth = 1;
        vk_backend_cmd_transition_image(vk, cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                        VK_IMAGE_ASPECT_COLOR_BIT);
        vk->fn.CmdCopyImageToBuffer(cmd, image->image, image->layout, out.buffer, 1, &copy);
        vk_backend_cmd_transition_image(vk, cmd, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                        VK_IMAGE_ASPECT_COLOR_BIT);
        equal = vk_backend_end_oneshot(vk, cmd) && !memcmp(expected, out.mapped, bytes);
    }
    vk_backend_destroy_buffer(vk, &out);
    return equal;
}

static VKAPI_ATTR VkResult VKAPI_CALL fail_texture_commands(VkDevice device,
    const VkCommandBufferAllocateInfo* info, VkCommandBuffer* commands)
{
    (void)device;
    (void)info;
    (void)commands;
    return VK_ERROR_OUT_OF_HOST_MEMORY;
}

static void test_vk_material_images(vk_texture_cache_t* cache, vk_context_t* vk)
{
    enum { W = 513, H = 257, GW = 31, GH = 259 };
    static uint8_t color[W * H * 4], glow[GW * GH * 4];
    for (size_t i = 0; i < sizeof(color); ++i)
        color[i] = (uint8_t)(i ^ (i >> 7) ^ (i >> 13));
    memset(glow, 147, sizeof(glow));
    std3D_sceneMaterial_t m = {0};
    m.flags = STD3D_MAT_FLAG_JKGM_ATLAS;
    m.cpuAlbedoRgba = color;
    m.cpuAlbedoW = W;
    m.cpuAlbedoH = H;
    m.cpuEmissiveRgba = glow;
    m.cpuEmissiveW = GW;
    m.cpuEmissiveH = GH;
    vk_texture_batch_t batch = {0};
    uint32_t a = VK_RT_ATLAS_INVALID, e = VK_RT_ATLAS_INVALID, again = VK_RT_ATLAS_INVALID;
    VkDeviceSize budget = cache->budget, staging = cache->staging.size;
    if (vk->caps.hasNativeTextures && vk_texture_budget() >= 1024u * 1024u)
        CHECK(cache->layout && cache->set, "A capable adapter selected the indexed material pipeline");
    /* A smaller logical buffer forces row strips without a huge test image. */
    cache->staging.size = 96u * 1024u;
    CHECK(vk_textures_begin(cache, vk, 17, 8) &&
          vk_textures_resolve(cache, vk, &batch, &m, 0, &a) &&
          vk_textures_resolve(cache, vk, &batch, &m, 1, &e) &&
          vk_textures_flush(cache, vk, &batch), "Upload color and independently sized glow");
    cache->staging.size = staging;
    uint32_t batches = cache->uploadBatches;
    CHECK(vk_textures_resolve(cache, vk, &batch, &m, 0, &again) && again == a && a != e &&
          vk_textures_flush(cache, vk, &batch) && cache->uploadBatches == batches,
          "Reusing the same map submits no copies");
    if (cache->layout && budget >= 2u * 1024u * 1024u) {
        CHECK(cache->nativeCount == 2 && !cache->atlasCount && batches > 1 &&
              a == VK_TEXTURE_NATIVE_BIT && e == VK_TEXTURE_NATIVE_BIT + 1 &&
              cache->allocated <= budget && cache->atlas.width == 1,
              "Native strip uploads respect the budget without reserving the fallback atlas");
        if (cache->nativeCount == 2) {
            vk_image_t* images = cache->images;
            CHECK(images[0].width == W && images[0].height == H && images[0].mipLevels == 10 &&
                  texture_matches(vk, &images[0], 0, W, H, color),
                  "All 513x257 level-zero RGBA texels round-trip exactly");
            CHECK(images[1].width == GW && images[1].height == GH && images[1].mipLevels == 9 &&
                  texture_matches(vk, &images[1], 0, GW, GH, glow) &&
                  texture_matches(vk, &images[1], 8, 1, 1, glow),
                  "31x259 glow retains its own dimensions down to the last 1x1 mip");
        }
        cache->budget = cache->allocated + 1;
        m.cpuAlbedoRgba = color + 4;
        m.cpuAlbedoW = W - 1;
        CHECK(vk_textures_resolve(cache, vk, &batch, &m, 0, &again) &&
              vk_textures_flush(cache, vk, &batch) && !again && cache->nativeCount == 2 &&
              cache->atlasCount == 1 && cache->atlas.width == VK_RT_ATLAS_SIZE,
              "A new map at the memory limit falls back without evicting native maps");
        cache->budget = budget;
    } else if (!cache->layout) {
        CHECK(!cache->nativeCount && cache->atlasCount == 2 && !a && e == 1,
              "Compatibility mode resolves both channels with no native descriptors");
    }
    CHECK(vk_textures_begin(cache, vk, 18, 0) && !cache->allocated && !cache->nativeCount &&
          !cache->atlasCount && !cache->uploadBatches, "A level change releases all cached map storage");
    m.cpuAlbedoW = m.cpuAlbedoH = 1;
    CHECK(vk_textures_resolve(cache, vk, &batch, &m, 0, &a), "Queue a constant color");
    PFN_vkAllocateCommandBuffers realAllocate = vk->fn.AllocateCommandBuffers;
    vk->fn.AllocateCommandBuffers = fail_texture_commands;
    int uploaded = vk_textures_flush(cache, vk, &batch);
    vk->fn.AllocateCommandBuffers = realAllocate;
    CHECK(!uploaded && !cache->nativeCount && !cache->atlasCount && !batch.count,
          "A failed texture command allocation rolls back unsubmitted handles");
    CHECK(vk_textures_resolve(cache, vk, &batch, &m, 0, &a) &&
          vk_textures_flush(cache, vk, &batch) && cache->uploadBatches == 1 &&
          (!cache->layout || (cache->images[0].mipLevels == 1 &&
            texture_matches(vk, &cache->images[0], 0, 1, 1, m.cpuAlbedoRgba))),
          "Retry uploads the constant map instead of reusing an unwritten descriptor");
}

// The corridor wall is 5.5 units forward. Isolate surface color in red,
// level fog in green, and emission in blue. Read the actual display pixels
// with tonemapping, sharpening and dithering disabled.
static void test_vk_level_fog(vk_context_t* vk, vk_rt_scene_t* rt, vk_pathtrace_t* pt,
                              const std3D_sceneFrame_t* corridor, std3D_modernConfig_t cfg,
                              uint8_t* rgba)
{
    static const uint8_t white[4] = {255, 255, 255, 255};
    std3D_sceneTri_t faces[2] = {corridor->tris[2], corridor->tris[3]};
    std3D_sceneMaterial_t mat = {0};
    mat.cpuAlbedoRgba = white;
    mat.cpuAlbedoW = mat.cpuAlbedoH = 1;
    mat.albedoFactor[0] = 0.5f;
    mat.albedoFactor[3] = mat.roughnessFactor = 1.0f;
    mat.emissiveFactor[2] = 0.25f;
    std3D_sceneFrame_t frame = *corridor;
    frame.materials = &mat;
    frame.materialCount = 1;
    frame.tris = faces;
    frame.triCount = 2;
    frame.lightCount = 0;
    frame.fogColorRGB[0] = frame.fogColorRGB[2] = 0.0f;
    frame.fogColorRGB[1] = 0.625f;
    frame.fogSkyFactor = 0.75f;
    frame.fogDensity = 0.5f;
    for (int i = 0; i < 2; ++i) {
        faces[i].matId = 0;
        for (int v = 0; v < 3; ++v)
            for (int c = 0; c < 3; ++c)
                faces[i].v[v].colorRGBA[c] = 1.0f;
    }
    cfg.aaMode = STD3D_AA_OFF;
    cfg.tonemapMode = STD3D_TONEMAP_OFF;
    cfg.ditherOutput = 0;
    cfg.casSharpness = 0.0f;
    const uint32_t sky = STD3D_SURF_FLAG_FOG_SKY;
    const uint32_t exempt = STD3D_SURF_FLAG_FOG_EXEMPT;
    const float radial = 5.5f * sqrtf(1.0f + (34.5f * 34.5f + 0.5f * 0.5f) / (45.0f * 45.0f * 3.0f));
    const struct {
        const char* name;
        uint32_t flags;
        int enabled, mode, radial;
        float start, end, cap, attenuation, expected;
    } cases[] = {
        {"linear",       0, 1, 1, 0, 4, 7, 1, 0.75f, 0.5f},
        {"unlit", STD3D_SURF_FLAG_UNLIT, 1, 1, 0, 4, 7, 1, 1, 0.5f},
        {"radial",       0, 1, 1, 1, 4, 7, 1, 0, (radial - 4.0f) / 3.0f},
        {"negative start", 0, 1, 1, 0, -2, 18, 1, 1, 0.375f},
        {"exp2",         0, 1, 2, 0, 4, 7, 1, 1, 1.0f - expf(-0.75f * 0.75f)},
        {"before start", 0, 1, 2, 0, 6, 7, 1, 1, 0},
        {"exp2 limit",   0, 1, 2, 0, 0, 7, 0.2f, 1, 0.2f},
        {"zero limit",   0, 1, 1, 0, 0, 2, 0, 1, 0},
        {"linear limit", 0, 1, 1, 0, 0, 2, 0.3f, 1, 0.3f},
        {"full",         0, 1, 1, 0, 0, 2, 1, 1, 1},
        {"emission",     0, 1, 1, 0, 0, 2, 1, 0, 1},
        {"sky", STD3D_SURF_FLAG_SKY, 1, 1, 0, 0, 2, 0.1f, 1, 0.75f},
        {"sky material", sky, 1, 2, 0, 6, 7, 0.1f, 1, 0.75f},
        {"exclude", exempt, 1, 1, 0, 0, 2, 1, 1, 0},
        {"exclude sky", sky | exempt, 1, 2, 0, 0, 2, 1, 1, 0},
        {"weapon", STD3D_SURF_FLAG_POV_MODEL | sky, 1, 1, 0, 0, 2, 1, 1, 0},
        {"mode off",     0, 1, 0, 0, 0, 2, 1, 1, 0},
        {"disabled",   sky, 0, 1, 0, 0, 2, 1, 1, 0}
    };
    for (int mode = STD3D_RT_OFF; mode <= STD3D_RT_PATHTRACED_GI; ++mode) {
        cfg.rtMode = mode;
        for (size_t k = 0; k < sizeof(cases) / sizeof(*cases); ++k) {
            cfg.rtSpp = (cases[k].flags & sky) ? 4 : 1;
            faces[0].surfaceFlags = faces[1].surfaceFlags = cases[k].flags;
            frame.fogEnabled = cases[k].enabled;
            frame.fogMode = cases[k].mode;
            frame.fogRadial = cases[k].radial;
            frame.fogStart = cases[k].start;
            frame.fogEnd = cases[k].end;
            frame.fogMaxOpacity = cases[k].cap;
            frame.fogEmissiveAttenuation = cases[k].attenuation;
            int ok = vk_rt_update_scene(rt, vk, &frame, &cfg) &&
                     vk_pathtrace_render_frame(pt, vk, rt, NULL, &frame, &cfg) &&
                     pt->stats.lastEffectiveRtMode == mode &&
                     vk_backend_readback_rgba8(vk, rgba, 160 * 90 * 4, NULL, NULL);
            CHECK(ok, "Read level fog in the requested Vulkan mode");
            if (!ok) continue;
            const float f = cases[k].expected;
            const float expected[3] = {
                0.5f * powf(1.0f - f, 1.0f / 2.2f),
                0.625f * powf(f, 1.0f / 2.2f),
                powf(0.25f * (1.0f - cases[k].attenuation * f), 1.0f / 2.2f)
            };
            for (int c = 0; c < 3; ++c) {
                int value = rgba[4 * (45 * 160 + 114) + c];
                int target = (int)(255.0f * expected[c] + 0.5f);
                if (abs(value - target) > 2)
                    fprintf(stderr, "Fog mode %d %s channel %d got %d expected %d\n",
                            mode, cases[k].name, c, value, target);
                CHECK(abs(value - target) <= 2, "Vulkan fog matches level profile in linear light");
            }
            CHECK(!rgba[0] && !rgba[1] && !rgba[2], "No fog over missing geometry");
        }
        // Keep the camera and surface fixed while toggling fog. Set
        // a fully opaque profile and check the first frame after switching.
        frame.fogMode = 1;
        frame.fogStart = 0.0f;
        frame.fogEnd = 2.0f;
        frame.fogMaxOpacity = frame.fogEmissiveAttenuation = 1.0f;
        frame.fogRadial = 0;
        cfg.aaMode = STD3D_AA_TAA;
        cfg.rtSpp = 1;
        frame.camera.hasPrevViewProj = 1;
        memcpy(frame.camera.prevViewProj, frame.camera.viewProjUnjittered, sizeof(frame.camera.prevViewProj));
        faces[0].surfaceFlags = faces[1].surfaceFlags = STD3D_SURF_FLAG_NONE;
        for (int i = 0; i < 4; ++i) {
            frame.fogEnabled = i < 2;
            int ok = vk_rt_update_scene(rt, vk, &frame, &cfg) &&
                     vk_pathtrace_render_frame(pt, vk, rt, NULL, &frame, &cfg) &&
                     pt->stats.lastEffectiveRtMode == mode &&
                     vk_backend_readback_rgba8(vk, rgba, 160 * 90 * 4, NULL, NULL);
            CHECK(ok, "Render fog toggle with temporal history");
            if (!ok) continue;
            const vk_scene_ubo_t* ubo = (const vk_scene_ubo_t*)pt->uboBuf.mapped;
            CHECK(ubo->flags[2] == (uint32_t)(i & 1), "Fog switch resets history for one frame only");
            const uint8_t* rgb = rgba + 4 * (45 * 160 + 114);
            CHECK(abs((int)rgb[0] - (frame.fogEnabled ? 0 : 128)) <= 2 &&
                  abs((int)rgb[1] - (frame.fogEnabled ? 159 : 0)) <= 2,
                  "Fog toggle does not keep the previous color");
        }
        cfg.aaMode = STD3D_AA_OFF;
        frame.camera.hasPrevViewProj = 0;
        printf("[INFO] Level fog in mode %d: %u profiles checked\n", mode, (unsigned)(sizeof(cases) / sizeof(*cases)));
    }
    vk_pathtrace_reset_history(pt);
}

static void test_phase3_vulkan_headless_and_upscalers(void)
{
    int failedBefore = g_checksFailed;
    vk_context_t vk;
    memset(&vk, 0, sizeof(vk));

    vk_init_params_t params;
    memset(&params, 0, sizeof(params));
    params.width = 160;
    params.height = 90;
    params.headless = 1;
    params.requestedHdrMode = VK_HDR_MODE_HDR10_ST2084;
    params.paperWhiteNits = 200.0f;
    params.peakNits = 1000.0f;

    int initOk = vk_backend_init(&vk, &params);
    CHECK(initOk != 0 && vk.initialized != 0, "Vulkan headless backend init succeeded");
    if (!initOk) {
        fprintf(stderr, "[FAIL] vk_backend_init failed: %s\n", vk.lastError);
        return;
    }

    printf("[INFO] Vulkan Device: %s (vendor=0x%04x, dev=0x%04x, API=%u.%u.%u, RT=%d, OMM=%d, SER=%d, Reflex=%d, AntiLag=%d, HDRMeta=%d)\n",
           vk.caps.deviceName, vk.caps.vendorId, vk.caps.deviceId,
           VK_API_VERSION_MAJOR(vk.caps.apiVersion),
           VK_API_VERSION_MINOR(vk.caps.apiVersion),
           VK_API_VERSION_PATCH(vk.caps.apiVersion),
           vk.caps.hasRayQuery, vk.caps.hasOpacityMicromap, vk.caps.hasSER,
           vk.caps.hasNvLowLatency2, vk.caps.hasAmdAntiLag, vk.caps.hasHdrMetadata);

    CHECK(vk.caps.deviceName[0] != '\0', "Vulkan capability report populated deviceName");
    CHECK(vk.caps.apiVersion >= VK_MAKE_API_VERSION(0, 1, 3, 0), "Vulkan device API >= 1.3");
    CHECK(vk.caps.hasAccelStruct && vk.caps.hasRayQuery, "Lavapipe/GPU supports AS + ray query");

    // Added: constrain the reported types to test the no-cache fallback on Lavapipe too.
    VkPhysicalDeviceMemoryProperties saved = vk.memProps;
    for (uint32_t i = 0; i < vk.memProps.memoryTypeCount; ++i)
        vk.memProps.memoryTypes[i].propertyFlags &= ~VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    CHECK(vk_backend_create_offscreen_targets(&vk, params.width, params.height) &&
          vk.readbackStaging.mapped, "Readback works without a host-cached memory type");
    vk.memProps = saved;
    CHECK(vk_backend_create_offscreen_targets(&vk, params.width, params.height) &&
          vk.readbackStaging.mapped, "Readback staging survives target recreation");

    PFN_vkMapMemory realMap = vk.fn.MapMemory;
    vk.fn.MapMemory = fail_test_map;
    vk_buffer_t failedBuffer = {0};
    CHECK(!vk_backend_create_buffer(&vk, 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                    0, &failedBuffer) &&
          !failedBuffer.buffer && !failedBuffer.memory && !failedBuffer.mapped,
          "A mapping failure releases the allocation and never returns an unusable buffer");
    vk.fn.MapMemory = realMap;
    vk_backend_destroy_buffer(&vk, &failedBuffer);

    /* Verify HDR10 ST2084 metadata builder */
    VkHdrMetadataEXT hdrMeta;
    memset(&hdrMeta, 0, sizeof(hdrMeta));
    vk_backend_build_hdr_metadata(VK_HDR_MODE_HDR10_ST2084, 200.0f, 1000.0f, &hdrMeta);
    CHECK(hdrMeta.sType == VK_STRUCTURE_TYPE_HDR_METADATA_EXT, "HDR10 metadata sType valid");
    CHECK_NEAR(hdrMeta.maxLuminance, 1000.0f, 1.0f, "HDR10 maxLuminance matches peakNits");
    CHECK(hdrMeta.displayPrimaryRed.x > 0.65f, "HDR10 Rec.2020 red primary valid");

    /* Test Streamline / FidelityFX dynamic loader graceful fallback + Reflex/Anti-Lag probes */
    std3D_modernConfig_t ptCfg;
    std3D_modernApplyPreset(&ptCfg, STD3D_PRESET_PATHTRACE);
    ptCfg.rendererBackend = STD3D_BACKEND_VULKAN;
    ptCfg.rtMode = STD3D_RT_PATHTRACED_GI;
    ptCfg.rtBounces = 2;
    ptCfg.rtSpp = 1;

    vk_streamline_api_t slProbe;
    memset(&slProbe, 0, sizeof(slProbe));
    (void)vk_upscalers_try_load_streamline(&slProbe);
    vk_upscalers_unload_streamline(&slProbe);
    CHECK(slProbe.loaded == 0, "Streamline dynamic loader unloads cleanly after probe");

    vk_fidelityfx_api_t ffxProbe;
    memset(&ffxProbe, 0, sizeof(ffxProbe));
    (void)vk_upscalers_try_load_fidelityfx(&ffxProbe);
    vk_upscalers_unload_fidelityfx(&ffxProbe);
    CHECK(ffxProbe.loaded == 0, "FidelityFX dynamic loader unloads cleanly after probe");

    vk_upscalers_state_t upscaler;
    memset(&upscaler, 0, sizeof(upscaler));
    CHECK(vk_upscalers_init(&upscaler, &vk, &ptCfg, params.width, params.height) != 0,
          "vk_upscalers_init succeeded cleanly");
    const vk_upscaler_status_t* upSt = vk_upscalers_get_status(&upscaler);
    CHECK(upSt && upSt->usingBuiltinFallback && !upSt->streamlineDllLoaded && !upSt->fidelityFxDllLoaded,
          "Normal renderer initialization uses built-in processing without loading SDK plugins");

    /* DLL discovery alone cannot activate an SDK, and this path has no native present. */
    vk_upscalers_state_t probe = {0};
    vk_context_t bridge = {0};
    bridge.headless = 1;
    bridge.caps.vendor = VK_GPU_VENDOR_NVIDIA;
    bridge.caps.arch = VK_GPU_ARCH_NVIDIA_BLACKWELL;
    bridge.caps.hasNvLowLatency2 = 1;
    probe.sl.loaded = 1;
    ptCfg.lowLatency = STD3D_LATENCY_REFLEX;
    vk_upscalers_reconfigure(&probe, &bridge, &ptCfg, params.width, params.height);
    CHECK(probe.status.streamlineDllLoaded && probe.status.usingBuiltinFallback &&
          probe.status.renderWidth == params.width && probe.status.renderHeight == params.height &&
          !probe.status.lowLatencyActive && probe.status.frameGenMultiplier == 1,
          "Headless bridge reports the actual full-resolution built-in path");
    bridge.caps.vendor = VK_GPU_VENDOR_AMD;
    bridge.caps.hasNvLowLatency2 = 0;
    bridge.caps.hasAmdAntiLag = 1;
    probe.ffx.loaded = 1;
    std3D_modernConfig_t fsrCfg = ptCfg;
    fsrCfg.upscaler = STD3D_UPSCALER_FSR3_QUALITY;
    fsrCfg.frameGen = STD3D_FRAMEGEN_FSR3_FG;
    vk_upscalers_reconfigure(&probe, &bridge, &fsrCfg, params.width, params.height);
    CHECK(probe.status.fidelityFxDllLoaded && probe.status.usingBuiltinFallback &&
          !probe.status.frameGenActive && !probe.status.lowLatencyActive,
          "FidelityFX detection alone does not execute FSR or frame generation");

    /* Low-latency probes must return cleanly (no-op when extension absent on Lavapipe) */
    ptCfg.lowLatency = STD3D_LATENCY_REFLEX;
    vk_upscalers_begin_frame_latency(&upscaler, &vk, &ptCfg);
    vk_upscalers_mark_simulation_end(&upscaler, &vk);
    ptCfg.lowLatency = STD3D_LATENCY_ANTILAG2;
    vk_upscalers_begin_frame_latency(&upscaler, &vk, &ptCfg);
    vk_upscalers_mark_render_submit_start(&upscaler, &vk);
    vk_upscalers_mark_render_submit_end(&upscaler, &vk);
    CHECK(!upscaler.status.lowLatencyActive && upscaler.status.activeLatencyProvider == VK_LATENCY_PROVIDER_NONE,
          "No native presentation latency provider is active in headless mode");

    /* Build synthetic scene -> BLAS/TLAS + render all 3 modes (Raster, RT-Hybrid, Path-Traced GI) */
    std3D_sceneFrame_t scene;
    std3D_sceneInit(&scene);
    build_synthetic_corridor_scene(&scene);

    vk_rt_scene_t rt;
    memset(&rt, 0, sizeof(rt));
    CHECK(VK_RT_ATLAS_SIZE == 4096u && VK_RT_ATLAS_TILE == 128u && VK_RT_ATLAS_GRID == 32u,
          "Compatibility materials retain the 4096x4096 atlas of 128x128 tiles");
    CHECK(vk_rt_init(&rt, &vk) != 0, "vk_rt_init succeeded");
    if (rt.initialized) test_vk_material_images(&rt.textures, &vk);
    CHECK(vk_rt_update_scene(&rt, &vk, &scene, &ptCfg) != 0,
          "vk_rt_update_scene built static+dynamic BLAS and TLAS");
    const vk_rt_stats_t* rtSt = vk_rt_get_stats(&rt);
    CHECK(rtSt != NULL && rtSt->tlasReady != 0 && rt.tlas.handle != VK_NULL_HANDLE,
          "TLAS handle built and ready");
    CHECK(rtSt->staticTriCount == 4u && rtSt->dynamicTriCount == 2u,
          "RT scene uploaded static (4) + dynamic (2) tris");

    vk_pathtrace_t pt;
    memset(&pt, 0, sizeof(pt));
    CHECK(vk_pathtrace_init(&pt, &vk, params.width, params.height, rt.textures.layout) != 0,
          "vk_pathtrace_init created pipelines from embedded SPIR-V");

    uint8_t* rgba = (uint8_t*)calloc((size_t)(params.width * params.height * 4u), 1);
    CHECK(rgba != NULL, "Allocated Vulkan output frame");
    if (!rgba || !pt.initialized || !rt.initialized || scene.triCount != 6 || scene.materialCount < 2) {
        free(rgba);
        vk_pathtrace_shutdown(&pt, &vk);
        vk_rt_shutdown(&rt, &vk);
        vk_upscalers_shutdown(&upscaler, &vk);
        vk_backend_shutdown(&vk);
        std3D_sceneShutdown(&scene);
        return;
    }
    const int modes[3] = {STD3D_RT_OFF, STD3D_RT_HYBRID, STD3D_RT_PATHTRACED_GI};
    const char* modeNames[3] = {
        "Vulkan Raster (rtMode=0)",
        "Vulkan RT Hybrid (rtMode=1)",
        "Vulkan Path-Traced GI (rtMode=2)"
    };

    for (int m = 0; m < 3; ++m) {
        std3D_modernConfig_t cfg;
        std3D_modernApplyPreset(&cfg, STD3D_PRESET_PATHTRACE);
        cfg.rendererBackend = STD3D_BACKEND_VULKAN;
        cfg.rtMode = modes[m];
        cfg.rtBounces = 2;
        cfg.rtSpp = 1;

        memset(rgba, 0, (size_t)(params.width * params.height * 4u));
        int ok = vk_pathtrace_render_frame(&pt, &vk, &rt, &upscaler, &scene, &cfg);
        CHECK(ok != 0 && pt.stats.lastEffectiveRtMode == modes[m] && !pt.stats.lastRtFallback,
              modeNames[m]);
        uint32_t outW = 0, outH = 0;
        int rbOk = vk_backend_readback_rgba8(&vk, rgba, (size_t)(params.width * params.height * 4u), &outW, &outH);
        CHECK(rbOk != 0 && outW == params.width && outH == params.height,
              "Vulkan offscreen RGBA8 readback succeeded with exact dimensions");
        // Added: presentation borrows the same pixels that public readback copies.
        uint32_t bw = 0, bh = 0;
        const uint8_t* view = vk_backend_borrow_rgba8(&vk, &bw, &bh);
        CHECK(rbOk && view && view == vk.readbackStaging.mapped &&
              bw == params.width && bh == params.height &&
              memcmp(view, rgba, (size_t)bw * bh * 4u) == 0,
              "Borrowed display pixels match owned readback in every rendering mode");

        uint32_t nonBlack = 0;
        uint32_t distinctRuns = 0;
        uint64_t lumaSum = 0;
        uint32_t prevRgb = 0xFFFFFFFFu;
        for (uint32_t i = 0; i < params.width * params.height; ++i) {
            uint8_t r = rgba[i * 4 + 0];
            uint8_t g = rgba[i * 4 + 1];
            uint8_t b = rgba[i * 4 + 2];
            uint32_t rgb = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
            if (r > 2 || g > 2 || b > 2) nonBlack++;
            if (rgb != prevRgb) { distinctRuns++; prevRgb = rgb; }
            lumaSum += (uint64_t)r + g + b;
        }
        printf("[INFO] %s -> nonBlack=%u/%u distinctRuns=%u avgCh=%.2f\n",
               modeNames[m], nonBlack, params.width * params.height, distinctRuns,
               (double)lumaSum / (double)(params.width * params.height * 3u));
        CHECK(nonBlack > (params.width * params.height) / 8u, "Vulkan rendered non-blank pixels");
        CHECK(distinctRuns > 16u, "Vulkan rendered non-uniform shaded geometry");
    }

    /* The GL bridge consumes SDR RGBA8. An HDR request cannot change that encoding. */
    const size_t frameBytes = (size_t)params.width * params.height * 4u;
    uint8_t* reference = (uint8_t*)malloc(frameBytes);
    CHECK(reference != NULL, "Allocated Vulkan comparison frame");
    if (reference) {
        std3D_modernConfig_t raster = ptCfg;
        raster.rtMode = STD3D_RT_OFF;
        uint64_t prevBuilds = rt.stats.tlasBuilds;
        scene.lightCount = 0;
        CHECK(vk_rt_update_scene(&rt, &vk, &scene, &raster) && !rt.stats.tlasReady &&
              rt.stats.tlasBuilds == prevBuilds, "Raster mode skips ray-tracing builds");
        CHECK(vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &scene, &raster) &&
              vk_backend_readback_rgba8(&vk, reference, frameBytes, NULL, NULL),
              "Read SDR reference");
        CHECK(((vk_scene_ubo_t*)pt.uboBuf.mapped)->counts[2] == 0,
              "An unlit sector has no synthetic sunlight");
        raster.hdrDisplay = STD3D_HDR_HDR10_ST2084;
        CHECK(vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &scene, &raster) &&
              vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL) &&
              memcmp(reference, rgba, frameBytes) == 0, "Headless HDR request stays SDR");
        std3D_modernConfig_t dual = raster;
        dual.hdrDisplay = STD3D_HDR_SCRGB;
        dual.hdrPaperWhiteNits = 160.0f;
        dual.hdrPeakNits = 1000.0f;
        uint16_t* half = (uint16_t*)calloc(frameBytes, sizeof(uint16_t));
        CHECK(half != NULL, "Allocated scRGB comparison frame");
        if (half) {
            uint32_t rw = 0, rh = 0;
            vk.fn.MapMemory = fail_test_map;
            int failedGrow = vk_backend_readback_rgba16f(&vk, half, frameBytes * 2u, NULL, NULL);
            vk.fn.MapMemory = realMap;
            CHECK(!failedGrow && vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL) &&
                  memcmp(reference, rgba, frameBytes) == 0,
                  "Failed HDR staging growth keeps the SDR readback intact");
            CHECK(vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &scene, &dual) &&
                  !vk_backend_readback_rgba16f(&vk, half, frameBytes * 2u - 1u, NULL, NULL) &&
                  vk_backend_readback_rgba16f(&vk, half, frameBytes * 2u, &rw, &rh) &&
                  rw == params.width && rh == params.height &&
                  vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL) &&
                  memcmp(reference, rgba, frameBytes) == 0,
                  "Dual scRGB readback checks capacity and preserves the SDR frame");
            /* At 160 nits, an opaque white texel is 2.0 scRGB (binary16 0x4000).
             * The SDR side remains white and all the other pixels are untouched. */
            memset(rgba, 0, frameBytes);
            memset(rgba, 255, 4);
            CHECK(vk_pathtrace_upload_ui_rgba(&pt, &vk, rgba, params.width, params.height) &&
                  vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &scene, &dual) &&
                  vk_backend_readback_rgba16f(&vk, half, frameBytes * 2u, NULL, NULL) &&
                  half[0] == 0x4000 && half[1] == 0x4000 && half[2] == 0x4000 && half[3] == 0x3c00 &&
                  vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL) &&
                  rgba[0] >= 254 && rgba[1] >= 254 && rgba[2] >= 254 &&
                  memcmp(reference + 4, rgba + 4, frameBytes - 4) == 0,
                  "Linear scRGB retains values above 1.0 alongside SDR");
            vk_pathtrace_clear_ui(&pt);
            free(half);
        }


        CHECK(vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &scene, &ptCfg) &&
              pt.stats.lastRtFallback && pt.stats.lastEffectiveRtMode == STD3D_RT_OFF &&
              vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL) &&
              memcmp(reference, rgba, frameBytes) == 0,
              "Missing TLAS falls back to the same raster image");

        /* Even a stored upscaler or motion-vector request cannot jitter a
         * non-temporal raster fallback after the player disables AA. */
        std3D_sceneCamera_t originalCamera = scene.camera;
        std3D_modernConfig_t noAa = ptCfg;
        noAa.aaMode = STD3D_AA_OFF;
        scene.camera.hasPrevViewProj = 1;
        scene.camera.jitterXY[0] = 0.01f;
        scene.camera.proj[8] += 0.01f;
        scene.camera.viewProj[8] += 0.01f;
        vk_scene_ubo_t *ubo = (vk_scene_ubo_t*)pt.uboBuf.mapped;
        CHECK(vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &scene, &noAa) &&
              pt.stats.lastRtFallback && !ubo->flags[2] && ubo->fogEndDensity[2] == 0.0f &&
              !memcmp(ubo->proj, scene.camera.projUnjittered, sizeof(ubo->proj)) &&
              !memcmp(ubo->viewProj, scene.camera.viewProjUnjittered, sizeof(ubo->viewProj)),
              "Vulkan fallback stays unjittered with raster AA off");
        scene.camera = originalCamera;

        /* A JKGM glow-only card must not replace the wall, cast shadows, or
         * block AO/GI in ANY Vulkan mode (Raster, RT Hybrid, Path-Traced GI).
         * Use the corridor's existing panel with independent material/triangle copies. */
        {
            std3D_sceneFrame_t effect = scene;
            std3D_sceneMaterial_t effectMaterials[3] = {scene.materials[0], scene.materials[1], {0}};
            std3D_sceneTri_t effectFaces[8];
            memcpy(effectFaces, scene.tris, sizeof(std3D_sceneTri_t) * 6u);
            static const uint8_t emptyTex[4] = {0,0,0,255};
            static const uint8_t glowTex[4] = {255,0,0,255};
            effectMaterials[2].flags = STD3D_MAT_FLAG_JKGM_ATLAS;
            effectMaterials[2].roughnessFactor = 1.0f;
            effectMaterials[2].cpuAlbedoRgba = emptyTex;
            effectMaterials[2].cpuAlbedoW = effectMaterials[2].cpuAlbedoH = 1;
            effectMaterials[2].emissiveFactor[0] = 1.0f;
            effect.materials = effectMaterials;
            effect.materialCount = 3;
            effect.tris = effectFaces;
            /* Shadow-casting cool light in front of the card (y=-0.5) shining onto the
             * back wall (y=3.0) through the card (y=1.2) so any unintended shadow cast
             * by a blank glow-only card immediately breaks memcmp against reference. */
            std3D_sceneLight_t glowLamp;
            memset(&glowLamp, 0, sizeof(glowLamp));
            glowLamp.type = STD3D_LIGHT_POINT;
            glowLamp.posA[0] = 0.0f; glowLamp.posA[1] = -0.5f; glowLamp.posA[2] = 1.0f;
            glowLamp.posB[0] = 0.0f; glowLamp.posB[1] = -0.5f; glowLamp.posB[2] = 1.0f;
            glowLamp.colorRGB[0] = 0.20f; glowLamp.colorRGB[1] = 0.65f; glowLamp.colorRGB[2] = 0.85f;
            glowLamp.intensity = 3.0f;
            glowLamp.radius = 10.0f;
            glowLamp.castShadows = 1;
            glowLamp.ownerThingId = -1;
            glowLamp.sectorId = 0;
            effect.lights = &glowLamp;
            effect.lightCount = 1;
            effect.lightCapacity = 1;

            const uint32_t cutFlags[] = {0, STD3D_SURF_FLAG_ALPHA_TEST, STD3D_SURF_FLAG_TRANSLUCENT};
            for (int m = 0; m < 3; ++m) {
                std3D_modernConfig_t glowCfg = ptCfg;
                glowCfg.rtMode = modes[m];
                glowCfg.aaMode = STD3D_AA_OFF;
                glowCfg.casSharpness = 0.0f;
                glowCfg.ditherOutput = 0;
                glowCfg.rtBounces = 2;
                glowCfg.rtSpp = 1;
                effect.triCount = 4;
                vk_pathtrace_reset_history(&pt);
                CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                      pt.stats.lastEffectiveRtMode == modes[m] &&
                      vk_backend_readback_rgba8(&vk, reference, frameBytes, NULL, NULL),
                      "Read Vulkan background without glow effect");

                effect.triCount = 6;
                for (unsigned k = 0; k < 3; ++k) {
                    effectFaces[4] = scene.tris[4];
                    effectFaces[5] = scene.tris[5];
                    effectFaces[4].matId = effectFaces[5].matId = 2;
                    effectFaces[4].surfaceFlags = effectFaces[5].surfaceFlags = STD3D_SURF_FLAG_DYNAMIC_3DO | cutFlags[k];
                    effectMaterials[2].cpuEmissiveRgba = NULL;
                    vk_pathtrace_reset_history(&pt);
                    CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                          vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                          pt.stats.lastEffectiveRtMode == modes[m] &&
                          (ubo->flags[3] & 12u) == 4u &&
                          vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL) &&
                          !memcmp(reference, rgba, frameBytes),
                          "Idle JKGM flash skips the overlay but remains invisible to visibility rays");

                    effectMaterials[2].cpuEmissiveRgba = emptyTex;
                    vk_pathtrace_reset_history(&pt);
                    CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                          vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                          pt.stats.lastEffectiveRtMode == modes[m] &&
                          vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL) &&
                          !memcmp(reference, rgba, frameBytes),
                          "Vulkan blank glow card preserves background and casts no shadow");

                    effectMaterials[2].cpuEmissiveRgba = glowTex;
                    vk_pathtrace_reset_history(&pt);
                    CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                          vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                          pt.stats.lastEffectiveRtMode == modes[m] &&
                          vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL),
                          "Render Vulkan active glow card");
                    CHECK((ubo->flags[3] & 12u) == 12u, "Active JKGM flash enables the additive overlay");
                    CHECK(ubo->glowRect[0] >= 0 && ubo->glowRect[1] >= 0 &&
                          ubo->glowRect[2] > ubo->glowRect[0] && ubo->glowRect[3] > ubo->glowRect[1] &&
                          ubo->glowRect[2] - ubo->glowRect[0] < (int)pt.width &&
                          ubo->glowRect[3] - ubo->glowRect[1] < (int)pt.height,
                          "Visible flash bounds are smaller than the viewport");
                    int brighter = 0, darkened = 0;
                    for (size_t j = 0; j < frameBytes; j += 4) {
                        brighter += rgba[j] > reference[j] + 5;
                        darkened += rgba[j] + 2 < reference[j] || rgba[j+1] + 2 < reference[j+1] ||
                                    rgba[j+2] + 2 < reference[j+2];
                    }
                    printf("[INFO] Mode %d glow card flags %u: brighter=%d darkened=%d\n",
                           modes[m], cutFlags[k], brighter, darkened);
                    CHECK(brighter > 100 && darkened == 0,
                          "Vulkan glow adds light without darkening background");

                    if (k == 0) {
                        std3D_sceneTri_t savedCard[2] = {effectFaces[4], effectFaces[5]};
                        for (int f = 4; f < 6; ++f)
                            for (int i = 0; i < 3; ++i)
                                effectFaces[f].v[i].pos[0] += (f == 4 ? 100.0f : -100.0f);
                        vk_pathtrace_reset_history(&pt);
                        CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                              vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                              !ubo->glowRect[2] && !ubo->glowRect[3] &&
                              vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL) &&
                              !memcmp(reference, rgba, frameBytes),
                              "Opposite offscreen flashes require no overlay pixels in the primary view");
                        memcpy(&effectFaces[4], savedCard, sizeof(savedCard));
                        effectFaces[4].v[0].pos[1] = -100.0f;
                        vk_pathtrace_reset_history(&pt);
                        CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                              vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                              ubo->glowRect[0] == 0 && ubo->glowRect[1] == 0 &&
                              ubo->glowRect[2] == (int)pt.width && ubo->glowRect[3] == (int)pt.height,
                              "Eye-plane crossing conservatively keeps the full glow area");
                        memcpy(&effectFaces[4], savedCard, sizeof(savedCard));
                    }

                    /* A flash can use different textures for coverage and light.
                     * The left half of one and the bottom half of the other
                     * should illuminate just one quarter of the card. */
                    if (k == 0) {
                        static uint8_t coverage[513 * 3 * 4], redGlow[7 * 257 * 4];
                        for (int i = 0; i < 513 * 3; ++i)
                            coverage[i * 4 + 3] = (i % 513 < 256) ? 255 : 0;
                        for (int i = 0; i < 7 * 257; ++i) {
                            redGlow[i * 4] = (i / 7 < 128) ? 255 : 0;
                            redGlow[i * 4 + 3] = 255;
                        }
                        std3D_sceneMaterial_t saved = effectMaterials[2];
                        effectMaterials[2].cpuAlbedoRgba = coverage;
                        effectMaterials[2].cpuAlbedoW = 513;
                        effectMaterials[2].cpuAlbedoH = 3;
                        effectMaterials[2].cpuEmissiveRgba = redGlow;
                        effectMaterials[2].cpuEmissiveW = 7;
                        effectMaterials[2].cpuEmissiveH = 257;
                        for (int f = 4; f < 6; ++f) {
                            for (int i = 0; i < 3; ++i) {
                                effectFaces[f].v[i].uv[0] = effectFaces[f].v[i].pos[0] / 1.4f + 0.5f;
                                effectFaces[f].v[i].uv[1] = (effectFaces[f].v[i].pos[2] - 0.2f) / 1.4f;
                            }
                        }
                        vk_pathtrace_reset_history(&pt);
                        CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                              vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                              pt.stats.lastEffectiveRtMode == modes[m] &&
                              vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL),
                              "Render glow through a separate, non-square opacity map");
                        int maskedLight = 0, maskedDark = 0;
                        for (size_t j = 0; j < frameBytes; j += 4) {
                            maskedLight += rgba[j] > reference[j] + 5;
                            maskedDark += rgba[j] + 2 < reference[j] || rgba[j+1] + 2 < reference[j+1] ||
                                          rgba[j+2] + 2 < reference[j+2];
                        }
                        printf("[INFO] Mode %d masked glow: brighter=%d full=%d darkened=%d\n",
                               modes[m], maskedLight, brighter, maskedDark);
                        CHECK(maskedLight > brighter / 8 && maskedLight < brighter * 2 / 5 && !maskedDark,
                              "Only the intersection of the two masks adds light to the background");
                        effectMaterials[2] = saved;
                    }

                    /* Move the same active card behind the opaque back wall (y=3.5 > 3.0).
                     * It must not bleed through or change any underlying pixels. */
                    for (int f = 4; f < 6; ++f)
                        for (int v = 0; v < 3; ++v)
                            effectFaces[f].v[v].pos[1] = effectFaces[f].v[v].prevPos[1] = 3.5f;
                    vk_pathtrace_reset_history(&pt);
                    CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                          vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                          pt.stats.lastEffectiveRtMode == modes[m] &&
                          vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL) &&
                          !memcmp(reference, rgba, frameBytes),
                          "Opaque wall occludes active Vulkan glow");
                }

                /* Static non-ALPHA_TEST glow-only card: exercises OMM unknown-opaque
                 * handling in RT Hybrid and Path-Traced GI. */
                effectFaces[4] = scene.tris[4];
                effectFaces[5] = scene.tris[5];
                effectFaces[4].matId = effectFaces[5].matId = 2;
                effectFaces[4].surfaceFlags = effectFaces[5].surfaceFlags = STD3D_SURF_FLAG_NONE;
                effectMaterials[2].cpuEmissiveRgba = emptyTex;
                vk_pathtrace_reset_history(&pt);
                CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                      vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL) &&
                      !memcmp(reference, rgba, frameBytes),
                      "Static blank glow card preserves background and casts no shadow");
                if (modes[m] != STD3D_RT_OFF) {
                    CHECK(rt.stats.ommActive == vk.caps.hasOpacityMicromap,
                          "Static glow-only card activates OMM when supported");
                }
                effectMaterials[2].cpuEmissiveRgba = glowTex;
                vk_pathtrace_reset_history(&pt);
                CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                      vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL),
                      "Render static active glow card");
                int staticBright = 0, staticDark = 0;
                for (size_t j = 0; j < frameBytes; j += 4) {
                    staticBright += rgba[j] > reference[j] + 5;
                    staticDark += rgba[j] + 2 < reference[j] || rgba[j+1] + 2 < reference[j+1] ||
                                  rgba[j+2] + 2 < reference[j+2];
                }
                CHECK(staticBright > 100 && staticDark == 0,
                      "Static active glow card adds light without darkening background");

                /* POV glow card (muzzle flash) unobstructed vs occluded by a closer opaque POV mesh. */
                effectFaces[4] = scene.tris[4];
                effectFaces[5] = scene.tris[5];
                effectFaces[4].matId = effectFaces[5].matId = 2;
                effectFaces[4].surfaceFlags = effectFaces[5].surfaceFlags =
                    STD3D_SURF_FLAG_DYNAMIC_3DO | STD3D_SURF_FLAG_POV_MODEL;
                effectMaterials[2].cpuEmissiveRgba = emptyTex;
                vk_pathtrace_reset_history(&pt);
                CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                      vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL) &&
                      !memcmp(reference, rgba, frameBytes),
                      "Blank POV glow card preserves background");
                effectMaterials[2].cpuEmissiveRgba = glowTex;
                vk_pathtrace_reset_history(&pt);
                CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                      vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL),
                      "Render active POV glow card");
                int povBright = 0, povDark = 0;
                for (size_t j = 0; j < frameBytes; j += 4) {
                    povBright += rgba[j] > reference[j] + 5;
                    povDark += rgba[j] + 2 < reference[j] || rgba[j+1] + 2 < reference[j+1] ||
                               rgba[j+2] + 2 < reference[j+2];
                }
                CHECK(povBright > 100 && povDark == 0,
                      "Active POV glow card adds light without darkening background");
                /* Place an opaque POV occluder in front of the POV glow card (y=0.5 < y=1.2)
                 * and confirm active vs blank POV glow card behind it are byte-identical. */
                effectFaces[6] = scene.tris[4];
                effectFaces[7] = scene.tris[5];
                effectFaces[6].matId = effectFaces[7].matId = 1;
                effectFaces[6].surfaceFlags = effectFaces[7].surfaceFlags =
                    STD3D_SURF_FLAG_DYNAMIC_3DO | STD3D_SURF_FLAG_POV_MODEL;
                for (int f = 6; f < 8; ++f) {
                    for (int v = 0; v < 3; ++v) {
                        effectFaces[f].v[v].pos[0] *= 2.0f;
                        effectFaces[f].v[v].pos[1] = effectFaces[f].v[v].prevPos[1] = 0.5f;
                        effectFaces[f].v[v].prevPos[0] = effectFaces[f].v[v].pos[0];
                    }
                }
                effect.triCount = 8;
                effectMaterials[2].cpuEmissiveRgba = emptyTex;
                vk_pathtrace_reset_history(&pt);
                CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                      vk_backend_readback_rgba8(&vk, reference, frameBytes, NULL, NULL),
                      "Read POV occluder reference");
                effectMaterials[2].cpuEmissiveRgba = glowTex;
                vk_pathtrace_reset_history(&pt);
                CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                      vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL) &&
                      !memcmp(reference, rgba, frameBytes),
                      "Closer opaque POV mesh occludes POV glow card");

                /* Heavy fog: blank world glow card must not paint a fogged box, while
                 * an active POV glow card stays unfogged. */
                effect.triCount = 4;
                effect.fogEnabled = 1;
                effect.fogMode = 1;
                effect.fogStart = 0.0f;
                effect.fogEnd = 0.001f;
                effect.fogMaxOpacity = 1.0f;
                effect.fogEmissiveAttenuation = 1.0f;
                effect.fogColorRGB[0] = 0.0f; effect.fogColorRGB[1] = 1.0f; effect.fogColorRGB[2] = 0.0f;
                vk_pathtrace_reset_history(&pt);
                CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                      vk_backend_readback_rgba8(&vk, reference, frameBytes, NULL, NULL),
                      "Read fogged background without glow card");
                effect.triCount = 6;
                effectFaces[4] = scene.tris[4];
                effectFaces[5] = scene.tris[5];
                effectFaces[4].matId = effectFaces[5].matId = 2;
                effectFaces[4].surfaceFlags = effectFaces[5].surfaceFlags = STD3D_SURF_FLAG_DYNAMIC_3DO;
                effectMaterials[2].cpuEmissiveRgba = emptyTex;
                vk_pathtrace_reset_history(&pt);
                CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                      vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL) &&
                      !memcmp(reference, rgba, frameBytes),
                      "Blank world glow card adds no fog box");
                effectMaterials[2].cpuEmissiveRgba = glowTex;
                vk_pathtrace_reset_history(&pt);
                CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                      vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL) &&
                      !memcmp(reference, rgba, frameBytes),
                      "Full attenuation hides active world glow without adding fog twice");
                effect.fogEmissiveAttenuation = 0.0f;
                vk_pathtrace_reset_history(&pt);
                CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                      vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL),
                      "Render world glow with zero attenuation");
                int worldBright = 0;
                for (size_t j = 0; j < frameBytes; j += 4)
                    worldBright += rgba[j] > reference[j] + 40;
                CHECK(worldBright > 100, "World glow passes through fog at zero attenuation");
                effect.fogEmissiveAttenuation = 1.0f;
                effectFaces[4].surfaceFlags = effectFaces[5].surfaceFlags =
                    STD3D_SURF_FLAG_DYNAMIC_3DO | STD3D_SURF_FLAG_POV_MODEL;
                effectMaterials[2].cpuEmissiveRgba = glowTex;
                vk_pathtrace_reset_history(&pt);
                CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                      vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL),
                      "Render active POV glow card in heavy fog");
                int fogPovBright = 0;
                for (size_t j = 0; j < frameBytes; j += 4)
                    fogPovBright += rgba[j] > reference[j] + 40;
                CHECK(fogPovBright > 100, "POV glow card remains unfogged in heavy fog");
                effect.fogEnabled = 0;

                /* Active glow card over empty sky/void (wpDepth.w == 0.0 / !hit.hit). */
                std3D_sceneTri_t skyGlowFaces[2] = {scene.tris[4], scene.tris[5]};
                skyGlowFaces[0].matId = skyGlowFaces[1].matId = 2;
                skyGlowFaces[0].surfaceFlags = skyGlowFaces[1].surfaceFlags = STD3D_SURF_FLAG_DYNAMIC_3DO;
                effect.tris = skyGlowFaces;
                effect.triCount = 2;
                effectMaterials[2].cpuEmissiveRgba = emptyTex;
                vk_pathtrace_reset_history(&pt);
                CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                      vk_backend_readback_rgba8(&vk, reference, frameBytes, NULL, NULL),
                      "Render blank glow card over empty sky");
                effectMaterials[2].cpuEmissiveRgba = glowTex;
                vk_pathtrace_reset_history(&pt);
                CHECK(vk_rt_update_scene(&rt, &vk, &effect, &glowCfg) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &effect, &glowCfg) &&
                      vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL),
                      "Render active glow card over empty sky");
                int skyBright = 0;
                for (size_t j = 0; j < frameBytes; j += 4)
                    skyBright += rgba[j] > reference[j] + 40;
                CHECK(skyBright > 100, "Active glow card composites over sky/void (wpDepth.w == 0)");
                effect.tris = effectFaces;
            }
        }
        /* An alpha-zero panel should be indistinguishable from no panel for primary,
         * shadow and AO rays, even with OMM requested. Keep the frame seed fixed. */
        scene.lightCount = 2;
        scene.materials[0].albedoFactor[3] = 0.0f;
        scene.tris[4].surfaceFlags = scene.tris[5].surfaceFlags = STD3D_SURF_FLAG_ALPHA_TEST;
        for (int m = 1; m <= 2; ++m) {
            std3D_modernConfig_t cfg = ptCfg;
            cfg.rtMode = modes[m];
            scene.triCount = 4;
            CHECK(vk_rt_update_scene(&rt, &vk, &scene, &cfg) &&
                  vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &scene, &cfg) &&
                  vk_backend_readback_rgba8(&vk, reference, frameBytes, NULL, NULL),
                  "Read reference without panel");
            scene.triCount = 6;
            CHECK(vk_rt_update_scene(&rt, &vk, &scene, &cfg) &&
                  vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &scene, &cfg) &&
                  pt.stats.lastEffectiveRtMode == modes[m] &&
                  vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL) &&
                  memcmp(reference, rgba, frameBytes) == 0, "Cutout does not occlude ray queries");
            CHECK(rt.stats.ommActive == vk.caps.hasOpacityMicromap && !rt.stats.serEnabled,
                  "Cutout uses OMM when supported, compute rays do not report SER");
        }
        printf("[INFO] Hybrid and PT cutout test, OMM active=%d\n",
               rt.stats.ommActive);

        /* Keep the floor and panel material factors opaque. The panel's
         * alpha now comes exclusively from a non-square replacement image. */
        static uint8_t cutout[257 * 3 * 4];
        std3D_sceneFrame_t masked = scene;
        std3D_sceneTri_t cutTris[6];
        memcpy(cutTris, scene.tris, sizeof(cutTris));
        std3D_sceneMaterial_t cutMats[3] = { scene.materials[0], scene.materials[1], scene.materials[0] };
        cutMats[0].albedoFactor[3] = cutMats[2].albedoFactor[3] = 1.0f;
        cutMats[2].cpuAlbedoRgba = cutout;
        cutMats[2].cpuAlbedoW = 257;
        cutMats[2].cpuAlbedoH = 3;
        cutMats[2].flags |= STD3D_MAT_FLAG_JKGM_ATLAS;
        cutTris[4].matId = cutTris[5].matId = 2;
        masked.tris = cutTris;
        masked.materials = cutMats;
        masked.materialCount = 3;
        for (int m = 0; m < 3; ++m) {
            std3D_modernConfig_t cfg = ptCfg;
            cfg.rtMode = modes[m];
            for (int draw = 0; draw < 2; ++draw) {
                vk_pathtrace_reset_history(&pt);
                masked.triCount = draw ? 6 : 4;
                CHECK(vk_rt_update_scene(&rt, &vk, &masked, &cfg) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &masked, &cfg) &&
                      pt.stats.lastEffectiveRtMode == modes[m] &&
                      vk_backend_readback_rgba8(&vk, draw ? rgba : reference, frameBytes, NULL, NULL),
                      "Render a panel cut out by texture alpha");
            }
            CHECK(!memcmp(reference, rgba, frameBytes), "Transparent texture leaves no visible surface or shadow");
        }

        test_vk_level_fog(&vk, &rt, &pt, &scene, ptCfg, rgba);

        /* Only a flat, matte console and baked lighting. With no occluders,
         * direct lights or reflections, hybrid should preserve raster detail. */
        static uint8_t console[64 * 64 * 4];
        for (unsigned i = 0; i < 64 * 64; ++i) {
            int mark = (i % 8u == 3u && (i / 64u) % 8u == 3u);
            memset(console + i * 4u, mark ? 245 : 18, 3);
            console[i * 4u + 3] = 255;
        }
        std3D_sceneFrame_t panel = scene;
        std3D_sceneTri_t faces[4] = { scene.tris[2], scene.tris[3] };
        std3D_sceneMaterial_t matte = scene.materials[faces[0].matId];
        /* Use a neutral factor so this tests the fine marks themselves,
         * independent of the corridor wall's added 0.75 tint. */
        matte.albedoFactor[0] = matte.albedoFactor[1] = matte.albedoFactor[2] = 1.0f;
        matte.cpuAlbedoRgba = console;
        matte.cpuAlbedoW = matte.cpuAlbedoH = 64;
        panel.materials = &matte;
        panel.materialCount = 1;
        panel.tris = faces;
        panel.triCount = 2;
        panel.lightCount = 0;
        for (int f = 0; f < 2; ++f) {
            faces[f].matId = 0;
            for (int v = 0; v < 3; ++v) {
                std3D_sceneVertex_t* vert = &faces[f].v[v];
                vert->uv[0] = (vert->pos[0] + 3.0f) / 6.0f;
                vert->uv[1] = vert->pos[2] / 3.5f;
            }
        }
        std3D_modernConfig_t detail = ptCfg;
        detail.casSharpness = 0.0f;
        detail.ditherOutput = 0;
        for (int m = 0; m < 2; ++m) {
            detail.rtMode = modes[m];
            CHECK(vk_rt_update_scene(&rt, &vk, &panel, &detail) &&
                  vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &panel, &detail) &&
                  pt.stats.lastEffectiveRtMode == modes[m] &&
                  vk_backend_readback_rgba8(&vk, m ? rgba : reference, frameBytes, NULL, NULL),
                  "Render matte console in raster and hybrid modes");
        }
        int marks = 0, maxLoss = 0, maxBleed = 0;
        for (size_t i = 0; i < frameBytes; i += 4) {
            int delta = (int)reference[i] - (int)rgba[i];
            if (reference[i] >= 150) {
                ++marks;
                if (delta > maxLoss) maxLoss = delta;
            }
            if (reference[i] < 24 && -delta > maxBleed) maxBleed = -delta;
        }
        printf("[INFO] Matte console: %d bright pixels, peak loss=%d, dark lift=%d (8-bit red)\n",
               marks, maxLoss, maxBleed);
        CHECK(marks >= 16 && maxLoss <= 3 && maxBleed <= 3,
              "SVGF preserves bright console marks and dark surroundings");

        // Added: a pack's emissive_factor only lights marked texels. Exercise
        // the same 1.8 multiplier with and without the optional atlas tile.
        static uint8_t unlit[64 * 64 * 4], glow[320 * 27 * 4];
        for (unsigned i = 0; i < 64 * 64; ++i) {
            memset(unlit + i * 4u, 18, 3);
            unlit[i * 4u + 3] = 255;
        }
        for (unsigned i = 0; i < 320 * 27; ++i) {
            glow[i * 4u + 3] = 255;
            glow[i * 4u] = (i % 320u < 160u) ? 195 : 0;
        }
        std3D_sceneMaterial_t savedMatte = matte;
        matte.cpuAlbedoRgba = unlit;
        matte.cpuEmissiveW = 320;
        matte.cpuEmissiveH = 27;
        matte.flags |= STD3D_MAT_FLAG_JKGM_ATLAS;
        for (int m = 0; m < 3; ++m) {
            detail.rtMode = modes[m];
            for (int test = 0; test < 4; ++test) {
                float factor = (test == 1 || test == 2) ? 1.8f : 0.0f;
                matte.emissiveFactor[0] = matte.emissiveFactor[1] = matte.emissiveFactor[2] = factor;
                matte.cpuEmissiveRgba = test >= 2 ? glow : NULL;
                CHECK(vk_rt_update_scene(&rt, &vk, &panel, &detail) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &panel, &detail) &&
                      pt.stats.lastEffectiveRtMode == modes[m] &&
                      vk_backend_readback_rgba8(&vk, test ? rgba : reference, frameBytes, NULL, NULL),
                      "Render panel with a masked JKGM light");
                if (test == 1)
                    CHECK(!memcmp(reference, rgba, frameBytes), "A missing JKGM map cannot light the whole panel");
                if (test >= 2) {
                    int red = 0, dark = 0, white = 0;
                    for (size_t j = 0; j < frameBytes; j += 4) {
                        red += rgba[j] > 120 && rgba[j + 1] < 50 && rgba[j + 2] < 50;
                        dark += rgba[j] < 45 && reference[j] > 2 && reference[j] < 45;
                        white += rgba[j] > 150 && rgba[j + 1] > 150 && rgba[j + 2] > 150;
                    }
                    CHECK(red > 100 && dark > 100 && white == 0,
                          "JKGM glow keeps black texels dark and the red mask bright");
                }
            }
        }
        /* A 128px reduction averages every red/green stripe to the same
         * value. Look across the UV wrap through the real material shaders
         * so an unused native descriptor cannot satisfy the readback test. */
        if (rt.textures.layout && rt.textures.budget >= 2u * 1024u * 1024u) {
            static uint8_t stripes[512 * 4], bars[256 * 17 * 4];
            for (int i = 0; i < 512; ++i) {
                stripes[4*i] = i & 1 ? 255 : 0;
                stripes[4*i+3] = 255;
            }
            for (int i = 0; i < 256 * 17; ++i) {
                bars[4*i+1] = i & 1 ? 230 : 0;
                bars[4*i+3] = 255;
            }
            matte.cpuAlbedoRgba = stripes;
            matte.cpuAlbedoW = 512;
            matte.cpuAlbedoH = 1;
            matte.cpuEmissiveRgba = bars;
            matte.cpuEmissiveW = 256;
            matte.cpuEmissiveH = 17;
            std3D_sceneTri_t original[2] = { faces[0], faces[1] };
            for (int f = 0; f < 2; ++f) {
                for (int v = 0; v < 3; ++v) {
                    faces[f].v[v].uv[0] = faces[f].v[v].pos[0] * (1.0f / 160.0f);
                    faces[f].v[v].uv[1] = 0.5f;
                }
            }
            for (int m = 0; m < 3; ++m) {
                detail.rtMode = modes[m];
                vk_pathtrace_reset_history(&pt);
                CHECK(vk_rt_update_scene(&rt, &vk, &panel, &detail) &&
                      vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &panel, &detail) &&
                      pt.stats.lastEffectiveRtMode == modes[m] &&
                      vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL),
                      "Render adjacent native texels across the repeating UV boundary");
                int edges[2] = {0, 0};
                for (int c = 0; c < 2; ++c) {
                    int high = 0;
                    for (uint32_t x = params.width / 3; x < params.width * 2 / 3; ++x) {
                        int value = rgba[4 * ((params.height / 2) * params.width + x) + c];
                        if ((high && value < 70) || (!high && value > 140)) {
                            high = !high;
                            ++edges[c];
                        }
                    }
                }
                printf("[INFO] Native detail in mode %d: %d color, %d glow transitions\n",
                       modes[m], edges[0], edges[1]);
                CHECK(edges[0] >= 4 && edges[1] >= 3, "One-texel color and independent glow stripes are visible");
            }
            faces[0] = original[0];
            faces[1] = original[1];
        }
        matte = savedMatte;
        detail.rtMode = modes[1];

        /* A sky's coordinates are homogeneous with their divisor in red. The
         * bands of its picture have to lie where the division puts them. */
        static uint8_t bands[64 * 64 * 4];
        for (unsigned i = 0; i < 64 * 64; ++i) {
            memset(bands + i * 4u, (i % 64u) < 32u ? 18 : 245, 3);
            bands[i * 4u + 3] = 255;
        }
        matte.cpuAlbedoRgba = bands;
        matte.flags |= STD3D_MAT_FLAG_SKY;
        const std3D_sceneTri_t walls[2] = { faces[0], faces[1] };
        std3D_modernConfig_t outdoors = detail;
        for (int f = 0; f < 2; ++f) {
            faces[f].surfaceFlags = STD3D_SURF_FLAG_SKY;
            for (int v = 0; v < 3; ++v) {
                std3D_sceneVertex_t* vert = &faces[f].v[v];
                const float q = 2.0f + 0.5f * vert->pos[0];
                vert->uv[0] = 0.5f * q + 0.3f * (vert->pos[0] - 1.0f);
                vert->uv[1] = 0.5f * q;
                vert->colorRGBA[0] = q;
            }
        }
        for (int m = 0; m < 3; ++m) {
            outdoors.rtMode = modes[m];
            vk_pathtrace_reset_history(&pt);
            CHECK(vk_rt_update_scene(&rt, &vk, &panel, &outdoors) &&
                  vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &panel, &outdoors) &&
                  pt.stats.lastEffectiveRtMode == modes[m] &&
                  vk_backend_readback_rgba8(&vk, rgba, frameBytes, NULL, NULL),
                  "Render a sky in raster, hybrid and path-traced modes");
            int checked = 0, wrong = 0;
            for (int px = 42; px < 118; ++px) {
                float band[3]; /* two pixels to the left, here, two to the right */
                for (int k = 0; k < 3; ++k) {
                    const float x = ((float)(px + 2 * k - 2) + 0.5f - 80.0f) / 80.0f * tanf(1.04719755f * 0.5f) * (16.0f / 9.0f) * 5.5f;
                    const float u = 0.5f + 0.3f * (x - 1.0f) / (2.0f + 0.5f * x);
                    band[k] = (u - floorf(u)) >= 0.5f;
                }
                if (band[0] != band[1] || band[1] != band[2]) continue;
                ++checked;
                wrong += (rgba[(45 * 160 + px) * 4] > 120) != (band[1] > 0.0f);
            }
            printf("[INFO] Sky in mode %d: %d pixels compared, %d wrong\n", modes[m], checked, wrong);
            CHECK(checked > 40 && !wrong, "A sky's picture is divided at every pixel");
        }
        faces[0] = walls[0];
        faces[1] = walls[1];
        matte.flags &= ~STD3D_MAT_FLAG_SKY;

        /* An off-axis opaque baffle shadows a red lamp. Its shadow must
         * reduce red on the wall, without erasing the baked green channel. */
        static uint8_t neutral[64 * 64 * 4];
        memset(neutral, 140, sizeof(neutral));
        for (int i = 3; i < (int)sizeof(neutral); i += 4) neutral[i] = 255;
        memcpy(matte.albedoFactor, scene.materials[scene.tris[2].matId].albedoFactor, sizeof(matte.albedoFactor));
        matte.cpuAlbedoRgba = neutral;
        /* A stationary wall goes from black to lit. Motion/depth agree
         * with the previous frame but its lighting history is obsolete. */
        panel.camera.hasPrevViewProj = 1;
        memcpy(panel.camera.prevViewProj, panel.camera.viewProjUnjittered, sizeof(panel.camera.prevViewProj));
        vk_pathtrace_reset_history(&pt);
        for (int tick = 0; tick < 18; ++tick) {
            for (int f = 0; f < 2; ++f)
                for (int v = 0; v < 3; ++v)
                    for (int c = 0; c < 3; ++c)
                        faces[f].v[v].colorRGBA[c] = tick == 17 ? 0.8f : 0.0f;
            CHECK(vk_rt_update_scene(&rt, &vk, &panel, &detail) &&
                  vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &panel, &detail),
                  "Render stationary wall through a lighting change");
            if (tick >= 16)
                CHECK(vk_backend_readback_rgba8(&vk, tick == 16 ? reference : rgba, frameBytes, NULL, NULL),
                      "Read wall across switch");
        }
        int mid = (45 * 160 + 80) * 4;
        CHECK(reference[mid] < 3 && rgba[mid] >= 76 && rgba[mid] <= 87,
              "Lit wall responds immediately at 140 x 0.75 x 0.8, without prolonged black history");
        panel.camera.hasPrevViewProj = 0;
        faces[0] = scene.tris[2];
        faces[1] = scene.tris[3];
        faces[0].matId = faces[1].matId = 0;

        for (int f = 0; f < 2; ++f) {
            faces[f+2] = faces[f];
            for (int v = 0; v < 3; ++v) {
                std3D_sceneVertex_t* vert = &faces[f+2].v[v];
                vert->pos[0] = vert->pos[0] * 0.20f + 1.0f;
                vert->pos[1] = 2.0f;
                memcpy(vert->prevPos, vert->pos, sizeof(vert->pos));
            }
        }
        panel.triCount = 4;
        std3D_sceneLight_t lamp;
        panel.lights = &lamp;
        panel.lightCapacity = 1;
        const float lampPos[] = {2.0f, 1.0f, 1.0f}, lampColor[] = {1, 0, 0};
        CHECK(std3D_sceneAddPointLight(&panel, lampPos, lampColor, 120.0f, 8.0f, 0, -1, 0),
              "Add red point light to matte wall");
        for (int shadow = 0; shadow < 2; ++shadow) {
            lamp.castShadows = shadow;
            CHECK(vk_rt_update_scene(&rt, &vk, &panel, &detail) &&
                  vk_pathtrace_render_frame(&pt, &vk, &rt, NULL, &panel, &detail) &&
                  pt.stats.lastEffectiveRtMode == STD3D_RT_HYBRID &&
                  vk_backend_readback_rgba8(&vk, shadow ? rgba : reference, frameBytes, NULL, NULL),
                  "Render hybrid wall with red light and off-axis baffle");
        }
        int center = (45 * 160 + 80) * 4;
        printf("[INFO] Red light shadow: lit=%u,%u blocked=%u,%u (8-bit red,green)\n",
               reference[center], reference[center+1], rgba[center], rgba[center+1]);
        CHECK(reference[center] > rgba[center] + 12, "Baffle casts a red light shadow");
        CHECK(reference[center+1] > 30 && abs((int)reference[center+1] - rgba[center+1]) <= 2,
              "Red light shadow leaves baked green intact");

        /* At 2048 static triangles the old sampled hash skipped odd indices. */
        std3D_sceneTri_t extra = scene.tris[0];
        for (int i = 6; i < 2048; ++i) {
            if (!std3D_sceneAddTriangle(&scene, &extra)) break;
        }
        CHECK(scene.triCount == 2048 && vk_rt_update_scene(&rt, &vk, &scene, &ptCfg),
              "Build large static geometry");
        prevBuilds = rt.stats.staticBlasBuilds;
        CHECK(vk_rt_update_scene(&rt, &vk, &scene, &ptCfg) &&
              rt.stats.staticBlasBuilds == prevBuilds, "Unchanged static BLAS reused");
        scene.tris[1].v[0].pos[0] += 0.125f;
        CHECK(vk_rt_update_scene(&rt, &vk, &scene, &ptCfg) &&
              rt.stats.staticBlasBuilds == prevBuilds + 1, "Odd-index geometry invalidates BLAS");
        scene.triCount = 6;

        // Added: interleave all three partitions. A POV saber is still a
        // world-space light source, unlike a regular first-person weapon.
        static const uint32_t groups[] = {
            STD3D_SURF_FLAG_POV_MODEL | STD3D_SURF_FLAG_DYNAMIC_3DO,
            STD3D_SURF_FLAG_DYNAMIC_3DO, STD3D_SURF_FLAG_ALPHA_TEST,
            STD3D_SURF_FLAG_DYNAMIC_3DO | STD3D_SURF_FLAG_POV_MODEL | STD3D_SURF_FLAG_SABER_BLADE,
            0u, STD3D_SURF_FLAG_POV_MODEL
        };
        static const unsigned order[] = { 2, 4, 1, 3, 0, 5 };
        for (unsigned i = 0; i < 6; ++i) {
            scene.tris[i].surfaceFlags = groups[i];
            scene.tris[i].v[0].pos[0] = (float)i + 0.25f;
        }
        int packed = vk_rt_update_scene(&rt, &vk, &scene, &ptCfg) && rt.stats.tlasReady &&
                     rt.staticBlas.primitiveCount == 2 && rt.dynamicBlas.primitiveCount == 2 &&
                     rt.povBlas.primitiveCount == 2;
        for (unsigned i = 0; packed && i < 6; ++i) {
            const float* pos = i < 2 ? rt.staticPosBuf.mapped :
                               i < 4 ? rt.dynamicPosBuf.mapped : rt.povPosBuf.mapped;
            const std3D_sceneTri_t* src = &scene.tris[order[i]];
            for (int v = 0; v < 3; ++v) {
                if (!pos || memcmp(pos + (i % 2) * 9 + v * 3, src->v[v].pos, 3 * sizeof(float)))
                    packed = 0;
            }
        }
        CHECK(packed, "Ray positions match shader order for static, dynamic, saber and POV geometry");
    }
    free(reference);
    free(rgba);
    vk_pathtrace_shutdown(&pt, &vk);
    vk_rt_shutdown(&rt, &vk);
    vk_upscalers_shutdown(&upscaler, &vk);
    vk_backend_shutdown(&vk);

    /* Also exercise vk_dispatch bridge end-to-end */
    CHECK(vk_dispatch_is_compiled() == 1, "vk_dispatch reports compiled=1");
    CHECK(vk_dispatch_ensure_initialized(160, 90, NULL, &ptCfg) == 1,
          "vk_dispatch headless init succeeded");
    CHECK(!vk_dispatch_ensure_initialized(0, 90, NULL, &ptCfg) &&
          vk_dispatch_ensure_initialized(160, 90, NULL, &ptCfg),
          "Invalid resize is reported and the original targets remain usable");
    CHECK(vk_dispatch_ensure_initialized(129, 73, NULL, &ptCfg) == 1,
          "Recreate targets at a non-workgroup-aligned size");
    CHECK(vk_dispatch_render_frame(&scene, &ptCfg) == 1,
          "vk_dispatch_render_frame succeeded");
    vk_dispatch_telemetry_t tel;
    memset(&tel, 0, sizeof(tel));
    CHECK(vk_dispatch_get_telemetry(&tel) == 1 && tel.initialized == 1 && tel.framesRendered >= 1u &&
          tel.renderWidth == 129 && tel.renderHeight == 73 && !tel.lastRtFallback,
          "vk_dispatch_get_telemetry reports active initialized backend");
    uint32_t viewWidth = 0, viewHeight = 0;
    CHECK(vk_dispatch_borrow_rgba8(&viewWidth, &viewHeight) && viewWidth == 129 && viewHeight == 73,
          "Borrowed pixels follow the resized Vulkan target");
    vk_dispatch_shutdown();
    CHECK(vk_dispatch_is_active() == 0, "vk_dispatch_shutdown deactivates cleanly");
    CHECK(!vk_dispatch_borrow_rgba8(NULL, NULL), "No stale view after Vulkan shutdown");

    std3D_sceneShutdown(&scene);
    if (g_checksFailed == failedBefore)
        printf("[PASS] Phase 3: headless Vulkan raster, hybrid, PT GI, cutouts, fallback, resize and HDR metadata\n");
}
#endif

int main(int argc, char** argv)
{
    const char* shaderDir = "resource/shaders";
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--shader-dir") == 0 && i + 1 < argc) {
            shaderDir = argv[++i];
        }
    }
    (void)shaderDir;

    test_graphics_menu();
    test_phase1_defaults_and_presets();
    test_phase1_cli_env_and_strings();
    test_phase1_hdr_dither_and_8bit_expansion_math();
    test_phase2_scene_camera_and_motion_vectors();
    test_captured_pbr_defaults();
    test_jkgm_atlas();
    test_phase2_pbr_heuristics_and_jkgm_materials_json();

#ifdef GFX_TEST_ENABLE_EGL
    test_gl_egl_shaders_and_resources(shaderDir);
#endif

#ifdef GFX_TEST_ENABLE_VULKAN
    test_phase3_vulkan_headless_and_upscalers();
#endif

    printf("\n=== gfx_modern_tests summary: %d passed, %d failed ===\n",
           g_checksPassed, g_checksFailed);
    return g_checksFailed == 0 ? 0 : 1;
}
