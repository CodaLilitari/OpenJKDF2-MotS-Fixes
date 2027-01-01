#ifndef _PLATFORM_GL_JKGM_H
#define _PLATFORM_GL_JKGM_H

#include "types.h"
#include <stdbool.h>   // Added: PNG menu background support

#ifdef __cplusplus
extern "C" {
#endif

// Added: PNG menu background support
bool jkgm_loadPngImage(
    const char* name,
    int* outWidth,
    int* outHeight,
    int* outHasAlpha,
    unsigned char** outData,
    int flip_bgr
);

void* jkgm_alloc_aligned(size_t amt);
void jkgm_aligned_free(void* p);

#ifdef SDL2_RENDER
#if defined(TARGET_CAN_JKGM)
// Phase 2 Extended JKGM PBR material side-table record (avoids modifying rdDDrawSurface ABI)
typedef struct jkgm_pbr_material_t
{
    uint32_t normal_texture_id;
    uint32_t roughness_texture_id;
    uint32_t metallic_texture_id;
    float    roughness_factor;
    float    metallic_factor;
    int      has_normal_map;
    int      has_roughness_map;
    int      has_metallic_map;
    int      has_pbr_factors;
} jkgm_pbr_material_t;

// A path-only match or original MAT drawn before the scene palette is ready
// remains provisional. The next material request with a palette retries it.
enum { JKGM_PENDING_PALETTE = -1 };
void jkgm_startup();
void jkgm_populate_cache();
void jkgm_populate_shortcuts(tVBuffer *vbuf, rdDDrawSurface *texture, rdMaterial* material, int is_alpha_tex, int mipmap_level, int cel);
int jkgm_std3D_AddToTextureCache(tVBuffer *vbuf, rdDDrawSurface *texture, int is_alpha_tex, int no_alpha, rdMaterial* material, rdTexture* pRdTexture, int cel);
// Return independent RGBA8 images owned by the caller (free).
struct jkgm_scene_map;
int jkgm_make_scene_maps(const rdDDrawSurface* surface, struct jkgm_scene_map* albedo,
                         struct jkgm_scene_map* emission, size_t* remaining);
void jkgm_free_cache_entry(jkgm_cache_entry_t* entry);
void jkgm_write_png(const char *pFname, int width, int height, uint8_t* paFramebuffer);

int  jkgm_get_pbr_material(const rdDDrawSurface* surface, jkgm_pbr_material_t* outPbr);
int  jkgm_get_pbr_material_by_texid(uint32_t textureId, jkgm_pbr_material_t* outPbr);
void jkgm_purge_pbr_surface(const rdDDrawSurface* surface);
void jkgm_update_pbr_filtering(int enableLinear, int anisotropy);
int  jkgm_parse_pbr_json_string(const char* jsonText, const char* baseDir,
                                jkgm_pbr_material_t* outPbr,
                                char* outNormalPath, size_t normalPathCap,
                                char* outRoughnessPath, size_t roughnessPathCap,
                                char* outMetallicPath, size_t metallicPathCap);

#endif // ARCH_WASM
#endif //SDL2_RENDER

#ifdef __cplusplus
}
#endif

#endif // _PLATFORM_GL_JKGM_H