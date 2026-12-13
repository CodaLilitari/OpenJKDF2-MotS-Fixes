#include <assert.h>
#include <stddef.h>
#include <stdint.h>

#define SDL2_RENDER 1
#define TARGET_CAN_JKGM 1
#define RDMATERIAL_MAX_TEXINFOS 8

enum { JKGM_PENDING_PALETTE = -1 };
typedef struct { int is_16bit, texture_loaded, skip_jkgm; } rdDDrawSurface;
typedef struct { void *palette; struct { struct { int is16bit; } format; } format; } tVBuffer;
typedef struct {
    unsigned num_mipmaps;
    int alpha_en, has_jkgm_override;
    tVBuffer *texture_struct[4];
    rdDDrawSurface opaqueMats[4], alphaMats[4];
} rdTexture;
typedef struct { struct { int texture_type; } header; rdTexture *texture_ptr; } rdTexinfo;
typedef struct {
    unsigned num_texinfo;
    rdTexinfo *texinfos[8];
    rdTexture *textures;
    void *palette_alloc;
} rdMaterial;
typedef struct { unsigned sizeMaterials; rdMaterial **aMaterials; } rdModel3;
typedef struct { int v1, v2, v3, flags; rdDDrawSurface *texture; } rdTri;

static int jkPlayer_bEnableTexturePrecache = 1, jkGuiBuildMulti_bRendering, ready = 1;
static int jkPlayer_bEnableJkgm = 1, palette_ready, purges;
static int std3D_GetSceneColormap(void) { return palette_ready; }
static void std3D_PurgeSurfaceRefs(rdDDrawSurface *s) { ++purges; s->texture_loaded = 0; }
static int full, uploads, last_cel;
static int std3D_IsReady(void) { return ready; }
static void std3D_UpdateFrameCount(rdDDrawSurface *surface) { (void)surface; }
static int std3D_AddToTextureCache(tVBuffer *v, rdDDrawSurface *s, int a, int b)
{
    (void)v; (void)s; (void)a; (void)b;
    assert(0);
    return 0;
}
static int jkgm_std3D_AddToTextureCache(tVBuffer *v, rdDDrawSurface *s, int alpha, int opaque,
                                        rdMaterial *material, rdTexture *owner, int cel)
{
    (void)alpha;
    assert(owner == material->textures && v == owner->texture_struct[0]);
    assert(s == (opaque ? owner->opaqueMats : owner->alphaMats));
    assert(cel == 1 || cel == 2);
    ++uploads;
    last_cel = cel;
    if (!full) s->texture_loaded = 1;
    return 1; /* A full GL cache leaves the surface unloaded but returns success. */
}

#include "renderer_production.inc"

static void check_preload(void)
{
    tVBuffer pixels = {0};
    rdTexture texture = {.num_mipmaps = 1, .texture_struct = {&pixels}};
    rdTexinfo solid = {0}, textured = {{8}, &texture};
    rdMaterial material = {.num_texinfo = 3, .texinfos = {&solid, &textured, &textured}, .textures = &texture};
    rdMaterial *materials[] = {NULL, &material};
    rdModel3 model = {2, materials};
    jkGuiBuildMulti_bRendering = 1;
    rdModel3_PreloadMaterials(&model);
    jkGuiBuildMulti_bRendering = 0;
    ready = 0;
    rdModel3_PreloadMaterials(&model);
    assert(uploads == 0);
    ready = 1;
    rdModel3_PreloadMaterials(&model);
    assert(uploads == 0);
    palette_ready = full = 1;
    rdModel3_PreloadMaterials(&model);
    assert(uploads == 1 && !texture.alphaMats[0].texture_loaded);
    full = uploads = 0;
    rdModel3_PreloadMaterials(&model);
    assert(uploads == 1 && last_cel == 1);
    rdModel3_PreloadMaterials(&model);
    assert(uploads == 1);
    assert(rdMaterial_AddToTextureCache(&material, &texture, 0, 1, 2));
    assert(uploads == 2 && last_cel == 2);

    texture.alphaMats[0].skip_jkgm = texture.opaqueMats[0].skip_jkgm = JKGM_PENDING_PALETTE;
    palette_ready = 0;
    assert(rdMaterial_AddToTextureCache(&material, &texture, 0, 0, 1));
    assert(uploads == 2 && purges == 0);
    palette_ready = 1;
    assert(rdMaterial_AddToTextureCache(&material, &texture, 0, 0, 1));
    assert(rdMaterial_AddToTextureCache(&material, &texture, 0, 1, 2));
    assert(uploads == 4 && purges == 2);
}

static void check_sort(void)
{
    enum { count = 8192 };
    static rdDDrawSurface surfaces[13];
    static rdTri tris[count];
    static unsigned seen[count];
    for (int i = 0; i < count; ++i) {
        int k = (i * 53) % 13;
        surfaces[k].is_16bit = k & 1;
        tris[i] = (rdTri){.v1 = i, .flags = (i % 3 == 0 ? 0x200 : 0) | (i % 11),
                          .texture = i % 9 ? &surfaces[k] : NULL};
    }
    rdCache_SortNormalTris(tris, count);
    for (int i = 0; i < count; ++i) {
        assert((unsigned)tris[i].v1 < count);
        assert(!seen[tris[i].v1]++);
        if (i) {
            assert(rdCache_TriCmp(&tris[i - 1], &tris[i]) <= 0);
            assert((tris[i - 1].flags & 0x200) <= (tris[i].flags & 0x200));
        }
    }
}

int main(void)
{
    check_preload();
    check_sort();
    return 0;
}
