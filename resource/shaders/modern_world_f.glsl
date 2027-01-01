// Phase 2 GPU World-Space PBR, Dynamic RGB & Capsule Lightsaber Lighting,
// PCF/PCSS Real-Time Shadows, Normal Mapping + POM, and GL_RG16F Motion Vectors (0BSD)
// Compatible with OpenGL 3.3 Core (#version 330) and GLES 3.0 (#version 300 es).
uniform bool jkCompactPositionZ;

layout(std140) uniform ModernCameraUBO
{
    mat4 u_viewProj;
    mat4 u_prevViewProj;
    mat4 u_view;
    vec4 u_cameraPos;         // xyz = camera world pos, w = farPlane
    vec4 u_jitterResolution;  // xy = TAA jitter (NDC), zw = viewport resolution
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

#define MAX_POINT_LIGHTS   64
#define MAX_CAPSULE_LIGHTS 16

struct PointLight
{
    vec4 posRadius;     // xyz = world position, w = attenuation radius
    vec4 colorIntensity; // rgb = linear color, w = intensity
};

struct CapsuleLight
{
    vec4 p0Radius;      // xyz = hilt/start world pos, w = blade tube radius
    vec4 p1Range;       // xyz = tip/end world pos, w = attenuation range
    vec4 colorIntensity; // rgb = linear color, w = intensity
};

layout(std140) uniform ModernLightsUBO
{
    vec4 u_lightCounts; // xy = point/capsule counts, zw = one-based shadow caster indices (zero if none)
    PointLight u_pointLights[MAX_POINT_LIGHTS];
    CapsuleLight u_capsuleLights[MAX_CAPSULE_LIGHTS];
};

// Material samplers
uniform sampler2D u_albedoTex;
uniform sampler2D u_worldPalette;
uniform sampler2D u_worldPaletteLights;
uniform sampler2D u_emissiveTex;
uniform sampler2D u_displacementTex;
uniform sampler2D u_normalTex;
uniform sampler2D u_roughnessTex;
uniform sampler2D u_metallicTex;
uniform sampler2D u_shadowMap0;
uniform sampler2D u_shadowMap1;

// Per-material / per-batch parameters
uniform int u_texMode;        // 0 = untextured, 1 = paletted R8, 2 = 16bpp BGR, 3 = RGBA expanded/JKGM
uniform int u_blendMode;      // 2 = opaque, 5 = srcalpha cutout, 6 = translucent invsrcalpha
uniform float u_pointShare;
uniform int u_surfaceClass;   // 0 = normal, 1 = sky
uniform int u_fogClass;       // 0 = fogged by distance, 1 = sky (takes skyFogFactor), 2 = exempt
uniform int u_saberRgbEnabled;
uniform vec3 u_saberRgbColor;
uniform vec4 u_albedoFactor;
uniform vec3 u_emissiveFactor;
uniform float u_displacementFactor;
uniform vec4 u_pbrFactors;    // x = roughnessFactor, y = metallicFactor, z = normalScale, w = mapMask
                              // mapMask bits: 1 = normal, 2 = roughness, 4 = metallic, 8 = emissive, 16 = displacement

in vec3 v_worldPos;
in vec3 v_viewPos;
in vec3 v_worldNormal;
in vec3 v_viewNormal;
in vec2 v_uv;
in vec4 v_color;
in float v_light;
in vec3 v_emissive;
in vec4 v_curClipNoJitter;
in vec4 v_prevClipNoJitter;

layout(location = 0) out vec4 fragColor;
layout(location = 1) out vec4 fragColorEmiss;
layout(location = 2) out vec4 fragColorPos;
layout(location = 3) out vec4 fragColorNormal;
layout(location = 4) out vec4 fragColorVelocity;

const float PBR_PI = 3.14159265359;

float pbr_ign(vec2 p)
{
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

mat3 pbr_cotangentFrame(vec3 N, vec3 p, vec2 uv)
{
    vec3 dp1 = dFdx(p);
    vec3 dp2 = dFdy(p);
    vec2 duv1 = dFdx(uv);
    vec2 duv2 = dFdy(uv);

    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;

    float maxLen2 = max(dot(T, T), dot(B, B));
    if (maxLen2 < 1e-10)
    {
        vec3 up = (abs(N.z) < 0.99) ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
        vec3 fallbackT = normalize(cross(up, N));
        vec3 fallbackB = cross(N, fallbackT);
        return mat3(fallbackT, fallbackB, N);
    }
    float invMax = inversesqrt(maxLen2);
    return mat3(T * invMax, B * invMax, N);
}

vec2 pbr_parallaxOcclusion(vec2 uv, vec3 Vworld, mat3 TBN, float heightScale)
{
    vec3 viewTS = normalize(transpose(TBN) * Vworld);
    if (abs(viewTS.z) < 0.08)
        return uv;

    const float minLayers = 8.0;
    const float maxLayers = 24.0;
    float numLayers = mix(maxLayers, minLayers, abs(viewTS.z));
    float layerDepth = 1.0 / numLayers;
    float curLayerDepth = 0.0;
    vec2 P = (viewTS.xy / viewTS.z) * heightScale;
    vec2 deltaUv = P / numLayers;

    vec2 curUv = uv;
    float curDepthMap = 1.0 - texture(u_displacementTex, curUv).r;
    for (int i = 0; i < 24; i++)
    {
        if (curLayerDepth >= curDepthMap)
            break;
        curUv -= deltaUv;
        curDepthMap = 1.0 - texture(u_displacementTex, curUv).r;
        curLayerDepth += layerDepth;
    }

    vec2 prevUv = curUv + deltaUv;
    float afterDepth = curDepthMap - curLayerDepth;
    float beforeDepth = (1.0 - texture(u_displacementTex, prevUv).r) - curLayerDepth + layerDepth;
    float weight = clamp(afterDepth / (afterDepth - beforeDepth + 1e-5), 0.0, 1.0);
    return mix(curUv, prevUv, weight);
}

// Cook-Torrance GGX Microfacet BRDF
float pbr_D_GGX(float NdotH, float alpha)
{
    float a2 = alpha * alpha;
    float denom = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
    return a2 / max(PBR_PI * denom * denom, 1e-6);
}

float pbr_G_SchlickGGX(float NdotX, float k)
{
    return NdotX / max(NdotX * (1.0 - k) + k, 1e-5);
}

float pbr_G_Smith(float NdotV, float NdotL, float roughness)
{
    float r = roughness + 1.0;
    float k = (r * r) * 0.125;
    return pbr_G_SchlickGGX(NdotV, k) * pbr_G_SchlickGGX(NdotL, k);
}

vec3 pbr_F_Schlick(float cosTheta, vec3 F0)
{
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 pbr_evalDirectBRDF(vec3 N, vec3 V, vec3 L, vec3 albedoLin, float roughness, float metallic, vec3 F0, bool includeDiffuse)
{
    float NdotL = max(dot(N, L), 0.0);
    float NdotV = max(dot(N, V), 1e-4);
    if (NdotL <= 0.0)
        return vec3(0.0);

    vec3 H = normalize(V + L);
    float NdotH = max(dot(N, H), 0.0);
    float HdotV = max(dot(H, V), 0.0);

    float alpha = max(roughness * roughness, 0.002);
    float D = pbr_D_GGX(NdotH, alpha);
    float G = pbr_G_Smith(NdotV, NdotL, roughness);
    vec3 F = pbr_F_Schlick(HdotV, F0);

    vec3 specular = (D * G * F) / max(4.0 * NdotV * NdotL, 1e-4);
    if (!includeDiffuse)
        return specular * NdotL;
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    vec3 diffuse = kD * albedoLin * (1.0 / PBR_PI);

    return (diffuse + specular) * NdotL;
}

// Smooth windowed inverse-square attenuation without near-field d->0 blowup
float pbr_attenuate(float dist, float radius)
{
    float r = max(radius, 0.01);
    float ratio = dist / r;
    float ratio2 = ratio * ratio;
    float window = clamp(1.0 - ratio2 * ratio2, 0.0, 1.0);
    return (window * window) / (1.0 + dist * dist);
}

// Analytical Capsule / Line-Segment Area Light (Single & Dual Lightsabers)
vec3 pbr_evalCapsuleLight(CapsuleLight cl, vec3 P, vec3 N, vec3 V, vec3 albedoLin, float roughness, float metallic, vec3 F0)
{
    vec3 A = cl.p0Radius.xyz;
    vec3 B = cl.p1Range.xyz;
    float bladeRadius = max(cl.p0Radius.w, 0.015);
    float range = max(cl.p1Range.w, 0.5);
    vec3 radiance = cl.colorIntensity.rgb * cl.colorIntensity.w;

    vec3 ab = B - A;
    float abLen2 = dot(ab, ab);

    // Closest point on segment AB for diffuse falloff & shading
    float tDiff = (abLen2 > 1e-6) ? clamp(dot(P - A, ab) / abLen2, 0.0, 1.0) : 0.0;
    vec3 closestDiff = A + ab * tDiff;
    vec3 LdiffVec = closestDiff - P;
    float distDiff = length(LdiffVec);
    if (distDiff > range)
        return vec3(0.0);

    // Three-point segment average for smooth diffuse along long lightsaber blades
    vec3 midPt = 0.5 * (A + B);
    vec3 dA = A - P;
    vec3 dM = midPt - P;
    vec3 dB = B - P;
    float ndlA = max(dot(N, normalize(dA)), 0.0) * pbr_attenuate(length(dA), range);
    float ndlM = max(dot(N, normalize(dM)), 0.0) * pbr_attenuate(length(dM), range);
    float ndlB = max(dot(N, normalize(dB)), 0.0) * pbr_attenuate(length(dB), range);
    float ndlClosest = max(dot(N, LdiffVec / max(distDiff, 1e-4)), 0.0) * pbr_attenuate(distDiff, range);
    float diffuseTerm = 0.5 * ndlClosest + (1.0 / 6.0) * (ndlA + ndlM + ndlB);

    // Karis 2013 representative-point closest point on segment to reflection ray R
    vec3 R = reflect(-V, N);
    vec3 L0 = A - P;
    vec3 Ld = B - A;
    float rDotLd = dot(R, Ld);
    float tSpec = (abLen2 > 1e-6)
        ? clamp((dot(R, L0) * rDotLd - dot(L0, Ld)) / max(dot(Ld, Ld) - rDotLd * rDotLd, 1e-5), 0.0, 1.0)
        : 0.0;
    vec3 segVec = L0 + Ld * tSpec;
    vec3 centerToRay = dot(segVec, R) * R - segVec;
    vec3 LspecVec = segVec + centerToRay * clamp(bladeRadius / max(length(centerToRay), 1e-5), 0.0, 1.0);
    float distSpec = max(length(LspecVec), 1e-4);
    vec3 Lspec = LspecVec / distSpec;

    float NdotLspec = max(dot(N, Lspec), 0.0);
    float NdotV = max(dot(N, V), 1e-4);
    vec3 H = normalize(V + Lspec);
    float NdotH = max(dot(N, H), 0.0);
    float HdotV = max(dot(H, V), 0.0);

    float alpha = max(roughness * roughness, 0.004);
    float alphaPrime = clamp(alpha + bladeRadius / (2.0 * distSpec), 0.0, 1.0);
    float specNorm = (alpha / alphaPrime) * (alpha / alphaPrime);

    float D = pbr_D_GGX(NdotH, alphaPrime) * specNorm;
    float G = pbr_G_Smith(NdotV, NdotLspec, roughness);
    vec3 F = pbr_F_Schlick(HdotV, F0);

    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    vec3 diffOut = kD * albedoLin * (1.0 / PBR_PI) * diffuseTerm;
    vec3 specOut = ((D * G * F) / max(4.0 * NdotV * NdotLspec, 1e-4)) * NdotLspec * pbr_attenuate(distSpec, range);

    return (diffOut + specOut) * radiance;
}

vec2 pbr_vogelDisk(int idx, int count, float phi)
{
    float r = sqrt((float(idx) + 0.5) / float(count));
    float theta = float(idx) * 2.3999632297 + phi;
    return vec2(cos(theta), sin(theta)) * r;
}

float pbr_sampleShadow(sampler2D shadowMap, mat4 lightVP, vec3 worldPos, vec3 N, vec3 L, int shadowMode)
{
    if (shadowMode == 0)
        return 1.0;

    vec4 sc = lightVP * vec4(worldPos, 1.0);
    if (sc.w <= 1e-5)
        return 1.0;

    vec3 proj = sc.xyz / sc.w;
    proj = proj * 0.5 + 0.5;
    if (proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0 || proj.z <= 0.0 || proj.z >= 1.0)
        return 1.0;

    float invSize = max(u_shadowParams.x, 1.0 / 4096.0);
    float baseBias = max(u_shadowParams.y, 0.0012);
    float ndotl = max(dot(N, L), 0.0);
    float bias = max(baseBias * (1.0 - ndotl), baseBias * 0.25);
    float receiverDepth = proj.z - bias;

    float phi = pbr_ign(gl_FragCoord.xy) * 6.28318530718;

    float filterRadius = 2.0 * invSize;
    if (shadowMode >= 2)
    {
        // PCSS: Blocker search -> adaptive penumbra filter radius
        float lightRadius = max(u_shadowParams.z, 0.015);
        float searchRadius = lightRadius * clamp(proj.z, 0.1, 1.0);
        float blockerSum = 0.0;
        int blockerCount = 0;

        for (int i = 0; i < 8; i++)
        {
            vec2 off = pbr_vogelDisk(i, 8, phi) * searchRadius;
            float d = texture(shadowMap, clamp(proj.xy + off, vec2(0.0), vec2(1.0))).r;
            if (d < receiverDepth)
            {
                blockerSum += d;
                blockerCount++;
            }
        }
        if (blockerCount == 0)
            return 1.0;

        float avgBlocker = blockerSum / float(blockerCount);
        float penumbra = ((receiverDepth - avgBlocker) / max(avgBlocker, 1e-4)) * lightRadius;
        filterRadius = clamp(penumbra, invSize, 12.0 * invSize);
    }

    float lit = 0.0;
    const int PCF_SAMPLES = 16;
    for (int i = 0; i < PCF_SAMPLES; i++)
    {
        vec2 off = pbr_vogelDisk(i, PCF_SAMPLES, phi) * filterRadius;
        float d = texture(shadowMap, clamp(proj.xy + off, vec2(0.0), vec2(1.0))).r;
        lit += (receiverDepth <= d) ? 1.0 : 0.0;
    }
    return lit * (1.0 / float(PCF_SAMPLES));
}

void main(void)
{
    vec3 geomN = normalize((dot(v_worldNormal, v_worldNormal) > 1e-8)
        ? v_worldNormal
        : cross(dFdx(v_worldPos), dFdy(v_worldPos)));
    vec3 V = normalize(u_cameraPos.xyz - v_worldPos);
    if (dot(geomN, V) < 0.0)
        geomN = -geomN;

    // A sky's picture hangs on the view and not on the face. Its coordinates have their divisor in red, see
    // std3D_scene.h. As in the classic renderer a ceiling sky goes on for 1000 units. It is neither lit nor bumpy.
    bool isSky = (u_surfaceClass == 1);
    vec2 uv = v_uv;
    vec3 vertexLight = v_color.rgb;
    float vertexLuma = v_light;
    if (isSky)
    {
        uv /= max(v_color.r, 0.001 * distance(v_worldPos, u_cameraPos.xyz));
        vertexLight = vec3(1.0);
        vertexLuma = 1.0;
    }

    mat3 TBN = pbr_cotangentFrame(geomN, v_worldPos, uv);

    int mapMask = int(u_pbrFactors.w + 0.5);
    if ((mapMask & 16) != 0 && abs(u_displacementFactor) > 1e-5 && !isSky)
    {
        uv = pbr_parallaxOcclusion(uv, V, TBN, abs(u_displacementFactor) * 0.04);
    }

    // Sample albedo matching JK's texture encoding modes
    vec4 sampledAlbedo = vec4(1.0);
    vec3 paletteEmissive = vec3(0.0);
    if (u_texMode == 0)
    {
        sampledAlbedo = vec4(1.0);
    }
    else if (u_texMode == 1)
    {
        // Paletted 8-bit R8 texture
        float idx = texture(u_albedoTex, uv).r;
        if (idx == 0.0 && (u_blendMode == 5 || u_blendMode == 6))
            discard;
        sampledAlbedo = texture(u_worldPalette, vec2(idx, 0.5));
        float row0PalIdx = texture(u_worldPaletteLights, vec2(idx, 0.0)).r;
        vec3 row0Rgb = texture(u_worldPalette, vec2(row0PalIdx, 0.5)).rgb;
        float baseLuma = dot(sampledAlbedo.rgb, vec3(0.2126, 0.7152, 0.0722));
        float row0Luma = dot(row0Rgb, vec3(0.2126, 0.7152, 0.0722));
        if (row0Luma > 0.16 && row0Luma >= baseLuma * 0.75)
            paletteEmissive = row0Rgb;
    }
    else if (u_texMode == 2)
    {
        // 16-bit MAT / JKGM BGR upload order
        vec4 s = texture(u_albedoTex, uv);
        sampledAlbedo = vec4(s.b, s.g, s.r, s.a);
    }
    else
    {
        // RGBA expanded 8-bit MAT or standard RGBA texture
        sampledAlbedo = texture(u_albedoTex, uv);
        if (u_blendMode == 5 || u_blendMode == 6)
        {
            if (sampledAlbedo.a < 0.01)
                discard;
        }
        else
        {
            sampledAlbedo.a = 1.0;
        }
    }

    // A material pack can give a picture that only glows, such as a muzzle flash or a bolt: its
    // albedo factor has no alpha. It covers nothing, and its glow is added to what is behind it.
    bool glowOnly = (u_albedoFactor.a == 0.0);
    float glowAlpha = sampledAlbedo.a * ((u_blendMode == 6) ? v_color.a : 1.0);
    sampledAlbedo *= u_albedoFactor;
    float alpha = sampledAlbedo.a * ((u_blendMode == 6) ? v_color.a : 1.0);
    if (alpha < 0.01 && (mapMask & 8) == 0)
        discard;

    // Normal mapping
    vec3 N = geomN;
    if ((mapMask & 1) != 0)
    {
        vec3 tsN = texture(u_normalTex, uv).rgb * 2.0 - 1.0;
        float nScale = (u_pbrFactors.z > 0.0) ? u_pbrFactors.z : 1.0;
        tsN.xy *= nScale;
        N = normalize(TBN * normalize(tsN));
    }

    // Roughness & Metallic
    float roughness = clamp(u_pbrFactors.x, 0.04, 1.0);
    float metallic = clamp(u_pbrFactors.y, 0.0, 1.0);
    if ((mapMask & 2) != 0)
        roughness = clamp(texture(u_roughnessTex, uv).g * roughness, 0.04, 1.0);
    if ((mapMask & 4) != 0)
        metallic = clamp(texture(u_metallicTex, uv).b * metallic, 0.0, 1.0);

    // Linearize albedo & baked sector vertex lighting
    vec3 albedoLin = pow(max(sampledAlbedo.rgb, vec3(0.0)), vec3(2.2));
    vec3 baked = max(vertexLight, vec3(0.0));
    float overbright = 1.0 + clamp(vertexLuma - 1.0, 0.0, 1.5) * 0.75;
    vec3 bakedLightLin = pow(baked, vec3(2.2)) * overbright;

    vec3 F0 = mix(vec3(0.04), albedoLin, metallic);
    float pbrBlend = clamp(u_colorFilter.w, 0.0, 1.0);

    vec3 Lo = vec3(0.0);

    // Local-light-proportional specular IBL (zero hardcoded floor so dark rooms stay truly dark!)
    float maxVCol = max(vertexLight.r, max(vertexLight.g, vertexLight.b));
    float skyGate = smoothstep(0.25, 0.80, maxVCol);
    vec3 Rworld = reflect(-V, N);
    float hemi = clamp(Rworld.z * 0.5 + 0.5, 0.0, 1.0);
    vec3 localEnv = bakedLightLin * 0.35 + u_ambientSkyColor.rgb * skyGate * 0.35;
    vec3 iblSpec = mix(localEnv * 0.45, localEnv, hemi);
    float NdotV = max(dot(N, V), 1e-4);
    vec3 F_ibl = pbr_F_Schlick(NdotV, F0);
    if (!isSky)
        Lo += F_ibl * iblSpec * (1.0 - roughness) * (1.0 - roughness) * 0.35 * pbrBlend;

    int shadowMode = int(u_ambientSkyDir.w + 0.5);
    int numShadows = int(u_shadowParams.w + 0.5);

    // Directional sky / sun key light (only active when camera is in an outdoor sky sector, gated by skyGate)
    if (dot(u_ambientSkyColor.rgb, u_ambientSkyColor.rgb) > 1e-6 && !isSky)
    {
        vec3 sunDir = normalize(u_ambientSkyDir.xyz);
        float skyShadow = (numShadows >= 2)
            ? pbr_sampleShadow(u_shadowMap1, u_shadowViewProj[1], v_worldPos, N, sunDir, shadowMode)
            : 1.0;
        Lo += pbr_evalDirectBRDF(N, V, sunDir, albedoLin, roughness, metallic, F0, true)
            * u_ambientSkyColor.rgb * skyShadow * skyGate * pbrBlend;
    }

    // Sith adds point light to the authored RGB intensities before modulating
    // the texture. Keep the GGX highlight separate so diffuse is counted once.
    vec3 pointFill = vec3(0.0);
    int numPoints = isSky ? 0 : clamp(int(u_lightCounts.x + 0.5), 0, MAX_POINT_LIGHTS);
    for (int i = 0; i < MAX_POINT_LIGHTS; i++)
    {
        if (i >= numPoints)
            break;
        vec3 Lvec = u_pointLights[i].posRadius.xyz - v_worldPos;
        float dist = length(Lvec);
        float radius = u_pointLights[i].posRadius.w;
        if (dist >= radius)
            continue;
        vec3 L = Lvec / max(dist, 1e-4);
        float shadow = (numShadows >= 1 && i + 1 == int(u_lightCounts.z))
            ? pbr_sampleShadow(u_shadowMap0, u_shadowViewProj[0], v_worldPos, N, L, shadowMode)
            : 1.0;
        vec3 light = u_pointLights[i].colorIntensity.rgb * u_pointLights[i].colorIntensity.w * shadow * pbrBlend;
        // rdCamera_AddLight stores radius = intensity / attenuationMax.
        pointFill += light * (1.0 - dist / radius);
        Lo += pbr_evalDirectBRDF(N, V, L, albedoLin, roughness, metallic, F0, false)
            * light * pbr_attenuate(dist, radius);
    }

    // Match rdCache's channel limits without clipping existing HDR lighting.
    float ambientScale = (u_ambientSkyColor.w > 0.0) ? u_ambientSkyColor.w : 1.0;
    vec3 diffuseLin = bakedLightLin;
    if (any(greaterThan(pointFill, vec3(0.0))))
    {
        vec3 lit = max(baked, min(baked + pointFill * u_pointShare, vec3(1.0)));
        diffuseLin = pow(lit, vec3(2.2)) * overbright;
    }
    Lo += albedoLin * diffuseLin * ambientScale;

    // Analytical Capsule / Line-Segment Lightsabers (single & dual)
    int numCapsules = isSky ? 0 : clamp(int(u_lightCounts.y + 0.5), 0, MAX_CAPSULE_LIGHTS);
    for (int i = 0; i < MAX_CAPSULE_LIGHTS; i++)
    {
        if (i >= numCapsules)
            break;
        float shadow = (numShadows >= 1 && i + 1 == int(u_lightCounts.w))
            ? pbr_sampleShadow(u_shadowMap0, u_shadowViewProj[0], v_worldPos, N,
                normalize(0.5 * (u_capsuleLights[i].p0Radius.xyz + u_capsuleLights[i].p1Range.xyz) - v_worldPos), shadowMode)
            : 1.0;
        Lo += pbr_evalCapsuleLight(u_capsuleLights[i], v_worldPos, N, V, albedoLin, roughness, metallic, F0) * shadow * pbrBlend;
    }

    // Emissive contribution
    vec3 emissiveLin = vec3(0.0);
    if ((mapMask & 8) != 0)
    {
        vec3 eTex = texture(u_emissiveTex, uv).rgb;
        vec3 eFac = (dot(u_emissiveFactor, u_emissiveFactor) > 1e-6) ? u_emissiveFactor : vec3(1.0);
        emissiveLin += pow(max(eTex, vec3(0.0)), vec3(2.2)) * eFac;
    }
    if (dot(paletteEmissive, paletteEmissive) > 1e-6)
    {
        emissiveLin += pow(paletteEmissive, vec3(2.2));
    }
    emissiveLin += max(v_emissive, vec3(0.0)) * albedoLin;

    // Analytic tapered white-hot plasma core + saturated colored corona for all lightsabers
    if (u_saberRgbEnabled != 0)
    {
        float taper = mix(1.0, 0.62, clamp(v_uv.y, 0.0, 1.0));
        float rx = abs(v_uv.x * 2.0 - 1.0) / taper;
        float ry = 0.0;
        if (v_uv.y > 0.94)
            ry = (v_uv.y - 0.94) / 0.06;
        else if (v_uv.y < 0.02)
            ry = (0.02 - v_uv.y) / 0.02;
        float d = sqrt(rx * rx + ry * ry);
        if (d >= 1.0)
            discard;

        float core = 1.0 - smoothstep(0.10, 0.42, d);
        float corona = pow(clamp(1.0 - d, 0.0, 1.0), 1.85);
        vec3 hueSrgb = u_saberRgbColor;
        if (max(hueSrgb.r, max(hueSrgb.g, hueSrgb.b)) < 0.05)
            hueSrgb = vec3(0.25, 0.95, 0.35);
        vec3 hueLin = pow(max(hueSrgb, vec3(0.0)), vec3(2.2));

        Lo = hueLin * (2.15 * corona) + (vec3(1.0, 0.99, 0.94) * 4.5 + hueLin * 1.6) * (core * core);
        alpha = clamp(core, 0.0, 1.0);
        emissiveLin = hueLin * (1.35 * corona);
    }
    else
    {
        // Self-illuminate genuine row-0 fullbright console/neon texels & JKGM emissives in direct color too
        if (glowOnly)
            Lo = vec3(0.0);
        Lo += emissiveLin * 0.85;
    }

    float eBoost = (u_colorAdd.w > 0.0) ? u_colorAdd.w : 1.15;
    emissiveLin *= eBoost;

    // Classic modulates the world and the glow pass separately.
    vec3 colorOut = Lo * u_colorTint.rgb;
    emissiveLin *= u_colorFilter.rgb;

    // Per-pixel depth fog (linear or exp2)
    int fogMode = int(u_fogColor.w + 0.5);
    if (fogMode != 0 && u_fogClass != 2)
    {
        float fogFactor = 0.0;
        if (u_fogClass == 1)
        {
            fogFactor = u_fogParams.w;
        }
        else
        {
            float dist = (u_fogParams2.x > 0.5) ? length(v_viewPos) : abs(v_viewPos.z);
            if (fogMode == 1)
                fogFactor = clamp((dist - u_fogParams.x) * u_fogParams.y, 0.0, 1.0);
            else
            {
                float d = max(dist - u_fogParams.x, 0.0) * u_fogParams.y;
                fogFactor = 1.0 - exp(-(d * d));
            }
            fogFactor = min(fogFactor, u_fogParams.z);
        }
        vec3 fogLin = glowOnly ? vec3(0.0) : pow(max(u_fogColor.rgb, vec3(0.0)), vec3(2.2));
        colorOut = mix(colorOut, fogLin * u_colorTint.rgb, fogFactor);
        emissiveLin *= (1.0 - fogFactor * u_fogParams2.y);
    }

    // Classic adds flashes to display RGB after fog, including signed offsets.
    if (!glowOnly && any(notEqual(u_colorAdd.rgb, vec3(0.0))))
    {
        vec3 displayRgb = pow(max(colorOut, vec3(0.0)), vec3(1.0 / 2.2));
        colorOut = pow(max(displayRgb + u_colorAdd.rgb, vec3(0.0)), vec3(2.2));
    }

    // Premultiply translucent faces to match JK GL_ONE / GL_ONE_MINUS_SRC_ALPHA contract
    // (analytic saber output is already premultiplied: opaque white core + additive colored corona)
    if (u_blendMode == 6 && u_saberRgbEnabled == 0)
    {
        colorOut *= glowOnly ? glowAlpha : alpha;
        emissiveLin *= glowOnly ? glowAlpha : alpha;
    }

    fragColor = vec4(max(colorOut, vec3(0.0)), alpha);
    fragColorEmiss = vec4(max(emissiveLin, vec3(0.0)), alpha);

    // Linear positive view-space depth for GTAO/SSR/SSGI/TAA
    // Premultiply position/normal by alpha on GL_ONE/GL_ONE_MINUS_SRC_ALPHA translucent draws
    // so transparent coronas never additively corrupt background G-buffer depth.
    float gbufWeight = (u_blendMode == 6 || u_saberRgbEnabled != 0) ? alpha : 1.0;
    // A sky has no distance. GTAO, SSR and SSGI leave out what is further than 20000 units.
    float linearViewZ = isSky ? 30000.0 : max(abs(v_viewPos.z), 1e-4);
    float posX = jkCompactPositionZ ? linearViewZ : v_viewPos.x;
    fragColorPos = vec4(vec3(posX, v_viewPos.y, linearViewZ) * gbufWeight, alpha);

    // View-space unit normal in +Z-into-screen convention (.rgb), roughness in .a
    vec3 viewN = normalize(mat3(u_view) * N);
    fragColorNormal = vec4(vec3(viewN.x, viewN.y, -viewN.z) * gbufWeight, roughness * gbufWeight);

    // Per-pixel unjittered screen UV motion vector: curUv - prevUv
    vec2 curNdc = v_curClipNoJitter.xy / max(abs(v_curClipNoJitter.w), 1e-5);
    vec2 prevNdc = v_prevClipNoJitter.xy / max(abs(v_prevClipNoJitter.w), 1e-5);
    // RG16F stores only xy, but blending still needs source alpha. Transparent
    // glass and the additive corona must not erase the background motion.
    fragColorVelocity = vec4((curNdc - prevNdc) * (0.5 * gbufWeight), 0.0, alpha);
}
