// Dual-Kawase / 13-tap Karis-weighted HDR bloom downsample pass (0BSD)
// Compatible with OpenGL 3.3 Core (#version 330) and GLES 3.0 (#version 300 es).
uniform sampler2D tex;
uniform sampler2D tex2;
uniform vec2 iResolution;
uniform float param1; // mipLevel (0.0 = Karis average + optional HDR scene threshold bleed)
uniform float param2; // hdrThreshold (<= 0.0 disables tex2 HDR bleed)
uniform float param3; // hdrKnee (soft threshold knee, e.g. 0.5)

in vec4 f_color;
in vec2 f_uv;
in vec3 f_coord;

out vec4 fragColor;

float bloom_luma(vec3 c)
{
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

vec3 bloom_prefilter(vec3 c, float threshold, float knee)
{
    float br = max(c.r, max(c.g, c.b));
    float k = max(knee, 1e-4);
    float soft = clamp(br - threshold + k, 0.0, 2.0 * k);
    soft = (soft * soft) / (4.0 * k + 1e-5);
    float contrib = max(soft, br - threshold) / max(br, 1e-5);
    return max(c * max(contrib, 0.0), vec3(0.0));
}

vec3 sample_source(vec2 uv, bool firstMip, float threshold, float knee)
{
    vec3 c = max(texture(tex, uv).rgb, vec3(0.0));
    if (firstMip && threshold > 0.0)
    {
        vec3 sceneCol = max(texture(tex2, uv).rgb, vec3(0.0));
        c += bloom_prefilter(sceneCol, threshold, knee);
    }
    return c;
}

void main(void)
{
    vec2 texel = 1.0 / max(vec2(textureSize(tex, 0)), vec2(1.0));
    bool firstMip = (param1 < 0.5);
    float threshold = param2;
    float knee = param3;

    // 13-tap box-tent downsample (Jimenez 2014 / CoD:AW pattern)
    vec3 a = sample_source(f_uv + texel * vec2(-2.0,  2.0), firstMip, threshold, knee);
    vec3 b = sample_source(f_uv + texel * vec2( 0.0,  2.0), firstMip, threshold, knee);
    vec3 c = sample_source(f_uv + texel * vec2( 2.0,  2.0), firstMip, threshold, knee);

    vec3 d = sample_source(f_uv + texel * vec2(-1.0,  1.0), firstMip, threshold, knee);
    vec3 e = sample_source(f_uv + texel * vec2( 1.0,  1.0), firstMip, threshold, knee);

    vec3 f = sample_source(f_uv + texel * vec2(-2.0,  0.0), firstMip, threshold, knee);
    vec3 g = sample_source(f_uv,                            firstMip, threshold, knee);
    vec3 h = sample_source(f_uv + texel * vec2( 2.0,  0.0), firstMip, threshold, knee);

    vec3 i = sample_source(f_uv + texel * vec2(-1.0, -1.0), firstMip, threshold, knee);
    vec3 j = sample_source(f_uv + texel * vec2( 1.0, -1.0), firstMip, threshold, knee);

    vec3 k = sample_source(f_uv + texel * vec2(-2.0, -2.0), firstMip, threshold, knee);
    vec3 l = sample_source(f_uv + texel * vec2( 0.0, -2.0), firstMip, threshold, knee);
    vec3 m = sample_source(f_uv + texel * vec2( 2.0, -2.0), firstMip, threshold, knee);

    vec3 g0 = (d + e + i + j) * 0.25;
    vec3 g1 = (a + b + f + g) * 0.25;
    vec3 g2 = (b + c + g + h) * 0.25;
    vec3 g3 = (f + g + k + l) * 0.25;
    vec3 g4 = (g + h + l + m) * 0.25;

    vec3 result;
    if (firstMip)
    {
        // Karis average suppresses single-texel HDR firefly shimmering.
        float w0 = 0.5   / (1.0 + bloom_luma(g0));
        float w1 = 0.125 / (1.0 + bloom_luma(g1));
        float w2 = 0.125 / (1.0 + bloom_luma(g2));
        float w3 = 0.125 / (1.0 + bloom_luma(g3));
        float w4 = 0.125 / (1.0 + bloom_luma(g4));
        result = (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3 + g4 * w4) / max(w0 + w1 + w2 + w3 + w4, 1e-5);
    }
    else
    {
        result = g0 * 0.5 + (g1 + g2 + g3 + g4) * 0.125;
    }

    // Prevent extreme HDR NaNs/Infs from poisoning the mip chain.
    result = min(max(result, vec3(0.0)), vec3(64.0));
    fragColor = vec4(result, 1.0);
}
