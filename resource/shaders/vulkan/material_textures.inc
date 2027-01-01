/* SPDX-License-Identifier: 0BSD
 * Material handles match vk_textures.h. The compatibility binary never
 * declares set 1 or requires non-uniform descriptor indexing. */
const uint ATLAS_INVALID = 0xFFFFFFFFu;
const uint ATLAS_GRID = 32u;
const int ATLAS_TILE_I = 128;
const float ATLAS_TILE = float(ATLAS_TILE_I);

#ifdef OJ_NATIVE_TEXTURES
const uint NATIVE_BIT = 0x4000u;
layout(set = 1, binding = 0) uniform sampler mapSampler;
layout(set = 1, binding = 1) uniform texture2D mapImages[2048];
// A ray group can hit a different material in every lane. Decorate the
// sampled image itself, including when querying a glow map's own extent.
#define MAP_IMAGE(id) nonuniformEXT(sampler2D(mapImages[nonuniformEXT((id) ^ NATIVE_BIT)], mapSampler))
#endif

// Keep one-screen-pixel transitions on magnified MATs.
vec2 pixelBlend(vec2 p, vec2 width)
{
    return clamp((fract(p) - 0.5) / clamp(width, vec2(1e-4), vec2(1.0)) + 0.5, 0.0, 1.0);
}

vec4 sampleTile(uint tile, vec2 uv, vec2 width)
{
    ivec2 base = ivec2(tile % ATLAS_GRID, tile / ATLAS_GRID) * ATLAS_TILE_I;
    vec2 p = fract(uv) * ATLAS_TILE - 0.5;
    vec2 f = pixelBlend(p, width);
    ivec2 lo = ivec2(floor(p)) & (ATLAS_TILE_I - 1);
    ivec2 hi = (lo + 1) & (ATLAS_TILE_I - 1);
    vec4 c00 = texelFetch(uAlbedoAtlas, base + lo, 0);
    vec4 c10 = texelFetch(uAlbedoAtlas, base + ivec2(hi.x, lo.y), 0);
    vec4 c01 = texelFetch(uAlbedoAtlas, base + ivec2(lo.x, hi.y), 0);
    vec4 c11 = texelFetch(uAlbedoAtlas, base + hi, 0);
    return mix(mix(c00, c10, f.x), mix(c01, c11, f.x), f.y);
}

#ifdef OJ_RASTER
vec4 sampleMaterial(uint id, vec2 uv, vec2 dx, vec2 dy, bool pack)
{
    vec2 fw = abs(dx) + abs(dy);
#ifdef OJ_NATIVE_TEXTURES
    if ((id & NATIVE_BIT) != 0u) {
        if (!pack) {
            vec2 size = vec2(textureSize(MAP_IMAGE(id), 0));
            vec2 p = fract(uv) * size - 0.5;
            // Small stock texels used to be replicated into a 128px tile.
            // Preserve that narrow transition without storing duplicate texels.
            vec2 blend = pixelBlend(p, min(fw, vec2(1.0 / ATLAS_TILE)) * size);
            uv = (floor(p) + blend + 0.5) / size;
            if (max(size.x, size.y) <= ATLAS_TILE)
                return textureLod(MAP_IMAGE(id), uv, 0.0);
        }
        // Derivatives are for the unwrapped UV, even across a repeat edge.
        return textureGrad(MAP_IMAGE(id), uv, dx, dy);
    }
#endif
    return sampleTile(id, uv, fw * ATLAS_TILE);
}
#else
// A ray footprint is in normalized UV units. Convert separately for color
// and emission. Visibility queries use mip zero to preserve thin cutouts.
vec4 sampleRayMap(uint id, vec2 uv, float footprint, float tileWidth)
{
#ifdef OJ_NATIVE_TEXTURES
    if ((id & NATIVE_BIT) != 0u) {
        float lod = 0.0;
        if (footprint > 0.0) {
            vec2 size = vec2(textureSize(MAP_IMAGE(id), 0));
            lod = max(0.0, log2(footprint * sqrt(size.x * size.y)));
        }
        return textureLod(MAP_IMAGE(id), uv, lod);
    }
#endif
    return sampleTile(id, uv, vec2(tileWidth));
}
#endif
