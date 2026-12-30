// Phase 2 Screen-Space Reflections (SSR) with Adaptive Linear + Binary Search (0BSD)
// Compatible with OpenGL 3.3 Core (#version 330) and GLES 3.0 (#version 300 es).
uniform bool jkCompactPositionZ;
uniform sampler2D tex;   // Scene HDR color (tex0)
uniform sampler2D tex2;  // Scene depth/pos (tex2)
uniform sampler2D tex3;  // Scene view-space normal.rgb + roughness in .a (tex3)
uniform sampler2D tex4;  // Optional material/metallic buffer (.r = roughness, .g = metallic)
uniform vec2 iResolution;
uniform float param1;    // SSR strength (default 0.65)
uniform float param2;    // Max roughness cutoff (default 0.65)
uniform float param3;    // Frame temporal jitter phase
uniform vec4 ssrProjParams; // (tanHalfFovX, tanHalfFovY, thickness, hasMaterialTex)

in vec4 f_color;
in vec2 f_uv;
in vec3 f_coord;

out vec4 fragColor;

float ssr_ign(vec2 p)
{
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

float ssr_readDepth(vec2 uv)
{
    vec4 s = texture(tex2, clamp(uv, vec2(0.0), vec2(1.0)));
    return jkCompactPositionZ ? s.r : s.z;
}

vec3 ssr_reconstructViewPos(vec2 uv, float z, vec2 tanHalfFov)
{
    vec2 ndc = uv * 2.0 - 1.0;
    return vec3(ndc.x * tanHalfFov.x * z, ndc.y * tanHalfFov.y * z, z);
}

vec2 ssr_projectToUv(vec3 p, vec2 tanHalfFov)
{
    vec2 ndc = vec2(p.x / max(p.z * tanHalfFov.x, 1e-5), p.y / max(p.z * tanHalfFov.y, 1e-5));
    return ndc * 0.5 + 0.5;
}

void main(void)
{
    vec4 baseColor = texture(tex, f_uv);
    float strength = (param1 > 0.0) ? param1 : 0.40;
    float maxRoughness = (param2 > 0.0) ? param2 : 0.48;

    float centerZ = ssr_readDepth(f_uv);
    if (centerZ <= 1e-4 || centerZ > 2.0e4 || strength <= 1e-4)
    {
        fragColor = baseColor;
        return;
    }

    vec4 normSample = texture(tex3, f_uv);
    float nLen2 = dot(normSample.rgb, normSample.rgb);
    if (nLen2 < 1e-5)
    {
        fragColor = baseColor;
        return;
    }
    vec3 N = normSample.rgb * inversesqrt(nLen2);

    float roughness = clamp(normSample.a, 0.04, 1.0);
    float metallic = 0.0;
    if (ssrProjParams.w > 0.5)
    {
        vec4 matSample = texture(tex4, f_uv);
        roughness = clamp(matSample.r, 0.04, 1.0);
        metallic = clamp(matSample.g, 0.0, 1.0);
    }

    if (roughness >= maxRoughness)
    {
        fragColor = baseColor;
        return;
    }

    vec2 res = max(iResolution, vec2(1.0));
    float aspect = res.x / res.y;
    float tanY = (ssrProjParams.y > 1e-4) ? ssrProjParams.y : 0.7002075;
    float tanX = (ssrProjParams.x > 1e-4) ? ssrProjParams.x : (tanY * aspect);
    vec2 tanHalfFov = vec2(tanX, tanY);

    vec3 P = ssr_reconstructViewPos(f_uv, centerZ, tanHalfFov);
    vec3 V = normalize(-P);
    if (dot(N, V) < 0.0)
        N = -N;

    vec3 R = reflect(-V, N);
    // Reject rays pointing sharply back toward the camera (cannot intersect front depth).
    if (R.z < -0.15)
    {
        fragColor = baseColor;
        return;
    }

    float jitter = ssr_ign(f_uv * res + vec2(fract(param3 * 0.618034) * 37.0));
    float maxDist = min(centerZ * 3.5 + 8.0, 48.0);
    float thickness = max((ssrProjParams.z > 1e-4 ? ssrProjParams.z : 0.35), centerZ * 0.035);

    const int MAX_STEPS = 28;
    float stepSize = maxDist / float(MAX_STEPS);

    vec3 hitPos = P;
    vec2 hitUv = f_uv;
    bool hit = false;
    float prevT = 0.0;
    float curT = stepSize * (0.25 + 0.75 * jitter);

    for (int i = 0; i < MAX_STEPS; i++)
    {
        vec3 sampleP = P + R * curT;
        if (sampleP.z <= 0.05)
            break;

        vec2 sampleUv = ssr_projectToUv(sampleP, tanHalfFov);
        if (sampleUv.x < 0.0 || sampleUv.x > 1.0 || sampleUv.y < 0.0 || sampleUv.y > 1.0)
            break;

        float sceneZ = ssr_readDepth(sampleUv);
        if (sceneZ > 1e-4 && sceneZ < 2.0e4)
        {
            float depthDelta = sampleP.z - sceneZ;
            if (depthDelta > 0.0 && depthDelta < thickness * (1.0 + curT * 0.06))
            {
                // 4-step binary refinement for crisp contact reflections.
                float lo = prevT;
                float hi = curT;
                for (int b = 0; b < 4; b++)
                {
                    float mid = 0.5 * (lo + hi);
                    vec3 midP = P + R * mid;
                    vec2 midUv = ssr_projectToUv(midP, tanHalfFov);
                    float midZ = ssr_readDepth(midUv);
                    if (midP.z > midZ)
                        hi = mid;
                    else
                        lo = mid;
                }
                hitPos = P + R * hi;
                hitUv = ssr_projectToUv(hitPos, tanHalfFov);
                float finalZ = ssr_readDepth(hitUv);
                float finalDelta = abs(hitPos.z - finalZ);
                if (finalDelta < thickness * 1.5 && hitUv.x >= 0.0 && hitUv.x <= 1.0 && hitUv.y >= 0.0 && hitUv.y <= 1.0)
                {
                    hit = true;
                }
                break;
            }
        }

        prevT = curT;
        curT += stepSize * (1.0 + float(i) * 0.08);
    }

    // Past everything in its way a ray ends in the sky, which has no distance.
    if (!hit && R.z > 0.05)
    {
        vec2 skyUv = ssr_projectToUv(R, tanHalfFov);
        if (skyUv.x >= 0.0 && skyUv.x <= 1.0 && skyUv.y >= 0.0 && skyUv.y <= 1.0 && ssr_readDepth(skyUv) > 2.0e4)
        {
            hitUv = skyUv;
            hit = true;
        }
    }

    if (!hit)
    {
        fragColor = baseColor;
        return;
    }

    // Smooth edge fade, distance fade, quadratic roughness fade, and Schlick Fresnel weighting.
    vec2 edgeDist = min(hitUv, 1.0 - hitUv);
    float edgeFade = smoothstep(0.0, 0.08, min(edgeDist.x, edgeDist.y));
    float distFade = 1.0 - smoothstep(maxDist * 0.6, maxDist, length(hitPos - P));
    float roughRatio = clamp(roughness / max(maxRoughness, 1e-4), 0.0, 1.0);
    float roughFade = (1.0 - roughRatio) * (1.0 - roughRatio);

    float ndotv = clamp(dot(N, V), 0.0, 1.0);
    vec3 F0 = mix(vec3(0.04), max(baseColor.rgb, vec3(0.04)), metallic);
    vec3 fresnel = F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(1.0 - ndotv, 5.0);

    // Roughness-scaled glossy lobe filter: razor-sharp on water/chrome, soft sheen on brushed metal.
    vec2 texel = 1.0 / res;
    float blurPx = roughness * roughness * 8.0;
    vec3 reflColor = max(texture(tex, hitUv).rgb, vec3(0.0));
    if (blurPx > 0.25)
    {
        vec2 off = texel * blurPx;
        reflColor = (reflColor * 2.0
                   + max(texture(tex, clamp(hitUv + vec2( off.x,  0.0), vec2(0.0), vec2(1.0))).rgb, vec3(0.0))
                   + max(texture(tex, clamp(hitUv + vec2(-off.x,  0.0), vec2(0.0), vec2(1.0))).rgb, vec3(0.0))
                   + max(texture(tex, clamp(hitUv + vec2( 0.0,  off.y), vec2(0.0), vec2(1.0))).rgb, vec3(0.0))
                   + max(texture(tex, clamp(hitUv + vec2( 0.0, -off.y), vec2(0.0), vec2(1.0))).rgb, vec3(0.0))) * (1.0 / 6.0);
    }
    reflColor = min(reflColor, vec3(6.0));

    float weight = clamp(edgeFade * distFade * roughFade * strength, 0.0, 1.0);
    vec3 outRgb = mix(baseColor.rgb, reflColor, clamp(fresnel * weight, vec3(0.0), vec3(0.45)));

    fragColor = vec4(outRgb, baseColor.a);
}
