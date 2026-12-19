#version 460
/*
 * OpenJKDF2 Phase 3 — Built-in 0BSD SVGF Temporal Reprojection & Variance Moments Shader
 * Also provides motion-vector-guided temporal anti-aliasing for rtMode=0.
 *
 * SPDX-License-Identifier: 0BSD
 */

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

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

layout(set = 0, binding = 1, rgba16f) uniform readonly  image2D imgCurrRaw;
layout(set = 0, binding = 2, rgba16f) uniform readonly  image2D imgPrevAccum;
layout(set = 0, binding = 3, rgba16f) uniform readonly  image2D imgPrevMoments;
layout(set = 0, binding = 4, rgba16f) uniform readonly  image2D imgCurrNormalRough;
layout(set = 0, binding = 5, rgba16f) uniform readonly  image2D imgPrevNormalRough;
layout(set = 0, binding = 6, rgba16f) uniform readonly  image2D imgCurrWorldPosDepth;
layout(set = 0, binding = 7, rgba16f) uniform readonly  image2D imgPrevWorldPosDepth;
layout(set = 0, binding = 8, rg16f)   uniform readonly  image2D imgMotionVectors;
layout(set = 0, binding = 9, rgba16f) uniform writeonly image2D imgOutAccum;
layout(set = 0, binding = 10, rgba16f) uniform writeonly image2D imgOutMoments;

layout(set = 0, binding = 11, r32f) uniform writeonly image2D imgDeviceDepth;

float luminance(vec3 c)
{
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

void main()
{
    ivec2 pix = ivec2(gl_GlobalInvocationID.xy);
    int w = int(ubo.flags.x);
    int h = int(ubo.flags.y);
    if (pix.x >= w || pix.y >= h) return;

    vec3 currColor = max(imageLoad(imgCurrRaw, pix).rgb, vec3(0.0));
    vec4 currNrmR  = imageLoad(imgCurrNormalRough, pix);
    vec4 currWpZ   = imageLoad(imgCurrWorldPosDepth, pix);
    float currLum  = luminance(currColor);

    // All three renderers provide positive view-space depth. Reproject it
    // even in the path tracer, which never populates the raster depth buffer.
    if ((ubo.flags.w & 2u) != 0u) {
        vec4 clip = ubo.proj * vec4(0.0, 0.0, -currWpZ.w, 1.0);
        float depth = clip.w > 0.0 ? clamp(0.5 * clip.z / clip.w + 0.5, 0.0, 1.0) : 1.0;
        imageStore(imgDeviceDepth, pix, vec4(depth));
    }
    // An external temporal upscaler replaces the raster TAA pass. Traced
    // irradiance still needs the variance-guided denoiser.
    bool validHistory = (ubo.rtParams.x != 0u || (ubo.flags.w & 2u) == 0u) && (ubo.flags.z != 0u) && (currWpZ.w > 0.0);
    vec3 prevColor = currColor;
    vec4 prevMom   = vec4(currLum, currLum * currLum, 0.0, 0.0);

    if (validHistory) {
        vec2 mv = imageLoad(imgMotionVectors, pix).rg;
        vec2 currUv = (vec2(pix) + 0.5) / vec2(float(w), float(h));
        vec2 prevUv = currUv + mv;

        if (prevUv.x >= 0.0 && prevUv.x < 1.0 && prevUv.y >= 0.0 && prevUv.y < 1.0) {
            ivec2 prevPix = clamp(ivec2(prevUv * vec2(float(w), float(h))), ivec2(0), ivec2(w - 1, h - 1));
            vec4 prevNrmR = imageLoad(imgPrevNormalRough, prevPix);
            vec4 prevWpZ  = imageLoad(imgPrevWorldPosDepth, prevPix);

            float depthDiff = abs(currWpZ.w - prevWpZ.w) / max(currWpZ.w, 0.25);
            float nrmDot    = dot(normalize(currNrmR.xyz), normalize(prevNrmR.xyz));
            if (prevWpZ.w > 0.0 && depthDiff < 0.08 && nrmDot > 0.90) {
                prevColor = max(imageLoad(imgPrevAccum, prevPix).rgb, vec3(0.0));
                prevMom   = imageLoad(imgPrevMoments, prevPix);
            } else {
                validHistory = false;
            }
        } else {
            validHistory = false;
        }
    }

    float histLen = validHistory ? min(prevMom.z + 1.0, 32.0) : 1.0;
    float alpha = validHistory ? max(1.0 / histLen, 0.06) : 1.0;
    float alphaMoments = validHistory ? max(1.0 / histLen, 0.20) : 1.0;

    /* A switch or explosion can relight a stationary surface in one tick.
     * Limit stale irradiance to the current neighborhood in traced modes
     * too. Leave headroom for noise between successive ray samples. */
    if (validHistory) {
        vec3 minC = currColor;
        vec3 maxC = currColor;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                ivec2 np = clamp(pix + ivec2(dx, dy), ivec2(0), ivec2(w - 1, h - 1));
                vec3 nc = imageLoad(imgCurrRaw, np).rgb;
                minC = min(minC, nc);
                maxC = max(maxC, nc);
            }
        }
        vec3 pad = ubo.rtParams.x == 0u ? vec3(0.0) : maxC * 0.08 + vec3(0.001);
        prevColor = clamp(prevColor, minC - pad, maxC + pad);
    }

    vec3 outColor = mix(prevColor, currColor, alpha);
    float m1 = mix(prevMom.x, currLum, alphaMoments);
    float m2 = mix(prevMom.y, currLum * currLum, alphaMoments);
    float variance = max(0.0, m2 - m1 * m1);

    /* Boost initial variance estimate when history length is short so à-trous cleans frame 1 */
    if (histLen < 4.0) {
        float sumL = 0.0;
        float sumL2 = 0.0;
        float cnt = 0.0;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                ivec2 np = clamp(pix + ivec2(dx, dy), ivec2(0), ivec2(w - 1, h - 1));
                float l = luminance(imageLoad(imgCurrRaw, np).rgb);
                sumL  += l;
                sumL2 += l * l;
                cnt   += 1.0;
            }
        }
        float meanL = sumL / cnt;
        float spatialVar = max(0.0, (sumL2 / cnt) - meanL * meanL);
        variance = max(variance, spatialVar);
    }

    imageStore(imgOutAccum, pix, vec4(outColor, variance));
    imageStore(imgOutMoments, pix, vec4(m1, m2, histLen, variance));
}
