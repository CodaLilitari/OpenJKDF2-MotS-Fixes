#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_ray_query : require
/*
 * OpenJKDF2 Phase 3 — Cross-Vendor RT Hybrid Compute Shader (rtMode = 1)
 * Textured rayQueryEXT soft area shadows, glossy metal/water RT reflections,
 * RTAO, and albedo-demodulated irradiance export for razor-sharp SVGF denoising.
 *
 * SPDX-License-Identifier: 0BSD
 */

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

const float PI = 3.14159265359;
const uint SURF_ALPHA_TEST  = (1u << 0);
const uint SURF_SKY         = (1u << 2);
const uint SURF_WATER       = (1u << 3);
const uint SURF_METAL       = (1u << 4);
const uint SURF_FULLBRIGHT  = (1u << 5);
const uint SURF_SABER_BLADE = (1u << 9);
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

layout(set = 0, binding = 1) uniform accelerationStructureEXT topLevelAS;

struct GpuTri {
    vec4 v0;
    vec4 v1;
    vec4 v2;
    vec4 pv0;
    vec4 pv1;
    vec4 pv2;
    vec4 n0;
    vec4 n1;
    vec4 n2;
    vec4 c0;
    vec4 c1;
    vec4 c2;
    vec4 emissive;
};

struct GpuMaterial {
    vec4 albedoFactor;
    vec4 emissiveRough;
    vec4 metalFlags;
};

struct GpuLight {
    vec4 posAType;
    vec4 posBRadius;
    vec4 colorIntensity;
    vec4 extra;
};

layout(std430, set = 0, binding = 2) readonly buffer TriBuffer {
    GpuTri tris[];
};

layout(std430, set = 0, binding = 3) readonly buffer MaterialBuffer {
    GpuMaterial materials[];
};

layout(std430, set = 0, binding = 4) readonly buffer LightBuffer {
    GpuLight lights[];
};

layout(set = 0, binding = 5, rgba16f) uniform readonly  image2D imgDirectHdr;
layout(set = 0, binding = 6, rgba16f) uniform readonly  image2D imgAlbedoMetallic;
layout(set = 0, binding = 7, rgba16f) uniform readonly  image2D imgNormalRoughness;
layout(set = 0, binding = 8, rgba16f) uniform readonly  image2D imgWorldPosDepth;
layout(set = 0, binding = 9, rgba16f) uniform writeonly image2D imgRtOut;
layout(set = 0, binding = 10) uniform sampler2D uAlbedoAtlas;

vec4 sampleAtlas(uint tileIdx, vec2 uv)
{
    ivec2 base = ivec2(int(tileIdx % ATLAS_GRID) * ATLAS_TILE_I,
                       int(tileIdx / ATLAS_GRID) * ATLAS_TILE_I);
    vec2 p = fract(uv) * ATLAS_TILE - vec2(0.5);
    vec2 f = fract(p);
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

uint pcgHash(inout uint state)
{
    state = state * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float rand01(inout uint rng)
{
    return float(pcgHash(rng)) * (1.0 / 4294967296.0);
}

void buildOrthonormalBasis(vec3 N, out vec3 T, out vec3 B)
{
    vec3 up = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    T = normalize(cross(up, N));
    B = cross(N, T);
}

vec3 sampleCosineHemisphere(vec3 N, float u1, float u2)
{
    float r = sqrt(u1);
    float phi = 2.0 * PI * u2;
    vec3 T, B;
    buildOrthonormalBasis(N, T, B);
    return normalize(T * (r * cos(phi)) + B * (r * sin(phi)) + N * sqrt(max(0.0, 1.0 - u1)));
}

vec3 sampleGgxDirection(vec3 N, vec3 V, float roughness, float u1, float u2)
{
    float a = max(roughness * roughness, 0.015);
    float phi = 2.0 * PI * u1;
    float cosTheta = sqrt((1.0 - u2) / (1.0 + (a * a - 1.0) * u2));
    float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));
    vec3 T, B;
    buildOrthonormalBasis(N, T, B);
    vec3 H = normalize(T * (sinTheta * cos(phi)) + B * (sinTheta * sin(phi)) + N * cosTheta);
    return reflect(-V, H);
}

