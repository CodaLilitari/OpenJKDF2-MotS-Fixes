#version 460
#extension GL_EXT_ray_query : require
/*
 * OpenJKDF2 Phase 3 — Multi-Bounce Hardware Path-Traced GI Compute Shader (rtMode = 2)
 * Cross-vendor VK_KHR_ray_query Monte Carlo path tracer with:
 * - Real 2D Vulkan texture atlas sampling (1024 cached MAT textures) + alpha-cutout grates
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
const uint ATLAS_INVALID    = 0xFFFFFFFFu;
const float ATLAS_SIZE      = 2048.0;
const uint  ATLAS_GRID      = 32u;
const float ATLAS_TILE      = 64.0;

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

layout(set = 0, binding = 5, rgba16f) uniform writeonly image2D imgRtOut;
layout(set = 0, binding = 6, rgba16f) uniform writeonly image2D imgAlbedoMetallic;
layout(set = 0, binding = 7, rgba16f) uniform writeonly image2D imgNormalRoughness;
layout(set = 0, binding = 8, rgba16f) uniform writeonly image2D imgWorldPosDepth;
layout(set = 0, binding = 9, rg16f)   uniform writeonly image2D imgMotionVectors;
layout(set = 0, binding = 10) uniform sampler2D uAlbedoAtlas;

vec4 sampleAtlas(uint tileIdx, vec2 uv)
{
    uint tx = tileIdx % ATLAS_GRID;
    uint ty = tileIdx / ATLAS_GRID;
    vec2 tileUv = fract(uv);
    vec2 innerPx = vec2(0.5) + tileUv * (ATLAS_TILE - 1.0);
    vec2 atlasUv = (vec2(float(tx) * ATLAS_TILE, float(ty) * ATLAS_TILE) + innerPx) / ATLAS_SIZE;
    return textureLod(uAlbedoAtlas, atlasUv, 0.0);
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

vec3 fresnelSchlick(float cosTheta, vec3 F0)
{
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 evalSky(vec3 dir, bool isSecondary)
{
    float h = clamp(dir.z * 0.5 + 0.5, 0.0, 1.0);
    vec3 ambLin = max(ubo.ambientFog0.rgb, vec3(0.0));
    vec3 skyLin = max(ubo.skyFog1.rgb, vec3(0.0));

    bool hasSkySun = false;
    vec3 sunContrib = vec3(0.0);
    uint lc = min(ubo.counts.z, 16u);
    for (uint i = 0u; i < lc; ++i) {
        if (int(lights[i].posAType.w + 0.5) == 2) {
            hasSkySun = true;
            if (!isSecondary) {
                vec3 sunDir = normalize(lights[i].posAType.xyz);
                float s = pow(max(dot(dir, sunDir), 0.0), 64.0);
                sunContrib += lights[i].colorIntensity.rgb * lights[i].colorIntensity.w * s * 0.25;
            }
        }
    }

    /* Closed indoor levels use dim indoor ambient fallback so sector gaps never blow out rooms */
    if (!hasSkySun) {
        return ambLin * (isSecondary ? 0.15 : 0.25);
    }
    vec3 baseSky = mix(ambLin * 0.25, skyLin * 0.55, h);
    return (isSecondary ? baseSky * 0.40 : baseSky) + sunContrib;
}

bool traceShadowVisible(vec3 origin, vec3 dir, float tMin, float tMax)
{
    rayQueryEXT rq;
    rayQueryInitializeEXT(rq, topLevelAS,
                          gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsOpaqueEXT,
                          0xFF, origin, tMin, dir, tMax);
    while (rayQueryProceedEXT(rq)) {}
    return rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT;
}

