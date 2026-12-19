// Phase 2 Screen-Space Global Illumination (SSGI) for Colored Saber & Emissive Bounce (0BSD)
// Gathers short-range indirect diffuse bounce from HDR scene + emissive buffers.
uniform bool jkCompactPositionZ;
uniform sampler2D tex;   // Scene HDR color (tex0)
uniform sampler2D tex2;  // Scene depth/pos (tex2)
uniform sampler2D tex3;  // Scene normal (tex3)
uniform sampler2D tex4;  // Scene emissive HDR buffer (tex1)
uniform vec2 iResolution;
uniform float param1;    // SSGI bounce intensity (default 0.65)
uniform float param2;    // World/view search radius (default 3.0)
uniform float param3;    // Frame temporal phase
uniform vec4 ssgiProjParams; // (tanHalfFovX, tanHalfFovY, hasEmissiveTex, unused)

in vec4 f_color;
in vec2 f_uv;
in vec3 f_coord;

out vec4 fragColor;

const float SSGI_PI = 3.14159265359;

float ssgi_ign(vec2 p)
{
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

float ssgi_readDepth(vec2 uv)
{
    vec4 s = texture(tex2, clamp(uv, vec2(0.0), vec2(1.0)));
    return jkCompactPositionZ ? s.r : s.z;
}

vec3 ssgi_reconstructViewPos(vec2 uv, float z, vec2 tanHalfFov)
{
    vec2 ndc = uv * 2.0 - 1.0;
    return vec3(ndc.x * tanHalfFov.x * z, ndc.y * tanHalfFov.y * z, z);
}

void main(void)
{
    vec4 baseColor = texture(tex, f_uv);
    float intensity = (param1 > 0.0) ? param1 : 0.45;
    float centerZ = ssgi_readDepth(f_uv);

    if (centerZ <= 1e-4 || centerZ > 2.0e4 || intensity <= 1e-4)
    {
        fragColor = baseColor;
        return;
    }

    vec2 res = max(iResolution, vec2(1.0));
    vec2 texel = 1.0 / res;
    float aspect = res.x / res.y;
    float tanY = (ssgiProjParams.y > 1e-4) ? ssgiProjParams.y : 0.7002075;
    float tanX = (ssgiProjParams.x > 1e-4) ? ssgiProjParams.x : (tanY * aspect);
    vec2 tanHalfFov = vec2(tanX, tanY);

    vec3 P = ssgi_reconstructViewPos(f_uv, centerZ, tanHalfFov);
    vec3 V = normalize(-P);

    vec3 N = texture(tex3, f_uv).rgb;
    float nLen2 = dot(N, N);
    if (nLen2 < 1e-5)
    {
        fragColor = baseColor;
        return;
    }
    N *= inversesqrt(nLen2);
    if (dot(N, V) < 0.0)
        N = -N;

    float radius = (param2 > 0.0) ? param2 : 3.0;
    float screenRadiusPx = clamp((radius / max(centerZ * tanY, 1e-4)) * (0.5 * res.y), 8.0, min(res.y * 0.22, 128.0));

    float temporal = fract(param3 * 0.61803398875);
    float baseAngle = ssgi_ign(f_uv * res + vec2(temporal * 29.0, temporal * 43.0)) * 2.0 * SSGI_PI;
    float stepJitter = ssgi_ign(f_uv.yx * res + vec2(11.0, 7.0) + vec2(temporal * 19.0));

    const int NUM_DIRS = 6;
    const int STEPS = 3;

    vec3 indirectSum = vec3(0.0);
    float weightSum = 0.0;

    for (int d = 0; d < NUM_DIRS; d++)
    {
        float ang = baseAngle + (float(d) * (2.0 * SSGI_PI / float(NUM_DIRS)));
        vec2 dir = vec2(cos(ang), sin(ang));

        for (int s = 0; s < STEPS; s++)
        {
            float t = (float(s) + 0.35 + 0.65 * stepJitter) / float(STEPS);
            float distPx = t * t * screenRadiusPx;
            vec2 sampleUv = f_uv + dir * (distPx * texel);
            if (sampleUv.x < 0.0 || sampleUv.x > 1.0 || sampleUv.y < 0.0 || sampleUv.y > 1.0)
                continue;

            float sampleZ = ssgi_readDepth(sampleUv);
            if (sampleZ <= 1e-4 || sampleZ > 2.0e4)
                continue;

            vec3 Ps = ssgi_reconstructViewPos(sampleUv, sampleZ, tanHalfFov);
            vec3 diff = Ps - P;
            float dist2 = dot(diff, diff);
            if (dist2 < 1e-4 || dist2 > radius * radius * 2.25)
                continue;

            float dist = sqrt(dist2);
            vec3 L = diff / dist;
            float ndotl = max(dot(N, L), 0.0);
            if (ndotl <= 0.01)
                continue;

            // Backface check on emitter surface for realistic directional light bounce.
            vec3 Ns = texture(tex3, sampleUv).rgb;
            float nsLen2 = dot(Ns, Ns);
            float emitterFacing = 1.0;
            if (nsLen2 > 1e-5)
            {
                Ns *= inversesqrt(nsLen2);
                emitterFacing = max(dot(Ns, -L), 0.15);
            }

            // Bounce only dynamic HDR excess + genuine emissives (never re-bounce static baked ambient!).
            vec3 sampleRad = max(texture(tex, sampleUv).rgb - vec3(0.25), vec3(0.0)) * 0.45;
            if (ssgiProjParams.z > 0.5)
            {
                sampleRad += max(texture(tex4, sampleUv).rgb, vec3(0.0)) * 1.35;
            }
            // Clamp fireflies so single bright pixels do not cause blotches.
            sampleRad = min(sampleRad, vec3(4.0));

            float atten = 1.0 / (1.0 + dist2 * (2.0 / max(radius * radius, 0.25)));
            float w = ndotl * emitterFacing * atten;
            indirectSum += sampleRad * w;
            weightSum += 1.0;
        }
    }

    vec3 indirect = (weightSum > 0.0) ? (indirectSum / float(NUM_DIRS * STEPS)) : vec3(0.0);
    // Modulate bounce gently by receiving surface albedo proxy while avoiding self-glow blowup.
    vec3 albedoProxy = clamp(baseColor.rgb, vec3(0.08), vec3(1.0));
    vec3 outRgb = baseColor.rgb + indirect * albedoProxy * intensity;

    fragColor = vec4(outRgb, baseColor.a);
}
