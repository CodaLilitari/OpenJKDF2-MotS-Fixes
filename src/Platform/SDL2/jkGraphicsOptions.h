/* SPDX-License-Identifier: 0BSD */
#ifndef JK_GRAPHICS_OPTIONS_H
#define JK_GRAPHICS_OPTIONS_H

#include "Platform/std3D_modern.h"
#include <string.h>

/* The menu owns a draft until OK. Legacy bloom and SSAO can independently
 * enable a pass even with the modern option off. Present one control per pass. */
typedef struct jkGraphicsDraft
{
    std3D_modernConfig_t config;
    int legacyBloom;
    int legacySsao;
    int software;
} jkGraphicsDraft;

enum jkGraphicsAction
{
    GFX_CLASSIC = 200, GFX_MODERN, GFX_ULTRA, GFX_RASTER, GFX_HYBRID, GFX_PATH,
    GFX_BACKEND, GFX_SOFTWARE,
    GFX_AA, GFX_AF, GFX_PALETTE, GFX_HDR, GFX_BLOOM, GFX_AO,
    GFX_TONEMAP, GFX_DITHER,
    GFX_LIGHTS, GFX_SHADOWS, GFX_PBR, GFX_SSR, GFX_SSGI, GFX_VELOCITY,
    GFX_RT, GFX_BOUNCES, GFX_SAMPLES, GFX_MICROMAPS, GFX_RASTER_TAA,
    GFX_UPSCALER, GFX_DISPLAY, GFX_WHITE, GFX_PEAK, GFX_BALANCE, GFX_END
};

static inline int jkGraphics_Bloom(const jkGraphicsDraft *draft)
{
    return draft->config.bloomQuality == STD3D_BLOOM_DUAL_KAWASE ? 2 : !!draft->legacyBloom;
}

static inline int jkGraphics_AO(const jkGraphicsDraft *draft)
{
    return draft->config.aoMode ? draft->config.aoMode : !!draft->legacySsao;
}

static inline void jkGraphics_ChoosePreset(std3D_modernConfig_t *cfg, int id)
{
    static const std3D_modernPreset_t presets[] = {
        STD3D_PRESET_CLASSIC, STD3D_PRESET_MODERN, STD3D_PRESET_ULTRA,
        STD3D_PRESET_MODERN, STD3D_PRESET_MODERN, STD3D_PRESET_PATHTRACE
    };
    std3D_modernApplyPreset(cfg, presets[id - GFX_CLASSIC]);
    if (id == GFX_RASTER || id == GFX_HYBRID) {
        cfg->rendererBackend = STD3D_BACKEND_VULKAN;
        cfg->rtMode = id == GFX_RASTER ? STD3D_RT_OFF : STD3D_RT_HYBRID;
    }
}

/* Match actual field values, not just the last preset identifier. */
static inline int jkGraphics_MatchingPreset(const jkGraphicsDraft *draft)
{
    if (draft->software || draft->legacyBloom || draft->legacySsao) return 0;
    const std3D_modernConfig_t *cfg = &draft->config;
    std3D_modernConfig_t preset;
    for (int id = GFX_CLASSIC; id <= GFX_PATH; ++id) {
        jkGraphics_ChoosePreset(&preset, id);
        if (memcmp(&preset, cfg, sizeof(preset)) == 0) return id;
    }
    return 0;
}

