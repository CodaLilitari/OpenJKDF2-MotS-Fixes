#version 460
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
const uint ATLAS_INVALID    = 0xFFFFFFFFu;
const uint ATLAS_GRID       = 32u;
const int  ATLAS_TILE_I     = 128;
const float ATLAS_TILE      = 128.0;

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
} ubo;

struct GpuMaterial {
    vec4 albedoFactor;
    vec4 emissiveRough;
    vec4 metalFlags; /* x=metallic, y=disp, z=matFlags, w=atlasTileIdx (0xFFFFFFFF if untextured) */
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
layout(location = 1) out vec4 outAlbedoMetallic;
layout(location = 2) out vec4 outNormalRoughness;
layout(location = 3) out vec4 outWorldPosDepth;
layout(location = 4) out vec2 outMotionVectors;

vec4 sampleAtlas(uint tileIdx, vec2 uv)
{
    ivec2 base = ivec2(int(tileIdx % ATLAS_GRID) * ATLAS_TILE_I,
                       int(tileIdx / ATLAS_GRID) * ATLAS_TILE_I);
    vec2 p = fract(uv) * ATLAS_TILE - vec2(0.5);
    /* Sub-texel anti-aliased 1997 pixel-art filtering: 1-screen-pixel crisp edges when
     * magnified up close, smooth 4-tap wrapped bilinear when minified in the distance. */
    vec2 fw = max(fwidth(uv) * ATLAS_TILE, vec2(1e-4));
    vec2 f = clamp((fract(p) - 0.5) / min(fw, vec2(1.0)) + 0.5, 0.0, 1.0);
    ivec2 i0 = ivec2(floor(p));
    ivec2 p00 = ivec2(i0.x & 127,       i0.y & 127);
    ivec2 p10 = ivec2((i0.x + 1) & 127, i0.y & 127);
    ivec2 p01 = ivec2(i0.x & 127,       (i0.y + 1) & 127);
    ivec2 p11 = ivec2((i0.x + 1) & 127, (i0.y + 1) & 127);
    vec4 c00 = texelFetch(uAlbedoAtlas, base + p00, 0);
    vec4 c10 = texelFetch(uAlbedoAtlas, base + p10, 0);
    vec4 c01 = texelFetch(uAlbedoAtlas, base + p01, 0);
    vec4 c11 = texelFetch(uAlbedoAtlas, base + p11, 0);
    return mix(mix(c00, c10, f.x), mix(c01, c11, f.x), f.y);
}

vec3 srgbToLinear(vec3 c)
{
    return pow(max(c, vec3(0.0)), vec3(2.2));
}

float distributionGGX(vec3 N, vec3 H, float roughness)
{
    float a  = roughness * roughness;
    float a2 = a * a;
    float NdotH  = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;
    float denom  = NdotH2 * (a2 - 1.0) + 1.0;
    return a2 / max(PI * denom * denom, 1e-5);
}

float geometrySchlickGGX(float NdotV, float roughness)
{
    float r = roughness + 1.0;
    float k = (r * r) * 0.125;
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-5);
}