struct HitInfo {
    bool  hit;
    bool  hasTex;
    float t;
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

HitInfo traceScene(vec3 ro, vec3 rd)
{
    HitInfo info;
    info.hit = false;
    info.hasTex = false;
    info.t = 1e6;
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
    rayQueryInitializeEXT(rq, topLevelAS, gl_RayFlagsNoneEXT, 0xFF, ro, 0.004, rd, 500.0);
    while (rayQueryProceedEXT(rq)) {
        if (rayQueryGetIntersectionTypeEXT(rq, false) == gl_RayQueryCandidateIntersectionTriangleEXT) {
            uint ci = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, false));
            uint pi = uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, false));
            uint ti = ci + pi;
            if (ti < ubo.counts.x) {
                GpuTri tri = tris[ti];
                uint sf = floatBitsToUint(tri.n1.w);
                if ((sf & SURF_ALPHA_TEST) != 0u) {
                    vec2 b = rayQueryGetIntersectionBarycentricsEXT(rq, false);
                    float b0 = 1.0 - b.x - b.y;
                    float a = tri.c0.a * b0 + tri.c1.a * b.x + tri.c2.a * b.y;
                    uint mid = floatBitsToUint(tri.n0.w);
                    if (mid < ubo.counts.w) {
                        uint tile = floatBitsToUint(materials[mid].metalFlags.w);
                        if (tile != ATLAS_INVALID) {
                            vec2 uv = vec2(tri.v0.w, tri.pv0.w) * b0 + vec2(tri.v1.w, tri.pv1.w) * b.x + vec2(tri.v2.w, tri.pv2.w) * b.y;
                            a *= sampleAtlas(tile, uv).a;
                        }
                    }
                    if (a >= 0.5) {
                        rayQueryConfirmIntersectionEXT(rq);
                    }
                } else {
                    rayQueryConfirmIntersectionEXT(rq);
                }
            }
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
    vec2 uv   = vec2(tri.v0.w, tri.pv0.w) * b0 + vec2(tri.v1.w, tri.pv1.w) * bary.x + vec2(tri.v2.w, tri.pv2.w) * bary.y;
    uint matId  = floatBitsToUint(tri.n0.w);
    uint sFlags = floatBitsToUint(tri.n1.w);
    info.surfaceFlags = sFlags;

    vec3 matAlb = vec3(1.0);
    vec3 matEmi = vec3(0.0);
    float rough = 0.65;
    float metal = 0.05;
    uint atlasTile = ATLAS_INVALID;
    if (matId < ubo.counts.w) {
        GpuMaterial m = materials[matId];
        matAlb = m.albedoFactor.rgb;
        matEmi = m.emissiveRough.rgb;
        rough  = clamp(m.emissiveRough.w, 0.04, 1.0);
        metal  = clamp(m.metalFlags.x, 0.0, 1.0);
        atlasTile = floatBitsToUint(m.metalFlags.w);
    }
    if ((sFlags & SURF_METAL) != 0u) {
        metal = max(metal, 0.68);
        rough = min(rough, 0.32);
    }
    if ((sFlags & SURF_WATER) != 0u) {
        rough = min(rough, 0.06);
        metal = 0.0;
    }

    bool hasTex = (atlasTile != ATLAS_INVALID);
    info.hasTex = hasTex;
    if (hasTex) {
        vec4 texSample = sampleAtlas(atlasTile, uv);
        info.albedo     = srgbToLinear(texSample.rgb) * matAlb;
        info.bakedLight = srgbToLinear(clamp(vcol.rgb, vec3(0.0), vec3(2.0)));
    } else {
        info.albedo     = srgbToLinear(max(vcol.rgb * matAlb, vec3(0.0)));
        info.bakedLight = vec3(0.0);
    }

    info.emissive  = tri.emissive.rgb * (hasTex ? info.albedo : vec3(1.0)) + matEmi;
    info.roughness = rough;
    info.metallic  = metal;

    if ((sFlags & SURF_SABER_BLADE) != 0u) {
        info.emissive = max(info.emissive, max(info.albedo, vec3(0.25)) * 4.5);
    } else if ((sFlags & SURF_FULLBRIGHT) != 0u) {
        info.emissive = max(info.emissive, info.albedo * 0.90);
    }

    return info;
}

