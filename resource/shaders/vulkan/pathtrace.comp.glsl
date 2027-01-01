#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef OJ_NATIVE_TEXTURES
#extension GL_EXT_nonuniform_qualifier : require
#endif
#extension GL_EXT_ray_query : require
/*
 * OpenJKDF2 Phase 3 — Multi-Bounce Hardware Path-Traced GI Compute Shader (rtMode = 2)
 * Cross-vendor VK_KHR_ray_query Monte Carlo path tracer with:
 * - Native Vulkan materials and compatibility tiles + alpha-cutout grates
 * - Physical sRGB->linear albedo + JK1/MotS baked lighting & archlighting balance
 * - Analytical & NEE capsule lightsaber area emitters, blaster/point lights, sky sun
 * - Albedo-demodulated irradiance export so SVGF produces noise-free GI with razor-sharp textures!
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

layout(set = 0, binding = 5, rgba16f) uniform writeonly image2D imgRtOut;
layout(set = 0, binding = 11, rgba16f) uniform writeonly image2D imgFogLayer;
layout(set = 0, binding = 6, rgba16f) uniform writeonly image2D imgAlbedoMetallic;
layout(set = 0, binding = 7, rgba16f) uniform writeonly image2D imgNormalRoughness;
layout(set = 0, binding = 8, rgba16f) uniform writeonly image2D imgWorldPosDepth;
layout(set = 0, binding = 9, rg16f)   uniform writeonly image2D imgMotionVectors;
layout(set = 0, binding = 10) uniform sampler2D uAlbedoAtlas;

#include "material_textures.inc"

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

void buildBasis(vec3 N, out vec3 T, out vec3 B)
{
    vec3 up = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    T = normalize(cross(up, N));
    B = cross(N, T);
}

vec3 sampleCosineHemi(vec3 N, float u1, float u2)
{
    float r = sqrt(u1);
    float phi = 2.0 * PI * u2;
    vec3 T, B;
    buildBasis(N, T, B);
    return normalize(T * (r * cos(phi)) + B * (r * sin(phi)) + N * sqrt(max(0.0, 1.0 - u1)));
}

vec3 sampleGgxReflect(vec3 N, vec3 V, float roughness, float u1, float u2)
{
    float a = max(roughness * roughness, 0.02);
    float phi = 2.0 * PI * u1;
    float cosTheta = sqrt((1.0 - u2) / (1.0 + (a * a - 1.0) * u2));
    float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));
    vec3 T, B;
    buildBasis(N, T, B);
    vec3 H = normalize(T * (sinTheta * cos(phi)) + B * (sinTheta * sin(phi)) + N * cosTheta);
    return normalize(reflect(-V, H));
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
        if (tile != ATLAS_INVALID) a *= sampleRayMap(tile, uv, 0.0, 0.25).a;
    }
    return a >= 0.5;
}

/* Additively accumulate zero-coverage glow-only cards along a primary ray up to tMax. */
vec3 traceGlowOverlay(vec3 origin, vec3 dir, uint cullMask, float tMax)
{
    if ((ubo.flags.w & 8u) == 0u || tMax <= 0.004) return vec3(0.0);
    rayQueryEXT rq;
    rayQueryInitializeEXT(rq, topLevelAS, gl_RayFlagsNoneEXT, cullMask, origin, 0.004, dir, tMax);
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
            float texAlpha = (atlasTile != ATLAS_INVALID) ? sampleRayMap(atlasTile, uv, 0.0, 1.0).a : 1.0;
            uint emitTile  = emissionTile(matFlags);
            vec3 glow      = (emitTile == ATLAS_INVALID) ? vec3(0.0) : sampleRayMap(emitTile, uv, 0.0, 1.0).rgb;
            vec3 matEmissive = materialEmission(matFlags, m.emissiveRough.rgb, glow);
            vec3 e = matEmissive * 0.85 * texAlpha * vcol.a;
            if (ubo.ambientFog0.w > 0.5) {
                float hitT = rayQueryGetIntersectionTEXT(rq, false);
                e *= glowTransmission(origin + dir * hitT, sf);
            }
            accum += max(e, vec3(0.0));
        }
    }
    return accum;
}