float geometrySmith(vec3 N, vec3 V, vec3 L, float roughness)
{
    return geometrySchlickGGX(max(dot(N, V), 0.0), roughness) *
           geometrySchlickGGX(max(dot(N, L), 0.0), roughness);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0)
{
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 evalPbrBrdf(vec3 N, vec3 V, vec3 L, vec3 albedo, float roughness, float metallic)
{
    float NdotL = max(dot(N, L), 0.0);
    float NdotV = max(dot(N, V), 0.001);
    if (NdotL <= 0.0) return vec3(0.0);

    vec3 H = normalize(V + L);
    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    float D = distributionGGX(N, H, roughness);
    float G = geometrySmith(N, V, L, roughness);
    vec3  F = fresnelSchlick(max(dot(H, V), 0.0), F0);

    vec3 spec = (D * G * F) / max(4.0 * NdotV * NdotL, 1e-4);
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    vec3 diff = kD * albedo / PI;
    return (diff + spec) * NdotL;
}

vec3 closestPointOnSegment(vec3 P, vec3 A, vec3 B)
{
    vec3 AB = B - A;
    float denom = dot(AB, AB);
    if (denom < 1e-6) return A;
    float t = clamp(dot(P - A, AB) / denom, 0.0, 1.0);
    return A + AB * t;
}

void main()
{
    uint matId = inMatFlags.x;
    uint sFlags = inMatFlags.y;

    vec4 matAlbedo = vec4(1.0);
    vec3 matEmissive = vec3(0.0);
    float roughness = 0.65;
    float metallic = 0.05;
    uint atlasTile = ATLAS_INVALID;

    if (matId < ubo.counts.w) {
        GpuMaterial m = materials[matId];
        matAlbedo = m.albedoFactor;
        matEmissive = m.emissiveRough.rgb;
        roughness = clamp(m.emissiveRough.w, 0.04, 1.0);
        metallic = clamp(m.metalFlags.x, 0.0, 1.0);
        atlasTile = floatBitsToUint(m.metalFlags.w);
    }

    if ((sFlags & SURF_METAL) != 0u) {
        metallic = max(metallic, 0.40);
        roughness = min(roughness, 0.54);
    }
    if ((sFlags & SURF_WATER) != 0u) {
        roughness = min(roughness, 0.08);
        metallic = 0.0;
    }

    bool hasTex = (atlasTile != ATLAS_INVALID);
    vec4 texSample = hasTex ? sampleAtlas(atlasTile, inUv) : vec4(1.0);
    float alpha = texSample.a * inColor.a * matAlbedo.a;
    if ((sFlags & SURF_ALPHA_TEST) != 0u && alpha < 0.5) {
        discard;
    }

    /* Convert authored sRGB texture albedo and JK1/MotS vertex lighting into linear space */
    vec3 albedo;
    vec3 bakedLight;
    if (hasTex) {
        albedo = srgbToLinear(texSample.rgb) * matAlbedo.rgb;
        bakedLight = srgbToLinear(clamp(inColor.rgb, vec3(0.0), vec3(2.0)));
    } else {
        albedo = srgbToLinear(max(inColor.rgb * matAlbedo.rgb, vec3(0.0)));
        bakedLight = vec3(0.0);
    }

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
        albedo = vec3(1.0);
        metallic = 0.0;
        roughness = 1.0;
        /* Depth w = 0.0 bypasses RTAO/shadow darkening, SVGF cross-blurring, and albedo demodulation */
        outWorldPosDepth = vec4(inWorldPos, 0.0);
    } else if ((sFlags & SURF_SKY) != 0u) {
        if (hasTex) {
            directHdr = albedo * 1.15 + emissive;
        } else {
            vec3 skyDir = normalize(inWorldPos - ubo.camPos.xyz);
            float h = clamp(skyDir.z * 0.5 + 0.5, 0.0, 1.0);
            vec3 skyLin = srgbToLinear(max(ubo.skyFog1.rgb, vec3(0.0)));
            directHdr = mix(skyLin * 0.35, skyLin * 0.95, h) + emissive;
        }
        outWorldPosDepth = vec4(inWorldPos, 0.0);
    } else if ((sFlags & SURF_UNLIT) != 0u) {
        directHdr = albedo + emissive;
        outWorldPosDepth = vec4(inWorldPos, inLinearDepth);
    } else {
        /* Pure baked JK1/MotS sector lighting (zero additive ambient double-counting!) */
        vec3 ambLin = srgbToLinear(max(ubo.ambientFog0.rgb, vec3(0.0)));
        float metalAtten = (ubo.rtParams.x == 0u) ? (1.0 - metallic * 0.25) : 1.0;
        directHdr = hasTex ? (albedo * metalAtten * bakedLight + emissive)
                           : (albedo * ambLin * 0.65 + emissive);

        float skyGate = hasTex ? smoothstep(0.25, 0.80, max(inColor.r, max(inColor.g, inColor.b))) : 1.0;
        uint lightCount = min(ubo.counts.z, 64u);
        for (uint i = 0u; i < lightCount; ++i) {
            GpuLight l = lights[i];
            int ltype = int(l.posAType.w + 0.5);
            vec3 lCol = l.colorIntensity.rgb * l.colorIntensity.w * (hasTex ? 0.55 : 1.0);
            float lRad = max(l.posBRadius.w, 0.1);

            if (ltype == 2) {
                vec3 L = normalize(l.posAType.xyz);
                directHdr += evalPbrBrdf(N, V, L, albedo, roughness, metallic) * lCol * skyGate * (hasTex ? 0.55 : 1.0);
            } else if (ltype == 1) {
                vec3 segP = closestPointOnSegment(inWorldPos, l.posAType.xyz, l.posBRadius.xyz);
                vec3 toL = segP - inWorldPos;
                float dist = length(toL);
                vec3 L = toL / max(dist, 1e-4);
                float atten = 1.0 / (1.0 + dist * dist);
                float win = clamp(1.0 - pow(dist / lRad, 4.0), 0.0, 1.0);
                atten *= win * win;
                float bladeLen = length(l.posBRadius.xyz - l.posAType.xyz);
                float effRough = clamp(roughness + bladeLen / max(2.0 * (dist + 0.25), 0.25) * 0.15, 0.04, 1.0);
                directHdr += evalPbrBrdf(N, V, L, albedo, effRough, metallic) * lCol * atten;
            } else {
                vec3 toL = l.posAType.xyz - inWorldPos;
                float dist = length(toL);
                vec3 L = toL / max(dist, 1e-4);
                float atten = 1.0 / (1.0 + dist * dist);
                float win = clamp(1.0 - pow(dist / lRad, 4.0), 0.0, 1.0);
                atten *= win * win;
                directHdr += evalPbrBrdf(N, V, L, albedo, roughness, metallic) * lCol * atten;
            }
        }

        if (ubo.ambientFog0.w > 0.5) {
            float fogFactor = 0.0;
            if (ubo.skyFog1.w < 1.5) {
                float denom = max(ubo.fogEndDensity.x - ubo.fogColorStart.w, 0.001);
                fogFactor = clamp((inLinearDepth - ubo.fogColorStart.w) / denom, 0.0, 1.0);
            } else {
                float d = inLinearDepth * ubo.fogEndDensity.y;
                fogFactor = 1.0 - exp(-d * d);
            }
            directHdr = mix(directHdr, srgbToLinear(ubo.fogColorStart.rgb), clamp(fogFactor, 0.0, 0.95));
        }
        outWorldPosDepth = vec4(inWorldPos, inLinearDepth);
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

    outDirectHdr       = vec4(max(directHdr, vec3(0.0)), 1.0);
    outAlbedoMetallic  = vec4(albedo, metallic);
    outNormalRoughness = vec4(N, roughness);
    outMotionVectors   = mv;
}
