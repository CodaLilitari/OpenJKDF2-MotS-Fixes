/* Asset-free regression: how much of a surface each stored mip of a large picture covers.
 *
 * The functions come from the engine's own sources, see run_mip_span_test.py. A picture is
 * loaded as a chain of synthetic mips, and every mip has to cover the same part of a surface.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SDL2_RENDER 1
#define QOL_IMPROVEMENTS 1

typedef float flex_t;
typedef struct { uint32_t is16bit, bpp; } rdTexFormat;
typedef struct { int32_t width, height; uint32_t size, rowSize, rowWidth; rdTexFormat format; } tRasterInfo;
typedef struct { tRasterInfo format; void* surface_lock_alloc; unsigned char* pPixels; } tVBuffer;
typedef struct { void* emissive_data; void* albedo_data; } rdDDrawSurface;
typedef struct { flex_t x, y; } rdVector2;
typedef struct
{
    uint32_t width_minus_1, height_minus_1, num_mipmaps;
    tVBuffer* texture_struct[4];
    rdDDrawSurface alphaMats[4], opaqueMats[4];
    uint32_t tiledMipsU, tiledMipsV;
} rdTexture;
typedef struct { rdTexture* texture_ptr; } rdTexinfo;
typedef struct { uint32_t num_texinfo; rdTexinfo* texinfos[2]; } rdMaterial;

static int rdroid_curAcceleration = 1;
static int32_t Main_bIndy;
static int locked, locks;
static int stdDisplay_VBufferLock(tVBuffer* pBuffer)
{
    pBuffer->surface_lock_alloc = pBuffer->pPixels;
    ++locked;
    ++locks;
    return 1;
}
static void stdDisplay_VBufferUnlock(tVBuffer* pBuffer)
{
    assert(pBuffer->surface_lock_alloc);
    pBuffer->surface_lock_alloc = NULL;
    --locked;
}

#include "mip_span_production.inc"

enum { ORDINARY, TILED };

static uint32_t capped(uint32_t size) { return size > 256 ? 256 : size; }

/* The picture: noise that repeats `own` times each way, or one color. */
static uint32_t texel(uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint32_t own, int flat)
{
    if (flat) return 0x1b1b1b1bu;
    x %= width / own;
    y %= height / own;
    uint32_t v = x * 0x9e3779b1u ^ y * 0x85ebca77u;
    v ^= v >> 15; v *= 0x2c1b3c6du; v ^= v >> 12;
    return v;
}

static rdTexture* build(uint32_t width, uint32_t height, uint32_t mips, uint32_t bpp, int kind, uint32_t own, int flat)
{
    rdTexture* pTexture = calloc(1, sizeof(*pTexture));
    assert(pTexture);
    pTexture->width_minus_1 = width - 1;
    pTexture->height_minus_1 = height - 1;
    pTexture->num_mipmaps = mips;
    pTexture->tiledMipsU = pTexture->tiledMipsV = 0xffffffffu; /* has to be set, not just added to */
    for (uint32_t i = 0; i < mips; ++i)
    {
        const uint32_t w = width >> i, h = height >> i;
        const uint32_t bytes = bpp / 8, rowSize = ((w * bytes + 3u) & ~3u) + 8;
        /* Copies that make up for the measure of this mip: its own size, capped, shifted left. */
        const uint32_t copiesU = kind == TILED ? (capped(w) << i) / capped(width) : 1;
        const uint32_t copiesV = kind == TILED ? (capped(h) << i) / capped(height) : 1;
        const uint32_t partW = w / copiesU, partH = h / copiesV;
        tVBuffer* pMip = calloc(1, sizeof(*pMip));
        assert(pMip);
        pMip->pPixels = malloc((size_t)rowSize * h);
        assert(pMip->pPixels);
        memset(pMip->pPixels, 0, (size_t)rowSize * h);
        for (uint32_t y = 0; y < h; ++y)
        {
            for (uint32_t x = 0; x < w; ++x)
            {
                const uint32_t v = texel(x % partW * (width / partW), y % partH * (height / partH), width, height, own, flat);
                memcpy(pMip->pPixels + (size_t)y * rowSize + x * bytes, &v, bytes);
            }
            for (uint32_t x = w * bytes; x < rowSize; ++x)
                pMip->pPixels[(size_t)y * rowSize + x] = (unsigned char)(x + y * 7 + i); /* padding is not picture */
        }
        pMip->format.width = (int32_t)w;
        pMip->format.height = (int32_t)h;
        pMip->format.rowSize = rowSize;
        pMip->format.size = rowSize * h;
        pMip->format.format.bpp = bpp;
        pMip->format.format.is16bit = bpp == 16;
        pTexture->texture_struct[i] = pMip;
    }
    return pTexture;
}

