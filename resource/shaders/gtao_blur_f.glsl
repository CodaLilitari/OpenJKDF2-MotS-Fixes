// Separable Depth- and Normal-Aware Bilateral Blur for GTAO (0BSD)
// Works cleanly with both GL_R16F compact Z and RGBA16F position buffers.
uniform bool jkCompactPositionZ;
uniform sampler2D tex;   // Input AO texture
uniform sampler2D tex2;  // Scene depth/position texture (tex2)
uniform sampler2D tex3;  // Scene normal texture (tex3)
uniform vec2 iResolution;
uniform float param1;    // Direction X (1.0 for horizontal pass, 0.0 for vertical pass)
uniform float param2;    // Direction Y (0.0 for horizontal pass, 1.0 for vertical pass)
uniform float param3;    // Depth sharpness / sensitivity (default 1.0)

in vec4 f_color;
in vec2 f_uv;
in vec3 f_coord;

// Output name matches OpenJKDF2's scalar AO R8 FBO contract.
out vec4 jkChannelwiseBlur;

float bilateral_readDepth(vec2 uv)
{
    vec4 s = texture(tex2, clamp(uv, vec2(0.0), vec2(1.0)));
    return jkCompactPositionZ ? s.r : s.z;
}

void main(void)
{
    vec2 res = max(iResolution, vec2(1.0));
    vec2 texel = 1.0 / res;
    vec2 dir = vec2(param1, param2);
    if (dot(dir, dir) < 0.25)
        dir = vec2(1.0, 0.0);

    float centerAO = texture(tex, f_uv).r;
    float centerZ = bilateral_readDepth(f_uv);
    vec3 centerN = texture(tex3, f_uv).rgb;
    float centerNLen = length(centerN);
    bool hasNormals = (centerNLen > 1e-4);
    if (hasNormals)
        centerN /= centerNLen;

    if (centerZ <= 1e-4 || centerZ > 2.5e4)
    {
        jkChannelwiseBlur = vec4(centerAO, centerAO, centerAO, 1.0);
        return;
    }

    float sharpness = (param3 > 1e-4) ? param3 : 1.0;
    // Relative depth tolerance prevents blurring across silhouettes at any distance.
    float depthSigma = max(centerZ * 0.045 / sharpness, 0.015);
    float invDepthSigma2 = 1.0 / (2.0 * depthSigma * depthSigma);

    const int RADIUS = 4;
    float spatialWeights[5];
    spatialWeights[0] = 0.227027;
    spatialWeights[1] = 0.1945946;
    spatialWeights[2] = 0.1216216;
    spatialWeights[3] = 0.054054;
    spatialWeights[4] = 0.016216;

    float aoSum = centerAO * spatialWeights[0];
    float weightSum = spatialWeights[0];

    for (int i = 1; i <= RADIUS; i++)
    {
        float sw = spatialWeights[i];
        vec2 offset = dir * (float(i) * texel);

        for (int sgn = -1; sgn <= 1; sgn += 2)
        {
            vec2 sampleUv = clamp(f_uv + offset * float(sgn), vec2(0.0), vec2(1.0));
            float sampleAO = texture(tex, sampleUv).r;
            float sampleZ = bilateral_readDepth(sampleUv);
            float dz = sampleZ - centerZ;
            float depthW = exp(-(dz * dz) * invDepthSigma2);

            float normW = 1.0;
            if (hasNormals)
            {
                vec3 sampleN = texture(tex3, sampleUv).rgb;
                float sLen = length(sampleN);
                if (sLen > 1e-4)
                {
                    float ndot = max(dot(centerN, sampleN / sLen), 0.0);
                    normW = ndot * ndot * ndot * ndot;
                }
            }

            float w = sw * depthW * normW;
            aoSum += sampleAO * w;
            weightSum += w;
        }
    }

    float finalAO = aoSum / max(weightSum, 1e-5);
    jkChannelwiseBlur = vec4(finalAO, finalAO, finalAO, 1.0);
}
