uniform sampler2D tex;
uniform sampler2D tex2;
uniform sampler2D tex3;
uniform vec2 iResolution;
uniform float param1;
uniform float param2;
uniform float param3;
uniform float scRGBPaperWhite; // positive only for the Windows scRGB overlay pass

// Phase 1/2 Modern HDR Composite, Tonemapping & Dithering uniforms.
// All default to 0 so Classic mode produces bit-identical legacy output.
uniform int tonemapMode;      // 0 = Off/Classic, 1 = AgX, 2 = ACES, 3 = Neutral
uniform float hdrExposure;    // 0.0 -> 1.0 default
uniform float bloomStrength;  // > 0.0 adds tex2 bloom in HDR before tonemapping
uniform int ditherEnabled;    // 1 = triangular interleaved-gradient dithering
uniform float frameSeed;      // Optional temporal seed for dithering
uniform int aoMixEnabled;     // 1 = multiply scene by scalar AO in tex3.r before bloom/tonemap
uniform float aoMixScale;     // Scale factor for AO mix (default 1.0 when <= 0)
uniform int inputIsLinear;    // 0 = sRGB-encoded input (Phase 1), 1 = linear HDR input (Phase 2)

in vec4 f_color;
in vec2 f_uv;
in vec3 f_coord;
out vec4 fragColor;

// AgX tonemapper (AgX inset/outset gamut matrices with toe-unity cubic filmic shoulder:
// preserves darks & midtones [0..0.30] linear ~1:1 without shadow crush while smoothly
// compressing & desaturating bright HDR highlights/sabers toward white).
vec3 tonemap_agx(vec3 val)
{
    const mat3 agx_mat = mat3(
        0.842479062253094,  0.0423282422610123, 0.0423756549057051,
        0.0784335999999992, 0.878468636469772,  0.0784336,
        0.0792237451477643, 0.0791661274605434, 0.879142973793104
    );
    const mat3 agx_mat_inv = mat3(
         1.19687900512017,   -0.0528968517574562, -0.0529716355144438,
        -0.0980208811401368,  1.15190312990417,   -0.0980434501171241,
        -0.0990297440797205, -0.0989611768448433,  1.15107367264116
    );

    vec3 x = max(val, vec3(0.0));
    vec3 neutral = x / pow(vec3(1.0) + x * x * x, vec3(1.0 / 3.0));
    vec3 v = max(agx_mat * x, vec3(0.0));
    v = v / pow(vec3(1.0) + v * v * v, vec3(1.0 / 3.0));
    vec3 agxOut = clamp(agx_mat_inv * v, vec3(0.0), vec3(1.0));
    float peak = max(x.r, max(x.g, x.b));
    return clamp(mix(neutral, agxOut, smoothstep(0.65, 2.50, peak)), vec3(0.0), vec3(1.0));
}

// ACES Filmic (Narkowicz fitted RRT+ODT curve, preserves punchy highlights)
vec3 tonemap_aces(vec3 x)
{
    x = max(x, vec3(0.0));
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), vec3(0.0), vec3(1.0));
}

// Khronos PBR Neutral tone mapper (zero toe offset so dark corridors never crush, smooth highlight compression)
vec3 tonemap_neutral(vec3 color)
{
    color = max(color, vec3(0.0));
    const float startCompression = 0.8 - 0.04;
    const float desaturation = 0.15;

    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression)
        return clamp(color, vec3(0.0), vec3(1.0));

    float d = 1.0 - startCompression;
    float newPeak = 1.0 - (d * d) / (peak + d - startCompression);
    color *= newPeak / max(peak, 1e-5);

    float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
    return clamp(mix(color, vec3(newPeak), g), vec3(0.0), vec3(1.0));
}

