// Phase 2 Temporal Anti-Aliasing (TAA) driven by GL_RG16F Motion Vectors (0BSD)
// Uses 3x3 closest-depth velocity dilation, YCoCg variance-clipped history clamping,
// and responsive disocclusion rejection to prevent ghosting.
uniform bool jkCompactPositionZ;
uniform sampler2D tex;   // Current frame color
uniform sampler2D tex2;  // Previous frame TAA history
uniform sampler2D tex3;  // GL_RG16F per-pixel motion vectors (curUv - prevUv)
uniform sampler2D tex4;  // Current frame depth/pos (for closest-depth velocity dilation)
uniform vec2 iResolution;
uniform float param1;    // History blend factor (default 0.88; 0.0 resets history)
uniform float param2;    // Variance gamma clamp width (default 1.25)
uniform float param3;    // History valid flag (> 0.5 when history is valid)

in vec4 f_color;
in vec2 f_uv;
in vec3 f_coord;

out vec4 fragColor;

vec3 taa_rgbToYCoCg(vec3 c)
{
    return vec3(
         0.25 * c.r + 0.5 * c.g + 0.25 * c.b,
         0.5  * c.r             - 0.5  * c.b,
        -0.25 * c.r + 0.5 * c.g - 0.25 * c.b
    );
}

vec3 taa_yCoCgToRgb(vec3 ycc)
{
    float tmp = ycc.x - ycc.z;
    return max(vec3(tmp + ycc.y, ycc.x + ycc.z, tmp - ycc.y), vec3(0.0));
}

float taa_readDepth(vec2 uv)
{
    vec4 s = texture(tex4, clamp(uv, vec2(0.0), vec2(1.0)));
    return jkCompactPositionZ ? s.r : s.z;
}

vec3 taa_clipAABB(vec3 aabbMin, vec3 aabbMax, vec3 history)
{
    vec3 center = 0.5 * (aabbMax + aabbMin);
    vec3 extents = max(0.5 * (aabbMax - aabbMin), vec3(1e-5));
    vec3 offset = history - center;
    vec3 units = abs(offset / extents);
    float maxUnit = max(units.x, max(units.y, units.z));
    if (maxUnit > 1.0)
        return center + offset / maxUnit;
    return history;
}

void main(void)
{
    vec4 currentRGBA = texture(tex, f_uv);
    if (param3 < 0.5 || param1 <= 1e-4)
    {
        fragColor = currentRGBA;
        return;
    }

    vec2 res = max(iResolution, vec2(1.0));
    vec2 texel = 1.0 / res;

    // 3x3 neighborhood statistics in YCoCg + closest-depth velocity dilation for moving edges.
    vec3 m1 = vec3(0.0);
    vec3 m2 = vec3(0.0);
    vec3 minC = vec3(1e9);
    vec3 maxC = vec3(-1e9);

    float bestDepth = 1e20;
    vec2 bestUv = f_uv;

    for (int y = -1; y <= 1; y++)
    {
        for (int x = -1; x <= 1; x++)
        {
            vec2 sampleUv = clamp(f_uv + vec2(float(x), float(y)) * texel, vec2(0.0), vec2(1.0));
            vec3 c = max(texture(tex, sampleUv).rgb, vec3(0.0));
            vec3 ycc = taa_rgbToYCoCg(c);
            m1 += ycc;
            m2 += ycc * ycc;
            minC = min(minC, ycc);
            maxC = max(maxC, ycc);

            float d = taa_readDepth(sampleUv);
            if (d > 1e-4 && d < bestDepth)
            {
                bestDepth = d;
                bestUv = sampleUv;
            }
        }
    }

    vec2 velocity = texture(tex3, bestUv).rg;
    vec2 prevUv = f_uv - velocity;

    if (prevUv.x < 0.0 || prevUv.x > 1.0 || prevUv.y < 0.0 || prevUv.y > 1.0)
    {
        fragColor = currentRGBA;
        return;
    }

    vec3 mean = m1 * (1.0 / 9.0);
    vec3 variance = max(m2 * (1.0 / 9.0) - mean * mean, vec3(0.0));
    vec3 stdDev = sqrt(variance);
    float gamma = (param2 > 0.0) ? param2 : 1.25;
    vec3 clipMin = max(minC, mean - gamma * stdDev);
    vec3 clipMax = min(maxC, mean + gamma * stdDev);

    vec3 historyRgb = max(texture(tex2, prevUv).rgb, vec3(0.0));
    vec3 historyYcc = taa_clipAABB(clipMin, clipMax, taa_rgbToYCoCg(historyRgb));
    vec3 clampedHistory = taa_yCoCgToRgb(historyYcc);

    // Reduce history weight during rapid motion to keep edges crisp and ghost-free.
    float speedPx = length(velocity * res);
    float motionAtten = clamp(1.0 - speedPx * 0.04, 0.35, 1.0);
    float historyWeight = clamp(param1, 0.0, 0.95) * motionAtten;

    // Karis-style luminance weighting prevents HDR highlight flicker during temporal blend.
    float curLuma = dot(currentRGBA.rgb, vec3(0.2126, 0.7152, 0.0722));
    float histLuma = dot(clampedHistory, vec3(0.2126, 0.7152, 0.0722));
    float wCur = (1.0 - historyWeight) / (1.0 + curLuma);
    float wHist = historyWeight / (1.0 + histLuma);

    vec3 outRgb = (currentRGBA.rgb * wCur + clampedHistory * wHist) / max(wCur + wHist, 1e-5);
    fragColor = vec4(max(outRgb, vec3(0.0)), currentRGBA.a);
}