#include "direct_lighting.inc"

float evalSaberProfileDist(vec2 uv)
{
    float taper = mix(1.0, 0.62, clamp(uv.y, 0.0, 1.0));
    float rx = abs(uv.x * 2.0 - 1.0) / taper;
    float ry = 0.0;
    if (uv.y > 0.94)
        ry = (uv.y - 0.94) / 0.06;
    else if (uv.y < 0.02)
        ry = (0.02 - uv.y) / 0.02;
    return sqrt(rx * rx + ry * ry);
}

vec3 evalSaberBladeHdr(vec3 hueSrgb, float d)
{
    if (max(hueSrgb.r, max(hueSrgb.g, hueSrgb.b)) < 0.05)
        hueSrgb = vec3(0.25, 0.95, 0.35);
    vec3 hueLin = srgbToLinear(hueSrgb);
    float coreT = 1.0 - smoothstep(0.08, 0.28, d);
    float rimT  = clamp((d - 0.20) / 0.34, 0.0, 1.0);
    return mix(hueLin * mix(2.75, 1.50, rimT), vec3(1.0, 0.99, 0.94) * 4.8 + hueLin * 1.8, coreT);
}

/* Match G-buffer cutouts in all ray types, including shadow and AO rays. */
bool candidateVisible(uint ti, vec2 b)
{
    if (ti >= ubo.counts.x) return false;
    GpuTri tri = tris[ti];
    uint sf = floatBitsToUint(tri.n1.w);
    uint mid = floatBitsToUint(tri.n0.w);
    if ((ubo.flags.w & 4u) != 0u && (sf & SURF_SABER_BLADE) == 0u &&
        mid < ubo.counts.w && materials[mid].albedoFactor.a == 0.0)
        return false;
    if ((sf & (SURF_ALPHA_TEST | SURF_SABER_BLADE)) == 0u) return true;

    float b0 = 1.0 - b.x - b.y;
    vec2 uv = vec2(tri.v0.w, tri.pv0.w) * b0 +
              vec2(tri.v1.w, tri.pv1.w) * b.x +
              vec2(tri.v2.w, tri.pv2.w) * b.y;
    if ((sf & SURF_SABER_BLADE) != 0u && evalSaberProfileDist(uv) > 0.54) return false;
    if ((sf & SURF_ALPHA_TEST) == 0u) return true;

    if ((sf & SURF_SKY) != 0u)
        uv = skyPictureUv(uv, tri.c0.r * b0 + tri.c1.r * b.x + tri.c2.r * b.y,
                          tri.v0.xyz * b0 + tri.v1.xyz * b.x + tri.v2.xyz * b.y);

    float a = tri.c0.a * b0 + tri.c1.a * b.x + tri.c2.a * b.y;
    if (mid < ubo.counts.w) {
        a *= materials[mid].albedoFactor.a;
        uint tile = floatBitsToUint(materials[mid].metalFlags.w);
        if (tile != ATLAS_INVALID) a *= sampleAtlas(tile, uv).a;
    }
    return a >= 0.5;
}

float traceClosestOpaqueT(vec3 origin, vec3 dir, uint cullMask, float tMax)
{
    if (tMax <= 0.001) return tMax;
    rayQueryEXT rq;
    rayQueryInitializeEXT(rq, topLevelAS, gl_RayFlagsNoneEXT, cullMask, origin, 0.001, dir, tMax);
    while (rayQueryProceedEXT(rq)) {
        if (rayQueryGetIntersectionTypeEXT(rq, false) == gl_RayQueryCandidateIntersectionTriangleEXT) {
            uint ti = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, false)) +
                      uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, false));
            if (candidateVisible(ti, rayQueryGetIntersectionBarycentricsEXT(rq, false)))
                rayQueryConfirmIntersectionEXT(rq);
        }
    }
    if (rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionTriangleEXT)
        return rayQueryGetIntersectionTEXT(rq, true);
    return tMax;
}

