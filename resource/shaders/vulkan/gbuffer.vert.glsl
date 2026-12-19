#version 460
/*
 * OpenJKDF2 Phase 3 — Vulkan Raster G-Buffer + PBR Vertex Shader
 * SPDX-License-Identifier: 0BSD
 */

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

layout(location = 0) in vec3  inPos;
layout(location = 1) in vec3  inPrevPos;
layout(location = 2) in vec3  inNormal;
layout(location = 3) in vec2  inUv;
layout(location = 4) in vec4  inColor;
layout(location = 5) in vec4  inEmissive;
layout(location = 6) in uvec2 inMatFlags;

layout(location = 0) out vec3 outWorldPos;
layout(location = 1) out vec3 outPrevWorldPos;
layout(location = 2) out vec3 outNormal;
layout(location = 3) out vec2 outUv;
layout(location = 4) out vec4 outColor;
layout(location = 5) out vec3 outEmissive;
layout(location = 6) flat out uvec2 outMatFlags;
layout(location = 7) out float outLinearDepth;

void main()
{
    vec4 clip = ubo.viewProj * vec4(inPos, 1.0);
    /* Convert OpenGL-style clip space (Y up, Z in [-w, w]) to Vulkan NDC (Y down, Z in [0, w]);
     * bias 1st-person POV weapon (bit 7) into near depth range so it never clips into nearby walls. */
    float vkZ = 0.5 * (clip.z + clip.w);
    if ((inMatFlags.y & (1u << 7)) != 0u) {
        vkZ *= 0.10;
    }
    gl_Position = vec4(clip.x, -clip.y, vkZ, clip.w);

    vec4 eyePos = ubo.view * vec4(inPos, 1.0);
    outLinearDepth = max(-eyePos.z, 0.001);

    outWorldPos     = inPos;
    outPrevWorldPos = inPrevPos;
    outNormal       = normalize(inNormal);
    outUv           = inUv;
    outColor        = inColor;
    outEmissive     = inEmissive.rgb;
    outMatFlags     = inMatFlags;
}
