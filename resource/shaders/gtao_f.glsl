// Screen-Space Horizon-Based Ground-Truth Ambient Occlusion (GTAO)
// Clean implementation from the public GTAO horizon-integral formulation
// (Jimenez et al., SIGGRAPH 2016). Works with both GL_R16F compact Z
// (jkCompactPositionZ=true) and full RGBA16F view-pos buffers.
uniform bool jkCompactPositionZ;
uniform sampler2D tex;   // Scene depth/position attachment (tex2)
uniform sampler2D tex2;  // Scene normal attachment (tex3)
uniform sampler2D tex3;  // Optional noise texture
uniform vec2 iResolution;
uniform float param1;    // Temporal/frame phase
uniform float param2;    // World/view-space AO radius (in linear Z units)
uniform float param3;    // AO intensity / contrast power
uniform vec4 gtaoProjParams; // (tanHalfFovX, tanHalfFovY, useNormalTex, qualityScale)

in vec4 f_color;
in vec2 f_uv;
in vec3 f_coord;

// Output name matches OpenJKDF2's scalar AO R8 FBO contract.
out vec4 jkOpaqueGrayscale;

const float GTAO_PI = 3.14159265359;
const float GTAO_HALF_PI = 1.57079632679;

float gtao_ign(vec2 p)
{
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

float gtao_readDepth(vec2 uv)
{
    vec4 s = texture(tex, clamp(uv, vec2(0.0), vec2(1.0)));
    return jkCompactPositionZ ? s.r : s.z;
}

vec3 gtao_reconstructViewPos(vec2 uv, float z, vec2 tanHalfFov)
{
    vec2 ndc = uv * 2.0 - 1.0;
    return vec3(ndc.x * tanHalfFov.x * z, ndc.y * tanHalfFov.y * z, z);
}

vec3 gtao_reconstructNormal(vec2 uv, vec3 P, vec2 texel, vec2 tanHalfFov)
{
    float zL = gtao_readDepth(uv - vec2(texel.x, 0.0));
    float zR = gtao_readDepth(uv + vec2(texel.x, 0.0));
    float zD = gtao_readDepth(uv - vec2(0.0, texel.y));
    float zU = gtao_readDepth(uv + vec2(0.0, texel.y));

    vec3 pL = gtao_reconstructViewPos(uv - vec2(texel.x, 0.0), zL, tanHalfFov);
    vec3 pR = gtao_reconstructViewPos(uv + vec2(texel.x, 0.0), zR, tanHalfFov);
    vec3 pD = gtao_reconstructViewPos(uv - vec2(0.0, texel.y), zD, tanHalfFov);
    vec3 pU = gtao_reconstructViewPos(uv + vec2(0.0, texel.y), zU, tanHalfFov);

    vec3 dPdx = (abs(zR - P.z) < abs(P.z - zL)) ? (pR - P) : (P - pL);
    vec3 dPdy = (abs(zU - P.z) < abs(P.z - zD)) ? (pU - P) : (P - pD);

    // +X right, +Y up, +Z into screen -> cross(dPdy, dPdx) faces camera (-Z).
    vec3 n = cross(dPdy, dPdx);
    float len2 = dot(n, n);
    if (len2 < 1e-12)
        return normalize(-P);
    return n * inversesqrt(len2);
}

float gtao_fastAcos(float x)
{
    return acos(clamp(x, -1.0, 1.0));
}

void main(void)
{
    vec2 res = max(iResolution, vec2(1.0));
    vec2 texel = 1.0 / res;

    float centerZ = gtao_readDepth(f_uv);
    if (centerZ <= 1e-4 || centerZ > 2.5e4)
    {
        jkOpaqueGrayscale = vec4(1.0, 1.0, 1.0, 1.0);
        return;
    }

    float aspect = res.x / res.y;
    float tanY = (gtaoProjParams.y > 1e-4) ? gtaoProjParams.y : 0.7002075; // ~70 deg VFOV
    float tanX = (gtaoProjParams.x > 1e-4) ? gtaoProjParams.x : (tanY * aspect);
    vec2 tanHalfFov = vec2(tanX, tanY);

    vec3 P = gtao_reconstructViewPos(f_uv, centerZ, tanHalfFov);
    vec3 V = normalize(-P);

    vec3 N;
    if (gtaoProjParams.z > 0.5)
    {
        vec3 nSample = texture(tex2, f_uv).rgb;
        float nLen2 = dot(nSample, nSample);
        N = (nLen2 > 1e-5) ? (nSample * inversesqrt(nLen2)) : gtao_reconstructNormal(f_uv, P, texel, tanHalfFov);
        if (dot(N, V) < 0.0)
            N = -N;
    }
    else
    {
        N = gtao_reconstructNormal(f_uv, P, texel, tanHalfFov);
    }

    // View-space radius in JK originalZ units (scales cleanly with scene Z).
    float worldRadius = (param2 > 1e-4) ? param2 : 1.25;
    float intensity = (param3 > 1e-4) ? param3 : 1.15;

    // Project view-space radius into screen pixels and clamp to avoid cache thrashing.
    float screenRadiusPx = (worldRadius / max(centerZ * tanY, 1e-4)) * (0.5 * res.y);
    screenRadiusPx = clamp(screenRadiusPx, 3.0, min(res.y * 0.12, 64.0));

    vec2 fragCoord = f_uv * res;
    float temporalOffset = fract(param1 * 0.61803398875);
    float noiseAngle = gtao_ign(fragCoord + vec2(temporalOffset * 17.0, temporalOffset * 31.0));
    float noiseStep  = gtao_ign(fragCoord.yx + vec2(3.7, 11.3) + vec2(temporalOffset * 23.0));

    const int NUM_SLICES = 3;
    const int STEPS_PER_DIR = 4;

    float visibilitySum = 0.0;
    float invFalloffRange = 1.0 / max(worldRadius * 0.85, 1e-4);
    float falloffStart = worldRadius * 0.15;

    for (int s = 0; s < NUM_SLICES; s++)
    {
        float phi = (GTAO_PI / float(NUM_SLICES)) * (float(s) + noiseAngle);
        vec2 omega = vec2(cos(phi), sin(phi));

        vec3 dirV = vec3(omega.x, omega.y, 0.0);
        vec3 orthoDir = dirV - dot(dirV, V) * V;
        float orthoLen2 = dot(orthoDir, orthoDir);
        orthoDir = (orthoLen2 > 1e-8) ? (orthoDir * inversesqrt(orthoLen2)) : vec3(1.0, 0.0, 0.0);

        vec3 axis = normalize(cross(orthoDir, V));
        vec3 projN = N - axis * dot(N, axis);
        float projNLen = length(projN);
        float cosN = clamp(dot(projN, V) / max(projNLen, 1e-5), -1.0, 1.0);
        float signN = (dot(projN, orthoDir) >= 0.0) ? 1.0 : -1.0;
        float nAngle = signN * gtao_fastAcos(cosN);
        float sinN = sin(nAngle);

        float maxCosPos = -1.0;
        float maxCosNeg = -1.0;

        for (int j = 0; j < STEPS_PER_DIR; j++)
        {
            float frac = (float(j) + 0.35 + 0.65 * noiseStep) / float(STEPS_PER_DIR);
            // Quadratic distribution concentrates taps near contact creases.
            float stepPx = max(1.0, frac * frac * screenRadiusPx);
            vec2 uvOffset = omega * (stepPx * texel);

            // Positive slice direction (+omega)
            vec2 uvPos = f_uv + uvOffset;
            if (uvPos.x >= 0.0 && uvPos.x <= 1.0 && uvPos.y >= 0.0 && uvPos.y <= 1.0)
            {
                float zPos = gtao_readDepth(uvPos);
                if (zPos > 1e-4 && zPos < 2.5e4)
                {
                    vec3 pPos = gtao_reconstructViewPos(uvPos, zPos, tanHalfFov);
                    vec3 diff = pPos - P;
                    float dist = length(diff);
                    if (dist > 1e-4)
                    {
                        float cosH = dot(diff, V) / dist;
                        float falloff = clamp((dist - falloffStart) * invFalloffRange, 0.0, 1.0);
                        cosH = mix(cosH, -1.0, falloff * falloff);
                        maxCosPos = max(maxCosPos, cosH);
                    }
                }
            }

            // Negative slice direction (-omega)
            vec2 uvNeg = f_uv - uvOffset;
            if (uvNeg.x >= 0.0 && uvNeg.x <= 1.0 && uvNeg.y >= 0.0 && uvNeg.y <= 1.0)
            {
                float zNeg = gtao_readDepth(uvNeg);
                if (zNeg > 1e-4 && zNeg < 2.5e4)
                {
                    vec3 pNeg = gtao_reconstructViewPos(uvNeg, zNeg, tanHalfFov);
                    vec3 diff = pNeg - P;
                    float dist = length(diff);
                    if (dist > 1e-4)
                    {
                        float cosH = dot(diff, V) / dist;
                        float falloff = clamp((dist - falloffStart) * invFalloffRange, 0.0, 1.0);
                        cosH = mix(cosH, -1.0, falloff * falloff);
                        maxCosNeg = max(maxCosNeg, cosH);
                    }
                }
            }
        }

        float hPos = gtao_fastAcos(maxCosPos);
        float hNeg = -gtao_fastAcos(maxCosNeg);

        float h1 = nAngle + max(hNeg - nAngle, -GTAO_HALF_PI);
        float h2 = nAngle + min(hPos - nAngle,  GTAO_HALF_PI);

        float arc1 = 0.25 * (-cos(2.0 * h1 - nAngle) + cosN + 2.0 * h1 * sinN);
        float arc2 = 0.25 * (-cos(2.0 * h2 - nAngle) + cosN + 2.0 * h2 * sinN);

        visibilitySum += projNLen * max(arc1 + arc2, 0.0);
    }

    float ao = clamp(visibilitySum / float(NUM_SLICES), 0.0, 1.0);
    // Distant sky / far-clip fade so far fog/sky never darkens.
    float farFade = smoothstep(4500.0, 12000.0, centerZ);
    ao = mix(ao, 1.0, farFade);
    ao = pow(clamp(ao, 0.0, 1.0), intensity);

    // Subtle multi-bounce approximation (keeps crevices rich without crushing to pure black).
    float aoMulti = ao / (ao + (1.0 - ao) * 0.65);
    ao = mix(ao, aoMulti, 0.35);

    jkOpaqueGrayscale = vec4(ao, ao, ao, 1.0);
}
