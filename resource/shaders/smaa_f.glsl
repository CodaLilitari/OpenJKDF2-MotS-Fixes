// Subpixel Morphological / Luma-Edge Post Anti-Aliasing (SMAA-style, 0BSD)
// Supports single-pass morphological edge search & blend (param1 < 0.5) as well
// as multi-pass edge-detect (param1 ~= 1.0) and edge-blend (param1 ~= 2.0).
uniform sampler2D tex;   // Input color buffer (or edge texture in pass 2)
uniform sampler2D tex2;  // Original color buffer in pass 2
uniform vec2 iResolution;
uniform float param1;    // Pass mode: 0 = single-pass full AA, 1 = edge detect, 2 = blend
uniform float param2;    // Edge threshold (default 0.08)
uniform float param3;    // Subpixel blend strength (default 0.75)

in vec4 f_color;
in vec2 f_uv;
in vec3 f_coord;

out vec4 fragColor;

float smaa_luma(vec3 c)
{
    return dot(c, vec3(0.299, 0.587, 0.114));
}

vec2 smaa_detectEdges(vec2 uv, vec2 texel, float threshold)
{
    vec3 cC = texture(tex, uv).rgb;
    vec3 cL = texture(tex, uv + vec2(-texel.x, 0.0)).rgb;
    vec3 cT = texture(tex, uv + vec2(0.0,  texel.y)).rgb;
    vec3 cR = texture(tex, uv + vec2( texel.x, 0.0)).rgb;
    vec3 cB = texture(tex, uv + vec2(0.0, -texel.y)).rgb;

    float lC = smaa_luma(cC);
    float dL = max(abs(lC - smaa_luma(cL)), max(abs(cC.r - cL.r), max(abs(cC.g - cL.g), abs(cC.b - cL.b))) * 0.5);
    float dT = max(abs(lC - smaa_luma(cT)), max(abs(cC.r - cT.r), max(abs(cC.g - cT.g), abs(cC.b - cT.b))) * 0.5);
    float dR = abs(lC - smaa_luma(cR));
    float dB = abs(lC - smaa_luma(cB));

    float maxDelta = max(max(dL, dT), max(dR, dB));
    float localThresh = max(threshold, maxDelta * 0.25);

    vec2 edges = step(vec2(localThresh), vec2(dL, dT));
    return edges;
}