bool traceShadowVisible(vec3 origin, vec3 dir, float tMin, float tMax)
{
    rayQueryEXT rq;
    /* Mask 0x01 excludes 1st-person POV weapon (0x02) from self-shadowing */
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
    return rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT;
}

struct HitInfo {
    bool  hit;
    bool  hasTex;
    float t;
    vec2  uv;
    vec3  pos;
    vec3  prevPos;
    vec3  normal;
    vec3  albedo;
    vec3  bakedLight;
    vec3  emissive;
    float roughness;
    float metallic;
    uint  surfaceFlags;
};

HitInfo traceScene(vec3 ro, vec3 rd, uint cullMask, bool isPrimaryRay)
{
    HitInfo info;
    info.hit = false;
    info.hasTex = false;
    info.t = 1e6;
    info.uv = vec2(0.0);
    info.pos = vec3(0.0);
    info.prevPos = vec3(0.0);
    info.normal = vec3(0.0, 0.0, 1.0);
    info.albedo = vec3(0.0);
    info.bakedLight = vec3(0.0);
    info.emissive = vec3(0.0);
    info.roughness = 0.7;
    info.metallic = 0.0;
    info.surfaceFlags = 0u;

    rayQueryEXT rq;
    rayQueryInitializeEXT(rq, topLevelAS, gl_RayFlagsNoneEXT, cullMask, ro, 0.004, rd, 500.0);
    while (rayQueryProceedEXT(rq)) {
        if (rayQueryGetIntersectionTypeEXT(rq, false) == gl_RayQueryCandidateIntersectionTriangleEXT) {
            uint ti = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, false)) +
                      uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, false));
            if (candidateVisible(ti, rayQueryGetIntersectionBarycentricsEXT(rq, false)))
                rayQueryConfirmIntersectionEXT(rq);
        }
    }

    if (rayQueryGetIntersectionTypeEXT(rq, true) != gl_RayQueryCommittedIntersectionTriangleEXT) {
        return info;
    }

    uint customIdx = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, true));
    uint primId    = uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, true));
    uint triIdx    = customIdx + primId;
    if (triIdx >= ubo.counts.x) return info;

    vec2 bary = rayQueryGetIntersectionBarycentricsEXT(rq, true);
    float b0  = 1.0 - bary.x - bary.y;
    GpuTri tri = tris[triIdx];

    info.hit     = true;
    info.t       = rayQueryGetIntersectionTEXT(rq, true);
    info.pos     = tri.v0.xyz * b0 + tri.v1.xyz * bary.x + tri.v2.xyz * bary.y;
    info.prevPos = tri.pv0.xyz * b0 + tri.pv1.xyz * bary.x + tri.pv2.xyz * bary.y;

    vec3 nrm = tri.n0.xyz * b0 + tri.n1.xyz * bary.x + tri.n2.xyz * bary.y;
    if (length(nrm) < 1e-4) {
        nrm = cross(tri.v1.xyz - tri.v0.xyz, tri.v2.xyz - tri.v0.xyz);
    }
    info.normal = normalize(nrm);
    if (dot(info.normal, -rd) < 0.0) info.normal = -info.normal;

    vec4 vcol = tri.c0 * b0 + tri.c1 * bary.x + tri.c2 * bary.y;
    vec2 uv0  = vec2(tri.v0.w, tri.pv0.w);
    vec2 uv1  = vec2(tri.v1.w, tri.pv1.w);
    vec2 uv2  = vec2(tri.v2.w, tri.pv2.w);
    vec2 uv   = uv0 * b0 + uv1 * bary.x + uv2 * bary.y;
    uint matId  = floatBitsToUint(tri.n0.w);
    uint sFlags = floatBitsToUint(tri.n1.w);
    bool isSky  = (sFlags & SURF_SKY) != 0u;
    if (isSky) uv = skyPictureUv(uv, vcol.r, info.pos);
    info.uv   = uv;
    info.surfaceFlags = sFlags;

    vec3 matAlb = vec3(1.0);
    vec3 matEmi = vec3(0.0);
    float rough = 0.65;
    float metal = 0.05;
    uint atlasTile = ATLAS_INVALID;
    // Altered: keep the JKGM flag together with the optional emission tile.
    uint matFlags = 0u;
    if (matId < ubo.counts.w) {
        GpuMaterial m = materials[matId];
        matAlb = m.albedoFactor.rgb;
        matEmi = m.emissiveRough.rgb;
        rough  = clamp(m.emissiveRough.w, 0.04, 1.0);
        metal  = clamp(m.metalFlags.x, 0.0, 1.0);
        atlasTile = floatBitsToUint(m.metalFlags.w);
        matFlags = floatBitsToUint(m.metalFlags.z);
    }
    if ((sFlags & SURF_METAL) != 0u) {
        metal = max(metal, 0.40);
        rough = min(rough, 0.54);
    }
    if ((sFlags & SURF_WATER) != 0u) {
        rough = min(rough, 0.06);
        metal = 0.0;
    }

    bool hasTex = (atlasTile != ATLAS_INVALID);
    vec3 glow = vec3(0.0);
    info.hasTex = hasTex;
    info.bakedLight = vcol.rgb;
    if (hasTex) {
        float footprint = 0.0;
        float fw = 1.0;
        if (isPrimaryRay && !isSky) {
            vec3 e1 = tri.v1.xyz - tri.v0.xyz;
            vec3 e2 = tri.v2.xyz - tri.v0.xyz;
            float worldArea2 = length(cross(e1, e2));
            vec2 duv1 = uv1 - uv0;
            vec2 duv2 = uv2 - uv0;
            float uvArea2 = abs(duv1.x * duv2.y - duv2.x * duv1.y);
            float uvPerUnit = sqrt(max(uvArea2, 1e-8) / max(worldArea2, 1e-8));
            float pixWorld = (info.t * 1.15) / (max(float(ubo.flags.y), 240.0) * max(abs(dot(info.normal, rd)), 0.25));
            footprint = pixWorld * uvPerUnit;
            fw = clamp(footprint * ATLAS_TILE, 0.02, 1.0);
        }
        vec4 texSample = sampleRayMap(atlasTile, uv, footprint, fw);
        info.albedo = srgbToLinear(texSample.rgb * matAlb);
        uint emitTile = emissionTile(matFlags);
        if (emitTile != ATLAS_INVALID)
            glow = sampleRayMap(emitTile, uv, footprint, fw).rgb;
    } else {
        info.albedo = srgbToLinear(matAlb);
    }

    matEmi = materialEmission(matFlags, matEmi, glow);
    info.emissive  = tri.emissive.rgb * (hasTex ? info.albedo : vec3(1.0)) + matEmi;
    info.roughness = rough;
    info.metallic  = metal;

    if ((sFlags & SURF_SABER_BLADE) != 0u) {
        info.emissive = evalSaberBladeHdr(matAlb, evalSaberProfileDist(uv));
    } else if ((sFlags & SURF_FULLBRIGHT) != 0u) {
        info.emissive = max(info.emissive, info.albedo * 0.90);
    }

    return info;
}

