#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef OJ_NATIVE_TEXTURES
#extension GL_EXT_nonuniform_qualifier : require
#endif
/*
 * OpenJKDF2 Phase 3 — Vulkan Raster G-Buffer + PBR + Texture Atlas + Capsule Lightsaber Fragment Shader
 * SPDX-License-Identifier: 0BSD
 */

const float PI = 3.14159265359;
const uint SURF_ALPHA_TEST  = (1u << 0);
const uint SURF_SKY         = (1u << 2);
const uint SURF_WATER       = (1u << 3);
const uint SURF_METAL       = (1u << 4);
const uint SURF_FULLBRIGHT  = (1u << 5);
const uint SURF_SABER_BLADE = (1u << 9);
const uint SURF_UNLIT       = (1u << 10);

layout(std140, set = 0, binding = 0) uniform SceneUBO {
    mat4 view;
    mat4 proj;
    mat4 viewProj;
    mat4 viewProjUnjittered;
    mat4 invViewProj;
    mat4 prevViewProj;
    vec4 camPos;
    vec4 camForward;
    vec4 ambientFog0;
    vec4 skyFog1;
    vec4 fogColorStart;
    vec4 fogEndDensity;
    uvec4 counts;
    uvec4 rtParams;
    uvec4 flags;
    vec4 postParams;
    vec4 postParams2;
    ivec4 glowRect;
    vec4 fogProfile;
} ubo;

struct GpuMaterial {
    vec4 albedoFactor;
    vec4 emissiveRough;
    vec4 metalFlags; /* x=metallic, y=disp, z=matFlags + emission tile, w=atlasTileIdx (0xFFFFFFFF if untextured) */
};

struct GpuLight {
    vec4 posAType;
    vec4 posBRadius;
    vec4 colorIntensity;
    vec4 extra;
};

layout(std430, set = 0, binding = 1) readonly buffer MaterialBuffer {
    GpuMaterial materials[];
};

layout(std430, set = 0, binding = 2) readonly buffer LightBuffer {
    GpuLight lights[];
};

layout(set = 0, binding = 3) uniform sampler2D uAlbedoAtlas;

layout(location = 0) in vec3  inWorldPos;
layout(location = 1) in vec3  inPrevWorldPos;
layout(location = 2) in vec3  inNormal;
layout(location = 3) in vec2  inUv;
layout(location = 4) in vec4  inColor;
layout(location = 5) in vec3  inEmissive;
layout(location = 6) flat in uvec2 inMatFlags;
layout(location = 7) in float inLinearDepth;

layout(location = 0) out vec4 outDirectHdr;
#ifndef OJ_GLOW_PASS
layout(location = 1) out vec4 outAlbedoMetallic;
layout(location = 2) out vec4 outNormalRoughness;
layout(location = 3) out vec4 outWorldPosDepth;
layout(location = 4) out vec2 outMotionVectors;
#endif

#define OJ_RASTER
#include "material_textures.inc"

vec3 srgbToLinear(vec3 c)
{
    return pow(max(c, vec3(0.0)), vec3(2.2));
}

#include "direct_lighting.inc"