vec4 smaa_singlePass(vec2 uv, vec2 texel, float threshold, float subpixCap)
{
    vec4 centerRGBA = texture(tex, uv);
    vec3 cM = centerRGBA.rgb;
    vec3 cN = texture(tex, uv + vec2( 0.0,  texel.y)).rgb;
    vec3 cS = texture(tex, uv + vec2( 0.0, -texel.y)).rgb;
    vec3 cE = texture(tex, uv + vec2( texel.x,  0.0)).rgb;
    vec3 cW = texture(tex, uv + vec2(-texel.x,  0.0)).rgb;

    float lM = smaa_luma(cM);
    float lN = smaa_luma(cN);
    float lS = smaa_luma(cS);
    float lE = smaa_luma(cE);
    float lW = smaa_luma(cW);

    float lMin = min(lM, min(min(lN, lS), min(lE, lW)));
    float lMax = max(lM, max(max(lN, lS), max(lE, lW)));
    float lRange = lMax - lMin;

    // Early out on flat or low-contrast regions to keep textures razor-sharp.
    if (lRange < max(threshold * 0.5, lMax * threshold))
        return centerRGBA;

    float lNW = smaa_luma(texture(tex, uv + vec2(-texel.x,  texel.y)).rgb);
    float lNE = smaa_luma(texture(tex, uv + vec2( texel.x,  texel.y)).rgb);
    float lSW = smaa_luma(texture(tex, uv + vec2(-texel.x, -texel.y)).rgb);
    float lSE = smaa_luma(texture(tex, uv + vec2( texel.x, -texel.y)).rgb);

    // Determine dominant edge orientation (horizontal vs vertical).
    float edgeH = abs(lNW - 2.0 * lN + lNE) + 2.0 * abs(lW - 2.0 * lM + lE) + abs(lSW - 2.0 * lS + lSE);
    float edgeV = abs(lNW - 2.0 * lW + lSW) + 2.0 * abs(lN - 2.0 * lM + lS) + abs(lNE - 2.0 * lE + lSE);
    bool isHorizontal = (edgeH >= edgeV);

    float l1 = isHorizontal ? lS : lW;
    float l2 = isHorizontal ? lN : lE;
    float grad1 = abs(l1 - lM);
    float grad2 = abs(l2 - lM);
    bool is1Steeper = (grad1 >= grad2);

    float gradScaled = 0.25 * max(grad1, grad2);
    float stepLength = isHorizontal ? texel.y : texel.x;
    float lLocalAvg = 0.5 * ((is1Steeper ? l1 : l2) + lM);
    if (is1Steeper)
        stepLength = -stepLength;

    vec2 baseUv = uv;
    if (isHorizontal)
        baseUv.y += stepLength * 0.5;
    else
        baseUv.x += stepLength * 0.5;

    vec2 edgeStep = isHorizontal ? vec2(texel.x, 0.0) : vec2(0.0, texel.y);

    // Walk along the silhouette edge in both directions (up to 10 steps) to find endpoints.
    vec2 uvNeg = baseUv - edgeStep;
    vec2 uvPos = baseUv + edgeStep;
    float endNeg = smaa_luma(texture(tex, uvNeg).rgb) - lLocalAvg;
    float endPos = smaa_luma(texture(tex, uvPos).rgb) - lLocalAvg;
    bool reachedNeg = abs(endNeg) >= gradScaled;
    bool reachedPos = abs(endPos) >= gradScaled;

    for (int i = 0; i < 8; i++)
    {
        if (reachedNeg && reachedPos)
            break;
        float sm = (i < 2) ? 1.0 : ((i == 2) ? 1.5 : ((i < 7) ? 2.0 : 4.0));
        if (!reachedNeg)
        {
            uvNeg -= edgeStep * sm;
            endNeg = smaa_luma(texture(tex, uvNeg).rgb) - lLocalAvg;
            reachedNeg = abs(endNeg) >= gradScaled;
        }
        if (!reachedPos)
        {
            uvPos += edgeStep * sm;
            endPos = smaa_luma(texture(tex, uvPos).rgb) - lLocalAvg;
            reachedPos = abs(endPos) >= gradScaled;
        }
    }

    float distNeg = isHorizontal ? (uv.x - uvNeg.x) : (uv.y - uvNeg.y);
    float distPos = isHorizontal ? (uvPos.x - uv.x) : (uvPos.y - uv.y);
    bool isCloserNeg = (distNeg < distPos);
    float distCloser = min(distNeg, distPos);
    float spanLength = max(distNeg + distPos, 1e-5);

    float pixelOffset = -distCloser / spanLength + 0.5;
    bool lumaCenterSmaller = (lM < lLocalAvg);
    bool goodSpan = ((isCloserNeg ? endNeg : endPos) < 0.0) != lumaCenterSmaller;
    float finalOffset = goodSpan ? pixelOffset : 0.0;

    // Gentle subpixel antialiasing for thin high-contrast wires/grates.
    float lAvg = (1.0 / 12.0) * (2.0 * (lN + lS + lE + lW) + (lNW + lNE + lSW + lSE));
    float subpixA = clamp(abs(lAvg - lM) / max(lRange, 1e-5), 0.0, 1.0);
    float subpixB = (-2.0 * subpixA + 3.0) * subpixA * subpixA;
    float subpixOffset = subpixB * subpixB * subpixCap;

    finalOffset = max(finalOffset, subpixOffset);

    vec2 finalUv = uv;
    if (isHorizontal)
        finalUv.y += finalOffset * stepLength;
    else
        finalUv.x += finalOffset * stepLength;

    vec3 outRgb = texture(tex, finalUv).rgb;
    return vec4(outRgb, centerRGBA.a);
}

void main(void)
{
    vec2 texel = 1.0 / max(vec2(textureSize(tex, 0)), vec2(1.0));
    float threshold = (param2 > 1e-4) ? param2 : 0.0833;
    float subpix = (param3 > 1e-4) ? clamp(param3, 0.0, 1.0) : 0.65;

    if (param1 > 0.5 && param1 < 1.5)
    {
        vec2 edges = smaa_detectEdges(f_uv, texel, threshold);
        fragColor = vec4(edges, 0.0, 1.0);
    }
    else if (param1 >= 1.5)
    {
        // Multi-pass neighborhood blend using edge mask in tex and color in tex2
        vec2 e = texture(tex, f_uv).rg;
        vec4 c = texture(tex2, f_uv);
        if (e.x + e.y < 0.5)
        {
            fragColor = c;
            return;
        }
        vec3 cL = texture(tex2, f_uv - vec2(texel.x, 0.0)).rgb;
        vec3 cT = texture(tex2, f_uv + vec2(0.0, texel.y)).rgb;
        float wL = e.x * 0.35 * subpix;
        float wT = e.y * 0.35 * subpix;
        vec3 blended = (c.rgb + cL * wL + cT * wT) / (1.0 + wL + wT);
        fragColor = vec4(blended, c.a);
    }
    else
    {
        fragColor = smaa_singlePass(f_uv, texel, threshold, subpix);
    }
}