vec3 evalDirectNEE(HitInfo h, vec3 V, inout uint rng, out vec3 points)
{
    vec3 origin = h.pos + h.normal * 0.012;
    vec3 direct = vec3(0.0);
    points = vec3(0.0);
    float skyGate = h.hasTex ? sceneSkyGate(h.bakedLight) : 1.0;
    uint lc = min(ubo.counts.z, 64u);
    for (uint i = 0u; i < lc; ++i) {
        GpuLight l = lights[i];
        vec3 point;
        vec3 contribution = evalSceneLight(l, h.pos, h.normal, V, h.albedo, h.roughness,
                                           h.metallic, h.hasTex, skyGate, point);
        if (i >= 24u || l.extra.y <= 0.5) {
            direct += contribution;
            points += point;
            continue;
        }
        if (!any(greaterThan(contribution + point, vec3(0.0)))) continue;
        int ltype = int(l.posAType.w + 0.5);
        vec3 L;
        float dist = 200.0;

        if (ltype == 2) {
            vec3 sunDir = normalize(l.posAType.xyz);
            vec3 T, B;
            buildBasis(sunDir, T, B);
            float ang = 2.0 * PI * rand01(rng);
            float r = 0.03 * sqrt(rand01(rng));
            L = normalize(sunDir + (T * cos(ang) + B * sin(ang)) * r);
        } else if (ltype == 1) {
            float segT = rand01(rng);
            vec3 segP = mix(l.posAType.xyz, l.posBRadius.xyz, segT);
            float capR = max(l.extra.x, 0.02);
            vec3 offset = (vec3(rand01(rng), rand01(rng), rand01(rng)) - 0.5) * 2.0 * capR;
            vec3 toL = (segP + offset) - h.pos;
            dist = length(toL);
            L = toL / max(dist, 1e-4);
        } else {
            vec3 offset = (vec3(rand01(rng), rand01(rng), rand01(rng)) - 0.5) * 0.10;
            vec3 toL = (l.posAType.xyz + offset) - h.pos;
            dist = length(toL);
            L = toL / max(dist, 1e-4);
        }

        float shadowCutoff = (ltype == 1) ? 0.045 : 0.025;
        if (traceShadowVisible(origin, L, 0.012, max(dist - shadowCutoff, 0.02))) {
            direct += contribution;
            points += point;
        }
    }
    return direct;
}

