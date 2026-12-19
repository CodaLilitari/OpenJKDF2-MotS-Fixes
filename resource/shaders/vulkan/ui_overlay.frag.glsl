#version 460
/*
 * OpenJKDF2 Phase 3 — Vulkan 2D HUD / Menu / Console Overlay Fragment Shader
 * Scales UI brightness to HDR paper-white nits when presenting on HDR10/scRGB.
 * SPDX-License-Identifier: 0BSD
 */

layout(push_constant) uniform UiPC {
    vec4 params; /* x = paperWhiteScale (1.0 in SDR), y = useTexture (0/1), z = pad, w = pad */
} pc;

layout(set = 0, binding = 0) uniform sampler2D uUiTex;

layout(location = 0) in vec2 inUv;
layout(location = 1) in vec4 inColor;

layout(location = 0) out vec4 outColor;

void main()
{
    vec4 tex = (pc.params.y > 0.5) ? texture(uUiTex, inUv) : vec4(1.0);
    vec4 col = tex * inColor;
    if (col.a <= 0.001) discard;
    outColor = vec4(col.rgb * pc.params.x, col.a);
}
