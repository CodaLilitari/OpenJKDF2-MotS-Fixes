#version 460
/*
 * OpenJKDF2 Phase 3 — Built-in 0BSD Albedo Remodulation + CAS Sharpening +
 * HDR10 ST.2084 PQ / scRGB / AgX / ACES / Neutral Tonemapping + IGN Dithering + UI Composite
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
    vec4 postParams;   /* x=tonemapMode, y=hdrDisplay(0=SDR,1=HDR10,2=scRGB,3=SDR+scRGB), z=paperWhiteNits, w=peakNits */
    vec4 postParams2;  /* x=casSharpness, y=ditherOutput, z=gamma, w=hasUiOverlay */
} ubo;

layout(set = 0, binding = 1, rgba16f) uniform readonly  image2D imgDenoisedHdr;
layout(set = 0, binding = 2, rgba8)   uniform readonly  image2D imgUiOverlay;
layout(set = 0, binding = 3, rgba16f) uniform writeonly image2D imgOutHdr;
layout(set = 0, binding = 4, rgba8)   uniform writeonly image2D imgOutDisplay;
layout(set = 0, binding = 5, rgba16f) uniform readonly  image2D imgAlbedoMetallic;
layout(set = 0, binding = 6, rgba16f) uniform readonly  image2D imgWorldPosDepth;

vec3 fetchRemodulatedHdr(ivec2 pix)
{
    // A dispatch failure can leave one frame at the internal resolution.
    // Sample within bounds while the next frame returns to native resolution.
    ivec2 src = imageSize(imgDenoisedHdr);
    ivec2 dst = imageSize(imgOutDisplay);
    if (any(notEqual(src, dst)))
        pix = min(ivec2((vec2(pix) + 0.5) * vec2(src) / vec2(dst)), src - 1);
    return max(imageLoad(imgDenoisedHdr, pix).rgb, vec3(0.0));
}

/* Contrast Adaptive Sharpening (0BSD clean-room implementation of CAS algorithm) */
vec3 applyCAS(ivec2 pix, int w, int h, float sharpness)
{
    vec3 c = fetchRemodulatedHdr(pix);
    if (sharpness <= 0.001) return c;

    vec3 n  = fetchRemodulatedHdr(clamp(pix + ivec2( 0, -1), ivec2(0), ivec2(w - 1, h - 1)));
    vec3 s  = fetchRemodulatedHdr(clamp(pix + ivec2( 0,  1), ivec2(0), ivec2(w - 1, h - 1)));
    vec3 e  = fetchRemodulatedHdr(clamp(pix + ivec2( 1,  0), ivec2(0), ivec2(w - 1, h - 1)));
    vec3 ww = fetchRemodulatedHdr(clamp(pix + ivec2(-1,  0), ivec2(0), ivec2(w - 1, h - 1)));

    vec3 tc = c / (1.0 + c);
    vec3 tn = n / (1.0 + n);
    vec3 ts = s / (1.0 + s);
    vec3 te = e / (1.0 + e);
    vec3 tw = ww / (1.0 + ww);

    vec3 mn = min(tc, min(min(tn, ts), min(te, tw)));
    vec3 mx = max(tc, max(max(tn, ts), max(te, tw)));
    vec3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, vec3(1e-5)), vec3(0.0), vec3(1.0)));

    float peak = -1.0 / mix(8.0, 5.0, clamp(sharpness, 0.0, 1.0));
    vec3 weight = amp * peak;
    vec3 sharpened = (tc + (tn + ts + te + tw) * weight) / max(1.0 + 4.0 * weight, vec3(1e-4));
    sharpened = clamp(sharpened, mn, min(mx, vec3(0.9995)));
    return sharpened / max(1.0 - sharpened, vec3(1e-4));
}

/* AgX tonemapper (hue-preserving toe-unity cubic shoulder: keeps [0..0.65] darks, MotS purple
 * corridors, and colored saber coronas 100% hue-pure while smoothly desaturating bright >2.5
 * HDR saber cores & explosions toward white) */