static void destroy(rdTexture* pTexture)
{
    for (int i = 0; i < 4; ++i)
        if (pTexture->texture_struct[i]) { free(pTexture->texture_struct[i]->pPixels); free(pTexture->texture_struct[i]); }
    free(pTexture);
}

static int failures;
static void expect(const rdTexture* pTexture, const rdDDrawSurface* pSurface, int mip, uint32_t width, uint32_t height, const char* pWhat)
{
    flex_t spanU = -1, spanV = -1;
    rdCache_GetTextureSpan(pTexture, pSurface, mip, &spanU, &spanV);
    if (spanU == (flex_t)width && spanV == (flex_t)height) return;
    printf("%s, %ux%u, mip %d: covers %gx%g units, expected %ux%u\n", pWhat, pTexture->width_minus_1 + 1,
        pTexture->height_minus_1 + 1, mip, (double)spanU, (double)spanV, width, height);
    ++failures;
}

/* Every mip of an ordinary picture covers what the whole picture covers. */
static void check_ordinary(uint32_t width, uint32_t height, uint32_t mips, uint32_t bpp, uint32_t own)
{
    rdTexture* pTexture = build(width, height, mips, bpp, ORDINARY, own, 0);
    rdMaterial_FindTiledMips(pTexture);
    for (uint32_t i = 0; i < mips; ++i)
        expect(pTexture, &pTexture->opaqueMats[i], (int)i, capped(width), capped(height), own > 1 ? "ordinary, repeats itself" : "ordinary");
    assert(!locked);
    destroy(pTexture);
}

/* A mip that holds the picture several times keeps the wide measure it was made for. */
static void check_tiled(uint32_t width, uint32_t height, uint32_t mips, uint32_t bpp, uint32_t own)
{
    rdTexture* pTexture = build(width, height, mips, bpp, TILED, own, 0);
    rdMaterial_FindTiledMips(pTexture);
    for (uint32_t i = 0; i < mips; ++i)
        expect(pTexture, &pTexture->opaqueMats[i], (int)i, capped(width >> i) << i, capped(height >> i) << i, own > 1 ? "tiled, repeats itself" : "tiled");
    assert(!locked);

    /* A replacement from a JKGM pack shows the picture once, whatever the mip holds. */
    static unsigned char png;
    for (uint32_t i = 0; i < mips; ++i)
    {
        pTexture->alphaMats[i].albedo_data = &png;
        expect(pTexture, &pTexture->alphaMats[i], (int)i, capped(width), capped(height), "tiled, replaced");
        pTexture->alphaMats[i].albedo_data = NULL;
        pTexture->alphaMats[i].emissive_data = &png;
        expect(pTexture, &pTexture->alphaMats[i], (int)i, capped(width), capped(height), "tiled, replaced by a glow map");
    }
    destroy(pTexture);
}

