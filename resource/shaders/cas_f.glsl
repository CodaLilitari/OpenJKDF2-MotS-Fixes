// Contrast Adaptive Sharpening (FidelityFX CAS algorithm specification)
// Clean standalone implementation following the public AMD FidelityFX CAS
// 5-tap cross-neighborhood contrast-adaptive filter formulation (MIT-clean math).
uniform sampler2D tex;
uniform vec2 iResolution;
uniform float param1; // sharpness in [0.0, 1.0] (0.0 = passthrough)
uniform float param2; // optional contrast clamp / unused
uniform float param3; // optional unused

in vec4 f_color;
in vec2 f_uv;
in vec3 f_coord;

out vec4 fragColor;

void main(void)
{
    vec4 centerSample = texture(tex, f_uv);
    float sharpness = clamp(param1, 0.0, 1.0);
    if (sharpness <= 1e-4)
    {
        fragColor = centerSample;
        return;
    }

    vec2 texel = 1.0 / max(vec2(textureSize(tex, 0)), vec2(1.0));

    // 5-tap cross neighborhood: b (north), d (west), e (center), f (east), h (south)
    vec3 b = texture(tex, f_uv + vec2( 0.0,  texel.y)).rgb;
    vec3 d = texture(tex, f_uv + vec2(-texel.x,  0.0)).rgb;
    vec3 e = centerSample.rgb;
    vec3 f = texture(tex, f_uv + vec2( texel.x,  0.0)).rgb;
    vec3 h = texture(tex, f_uv + vec2( 0.0, -texel.y)).rgb;

    // Soft min and max across the cross neighborhood (in perceptual/sRGB space).
    vec3 mnRGB = min(min(min(d, e), min(f, b)), h);
    vec3 mxRGB = max(max(max(d, e), max(f, b)), h);

    // Also include diagonal corners for smoother anti-ringing envelope.
    vec3 a = texture(tex, f_uv + vec2(-texel.x,  texel.y)).rgb;
    vec3 c = texture(tex, f_uv + vec2( texel.x,  texel.y)).rgb;
    vec3 g = texture(tex, f_uv + vec2(-texel.x, -texel.y)).rgb;
    vec3 i = texture(tex, f_uv + vec2( texel.x, -texel.y)).rgb;

    vec3 mnRGB2 = min(mnRGB, min(min(a, c), min(g, i)));
    vec3 mxRGB2 = max(mxRGB, max(max(a, c), max(g, i)));
    mnRGB += mnRGB2;
    mxRGB += mxRGB2;

    // CAS local contrast amplification factor (prevents ringing on already sharp edges).
    vec3 rcpMRGB = 1.0 / max(mxRGB, vec3(1e-5));
    vec3 ampRGB = clamp(min(mnRGB, 2.0 - mxRGB) * rcpMRGB, vec3(0.0), vec3(1.0));
    ampRGB = sqrt(ampRGB);

    // Filter peak weight from -1/8 (soft) to -1/5 (crisp).
    float peak = -1.0 / mix(8.0, 5.0, sharpness);
    vec3 wRGB = ampRGB * peak;

    // Apply normalized 5-tap sharpening kernel.
    vec3 rcpWeight = 1.0 / (1.0 + 4.0 * wRGB);
    vec3 outRGB = clamp(((b + d + f + h) * wRGB + e) * rcpWeight, vec3(0.0), vec3(1.0));

    fragColor = vec4(outRGB, centerSample.a);
}