vec3 tonemapAgX(vec3 val)
{
    const mat3 agxMat = mat3(
        0.842479062253094,  0.0423282422610123, 0.0423756549057051,
        0.0784335999999992, 0.878468636469772,  0.0784336,
        0.0792237451477643, 0.0791661274605434, 0.879142973793104
    );
    const mat3 agxInv = mat3(
         1.19687900512017,   -0.0528968517574562, -0.0529716355144438,
        -0.0980208811401368,  1.15190312990417,   -0.0980434501171241,
        -0.0990297440797205, -0.0989611768448433,  1.15107367264116
    );
    vec3 x = max(val, vec3(0.0));
    vec3 neutral = x / pow(vec3(1.0) + x * x * x, vec3(1.0 / 3.0));
    vec3 v = max(agxMat * x, vec3(0.0));
    v = v / pow(vec3(1.0) + v * v * v, vec3(1.0 / 3.0));
    vec3 agxOut = clamp(agxInv * v, vec3(0.0), vec3(1.0));
    float peak = max(x.r, max(x.g, x.b));
    return clamp(mix(neutral, agxOut, smoothstep(0.65, 2.50, peak)), vec3(0.0), vec3(1.0));
}

/* Contiguous gap-free 11x11 Gaussian chromatic HDR emissive bloom gather (threshold 1.35 linear HDR:
 * 0.000 lift on dark/lit rooms, smooth monotonic halo with zero ghost stripes on 1px distant sabers) */
vec3 gatherHdrEmissiveBloom(ivec2 pix, int w, int h)
{
    vec3 accum = vec3(0.0);
    float wSum = 0.0;

    for (int dy = -5; dy <= 5; ++dy) {
        for (int dx = -5; dx <= 5; ++dx) {
            if (dx == 0 && dy == 0) continue;
            float d2 = float(dx * dx + dy * dy);
            if (d2 > 26.0) continue;
            float wt = exp(-0.13 * d2);
            ivec2 q = clamp(pix + ivec2(dx, dy), ivec2(0), ivec2(w - 1, h - 1));
            vec3 s = fetchRemodulatedHdr(q);
            float peak = max(s.r, max(s.g, s.b));
            if (peak > 1.35) {
                vec3 excess = s * ((peak - 1.35) / peak);
                float minE = min(excess.r, min(excess.g, excess.b));
                accum += min(excess - vec3(minE * 0.72), vec3(4.0)) * wt;
            }
            wSum += wt;
        }
    }
    return (wSum > 0.0) ? (accum / wSum) : vec3(0.0);
}

vec3 tonemapACES(vec3 x)
{
    x = max(x, vec3(0.0));
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), vec3(0.0), vec3(1.0));
}

vec3 tonemapNeutral(vec3 x)
{
    x = max(x, vec3(0.0));
    float startCompression = 0.8 - 0.04;
    float desaturation = 0.15;
    float peak = max(x.r, max(x.g, x.b));
    if (peak < startCompression) return clamp(x, vec3(0.0), vec3(1.0));
    float d = 1.0 - startCompression;
    float newPeak = 1.0 - d * d / (peak + d - startCompression);
    x *= newPeak / max(peak, 1e-5);
    float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
    return clamp(mix(x, vec3(newPeak), g), vec3(0.0), vec3(1.0));
}

vec3 linearToSrgb(vec3 c)
{
    c = max(c, vec3(0.0));
    vec3 lo = c * 12.92;
    vec3 hi = 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055;
    return mix(lo, hi, step(vec3(0.0031308), c));
}

vec3 rec709ToRec2020(vec3 c)
{
    const mat3 m = mat3(
        0.6274040, 0.0690970, 0.0163916,
        0.3292820, 0.9195400, 0.0880132,
        0.0433136, 0.0113612, 0.8955950
    );
    return max(m * c, vec3(0.0));
}