/* A sprite or a beam shows its picture once, at any distance, also when it is larger than 256. */
static void check_whole(uint32_t width, uint32_t height, uint32_t mips, int kind)
{
    rdTexture* pTexture = build(width, height, mips, 16, kind, 1, 0);
    rdMaterial_FindTiledMips(pTexture);
    rdTexinfo info = {pTexture};
    rdMaterial material = {1, {&info, NULL}};
    rdVector2 corners[4] = {{0.5f, height - 0.5f}, {width - 0.5f, height - 0.5f}, {width - 0.5f, 0.5f}, {0.5f, 0.5f}}, scaled[4];
    const rdVector2* pDrawn = rdMaterial_FitWholePicture(&material, corners, scaled, 4);
    assert(corners[1].x == width - 0.5f && corners[1].y == height - 0.5f);
    if (width <= 256 && height <= 256) assert(pDrawn == corners); /* small pictures go through untouched */
    for (uint32_t i = 0; i < mips; ++i)
    {
        flex_t spanU, spanV;
        rdCache_GetTextureSpan(pTexture, &pTexture->alphaMats[i], (int)i, &spanU, &spanV);
        /* A tiled mip holds the picture several times, so once is only a part of it. */
        const float onceU = kind == TILED ? (float)capped(width) / (float)(capped(width >> i) << i) : 1.0f;
        const float onceV = kind == TILED ? (float)capped(height) / (float)(capped(height >> i) << i) : 1.0f;
        const float u = (pDrawn[1].x - pDrawn[0].x) / spanU / onceU, v = (pDrawn[0].y - pDrawn[3].y) / spanV / onceV;
        if (u > 1.0f || v > 1.0f || u < 1.0f - 1.01f / width || v < 1.0f - 1.01f / height)
        {
            printf("sprite, %ux%u, mip %u: shows the picture %gx%g times\n", width, height, i, (double)u, (double)v);
            ++failures;
        }
    }
    /* The software renderer measures a picture by its real size, so its coordinates stay. */
    rdroid_curAcceleration = 0;
    assert(rdMaterial_FitWholePicture(&material, corners, scaled, 4) == corners);
    rdroid_curAcceleration = 1;
    destroy(pTexture);
}