void main()
{
    uint matId = inMatFlags.x;
    uint sFlags = inMatFlags.y;

    vec4 matAlbedo = vec4(1.0);
    vec3 matEmissive = vec3(0.0);
    float roughness = 0.65;
    float metallic = 0.05;
    uint atlasTile = ATLAS_INVALID;
    // Altered: keep the JKGM flag together with the optional emission tile.
    uint matFlags = 0u;

    if (matId < ubo.counts.w) {
        GpuMaterial m = materials[matId];
        matAlbedo = m.albedoFactor;
        matEmissive = m.emissiveRough.rgb;
        roughness = clamp(m.emissiveRough.w, 0.04, 1.0);
        metallic = clamp(m.metalFlags.x, 0.0, 1.0);
        atlasTile = floatBitsToUint(m.metalFlags.w);
        matFlags = floatBitsToUint(m.metalFlags.z);
    }

    if ((sFlags & SURF_METAL) != 0u) {
        metallic = max(metallic, 0.40);
        roughness = min(roughness, 0.54);
    }
    if ((sFlags & SURF_WATER) != 0u) {
        roughness = min(roughness, 0.08);
        metallic = 0.0;
    }

    vec2 faceUv = (sFlags & SURF_SKY) != 0u ? skyPictureUv(inUv, inColor.r, inWorldPos) : inUv;
    vec2 dx = dFdx(faceUv), dy = dFdy(faceUv);
    // Keep zero-coverage cards out of the opaque G-buffer. The separate raster
    // pass writes just HDR, and hybrid traces its overlay in compute.
    bool glowOnly = matAlbedo.a == 0.0 && (sFlags & SURF_SABER_BLADE) == 0u;
    bool hybrid = ubo.rtParams.x == 1u;
#ifdef OJ_GLOW_PASS
    // The single-target pass draws additive cards in raster mode and
    // the depth-matched opaque fog layer in hybrid mode.
    if (glowOnly == hybrid) discard;
#else
    if (glowOnly) discard;
#endif
    bool hasTex = (atlasTile != ATLAS_INVALID);
    bool isPack = (matFlags & (1u << 12u)) != 0u;
    vec4 texSample = hasTex ? sampleMaterial(atlasTile, faceUv, dx, dy, isPack) : vec4(1.0);
    uint emitTile = emissionTile(matFlags);
    vec3 glow = emitTile == ATLAS_INVALID ? vec3(0.0) : sampleMaterial(emitTile, faceUv, dx, dy, isPack).rgb;
    matEmissive = materialEmission(matFlags, matEmissive, glow);
#ifdef OJ_GLOW_PASS
    if (!hybrid) {
        vec3 emission = matEmissive * 0.85 * texSample.a * inColor.a;
        emission *= glowTransmission(inWorldPos, sFlags);
        outDirectHdr = vec4(max(emission, vec3(0.0)), 0.0);
        return;
    }
#endif
    float alpha = texSample.a * inColor.a * matAlbedo.a;
    if ((sFlags & SURF_ALPHA_TEST) != 0u && alpha < 0.5) {
        discard;
    }

    // The texture and the material multiplier are both display-referred.
    vec3 albedo = srgbToLinear(texSample.rgb * matAlbedo.rgb);

    vec3 N = normalize(inNormal);
    vec3 V = normalize(ubo.camPos.xyz - inWorldPos);
    if (dot(N, V) < 0.0) {
        N = -N;
    }

    vec3 emissive = inEmissive * (hasTex ? albedo : vec3(1.0)) + matEmissive;
    if ((sFlags & SURF_FULLBRIGHT) != 0u && (sFlags & SURF_SABER_BLADE) == 0u) {
        emissive = max(emissive, albedo * 0.90);
    }

    vec3 directHdr = vec3(0.0);
    float lightingHint = 1.0;
    if ((sFlags & SURF_SABER_BLADE) != 0u) {
        float taper = mix(1.0, 0.62, clamp(inUv.y, 0.0, 1.0));
        float rx = abs(inUv.x * 2.0 - 1.0) / taper;
        float ry = 0.0;
        if (inUv.y > 0.94)
            ry = (inUv.y - 0.94) / 0.06;
        else if (inUv.y < 0.02)
            ry = (0.02 - inUv.y) / 0.02;
        float d = sqrt(rx * rx + ry * ry);
        if (d > 0.54) {
            discard;
        }
        vec3 hueSrgb = matAlbedo.rgb;
        if (max(hueSrgb.r, max(hueSrgb.g, hueSrgb.b)) < 0.05)
            hueSrgb = vec3(0.25, 0.95, 0.35);
        vec3 hueLin = srgbToLinear(hueSrgb);
        float coreT = 1.0 - smoothstep(0.08, 0.28, d);
        float rimT  = clamp((d - 0.20) / 0.34, 0.0, 1.0);
        vec3 rimHdr  = hueLin * mix(2.75, 1.50, rimT);
        vec3 coreHdr = vec3(1.0, 0.99, 0.94) * 4.8 + hueLin * 1.8;
        directHdr = mix(rimHdr, coreHdr, coreT);
        emissive = directHdr;
    }
#ifdef OJ_GLOW_PASS
    outDirectHdr = sceneFogLayer(inWorldPos, sFlags, emissive);
#else
    if ((sFlags & SURF_SABER_BLADE) != 0u) {
        albedo = vec3(1.0);
        metallic = 0.0;
        roughness = 1.0;
        /* Depth w = 0.0 bypasses RTAO/shadow darkening, SVGF cross-blurring, and albedo demodulation */
        outWorldPosDepth = vec4(inWorldPos, 0.0);
    } else if ((sFlags & SURF_SKY) != 0u) {
        if (hasTex) {
            directHdr = albedo + emissive;
        } else {
            vec3 skyDir = normalize(inWorldPos - ubo.camPos.xyz);
            float h = clamp(skyDir.z * 0.5 + 0.5, 0.0, 1.0);
            vec3 skyLin = srgbToLinear(max(ubo.skyFog1.rgb, vec3(0.0)));
            directHdr = mix(skyLin * 0.35, skyLin * 0.95, h) + emissive;
        }
        outWorldPosDepth = vec4(inWorldPos, 0.0);
    } else if ((sFlags & SURF_UNLIT) != 0u) {
        directHdr = albedo + emissive;
        outWorldPosDepth = vec4(inWorldPos, hybrid ? 0.0 : inLinearDepth);
    } else {
        directHdr = authoredBase(albedo, inColor.rgb, emissive);
        float skyGate = hasTex ? sceneSkyGate(inColor.rgb) : 1.0;
        if (hybrid) {
            // Defer all lights so ray visibility is applied before the common
            // diffuse clamp. Negative hints identify untextured surfaces,
            // with -2 excluding emissive solids from ambient occlusion.
            lightingHint = hasTex ? skyGate : (any(greaterThan(emissive, vec3(0.0))) ? -2.0 : -1.0);
            // Pack corner mode above the [-2,1] hint in the existing FP16 attachment.
            lightingHint += 4.0 * float((sFlags >> 11) & 3u);
        } else {
            vec3 points = vec3(0.0);
            vec3 highlights = vec3(0.0);
            uint lightCount = min(ubo.counts.z, 64u);
            for (uint i = 0u; i < lightCount; ++i) {
                vec3 point;
                highlights += evalSceneLight(lights[i], inWorldPos, N, V, albedo,
                                              roughness, metallic, hasTex, skyGate, point);
                points += point;
            }
            directHdr = addPointDiffuse(directHdr, albedo, points * pointShare(sFlags)) + highlights;
        }
        outWorldPosDepth = vec4(inWorldPos, inLinearDepth);
    }

    if (!hybrid && ubo.ambientFog0.w > 0.5) {
        vec4 layer = sceneFogLayer(inWorldPos, sFlags, emissive);
        directHdr = directHdr * (1.0 - layer.a) + layer.rgb;
    }

    vec2 mv = vec2(0.0);
    if (ubo.flags.z != 0u) {
        vec4 currClip = ubo.viewProjUnjittered * vec4(inWorldPos, 1.0);
        vec4 prevClip = ubo.prevViewProj * vec4(inPrevWorldPos, 1.0);
        if (abs(currClip.w) > 1e-5 && abs(prevClip.w) > 1e-5) {
            vec2 currUv = vec2(currClip.x / currClip.w * 0.5 + 0.5, 0.5 - currClip.y / currClip.w * 0.5);
            vec2 prevUv = vec2(prevClip.x / prevClip.w * 0.5 + 0.5, 0.5 - prevClip.y / prevClip.w * 0.5);
            mv = prevUv - currUv;
        }
    }

    outDirectHdr       = vec4(max(directHdr, vec3(0.0)), lightingHint);
    outAlbedoMetallic  = vec4(albedo, metallic);
    outNormalRoughness = vec4(N, roughness);
    outMotionVectors   = mv;
#endif
}
