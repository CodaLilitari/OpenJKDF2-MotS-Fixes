#version 460
/*
 * OpenJKDF2 Phase 3 — Built-in 0BSD SVGF Edge-Stopping À-Trous Wavelet Denoiser
 * Operates on albedo-demodulated irradiance (so aggressive spatial filtering removes
 * 1-spp path-tracing speckle while preserving 100% razor-sharp 1997 textures!).
 *
 * SPDX-License-Identifier: 0BSD
 */

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(push_constant) uniform AtrousPC {
    int stepSize;
    int iterIndex;
    int width;
    int height;
    int fog;
} pc;

layout(set = 0, binding = 0, rgba16f) uniform readonly  image2D imgInColorVar;
layout(set = 0, binding = 1, rgba16f) uniform readonly  image2D imgNormalRough;
layout(set = 0, binding = 2, rgba16f) uniform readonly  image2D imgWorldPosDepth;
layout(set = 0, binding = 3, rgba16f) uniform writeonly image2D imgOutColorVar;
layout(set = 0, binding = 4, rgba16f) uniform readonly  image2D imgAlbedoMetallic;
layout(set = 0, binding = 5, rgba16f) uniform readonly  image2D imgFogLayer;

// Apply after albedo remodulation so the filter cannot tint fog with
// neighboring textures or soften a material exclusion boundary.
vec3 finishColor(ivec2 p, vec3 color)
{
    if (pc.iterIndex == 2 && pc.fog != 0) {
        vec4 layer = imageLoad(imgFogLayer, p);
        return clamp(color * (1.0 - layer.a) + layer.rgb, vec3(0.0), vec3(16.0));
    }
    return color;
}

/* The 0.15 demodulation floor in hybrid and PT leaves darker texels scaled
 * by albedo / 0.15 in the filtered signal. Protect those texture edges.
 * Above the floor the signal is already independent of diffuse color. */
vec3 residualAlbedo(ivec2 p)
{
    return clamp(imageLoad(imgAlbedoMetallic, p).rgb / 0.15, 0.0, 1.0);
}

float detailWeight(vec3 center, ivec2 p)
{
    vec3 diff = abs(center - residualAlbedo(p));
    return 1.0 - smoothstep(0.0, 0.125, max(diff.r, max(diff.g, diff.b)));
}

float luminance(vec3 c)
{
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

void main()
{
    ivec2 pix = ivec2(gl_GlobalInvocationID.xy);
    if (pix.x >= pc.width || pix.y >= pc.height) return;

    vec4 centerCV = imageLoad(imgInColorVar, pix);
    vec4 centerWp = imageLoad(imgWorldPosDepth, pix);

    if (centerWp.w <= 0.0) {
        centerCV.rgb = finishColor(pix, centerCV.rgb);
        imageStore(imgOutColorVar, pix, centerCV);
        return;
    }

    vec3 centerDetail = residualAlbedo(pix);
    vec3  centerN  = normalize(imageLoad(imgNormalRough, pix).xyz);
    float centerZ  = centerWp.w;
    float centerL  = luminance(centerCV.rgb);
    float centerVar = max(centerCV.a, 0.0);

    /* 3x3 filtered variance + isolated 1-pixel Monte Carlo outlier suppression */
    float filtVar = 0.0;
    vec3  nbrSum = vec3(0.0);
    float nbrCnt = 0.0;
    const float varK[3] = float[3](0.25, 0.5, 0.25);
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            ivec2 p = clamp(pix + ivec2(dx, dy), ivec2(0), ivec2(pc.width - 1, pc.height - 1));
            vec4 sCV = imageLoad(imgInColorVar, p);
            filtVar += sCV.a * varK[dx + 1] * varK[dy + 1];
            // Only the first two passes use the neighbor mean below.
            // The last pass still needs all nine variance samples.
            if (pc.iterIndex < 2 && (dx != 0 || dy != 0)) {
                vec4 sWp = imageLoad(imgWorldPosDepth, p);
                vec3 sN  = normalize(imageLoad(imgNormalRough, p).xyz);
                if (sWp.w > 0.0 && abs(centerZ - sWp.w) < 0.14 * centerZ && dot(centerN, sN) > 0.85) {
                    float w = detailWeight(centerDetail, p);
                    nbrSum += sCV.rgb * w;
                    nbrCnt += w;
                }
            }
        }
    }
    /* Dark-corridor-aware firefly suppression BEFORE centerL drives wL (prevents self-locking 1-spp speckles) */
    if (pc.iterIndex <= 1 && nbrCnt >= 3.0) {
        vec3 nbrMean = nbrSum / nbrCnt;
        float nbrL = luminance(nbrMean);
        if (centerL > nbrL * 1.8 + 0.04) {
            centerCV.rgb = min(centerCV.rgb, nbrMean * 1.35 + vec3(0.02));
            centerL = luminance(centerCV.rgb);
        }
    }

    /* Irradiance is smooth across flat surfaces; allow wide variance-guided denoising */
    float sigmaL = max(5.0 * sqrt(max(filtVar, 0.0)) + 0.18, 0.25);

    const float kernel[3] = float[3](1.0 / 4.0, 1.0 / 2.0, 1.0 / 4.0);

    vec3  sumColor = centerCV.rgb;
    float sumVar   = centerVar;
    float sumW     = 1.0;

    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dy == 0) continue;
            ivec2 q = pix + ivec2(dx, dy) * pc.stepSize;
            if (q.x < 0 || q.y < 0 || q.x >= pc.width || q.y >= pc.height) continue;

            vec4 qWp = imageLoad(imgWorldPosDepth, q);
            if (qWp.w <= 0.0) continue;

            vec4 qCV = imageLoad(imgInColorVar, q);
            vec3 qN  = normalize(imageLoad(imgNormalRough, q).xyz);

            float wZ = exp(-abs(centerZ - qWp.w) / max(0.08 * centerZ, 0.05));
            float wN = pow(max(dot(centerN, qN), 0.0), 48.0);
            float wL = exp(-abs(centerL - luminance(qCV.rgb)) / sigmaL);
            float wK = kernel[dx + 1] * kernel[dy + 1];
            float w  = wK * wZ * wN * wL * detailWeight(centerDetail, q);

            sumColor += qCV.rgb * w;
            sumVar   += qCV.a * w * w;
            sumW     += w;
        }
    }

    vec3 outColor = sumColor / max(sumW, 1e-5);
    // Reconstruct scene color before temporal upscaling or display-space CAS.
    if (pc.iterIndex == 2)
        outColor *= max(imageLoad(imgAlbedoMetallic, pix).rgb, vec3(0.15));
    float outVar  = sumVar / max(sumW * sumW, 1e-5);
    imageStore(imgOutColorVar, pix, vec4(finishColor(pix, outColor), outVar));
}