int main(void)
{
    /* 256 and below: unchanged to the unit, also for sizes that do not halve evenly, and no pixel is read. */
    locks = 0;
    for (uint32_t width = 1; width <= 256; width += width < 20 ? 1 : 13)
    {
        for (uint32_t height = 1; height <= 256; height += height < 20 ? 1 : 59)
        {
            uint32_t mips = 1;
            while (mips < 4 && width >> mips && height >> mips) ++mips;
            rdTexture* pTexture = build(width, height, mips, 8, ORDINARY, 1, 0);
            rdMaterial_FindTiledMips(pTexture);
            for (uint32_t i = 0; i < mips; ++i)
                expect(pTexture, &pTexture->opaqueMats[i], (int)i, (width >> i) << i, (height >> i) << i, "small");
            destroy(pTexture);
        }
    }
    check_ordinary(1024, 1024, 1, 16, 1); /* one stored size: nothing to compare */
    assert(!locks);

    static const uint32_t sizes[][3] = {
        {512, 512, 2}, {512, 512, 4}, {1024, 1024, 2}, {1024, 1024, 4}, {2048, 2048, 4},
        {512, 256, 2}, {256, 512, 4}, {512, 128, 3}, {64, 512, 4}, {1024, 256, 4}, {256, 1024, 3}, {512, 1024, 4},
    };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i)
    {
        for (uint32_t bpp = 8; bpp <= 32; bpp += bpp == 8 ? 8 : 16)
        {
            for (uint32_t own = 1; own <= 4; own *= 2)
            {
                check_ordinary(sizes[i][0], sizes[i][1], sizes[i][2], bpp, own);
                check_tiled(sizes[i][0], sizes[i][1], sizes[i][2], bpp, own);
            }
        }
    }
    /* Not a power of two: 300 and 700 cannot hold whole copies, 768 and 1536 can. */
    check_ordinary(300, 300, 2, 16, 1);
    check_ordinary(700, 320, 3, 16, 1);
    check_ordinary(768, 768, 4, 16, 1);
    check_tiled(768, 768, 4, 16, 1);
    check_ordinary(1536, 512, 4, 16, 1);
    check_tiled(1536, 512, 4, 16, 1);

    check_whole(16, 16, 1, ORDINARY);
    check_whole(256, 256, 4, ORDINARY);
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i)
    {
        check_whole(sizes[i][0], sizes[i][1], sizes[i][2], ORDINARY);
        check_whole(sizes[i][0], sizes[i][1], sizes[i][2], TILED);
    }
    /* Solid colors and missing materials have no picture to fit. */
    rdVector2 corner = {1, 1}, scaled;
    rdTexinfo solid = {NULL};
    rdMaterial materials[2] = {{0, {NULL, NULL}}, {1, {&solid, NULL}}};
    assert(rdMaterial_FitWholePicture(NULL, &corner, &scaled, 1) == &corner);
    assert(rdMaterial_FitWholePicture(&materials[0], &corner, &scaled, 1) == &corner);
    assert(rdMaterial_FitWholePicture(&materials[1], &corner, &scaled, 1) == &corner);

    /* One different texel makes it a picture that only looks tiled. */
    rdTexture* pTexture = build(512, 512, 2, 16, TILED, 1, 0);
    pTexture->texture_struct[1]->pPixels[200 * pTexture->texture_struct[1]->format.rowSize + 2 * 200] ^= 1;
    rdMaterial_FindTiledMips(pTexture);
    expect(pTexture, &pTexture->opaqueMats[1], 1, 256, 256, "nearly tiled");
    destroy(pTexture);

    /* Repeats across only, so only that direction is kept. */
    pTexture = build(512, 512, 2, 8, TILED, 1, 0);
    for (int y = 0; y < 256; ++y) memset(pTexture->texture_struct[1]->pPixels + y * pTexture->texture_struct[1]->format.rowSize, y, 256);
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x)
        pTexture->texture_struct[1]->pPixels[y * pTexture->texture_struct[1]->format.rowSize + x] += (unsigned char)(x % 128);
    rdMaterial_FindTiledMips(pTexture);
    expect(pTexture, &pTexture->opaqueMats[1], 1, 512, 256, "tiled across only");
    destroy(pTexture);

    /* A single color looks the same at any size. It has to load, and get one of the two measures. */
    pTexture = build(1024, 512, 4, 8, ORDINARY, 1, 1);
    rdMaterial_FindTiledMips(pTexture);
    for (int i = 0; i < 4; ++i)
    {
        flex_t spanU, spanV;
        rdCache_GetTextureSpan(pTexture, &pTexture->opaqueMats[i], i, &spanU, &spanV);
        assert(spanU >= 256 && spanU <= 1024 && spanV >= 256 && spanV <= 512);
    }
    destroy(pTexture);

    /* A mip that is not in memory keeps its small stand-in size. */
    pTexture = build(512, 512, 2, 16, ORDINARY, 1, 0);
    free(pTexture->texture_struct[1]->pPixels);
    free(pTexture->texture_struct[1]);
    pTexture->texture_struct[1] = NULL;
    rdMaterial_FindTiledMips(pTexture);
    expect(pTexture, &pTexture->opaqueMats[0], 0, 256, 256, "missing mip");
    expect(pTexture, &pTexture->opaqueMats[1], 1, 16, 16, "missing mip");
    destroy(pTexture);

    /* Infernal Machine's coordinates count whole pictures, whatever their size. */
    Main_bIndy = 1;
    pTexture = build(512, 128, 4, 16, ORDINARY, 1, 0);
    for (int i = 0; i < 4; ++i) expect(pTexture, &pTexture->opaqueMats[i], i, 1, 1, "whole pictures");
    destroy(pTexture);
    Main_bIndy = 0;

    assert(!locked);
    if (failures) { printf("%d measures are wrong\n", failures); return 1; }
    puts("PASS every stored mip covers the same part of a surface");
    return 0;
}