void main()
{
    ivec2 pix = ivec2(gl_GlobalInvocationID.xy);
    int w = int(ubo.flags.x);
    int h = int(ubo.flags.y);
    if (pix.x >= w || pix.y >= h) return;
    bool glowPixel = all(greaterThanEqual(pix, ubo.glowRect.xy)) && all(lessThan(pix, ubo.glowRect.zw));

    uint spp = clamp(ubo.rtParams.z, 1u, 8u);
    uint maxBounces = clamp(ubo.rtParams.y, 1u, 4u);
    uint rng = uint(pix.x) * 1973u + uint(pix.y) * 9277u + ubo.rtParams.w * 26699u + 7919u;

    vec3 accumRadiance = vec3(0.0);
    vec3 accumGlow     = vec3(0.0);
    vec4 accumFog      = vec4(0.0);
    vec3 throughFog    = vec3(0.0);
    bool fog = ubo.ambientFog0.w > 0.5;
    vec4 guideAlbMet   = vec4(0.0);
    vec4 guideNrmRough = vec4(0.0, 0.0, 1.0, 1.0);
    vec4 guideWpDepth  = vec4(0.0);
    vec2 guideMv       = vec2(0.0);
    bool primaryIsSky  = true;

    for (uint s = 0u; s < spp; ++s) {
        vec2 sub = (s == 0u) ? vec2(0.5) + vec2(0.5 * float(w), -0.5 * float(h)) * ubo.fogEndDensity.zw
                             : vec2(rand01(rng), rand01(rng));
        vec2 uv = (vec2(pix) + sub) / vec2(float(w), float(h));
        vec2 ndcGL = vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);

        vec4 nearW = ubo.invViewProj * vec4(ndcGL, -1.0, 1.0);
        vec4 farW  = ubo.invViewProj * vec4(ndcGL,  1.0, 1.0);
        vec3 ro = nearW.xyz / max(abs(nearW.w), 1e-6) * sign(nearW.w == 0.0 ? 1.0 : nearW.w);
        vec3 farP = farW.xyz / max(abs(farW.w), 1e-6) * sign(farW.w == 0.0 ? 1.0 : farW.w);
        vec3 rd = normalize(farP - ro);

        vec3 throughput = vec3(1.0);
        vec3 sampleRad  = vec3(0.0);
        bool includeBaked = true;
        vec4 layer = vec4(0.0);

        for (uint bounce = 0u; bounce <= maxBounces; ++bounce) {
            /* Primary camera rays (0x03) render world + sabers (0x01) + 1st-person POV weapon (0x02);
             * secondary GI bounces (0x01) ignore the floating POV weapon to prevent self-occlusion. */
            HitInfo hit = traceScene(ro, rd, (bounce == 0u) ? 0x03u : 0x01u, bounce == 0u);
            if (bounce == 0u && glowPixel) {
                accumGlow += traceGlowOverlay(ro, rd, 0x03u, hit.hit ? hit.t : 500.0);
            }
            if (!hit.hit) {
                vec3 skyContrib = throughput * raySky(rd, bounce > 0u);
                if (bounce > 0u) skyContrib = min(skyContrib, vec3(2.2));
                sampleRad += skyContrib;
                break;
            }

            // Only the camera segment gets level fog. Each jittered ray
            // may hit a different surface or miss the world entirely.
            if (bounce == 0u && fog)
                layer = sceneFogLayer(hit.pos, hit.surfaceFlags, hit.emissive);

            if (bounce == 0u && s == 0u) {
                bool isSaber  = ((hit.surfaceFlags & SURF_SABER_BLADE) != 0u);
                guideAlbMet   = isSaber ? vec4(1.0, 1.0, 1.0, 0.0) : vec4(hit.albedo, hit.metallic);
                guideNrmRough = vec4(hit.normal, hit.roughness);
                vec4 eyeP     = ubo.view * vec4(hit.pos, 1.0);
                primaryIsSky  = ((hit.surfaceFlags & (SURF_SKY | SURF_UNLIT)) != 0u) || isSaber;
                float linZ    = primaryIsSky ? 0.0 : max(-eyeP.z, 0.001);
                guideWpDepth  = vec4(hit.pos, linZ);

                if (ubo.flags.z != 0u && linZ > 0.0) {
                    vec4 currClip = ubo.viewProjUnjittered * vec4(hit.pos, 1.0);
                    vec4 prevClip = ubo.prevViewProj * vec4(hit.prevPos, 1.0);
                    if (abs(currClip.w) > 1e-5 && abs(prevClip.w) > 1e-5) {
                        vec2 currUv = vec2(currClip.x / currClip.w * 0.5 + 0.5, 0.5 - currClip.y / currClip.w * 0.5);
                        vec2 prevUv = vec2(prevClip.x / prevClip.w * 0.5 + 0.5, 0.5 - prevClip.y / prevClip.w * 0.5);
                        guideMv = prevUv - currUv;
                    }
                }
            }

            if ((hit.surfaceFlags & SURF_SABER_BLADE) != 0u) {
                vec3 saberContrib = throughput * hit.emissive;
                if (bounce > 0u) saberContrib = min(saberContrib, vec3(2.2));
                sampleRad += saberContrib;
                break;
            }

            if ((hit.surfaceFlags & SURF_SKY) != 0u) {
                vec3 skyVal = hit.hasTex ? hit.albedo : raySky(rd, bounce > 0u);
                vec3 skyContrib = throughput * (skyVal + hit.emissive);
                if (bounce > 0u) skyContrib = min(skyContrib, vec3(2.2));
                sampleRad += skyContrib;
                break;
            }

            if ((hit.surfaceFlags & SURF_UNLIT) != 0u) {
                sampleRad += throughput * (hit.albedo + hit.emissive);
                break;
            }

            // Baked sector light already represents the static diffuse solution.
            // Show it to the camera and in reflections, but do not re-emit it
            // on every diffuse bounce. Dynamic light and emission still bounce.
            vec3 V = -rd;
            vec3 points;
            vec3 direct = evalDirectNEE(hit, V, rng, points);
            vec3 base = authoredBase(hit.albedo, hit.bakedLight, hit.emissive);
            vec3 lit = addPointDiffuse(base, hit.albedo, points * pointShare(hit.surfaceFlags));
            vec3 reflected = includeBaked ? lit : (lit - base + hit.emissive);
            vec3 contribution = throughput * (reflected + direct);
            if (bounce > 0u) contribution = min(contribution, vec3(2.2));
            sampleRad += contribution;
            if (bounce == maxBounces) break;

            /* Roughness-attenuated Fresnel & specular selection (eliminates 1-spp grazing fireflies on matte walls) */
            vec3 F0 = mix(vec3(0.04), hit.albedo, hit.metallic);
            float NdotV = max(dot(hit.normal, V), 0.0);
            vec3 F_rough = F0 + (max(vec3(1.0 - hit.roughness), F0) - F0) * pow(clamp(1.0 - NdotV, 0.0, 1.0), 5.0);
            float specProb = (hit.roughness > 0.72 && hit.metallic < 0.10)
                ? 0.0
                : clamp(max(F_rough.r, max(F_rough.g, F_rough.b)) * 0.65 + (1.0 - hit.roughness) * 0.25, 0.12, 0.85);
            vec3 nextDir;
            includeBaked = specProb > 0.0 && rand01(rng) < specProb;
            if (includeBaked) {
                nextDir = sampleGgxReflect(hit.normal, V, max(hit.roughness, 0.10), rand01(rng), rand01(rng));
                if (dot(nextDir, hit.normal) <= 0.005) break;
                vec3 H = normalize(V + nextDir);
                vec3 Fh = F0 + (max(vec3(1.0 - hit.roughness), F0) - F0) * pow(clamp(1.0 - max(dot(H, V), 0.0), 0.0, 1.0), 5.0);
                throughput *= min(Fh / specProb, vec3(1.15));
            } else {
                nextDir = sampleCosineHemi(hit.normal, rand01(rng), rand01(rng));
                throughput *= min(hit.albedo * (1.0 - hit.metallic) / max(1.0 - specProb, 0.15), vec3(1.15));
            }

            if (bounce >= 1u) {
                float pSurvive = clamp(max(throughput.r, max(throughput.g, throughput.b)), 0.05, 0.90);
                if (rand01(rng) > pSurvive) break;
                throughput = min(throughput / pSurvive, vec3(1.6));
            }

            ro = hit.pos + hit.normal * 0.012;
            rd = nextDir;
        }

        sampleRad = clamp(sampleRad, vec3(0.0), vec3(16.0));
        accumRadiance += sampleRad;
        if (fog) {
            accumFog += layer;
            throughFog += sampleRad * (1.0 - layer.a);
        }
    }

    vec3 meanHdr = accumRadiance / float(spp);
    if (fog) {
        // Normalize the transmitted samples before denoising. At a
        // silhouette an exempt near hit must retain its own weight.
        float weight = float(spp) - accumFog.a;
        if (spp > 1u && weight > 1e-5)
            meanHdr = throughFog / weight;
        accumFog.rgb += accumGlow;
        imageStore(imgFogLayer, pix, accumFog / float(spp));
    } else if ((ubo.flags.w & 8u) != 0u) {
        meanHdr = clamp(meanHdr + accumGlow / float(spp), vec3(0.0), vec3(16.0));
    }

    /* Demodulate by linear albedo (0.15 floor prevents dark-texel noise amplification) */
    vec3 storeVal = primaryIsSky ? meanHdr : (meanHdr / max(guideAlbMet.rgb, vec3(0.15)));

    imageStore(imgRtOut, pix, vec4(storeVal, 1.0));
    imageStore(imgAlbedoMetallic, pix, guideAlbMet);
    imageStore(imgNormalRoughness, pix, guideNrmRough);
    imageStore(imgWorldPosDepth, pix, guideWpDepth);
    imageStore(imgMotionVectors, pix, vec4(guideMv, 0.0, 0.0));
}