/* Additively accumulate zero-coverage glow-only cards along a primary ray up to tMax. */
vec3 traceGlowOverlay(vec3 origin, vec3 dir, uint cullMask, float tMax)
{
    if ((ubo.flags.w & 4u) == 0u || tMax <= 0.001) return vec3(0.0);
    rayQueryEXT rq;
    rayQueryInitializeEXT(rq, topLevelAS, gl_RayFlagsNoneEXT, cullMask, origin, 0.001, dir, tMax);
    vec3 accum = vec3(0.0);
    while (rayQueryProceedEXT(rq)) {
        if (rayQueryGetIntersectionTypeEXT(rq, false) == gl_RayQueryCandidateIntersectionTriangleEXT) {
            uint ti = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, false)) +
                      uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, false));
            if (ti >= ubo.counts.x) continue;
            GpuTri tri = tris[ti];
            uint sf = floatBitsToUint(tri.n1.w);
            if ((sf & SURF_SABER_BLADE) != 0u) continue;
            uint mid = floatBitsToUint(tri.n0.w);
            if (mid >= ubo.counts.w) continue;
            GpuMaterial m = materials[mid];
            if (m.albedoFactor.a != 0.0) continue;

            vec2 b = rayQueryGetIntersectionBarycentricsEXT(rq, false);
            float b0 = 1.0 - b.x - b.y;
            vec2 uv = vec2(tri.v0.w, tri.pv0.w) * b0 +
                      vec2(tri.v1.w, tri.pv1.w) * b.x +
                      vec2(tri.v2.w, tri.pv2.w) * b.y;
            vec4 vcol = tri.c0 * b0 + tri.c1 * b.x + tri.c2 * b.y;
            if ((sf & SURF_SKY) != 0u) {
                vec3 hitP = tri.v0.xyz * b0 + tri.v1.xyz * b.x + tri.v2.xyz * b.y;
                uv = skyPictureUv(uv, vcol.r, hitP);
            }

            uint atlasTile = floatBitsToUint(m.metalFlags.w);
            uint matFlags  = floatBitsToUint(m.metalFlags.z);
            float texAlpha = (atlasTile != ATLAS_INVALID) ? sampleAtlas(atlasTile, uv).a : 1.0;
            uint emitTile  = emissionTile(matFlags);
            vec3 glow      = (emitTile == ATLAS_INVALID) ? vec3(0.0) : sampleAtlas(emitTile, uv).rgb;
            vec3 matEmissive = materialEmission(matFlags, m.emissiveRough.rgb, glow);
            vec3 e = matEmissive * 0.85 * texAlpha * vcol.a;
            if ((sf & (1u << 7)) == 0u && ubo.ambientFog0.w > 0.5) {
                float hitT = rayQueryGetIntersectionTEXT(rq, false);
                float linZ = max(-(ubo.view * vec4(origin + dir * hitT, 1.0)).z, 0.001);
                e = applySceneFog(e, linZ) - applySceneFog(vec3(0.0), linZ);
            }
            accum += max(e, vec3(0.0));
        }
    }
    return accum;
}

float traceVisibility(vec3 origin, vec3 dir, float tMin, float tMax)
{
    rayQueryEXT rq;
    /* Mask 0x01 excludes 1st-person POV weapon (0x02) from casting floating shadows or RTAO */
    rayQueryInitializeEXT(rq, topLevelAS,
                          gl_RayFlagsTerminateOnFirstHitEXT,
                          0x01, origin, tMin, dir, tMax);
    while (rayQueryProceedEXT(rq)) {
        if (rayQueryGetIntersectionTypeEXT(rq, false) == gl_RayQueryCandidateIntersectionTriangleEXT) {
            uint ti = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, false)) +
                      uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, false));
            if (candidateVisible(ti, rayQueryGetIntersectionBarycentricsEXT(rq, false)))
                rayQueryConfirmIntersectionEXT(rq);
        }
    }
    return (rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT) ? 1.0 : 0.0;
}

