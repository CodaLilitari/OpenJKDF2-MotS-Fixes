#version 460
/*
 * OpenJKDF2 Phase 3 — Vulkan 2D HUD / Menu / Console Overlay Vertex Shader
 * SPDX-License-Identifier: 0BSD
 */

layout(location = 0) in vec2 inPosNdc;
layout(location = 1) in vec2 inUv;
layout(location = 2) in vec4 inColor;

layout(location = 0) out vec2 outUv;
layout(location = 1) out vec4 outColor;

void main()
{
    gl_Position = vec4(inPosNdc.x, inPosNdc.y, 0.0, 1.0);
    outUv       = inUv;
    outColor    = inColor;
}
