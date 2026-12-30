/* SPDX-License-Identifier: 0BSD */
#ifndef OPENJKDF2_JKGM_ATLAS_H
#define OPENJKDF2_JKGM_ATLAS_H

#include <stdint.h>
#include <stdlib.h>
#include "Platform/std3D_scene.h"

// Added: convert tightly packed RGB(A) into an owned Vulkan tile. Limit work
// per output pixel even for very large packs. Sample small maps at their
// native texel centers and average up to four samples along each larger axis.
static inline uint8_t* jkgm_atlas_tile(const uint8_t* pixels, int width, int height, int hasAlpha)
{
    const unsigned side = STD3D_SCENE_ATLAS_TILE;
    const unsigned channels = hasAlpha ? 4u : 3u;
    if (!pixels || width <= 0 || height <= 0 ||
        (size_t)width > SIZE_MAX / channels / (size_t)height)
        return NULL;
    const unsigned w = (unsigned)width, h = (unsigned)height;
    const unsigned nx = w >= 4u * side ? 4u : (w + side - 1u) / side;
    const unsigned ny = h >= 4u * side ? 4u : (h + side - 1u) / side;
    const unsigned samples = nx * ny;
    uint8_t* tile = (uint8_t*)malloc(side * side * 4u);
    if (!tile) return NULL;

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
    return tile;
}
#endif
