// Phase 2 GPU World-Space PBR & Motion Vector Vertex Shader (0BSD)
// Compatible with OpenGL 3.3 Core (#version 330) and GLES 3.0 (#version 300 es).
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_prevPos;
layout(location = 2) in vec3 a_normal;
layout(location = 3) in vec2 a_uv;
layout(location = 4) in vec4 a_color;
layout(location = 5) in float a_light;
layout(location = 6) in vec3 a_emissive;

layout(std140) uniform ModernCameraUBO
{
    mat4 u_viewProj;
    mat4 u_prevViewProj;
    mat4 u_view;
    vec4 u_cameraPos;         // xyz = camera world pos, w = farPlane
    vec4 u_jitterResolution;  // xy = TAA subpixel jitter (NDC), zw = viewport resolution
    vec4 u_ambientSkyDir;     // xyz = directional sky light dir (towards light), w = shadowMode
    vec4 u_ambientSkyColor;   // xyz = directional sky light RGB, w = ambientScale
    vec4 u_colorTint;         // xyz = linear world and fog gain, w = colorEffects fade
    vec4 u_colorFilter;       // xyz = linear glow gain, w = pbrStrength
    vec4 u_colorAdd;          // xyz = colorEffects add, w = hdrEmissiveBoost
    vec4 u_fogColor;          // xyz = fog RGB, w = fogMode
    vec4 u_fogParams;         // (start, invRangeOrDensity, maxOpacity, skyFogFactor)
    vec4 u_fogParams2;        // x = radial (1 = distance from the eye, 0 = depth along the view), y = emissiveAttenuation
    mat4 u_shadowViewProj[2]; // [0] = primary dynamic light shadow, [1] = directional sky shadow
    vec4 u_shadowParams;      // (invShadowMapSize, bias, pcssLightRadius, numShadowMaps)
};

out vec3 v_worldPos;
out vec3 v_viewPos;
out vec3 v_worldNormal;
out vec3 v_viewNormal;
out vec2 v_uv;
out vec4 v_color;
out float v_light;
out vec3 v_emissive;
out vec4 v_curClipNoJitter;
out vec4 v_prevClipNoJitter;

void main(void)
{
    vec4 world4 = vec4(a_pos, 1.0);
    vec4 prevWorld4 = vec4(a_prevPos, 1.0);

    vec4 clipPos = u_viewProj * world4;
    v_curClipNoJitter = clipPos;
    v_prevClipNoJitter = u_prevViewProj * prevWorld4;

    // Apply TAA subpixel jitter in clip space (velocity stays unjittered).
    clipPos.xy += u_jitterResolution.xy * clipPos.w;
    gl_Position = clipPos;

    v_worldPos = a_pos;
    v_viewPos = (u_view * world4).xyz;
    v_worldNormal = a_normal;
    v_viewNormal = mat3(u_view) * a_normal;
    v_uv = a_uv;
    v_color = a_color;
    v_light = a_light;
    v_emissive = a_emissive;
}