static inline void jkGraphics_Change(jkGraphicsDraft *draft, int id, int hasVulkan)
{
    std3D_modernConfig_t *c = &draft->config;
    if (!hasVulkan && ((id >= GFX_RASTER && id <= GFX_BACKEND) || (id >= GFX_RT && id < GFX_BALANCE))) return;
    if (id >= GFX_CLASSIC && id <= GFX_PATH) {
        draft->software = draft->legacyBloom = draft->legacySsao = 0;
        jkGraphics_ChoosePreset(c, id);
        return;
    }

    if (id == GFX_AA && hasVulkan && c->rendererBackend == STD3D_BACKEND_VULKAN)
        id = GFX_RASTER_TAA;
    switch (id) {
        case GFX_SOFTWARE:
            draft->software = !draft->software;
            break;
        case GFX_BACKEND:
            draft->software = 0;
            c->rendererBackend = c->rendererBackend == STD3D_BACKEND_VULKAN
                ? STD3D_BACKEND_OPENGL : STD3D_BACKEND_VULKAN;
            if (c->rendererBackend == STD3D_BACKEND_OPENGL) c->rtMode = STD3D_RT_OFF;
            break;
        case GFX_AA: c->aaMode = (c->aaMode + 1) % (STD3D_AA_TAA + 1); break;
        case GFX_AF:
            c->anisotropy = !c->anisotropy ? 2 : c->anisotropy >= 16 ? 0 : c->anisotropy * 2;
            break;
        case GFX_PALETTE: c->modernFiltering8bit = !c->modernFiltering8bit; break;
        case GFX_HDR: c->hdrPipeline = !c->hdrPipeline; break;
        case GFX_BLOOM: {
            int next = (jkGraphics_Bloom(draft) + 1) % 3;
            draft->legacyBloom = next == 1;
            c->bloomQuality = next == 2 ? STD3D_BLOOM_DUAL_KAWASE : STD3D_BLOOM_LEGACY;
            break;
        }
        case GFX_AO:
            c->aoMode = (jkGraphics_AO(draft) + 1) % (STD3D_AO_GTAO + 1);
            draft->legacySsao = 0;
            break;
        case GFX_TONEMAP: c->tonemapMode = (c->tonemapMode + 1) % (STD3D_TONEMAP_NEUTRAL + 1); break;
        case GFX_DITHER: c->ditherOutput = !c->ditherOutput; break;
        case GFX_LIGHTS:
            c->gpuLighting = !c->gpuLighting;
            if (!c->gpuLighting) c->shadows = STD3D_SHADOWS_OFF;
            break;
        case GFX_SHADOWS:
            c->shadows = (c->shadows + 1) % (STD3D_SHADOWS_PCSS + 1);
            if (c->shadows) c->gpuLighting = 1;
            break;
        case GFX_PBR: c->pbrMaterials = !c->pbrMaterials; break;
        case GFX_SSR: c->ssrMode = !c->ssrMode; break;
        case GFX_SSGI: c->ssgiMode = !c->ssgiMode; break;
        case GFX_VELOCITY: c->motionVectors = !c->motionVectors; break;
        case GFX_RT:
            draft->software = 0;
            c->rtMode = c->rendererBackend == STD3D_BACKEND_VULKAN
                ? (c->rtMode + 1) % (STD3D_RT_PATHTRACED_GI + 1) : STD3D_RT_OFF;
            c->rendererBackend = STD3D_BACKEND_VULKAN;
            break;
        case GFX_BOUNCES: c->rtBounces = c->rtBounces % 4 + 1; break;
        case GFX_SAMPLES: c->rtSpp = c->rtSpp % 8 + 1; break;
        case GFX_MICROMAPS: c->rtOpacityMicromaps = !c->rtOpacityMicromaps; break;
        case GFX_BALANCE: c->lightBalance = (c->lightBalance + 1) % 3; break;
        case GFX_UPSCALER:
            if (c->upscaler == STD3D_UPSCALER_OFF) c->upscaler = STD3D_UPSCALER_FSR3_NATIVE_AA;
            else if (c->upscaler >= STD3D_UPSCALER_FSR3_NATIVE_AA && c->upscaler < STD3D_UPSCALER_FSR3_PERF)
                ++c->upscaler;
            else c->upscaler = STD3D_UPSCALER_OFF;
            break;
        case GFX_DISPLAY: c->hdrDisplay = c->hdrDisplay == STD3D_HDR_SDR ? STD3D_HDR_SCRGB : STD3D_HDR_SDR; break;
        case GFX_WHITE: c->hdrPaperWhiteNits = c->hdrPaperWhiteNits > 380 ? 80 : c->hdrPaperWhiteNits + 20; break;
        case GFX_PEAK: c->hdrPeakNits = c->hdrPeakNits > 1900 ? 400 : c->hdrPeakNits + 100; break;
        case GFX_RASTER_TAA: c->aaMode = c->aaMode == STD3D_AA_TAA ? STD3D_AA_OFF : STD3D_AA_TAA; break;
    }
}
#endif
