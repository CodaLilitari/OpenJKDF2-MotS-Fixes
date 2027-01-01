/* SPDX-License-Identifier: 0BSD */
#ifndef OPENJKDF2_JKGM_ATLAS_H
#define OPENJKDF2_JKGM_ATLAS_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "Platform/std3D_scene.h"

typedef struct jkgm_scene_map {
    uint8_t* rgba;
    uint32_t width, height;
    int reduced;
} jkgm_scene_map_t;

// Compatibility path. Convert tightly packed RGB(A) into an owned Vulkan tile. Limit work
// per output pixel even for very large packs. Sample small maps at their
// native texel centers and average up to four samples along each larger axis.
static inline void jkgm_write_atlas_tile(uint8_t* tile, const uint8_t* pixels, unsigned w, unsigned h, int hasAlpha)
{
    const unsigned side = STD3D_SCENE_ATLAS_TILE;
    const unsigned channels = hasAlpha ? 4u : 3u;
    const unsigned nx = w >= 4u * side ? 4u : (w + side - 1u) / side;
    const unsigned ny = h >= 4u * side ? 4u : (h + side - 1u) / side;
    const unsigned samples = nx * ny;
    unsigned xs[STD3D_SCENE_ATLAS_TILE * 4u];
    for (unsigned i = 0; i < side * nx; ++i)
        xs[i] = (unsigned)((2u * i + 1u) * (uint64_t)w / (2u * side * nx));
    for (unsigned y = 0; y < side; ++y) {
        const uint8_t* rows[4];
        for (unsigned j = 0; j < ny; ++j) {
            unsigned sy = (unsigned)((2u * (y * ny + j) + 1u) * (uint64_t)h / (2u * side * ny));
            rows[j] = pixels + (size_t)sy * w * channels;
        }
        for (unsigned x = 0; x < side; ++x) {
            unsigned sum[4] = { 0, 0, 0, 0 };
            for (unsigned j = 0; j < ny; ++j) {
                for (unsigned i = 0; i < nx; ++i) {
                    const uint8_t* src = rows[j] + (size_t)xs[x * nx + i] * channels;
                    for (unsigned c = 0; c < channels; ++c)
                        sum[c] += src[c];
                }
            }
            uint8_t* out = tile + 4u * (y * side + x);
            out[3] = 255;
            for (unsigned c = 0; c < channels; ++c)
                out[c] = (uint8_t)((sum[c] + samples / 2u) / samples);
        }
    }
}

static inline uint8_t* jkgm_atlas_tile(const uint8_t* pixels, int width, int height, int hasAlpha)
{
    const unsigned channels = hasAlpha ? 4u : 3u;
    if (!pixels || width <= 0 || height <= 0 ||
        (size_t)width > SIZE_MAX / channels / (size_t)height)
        return NULL;
    uint8_t* tile = (uint8_t*)malloc(STD3D_SCENE_ATLAS_TILE * STD3D_SCENE_ATLAS_TILE * 4u);
    if (tile) jkgm_write_atlas_tile(tile, pixels, (unsigned)width, (unsigned)height, hasAlpha);
    return tile;
}

// The GL cache may release its decoded PNG as soon as another surface loads.
// Make a level-owned copy. Keep the true extent even for small, non-square
// and non-power-of-two maps. Charge only native copies against the budget.
static inline int jkgm_scene_map_copy(jkgm_scene_map_t* out, const uint8_t* pixels,
                                      int width, int height, int hasAlpha, size_t* remaining)
{
    if (!out || !pixels || !remaining || width <= 0 || height <= 0 ||
        (size_t)width > SIZE_MAX / 4u / (size_t)height)
        return 0;
    const size_t count = (size_t)width * (size_t)height;
    uint8_t* rgba = count * 4u <= *remaining ? (uint8_t*)malloc(count * 4u) : NULL;
    if (!rgba) {
        out->rgba = jkgm_atlas_tile(pixels, width, height, hasAlpha);
        out->width = out->height = STD3D_SCENE_ATLAS_TILE;
        out->reduced = 1;
        return out->rgba != NULL;
    }
    if (hasAlpha) {
        memcpy(rgba, pixels, count * 4u);
    } else {
        for (size_t i = 0; i < count; ++i) {
            memcpy(rgba + i * 4u, pixels + i * 3u, 3u);
            rgba[i * 4u + 3u] = 255;
        }
    }
    out->rgba = rgba;
    out->width = (uint32_t)width;
    out->height = (uint32_t)height;
    out->reduced = 0;
    *remaining -= count * 4u;
    return 1;
}
#endif