// Triangular-PDF Interleaved Gradient Noise dithering to eliminate 8-bit dark banding
float dither_ign(vec2 p)
{
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

vec3 dither_triangular(vec2 fragCoord, float seed)
{
    vec2 p = fragCoord + vec2(fract(seed * 0.61803398875) * 64.0, fract(seed * 0.38196601125) * 64.0);
    float n0 = dither_ign(p);
    float n1 = dither_ign(p + vec2(17.0, 29.0));
    float tri = (n0 - n1); // Triangular PDF in [-1, +1]
    return vec3(tri * (1.0 / 255.0));
}

void main(void)
{
    if (scRGBPaperWhite > 0.0)
    {
        vec4 overlay = texture(tex, vec2(f_uv.x, 1.0 - f_uv.y));
        vec3 scene = texture(tex2, f_uv).rgb;
        vec3 ui = clamp(overlay.rgb / max(overlay.a, 1.0 / 255.0), 0.0, 1.0);
        vec3 linearUI = mix(ui / 12.92, pow((ui + 0.055) / 1.055, vec3(2.4)),
                            step(vec3(0.04045), ui));
        linearUI *= clamp(scRGBPaperWhite, 80.0, 400.0) / 80.0;
        fragColor = vec4(mix(scene, linearUI, overlay.a), 1.0);
        return;
    }
    vec4 sampled_color = texture(tex, f_uv);
    vec4 vertex_color = f_color;
    vec4 blend = vec4(param2, param2, param2, param1);

    // Classic fast-path: bit-identical to original OpenJKDF2 texfbo_f.glsl
    if (tonemapMode == 0 && bloomStrength <= 0.0 && ditherEnabled == 0 && aoMixEnabled == 0 && inputIsLinear == 0)
    {
        fragColor = sampled_color * vertex_color * blend;
        fragColor.rgb = pow(max(fragColor.rgb, vec3(0.0)), vec3(1.0 / max(param3, 1e-4)));
        fragColor.rgba = clamp(fragColor.rgba, 0.0, 1.0);
        return;
    }

    vec4 col = sampled_color * vertex_color * blend;
    vec3 rgb = max(col.rgb, vec3(0.0));

    // Convert display-referred sRGB input to linear light for accurate AO, HDR bloom + tonemapping
    vec3 lin = (inputIsLinear != 0) ? rgb : pow(rgb, vec3(2.2));

    // Apply ambient occlusion in linear light (with floor so contact creases deepen without crushing dark rooms)
    if (aoMixEnabled != 0)
    {
        float ao = clamp(texture(tex3, f_uv).r, 0.0, 1.0);
        float scale = (aoMixScale > 0.0) ? aoMixScale : 1.0;
        lin *= clamp(mix(0.38, 1.0, ao) * scale, 0.0, 1.0);
    }

    if (bloomStrength > 0.0)
    {
        vec3 bloomSample = max(texture(tex2, f_uv).rgb, vec3(0.0));
        vec3 bloomLin = (inputIsLinear != 0) ? bloomSample : pow(bloomSample, vec3(2.2));
        lin += bloomLin * bloomStrength;
    }

    float exposure = (hdrExposure > 0.0) ? hdrExposure : 1.0;
    lin *= exposure;

    vec3 mapped;
    if (tonemapMode == 1)
    {
        mapped = tonemap_agx(lin);
    }
    else if (tonemapMode == 2)
    {
        mapped = tonemap_aces(lin);
    }
    else if (tonemapMode == 3)
    {
        mapped = tonemap_neutral(lin);
    }
    else
    {
        mapped = clamp(lin, vec3(0.0), vec3(1.0));
    }

    // Encode linear -> sRGB, then apply user gamma slider (param3 == 1.0 -> pure sRGB)
    vec3 outRgb = pow(max(mapped, vec3(0.0)), vec3(1.0 / (2.2 * max(param3, 1e-4))));

    if (ditherEnabled != 0)
    {
        outRgb += dither_triangular(gl_FragCoord.xy, frameSeed);
    }

    fragColor = vec4(clamp(outRgb, 0.0, 1.0), clamp(col.a, 0.0, 1.0));
}
