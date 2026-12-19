/* SPDX-License-Identifier: 0BSD
 * Shared by Vulkan raster and hybrid so toggling shadow visibility cannot
 * change a light's falloff, BRDF or the level's authored lighting. */
bool deferShadow(uint index, GpuLight light)
{
    return index < 16u && light.extra.y > 0.5;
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

vec3 evalPbrBrdf(vec3 N, vec3 V, vec3 L, vec3 albedo, float roughness, float metallic)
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
                    float roughness, float metallic, bool hasTex, float skyGate)
{
    int ltype = int(l.posAType.w + 0.5);
    vec3 lCol = l.colorIntensity.rgb * l.colorIntensity.w * (hasTex ? 0.55 : 1.0);
    float lRad = max(l.posBRadius.w, 0.1);

    if (ltype == 2) {
        vec3 L = normalize(l.posAType.xyz);
        return evalPbrBrdf(N, V, L, albedo, roughness, metallic) * lCol * skyGate * (hasTex ? 0.55 : 1.0);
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
        return evalPbrBrdf(N, V, L, albedo, effRough, metallic) * lCol * atten;
    } else {
        vec3 toL = l.posAType.xyz - P;
        float dist = length(toL);
        vec3 L = toL / max(dist, 1e-4);
        float atten = 1.0 / (1.0 + dist * dist);
        float win = clamp(1.0 - pow(dist / lRad, 4.0), 0.0, 1.0);
        atten *= win * win;
        return evalPbrBrdf(N, V, L, albedo, roughness, metallic) * lCol * atten;
    }
}

vec3 applySceneFog(vec3 directHdr, float depth)
{
    if (ubo.ambientFog0.w > 0.5) {
        float fogFactor = 0.0;
        if (ubo.skyFog1.w < 1.5) {
            float denom = max(ubo.fogEndDensity.x - ubo.fogColorStart.w, 0.001);
            fogFactor = clamp((depth - ubo.fogColorStart.w) / denom, 0.0, 1.0);
        } else {
            float d = depth * ubo.fogEndDensity.y;
            fogFactor = 1.0 - exp(-d * d);
        }
        directHdr = mix(directHdr, srgbToLinear(ubo.fogColorStart.rgb), clamp(fogFactor, 0.0, 0.95));
    }
    return directHdr;
}
