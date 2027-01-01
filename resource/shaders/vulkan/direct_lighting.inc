/* SPDX-License-Identifier: 0BSD
 * Shared by raster, hybrid and path tracing so changing visibility cannot
 * change a light's falloff, BRDF or the level's authored lighting. */
// vk_rt.c packs an optional emission tile plus one above the material flags.
uint emissionTile(uint flags)
{
    return (flags >> 16u) - 1u;
}

// Added: JKGM uses the emissive factor as a multiplier, with unit strength
// when omitted. Match modern_world_f.glsl, including black or missing maps.
vec3 materialEmission(uint flags, vec3 factor, vec3 color)
{
    if ((flags & (1u << 12u)) != 0u) { // STD3D_MAT_FLAG_JKGM_ATLAS
        vec3 scale = dot(factor, factor) > 1e-6 ? factor : vec3(1.0);
        return pow(max(color, vec3(0.0)), vec3(2.2)) * scale;
    }
    return (flags >> 16u) == 0u ? factor : factor + srgbToLinear(color) * 0.85;
}

// A sky's picture hangs on the view and not on the face. Its coordinates have
// their divisor in the vertex color's red, see std3D_scene.h. As in Classic a
// ceiling sky goes on for 1000 units.
vec2 skyPictureUv(vec2 uv, float divisor, vec3 worldPos)
{
    return uv / max(divisor, max(0.001 * distance(worldPos, ubo.camPos.xyz), 1e-6));
}

// Classic applies the light to the palette color before gamma decoding.
// Sector and 3DO vertex RGB already include the appropriate ambient floor.
vec3 authoredBase(vec3 albedo, vec3 vertexRGB, vec3 emission)
{
    return albedo * srgbToLinear(vertexRGB) + emission;
}

// Surface bits 11 and 12 describe point diffuse already present at corners.
// Keep specular, models and saber capsules at full strength.
float pointShare(uint flags)
{
    return (flags & (1u << 12)) != 0u ? 0.0 :
           (flags & (1u << 11)) != 0u ? 0.30 : 1.0;
}

float sceneSkyGate(vec3 vertexRGB)
{
    return smoothstep(0.25, 0.80, max(vertexRGB.r, max(vertexRGB.g, vertexRGB.b)));
}

// rdCamera sets radius = intensity / attenuationMax. Accumulate point
// lights in the same display space as rdCache, then clamp diffuse once.
// Keep existing emission and HDR highlights above diffuse white intact.
vec3 addPointDiffuse(vec3 base, vec3 albedo, vec3 points)
{
    if (!any(greaterThan(points, vec3(0.0)))) return base;
    vec3 displayBase = pow(max(base, vec3(0.0)), vec3(1.0 / 2.2));
    vec3 displayAlbedo = pow(max(albedo, vec3(0.0)), vec3(1.0 / 2.2));
    return max(base, min(albedo, srgbToLinear(displayBase + displayAlbedo * points)));
}

// A ray through a gap in the visible sector set is not a light source.
// Actual sky polygons are shaded independently, including through portals.
vec3 raySky(vec3 dir, bool secondary)
{
    uint lc = min(ubo.counts.z, 64u);
    for (uint i = 0u; i < lc; ++i) {
        GpuLight l = lights[i];
        if (int(l.posAType.w + 0.5) != 2) continue;
        vec3 sky = srgbToLinear(ubo.skyFog1.rgb);
        if (secondary) return sky;
        float sun = pow(max(dot(dir, normalize(l.posAType.xyz)), 0.0), 64.0);
        return sky + l.colorIntensity.rgb * l.colorIntensity.w * sun * 0.25;
    }
    return vec3(0.0);
}

float distributionGGX(vec3 N, vec3 H, float roughness)
{
    float a  = roughness * roughness;
    float a2 = a * a;
    float NdotH  = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;
    float denom  = NdotH2 * (a2 - 1.0) + 1.0;
    return a2 / max(PI * denom * denom, 1e-5);
}

float geometrySchlickGGX(float NdotV, float roughness)
{
    float r = roughness + 1.0;
    float k = (r * r) * 0.125;
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-5);
}