vec3 evalDirectNEE(HitInfo h, vec3 V, inout uint rng)
{
    uint lc = min(ubo.counts.z, 24u);
    if (lc == 0u) return vec3(0.0);

    vec3 origin = h.pos + h.normal * 0.012;
    vec3 direct = vec3(0.0);
    vec3 F0 = mix(vec3(0.04), h.albedo, h.metallic);

    for (uint i = 0u; i < lc; ++i) {
        GpuLight l = lights[i];
        int ltype = int(l.posAType.w + 0.5);
        vec3 lCol = l.colorIntensity.rgb * l.colorIntensity.w * (h.hasTex ? 0.55 : 1.0);
        float lRad = max(l.posBRadius.w, 0.1);

        vec3 L;
        float dist = 200.0;
        float atten = 1.0;

        if (ltype == 2) {
            vec3 sunDir = normalize(l.posAType.xyz);
            vec3 T, B;
            buildBasis(sunDir, T, B);
            float ang = 2.0 * PI * rand01(rng);
            float r = 0.03 * sqrt(rand01(rng));
            L = normalize(sunDir + (T * cos(ang) + B * sin(ang)) * r);
            if (h.hasTex) lCol *= 0.65;
        } else if (ltype == 1) {
            float segT = rand01(rng);
            vec3 segP = mix(l.posAType.xyz, l.posBRadius.xyz, segT);
            float capR = max(l.extra.x, 0.02);
            vec3 offset = (vec3(rand01(rng), rand01(rng), rand01(rng)) - 0.5) * 2.0 * capR;
            vec3 toL = (segP + offset) - h.pos;
            dist = length(toL);
            L = toL / max(dist, 1e-4);
            float win = clamp(1.0 - pow(dist / lRad, 4.0), 0.0, 1.0);
            atten = (win * win) / (1.0 + dist * dist);
        } else {
            vec3 offset = (vec3(rand01(rng), rand01(rng), rand01(rng)) - 0.5) * 0.10;
            vec3 toL = (l.posAType.xyz + offset) - h.pos;
            dist = length(toL);
            L = toL / max(dist, 1e-4);
            float win = clamp(1.0 - pow(dist / lRad, 4.0), 0.0, 1.0);
            atten = (win * win) / (1.0 + dist * dist);
        }

        float NdotL = max(dot(h.normal, L), 0.0);
        if (NdotL <= 0.0 || atten <= 1e-4) continue;

        if (l.extra.y <= 0.5 || traceShadowVisible(origin, L, 0.012, max(dist - 0.025, 0.02))) {
            vec3 H = normalize(V + L);
            float effR = max(h.roughness, 0.08);
            float a = effR * effR;
            float a2 = a * a;
            float NdotH = max(dot(h.normal, H), 0.0);
            float denom = NdotH * NdotH * (a2 - 1.0) + 1.0;
            float D = a2 / max(PI * denom * denom, 1e-4);
            vec3  F = fresnelSchlick(max(dot(H, V), 0.0), F0);
            float NdotV = max(dot(h.normal, V), 0.02);
            vec3  spec = min((D * F) / max(4.0 * NdotV * NdotL + 0.08, 0.08), vec3(4.5));
            vec3  diff = (vec3(1.0) - F) * (1.0 - h.metallic) * h.albedo / PI;
            direct += (diff + spec) * lCol * NdotL * atten;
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

    uint spp = clamp(ubo.rtParams.z, 1u, 8u);
    uint maxBounces = clamp(ubo.rtParams.y, 1u, 4u);
    uint rng = uint(pix.x) * 1973u + uint(pix.y) * 9277u + ubo.rtParams.w * 26699u + 7919u;

    vec3 accumRadiance = vec3(0.0);
    vec4 guideAlbMet   = vec4(0.0);
    vec4 guideNrmRough = vec4(0.0, 0.0, 1.0, 1.0);
    vec4 guideWpDepth  = vec4(0.0);
    vec2 guideMv       = vec2(0.0);
    bool primaryIsSky  = true;

    for (uint s = 0u; s < spp; ++s) {
        vec2 sub = (s == 0u) ? vec2(0.5 + ubo.fogEndDensity.z * 0.5, 0.5 + ubo.fogEndDensity.w * 0.5)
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

        for (uint bounce = 0u; bounce <= maxBounces; ++bounce) {
            HitInfo hit = traceScene(ro, rd);
            if (!hit.hit) {
                sampleRad += throughput * evalSky(rd, bounce > 0u);
                break;
            }

            if (bounce == 0u && s == 0u) {
                guideAlbMet   = vec4(hit.albedo, hit.metallic);
                guideNrmRough = vec4(hit.normal, hit.roughness);
                vec4 eyeP     = ubo.view * vec4(hit.pos, 1.0);
                primaryIsSky  = ((hit.surfaceFlags & SURF_SKY) != 0u);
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

            if ((hit.surfaceFlags & SURF_SKY) != 0u) {
                vec3 skyVal = hit.hasTex ? (hit.albedo * (bounce == 0u ? 1.15 : 0.45)) : evalSky(rd, bounce > 0u);
                sampleRad += throughput * (skyVal + hit.emissive);
                break;
            }

            /* Emissive + JK1/MotS baked sector light baseline (keeps indoor rooms faithful to authored darkness) */
            vec3 emiContrib = (bounce == 0u) ? hit.emissive : min(hit.emissive, vec3(1.8));
            vec3 bakedTerm  = hit.hasTex ? (hit.albedo * hit.bakedLight * (bounce == 0u ? 0.58 : 0.30)) : vec3(0.0);
            sampleRad += throughput * (emiContrib + bakedTerm);

            /* Next-Event Estimation (capsule sabers, blasters/point lights, sky sun) */
            vec3 V = -rd;
            vec3 nee = evalDirectNEE(hit, V, rng);
            if (bounce > 0u) nee = min(nee, vec3(2.2));
            sampleRad += throughput * nee;

            if (bounce == maxBounces) {
                vec3 ambLin = max(ubo.ambientFog0.rgb, vec3(0.0));
                sampleRad += throughput * hit.albedo * ambLin * (hit.hasTex ? 0.22 : 0.45);
                break;
            }

            /* Specular vs Diffuse indirect bounce */
            vec3 F0 = mix(vec3(0.04), hit.albedo, hit.metallic);
            float specProb = clamp(max(F0.r, max(F0.g, F0.b)) * 0.70 + (1.0 - hit.roughness) * 0.25, 0.15, 0.85);
            vec3 nextDir;
            if (rand01(rng) < specProb) {
                nextDir = sampleGgxReflect(hit.normal, V, max(hit.roughness, 0.10), rand01(rng), rand01(rng));
                if (dot(nextDir, hit.normal) <= 0.005) break;
                vec3 H = normalize(V + nextDir);
                vec3 F = fresnelSchlick(max(dot(H, V), 0.0), F0);
                throughput *= min(F / specProb, vec3(1.8));
            } else {
                nextDir = sampleCosineHemi(hit.normal, rand01(rng), rand01(rng));
                throughput *= min(hit.albedo * (1.0 - hit.metallic) / max(1.0 - specProb, 0.15), vec3(1.5));
            }

            if (bounce >= 1u) {
                float pSurvive = clamp(max(throughput.r, max(throughput.g, throughput.b)), 0.05, 0.90);
                if (rand01(rng) > pSurvive) break;
                throughput /= pSurvive;
            }

            ro = hit.pos + hit.normal * 0.012;
            rd = nextDir;
        }

        accumRadiance += clamp(sampleRad, vec3(0.0), vec3(16.0));
    }

    vec3 meanHdr = accumRadiance / float(spp);

    /* Demodulate by linear albedo for non-sky surfaces so SVGF cleans 1-spp GI while keeping textures razor-sharp! */
    vec3 storeVal = primaryIsSky ? meanHdr : (meanHdr / max(guideAlbMet.rgb, vec3(0.06)));

    imageStore(imgRtOut, pix, vec4(storeVal, 1.0));
    imageStore(imgAlbedoMetallic, pix, guideAlbMet);
    imageStore(imgNormalRoughness, pix, guideNrmRough);
    imageStore(imgWorldPosDepth, pix, guideWpDepth);
    imageStore(imgMotionVectors, pix, vec4(guideMv, 0.0, 0.0));
}