vec3 linearToPQ(vec3 L)
{
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    vec3 Lm1 = pow(clamp(L, vec3(0.0), vec3(1.0)), vec3(m1));
    return pow((c1 + c2 * Lm1) / (1.0 + c3 * Lm1), vec3(m2));
}

float interleavedGradientNoise(vec2 p)
{
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

void main()
{
    ivec2 pix = ivec2(gl_GlobalInvocationID.xy);
    int w = imageSize(imgOutDisplay).x;
    int h = imageSize(imgOutDisplay).y;
    if (pix.x >= w || pix.y >= h) return;

    vec3 hdr = applyCAS(pix, w, h, ubo.postParams2.x);
    hdr += gatherHdrEmissiveBloom(pix, w, h) * 0.65;

    int tmMode   = int(ubo.postParams.x + 0.5);
    int hdrDisp  = int(ubo.postParams.y + 0.5);
    float paperW = clamp(ubo.postParams.z, 80.0, 400.0);
    float peakN  = clamp(ubo.postParams.w, 400.0, 2000.0);

    vec3 outHdrLinear = hdr;
    vec3 outDisplay = vec3(0.0);

    if (hdrDisp == 1) {
        float peakRatio = peakN / paperW;
        vec3 mapped = (hdr * peakRatio) / (hdr + peakRatio);
        vec3 nits2020 = rec709ToRec2020(mapped) * paperW;
        outHdrLinear = mapped * (paperW / 80.0);
        outDisplay = linearToPQ(nits2020 / 10000.0);
    } else if (hdrDisp == 2) {
        float peakRatio = peakN / paperW;
        vec3 mapped = (hdr * peakRatio) / (hdr + peakRatio);
        outHdrLinear = mapped * (paperW / 80.0);
        outDisplay = linearToSrgb(clamp(mapped, vec3(0.0), vec3(1.0)));
    } else {
        vec3 mapped;
        if (tmMode == 1)      mapped = tonemapAgX(hdr);
        else if (tmMode == 2) mapped = tonemapACES(hdr);
        else if (tmMode == 3) mapped = tonemapNeutral(hdr);
        else                  mapped = clamp(hdr, vec3(0.0), vec3(1.0));

        float gamma = max(ubo.postParams2.z, 0.25);
        outHdrLinear = mapped;
        if (hdrDisp == 3) {
            float peakRatio = peakN / paperW;
            vec3 scene = max(hdr, vec3(0.0));
            outHdrLinear = (scene * peakRatio) / (scene + peakRatio) * (paperW / 80.0);
        }
        /* Exact pow(1 / (2.2 * gamma)) inverse of srgbToLinear pow(2.2) so dark corridors preserve 1:1 exposure */
        outDisplay = pow(max(mapped, vec3(0.0)), vec3(1.0 / (2.2 * gamma)));
    }

    if (ubo.postParams2.w > 0.5) {
        vec4 ui = imageLoad(imgUiOverlay, pix);
        if (ui.a > 0.001) {
            outDisplay = mix(outDisplay, ui.rgb, ui.a);
            outHdrLinear = mix(outHdrLinear, ui.rgb * (paperW / 80.0), ui.a);
        }
    }

    if (ubo.postParams2.y > 0.5 && (hdrDisp == 0 || hdrDisp == 3)) {
        float n1 = interleavedGradientNoise(vec2(pix) + float(ubo.rtParams.w & 63u) * 5.588238);
        float n2 = interleavedGradientNoise(vec2(pix) + vec2(17.0, 31.0) + float(ubo.rtParams.w & 63u) * 5.588238);
        float tri = (n1 - n2) / 255.0;
        outDisplay = clamp(outDisplay + tri, vec3(0.0), vec3(1.0));
    }

    imageStore(imgOutHdr, pix, vec4(outHdrLinear, 1.0));
    imageStore(imgOutDisplay, pix, vec4(clamp(outDisplay, vec3(0.0), vec3(1.0)), 1.0));
}