vec3 traceReflection(vec3 origin, vec3 dir)
{
    rayQueryEXT rq;
    rayQueryInitializeEXT(rq, topLevelAS, gl_RayFlagsNoneEXT, 0x01, origin, 0.01, dir, 250.0);
    while (rayQueryProceedEXT(rq)) {
        if (rayQueryGetIntersectionTypeEXT(rq, false) == gl_RayQueryCandidateIntersectionTriangleEXT) {
            uint ti = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, false)) +
                      uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, false));
            if (candidateVisible(ti, rayQueryGetIntersectionBarycentricsEXT(rq, false)))
                rayQueryConfirmIntersectionEXT(rq);
        }
    }

    if (rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT) {
        return raySky(dir, true);
    }

    uint customIdx = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, true));
    uint primId    = uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, true));
    uint triIdx    = customIdx + primId;
    if (triIdx >= ubo.counts.x) return raySky(dir, true);

    vec2 bary = rayQueryGetIntersectionBarycentricsEXT(rq, true);
    float b0 = 1.0 - bary.x - bary.y;
    GpuTri tri = tris[triIdx];

    vec3 hitP = tri.v0.xyz * b0 + tri.v1.xyz * bary.x + tri.v2.xyz * bary.y;
    vec3 hitN = normalize(tri.n0.xyz * b0 + tri.n1.xyz * bary.x + tri.n2.xyz * bary.y);
    if (dot(hitN, -dir) < 0.0) hitN = -hitN;

    vec4 hitCol = tri.c0 * b0 + tri.c1 * bary.x + tri.c2 * bary.y;
    vec2 hitUv  = vec2(tri.v0.w, tri.pv0.w) * b0 + vec2(tri.v1.w, tri.pv1.w) * bary.x + vec2(tri.v2.w, tri.pv2.w) * bary.y;
    uint matId  = floatBitsToUint(tri.n0.w);
    uint sFlags = floatBitsToUint(tri.n1.w);
    if ((sFlags & SURF_SKY) != 0u) hitUv = skyPictureUv(hitUv, hitCol.r, hitP);

    vec3 matAlb = vec3(1.0);
    vec3 matEmi = vec3(0.0);
    uint atlasTile = ATLAS_INVALID;
    if (matId < ubo.counts.w) {
        matAlb = materials[matId].albedoFactor.rgb;
        matEmi = materials[matId].emissiveRough.rgb;
        // Altered: apply JKGM glow only through its map, including secondary hits.
        uint matFlags = floatBitsToUint(materials[matId].metalFlags.z);
        uint emitTile = emissionTile(matFlags);
        vec3 glow = emitTile == ATLAS_INVALID ? vec3(0.0) : sampleAtlas(emitTile, hitUv).rgb;
        matEmi = materialEmission(matFlags, matEmi, glow);
        atlasTile = floatBitsToUint(materials[matId].metalFlags.w);
    }

    bool hasTex = (atlasTile != ATLAS_INVALID);
    vec4 texSample = hasTex ? sampleAtlas(atlasTile, hitUv) : vec4(1.0);
    vec3 albedo = srgbToLinear(texSample.rgb * matAlb);
    vec3 emissive = tri.emissive.rgb * (hasTex ? albedo : vec3(1.0)) + matEmi;

    if ((sFlags & SURF_SKY) != 0u) return hasTex ? albedo : raySky(dir, true);
    if ((sFlags & SURF_SABER_BLADE) != 0u) return evalSaberBladeHdr(matAlb, evalSaberProfileDist(hitUv));
    if ((sFlags & SURF_FULLBRIGHT) != 0u) return max(emissive, albedo * 0.90);

    vec3 base = authoredBase(albedo, hitCol.rgb, emissive);
    vec3 points = vec3(0.0);
    vec3 highlights = vec3(0.0);
    uint lc = min(ubo.counts.z, 16u);
    for (uint i = 0u; i < lc; ++i) {
        GpuLight l = lights[i];
        int ltype = int(l.posAType.w + 0.5);
        if (ltype == 0) {
            float d = length(l.posAType.xyz - hitP);
            points += l.colorIntensity.rgb * l.colorIntensity.w * max(1.0 - d / max(l.posBRadius.w, 0.1), 0.0);
            continue;
        }
        vec3 lPos = (ltype == 1) ? 0.5 * (l.posAType.xyz + l.posBRadius.xyz) : l.posAType.xyz;
        vec3 L = (ltype == 2) ? normalize(l.posAType.xyz) : normalize(lPos - hitP);
        float ndl = max(dot(hitN, L), 0.0);
        if (ndl > 0.0) {
            float atten = 1.0;
            if (ltype != 2) {
                float d = length(lPos - hitP);
                float r = max(l.posBRadius.w, 0.1);
                float w = clamp(1.0 - pow(d / r, 4.0), 0.0, 1.0);
                atten = (w * w) / (1.0 + d * d);
            }
            highlights += (albedo / PI) * l.colorIntensity.rgb * l.colorIntensity.w * (hasTex ? 0.50 : 1.0) * ndl * atten;
        }
    }
    return addPointDiffuse(base, albedo, points * pointShare(sFlags)) + highlights;
}

