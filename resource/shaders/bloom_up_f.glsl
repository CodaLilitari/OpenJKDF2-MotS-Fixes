// Dual-Kawase 9-tap 3x3 tent filter bloom upsample pass (0BSD)
// Compatible with OpenGL 3.3 Core (#version 330) and GLES 3.0 (#version 300 es).
uniform sampler2D tex;  // lower-resolution mip being upsampled
uniform sampler2D tex2; // higher-resolution mip to accumulate with
uniform vec2 iResolution;
uniform float param1;   // filterRadius in source texels (default 1.0)
uniform float param2;   // higher-res mix weight (1.0 when accumulating in-shader)
uniform float param3;   // upsample gain (default 1.0)

in vec4 f_color;
in vec2 f_uv;
in vec3 f_coord;

out vec4 fragColor;

void main(void)
{
    vec2 texel = 1.0 / max(vec2(textureSize(tex, 0)), vec2(1.0));
    float radius = (param1 > 0.0) ? param1 : 1.0;
    vec2 d = texel * radius;

    vec3 sum = vec3(0.0);
    sum += texture(tex, f_uv + vec2(-d.x,  d.y)).rgb * 1.0;
    sum += texture(tex, f_uv + vec2( 0.0,  d.y)).rgb * 2.0;
    sum += texture(tex, f_uv + vec2( d.x,  d.y)).rgb * 1.0;

    sum += texture(tex, f_uv + vec2(-d.x,  0.0)).rgb * 2.0;
    sum += texture(tex, f_uv).rgb                     * 4.0;
    sum += texture(tex, f_uv + vec2( d.x,  0.0)).rgb * 2.0;

    sum += texture(tex, f_uv + vec2(-d.x, -d.y)).rgb * 1.0;
    sum += texture(tex, f_uv + vec2( 0.0, -d.y)).rgb * 2.0;
    sum += texture(tex, f_uv + vec2( d.x, -d.y)).rgb * 1.0;

    vec3 upsampled = (sum * (1.0 / 16.0)) * ((param3 > 0.0) ? param3 : 1.0);
    vec3 base = (param2 > 0.0) ? max(texture(tex2, f_uv).rgb, vec3(0.0)) * param2 : vec3(0.0);
    vec3 outCol = min(max(upsampled + base, vec3(0.0)), vec3(64.0));

    fragColor = vec4(outCol, 1.0);
}