float geometrySmith(vec3 N, vec3 V, vec3 L, float roughness)
{
    return geometrySchlickGGX(max(dot(N, V), 0.0), roughness) *
           geometrySchlickGGX(max(dot(N, L), 0.0), roughness);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0)
{
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 evalPbrBrdf(vec3 N, vec3 V, vec3 L, vec3 albedo, float roughness, float metallic, bool specularOnly)
{
    float NdotL = max(dot(N, L), 0.0);
    float NdotV = max(dot(N, V), 0.001);
    if (NdotL <= 0.0) return vec3(0.0);

    vec3 H = normalize(V + L);
    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    float D = distributionGGX(N, H, roughness);
    float G = geometrySmith(N, V, L, roughness);
    vec3  F = fresnelSchlick(max(dot(H, V), 0.0), F0);

    vec3 spec = (D * G * F) / max(4.0 * NdotV * NdotL, 1e-4);
    if (specularOnly) return spec * NdotL;
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    vec3 diff = kD * albedo / PI;
    return (diff + spec) * NdotL;
}

vec3 closestPointOnSegment(vec3 P, vec3 A, vec3 B)
{
    vec3 AB = B - A;
    float denom = dot(AB, AB);
    if (denom < 1e-6) return A;
    float t = clamp(dot(P - A, AB) / denom, 0.0, 1.0);
    return A + AB * t;
}

vec3 evalSceneLight(GpuLight l, vec3 P, vec3 N, vec3 V, vec3 albedo,
                    float roughness, float metallic, bool hasTex, float skyGate, out vec3 pointDiffuse)
{
    pointDiffuse = vec3(0.0);
    int ltype = int(l.posAType.w + 0.5);
    vec3 lCol = l.colorIntensity.rgb * l.colorIntensity.w * (hasTex ? 0.55 : 1.0);
    float lRad = max(l.posBRadius.w, 0.1);

    if (ltype == 2) {
        vec3 L = normalize(l.posAType.xyz);
        return evalPbrBrdf(N, V, L, albedo, roughness, metallic, false) * lCol * skyGate * (hasTex ? 0.55 : 1.0);
    } else if (ltype == 1) {
        vec3 segP = closestPointOnSegment(P, l.posAType.xyz, l.posBRadius.xyz);
        vec3 toL = segP - P;
        float dist = length(toL);
        vec3 L = toL / max(dist, 1e-4);
        float atten = 1.0 / (1.0 + dist * dist);
        float win = clamp(1.0 - pow(dist / lRad, 4.0), 0.0, 1.0);
        atten *= win * win;
        float bladeLen = length(l.posBRadius.xyz - l.posAType.xyz);
        float effRough = clamp(roughness + bladeLen / max(2.0 * (dist + 0.25), 0.25) * 0.15, 0.04, 1.0);
        return evalPbrBrdf(N, V, L, albedo, effRough, metallic, false) * lCol * atten;
    } else {
        vec3 toL = l.posAType.xyz - P;
        float dist = length(toL);
        vec3 L = toL / max(dist, 1e-4);
        float atten = 1.0 / (1.0 + dist * dist);
        float win = clamp(1.0 - pow(dist / lRad, 4.0), 0.0, 1.0);
        atten *= win * win;
        pointDiffuse = l.colorIntensity.rgb * l.colorIntensity.w * max(1.0 - dist / lRad, 0.0);
        return evalPbrBrdf(N, V, L, albedo, roughness, metallic, true) * lCol * atten;
    }
}

// Level fog follows the GL scene profile. Fog-only sky materials keep
// ordinary geometry, texture coordinates, and lighting. Exclusion wins.
const uint FOG_POV = 1u << 7;
const uint FOG_SKY = 1u << 13;
const uint FOG_EXEMPT = 1u << 14;

float sceneFogAmount(vec3 worldPos, uint flags)
{
    if (ubo.ambientFog0.w < 0.5 || (flags & (FOG_POV | FOG_EXEMPT)) != 0u)
        return 0.0;
    if ((flags & (SURF_SKY | FOG_SKY)) != 0u)
        return ubo.fogProfile.y;

    vec3 eye = (ubo.view * vec4(worldPos, 1.0)).xyz;
    float dist = ubo.fogProfile.w > 0.5 ? length(eye) : abs(eye.z);
    float travel = max(dist - ubo.fogColorStart.w, 0.0);
    float amount;
    if (ubo.skyFog1.w < 1.5) {
        amount = travel / max(ubo.fogEndDensity.x - ubo.fogColorStart.w, 0.0001);
    } else {
        float d = travel * ubo.fogEndDensity.y;
        amount = 1.0 - exp(-d * d);
    }
    return min(amount, ubo.fogProfile.x);
}

// Radiance already includes emission. Restore the fraction of the latter
// that should pass through the fog. Composite once in linear HDR space.
vec4 sceneFogLayer(vec3 worldPos, uint flags, vec3 emission)
{
    float f = sceneFogAmount(worldPos, flags);
    vec3 color = srgbToLinear(ubo.fogColorStart.rgb);
    return vec4(f * (color + (1.0 - ubo.fogProfile.z) * emission), f);
}

// Additive glow has zero coverage and cannot contribute a veil of fog.
float glowTransmission(vec3 worldPos, uint flags)
{
    return 1.0 - ubo.fogProfile.z * sceneFogAmount(worldPos, flags);
}