void main()
{
    ivec2 pix = ivec2(gl_GlobalInvocationID.xy);
    int w = int(ubo.flags.x);
    int h = int(ubo.flags.y);
    if (pix.x >= w || pix.y >= h) return;

    vec4 directHdr = imageLoad(imgDirectHdr, pix);
    vec4 wpDepth   = imageLoad(imgWorldPosDepth, pix);

    vec3 glowOverlay = vec3(0.0);
    if ((ubo.flags.w & 4u) != 0u) {
        vec2 sub = vec2(0.5) + vec2(0.5 * float(w), -0.5 * float(h)) * ubo.fogEndDensity.zw;
        vec2 uv = (vec2(pix) + sub) / vec2(float(w), float(h));
        vec2 ndcGL = vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
        vec4 nearW = ubo.invViewProj * vec4(ndcGL, -1.0, 1.0);
        vec4 farW  = ubo.invViewProj * vec4(ndcGL,  1.0, 1.0);
        vec3 ro = nearW.xyz / max(abs(nearW.w), 1e-6) * sign(nearW.w == 0.0 ? 1.0 : nearW.w);
        vec3 farP = farW.xyz / max(abs(farW.w), 1e-6) * sign(farW.w == 0.0 ? 1.0 : farW.w);
        vec3 rd = normalize(farP - ro);

        /* gbuffer.vert.glsl biases POV depth by 0.10, so opaque POV meshes (0x02)
         * occlude world glow cards (0x01) while POV glow cards compete against
         * closer opaque POV meshes only. */
        float povTMax = traceClosestOpaqueT(ro, rd, 0x02u, 500.0);
        glowOverlay += traceGlowOverlay(ro, rd, 0x02u, povTMax);
        if (povTMax >= 500.0) {
            float worldTMax = traceClosestOpaqueT(ro, rd, 0x01u, 500.0);
            glowOverlay += traceGlowOverlay(ro, rd, 0x01u, worldTMax);
        }
    }

    if (wpDepth.w <= 0.0) {
        imageStore(imgRtOut, pix, vec4(clamp(directHdr.rgb + glowOverlay, vec3(0.0), vec3(16.0)), 1.0));
        return;
    }

    vec4 albMet   = imageLoad(imgAlbedoMetallic, pix);
    vec4 nrmRough = imageLoad(imgNormalRoughness, pix);
    vec3 P        = wpDepth.xyz;
    vec3 N        = normalize(nrmRough.xyz);
    float rough   = clamp(nrmRough.w, 0.04, 1.0);
    vec3 albedo   = max(albMet.rgb, vec3(0.0));
    float metal   = clamp(albMet.w, 0.0, 1.0);
    vec3 V        = normalize(ubo.camPos.xyz - P);
    vec3 origin   = P + N * 0.015;

    uint rng = uint(pix.x) * 1973u + uint(pix.y) * 9277u + ubo.rtParams.w * 26699u + 911u;

    // Textured surfaces already contain the level's baked occlusion.
    // Apply AO only to the untextured ambient term, never to emission.
    uint cornerMode = uint(floor((directHdr.a + 2.0) * 0.25));
    directHdr.a -= 4.0 * float(cornerMode);
    bool hasTex = directHdr.a >= 0.0;
    vec3 baseColor = directHdr.rgb;
    if (!hasTex && directHdr.a > -1.5) {
        float aoSum = 0.0;
        for (int i = 0; i < 2; ++i) {
            vec3 aoDir = sampleCosineHemisphere(N, rand01(rng), rand01(rng));
            aoSum += traceVisibility(origin, aoDir, 0.012, 2.2);
        }
        float rtao = mix(0.55, 1.0, aoSum * 0.5);
        baseColor *= rtao;
    }

    // Shadow the individual lights before combining their diffuse terms.
    // The original ray budget applies only to visibility queries.
    vec3 points = vec3(0.0);
    vec3 highlights = vec3(0.0);
    uint lc = min(ubo.counts.z, 64u);
    for (uint i = 0u; i < lc; ++i) {
        GpuLight l = lights[i];
        vec3 point;
        vec3 contribution = evalSceneLight(l, P, N, V, albedo, rough, metal,
                                           hasTex, hasTex ? directHdr.a : 1.0, point);
        if (i >= 16u || l.extra.y <= 0.5) {
            points += point;
            highlights += contribution;
            continue;
        }
        if (!any(greaterThan(contribution + point, vec3(0.0)))) continue;
        int ltype = int(l.posAType.w + 0.5);
        vec3 L;
        float dist = 150.0;

        if (ltype == 2) {
            vec3 baseDir = normalize(l.posAType.xyz);
            vec3 T, B;
            buildOrthonormalBasis(baseDir, T, B);
            float ang = 2.0 * PI * rand01(rng);
            float rad = 0.03 * sqrt(rand01(rng));
            L = normalize(baseDir + (T * cos(ang) + B * sin(ang)) * rad);
        } else if (ltype == 1) {
            vec3 segPt = mix(l.posAType.xyz, l.posBRadius.xyz, rand01(rng));
            float capR = max(l.extra.x, 0.02);
            vec3 jitter = vec3(rand01(rng) - 0.5, rand01(rng) - 0.5, rand01(rng) - 0.5) * capR;
            vec3 toL = (segPt + jitter) - P;
            dist = length(toL);
            L = toL / max(dist, 1e-4);
        } else {
            vec3 jitter = vec3(rand01(rng) - 0.5, rand01(rng) - 0.5, rand01(rng) - 0.5) * 0.08;
            vec3 toL = (l.posAType.xyz + jitter) - P;
            dist = length(toL);
            L = toL / max(dist, 1e-4);
        }

        float shadowCutoff = (ltype == 1) ? 0.045 : 0.03;
        float vis = traceVisibility(origin, L, 0.015, max(dist - shadowCutoff, 0.02));
        points += point * vis;
        highlights += contribution * vis;
    }
    baseColor = addPointDiffuse(baseColor, albedo, points * pointShare(cornerMode << 11)) + highlights;

    /* Glossy Metal / Water RT Reflections (energy-conserving Fresnel blend with quadratic roughness fade) */
    vec3 reflContrib = vec3(0.0);
    if (rough < 0.55 || metal > 0.25) {
        vec3 R = sampleGgxDirection(N, V, rough, rand01(rng), rand01(rng));
        if (dot(R, N) > 0.01) {
            vec3 F0 = mix(vec3(0.04), albedo, metal);
            vec3 F  = fresnelSchlick(max(dot(N, V), 0.0), F0);
            float rf = clamp(1.0 - rough / 0.60, 0.0, 1.0);
            float reflStrength = rf * rf;
            vec3 reflRad = clamp(traceReflection(origin, R), vec3(0.0), vec3(6.0));
            reflContrib = reflRad * F * reflStrength;
            baseColor *= (1.0 - reflStrength * metal * 0.55);
        }
    }

    vec3 outHdr = clamp(applySceneFog(baseColor + reflContrib, wpDepth.w) + glowOverlay, vec3(0.0), vec3(16.0));
    /* Albedo demodulation so SVGF denoises smooth lighting without blurring textures */
    vec3 demod = max(albedo, vec3(0.15));
    imageStore(imgRtOut, pix, vec4(outHdr / demod, 1.0));
}
