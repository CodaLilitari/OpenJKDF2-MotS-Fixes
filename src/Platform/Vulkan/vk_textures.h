/* Level-owned Vulkan material images. SPDX-License-Identifier: 0BSD */
#ifndef OPENJKDF2_VK_TEXTURES_H
#define OPENJKDF2_VK_TEXTURES_H

#include "vk_backend.h"
#include "Platform/std3D_scene.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A material handle must also fit in the high 16 bits of metalFlags.z
 * after adding one for an optional emission map. See material_textures.inc. */
#define VK_RT_ATLAS_SIZE      4096u
#define VK_RT_ATLAS_TILE      STD3D_SCENE_ATLAS_TILE
#define VK_RT_ATLAS_GRID      (VK_RT_ATLAS_SIZE / VK_RT_ATLAS_TILE)
#define VK_RT_ATLAS_MAX_TILES (VK_RT_ATLAS_GRID * VK_RT_ATLAS_GRID)
#define VK_RT_ATLAS_INVALID   0xFFFFFFFFu
#define VK_TEXTURE_NATIVE_BIT 0x4000u
#if VK_RT_ATLAS_MAX_TILES > VK_TEXTURE_NATIVE_BIT || VK_NATIVE_TEXTURE_COUNT > VK_TEXTURE_NATIVE_BIT
#error "The Vulkan texture handle ranges overlap."
#endif

typedef struct vk_texture_cache_s {
    vk_image_t            atlas;
    VkSampler             atlasSampler;
    vk_buffer_t           staging;
    VkDescriptorSetLayout layout;
    VkDescriptorPool      pool;
    VkDescriptorSet       set;
    VkSampler             sampler;
    float                 anisotropy;
    vk_image_t*           images;
    struct vk_texture_slot* slots;
    uint32_t              levelRevision;
    uint32_t              nativeCount;
    uint32_t              atlasCount;
    VkDeviceSize          budget;
    VkDeviceSize          allocated;
    uint32_t              uploadBatches;
    int                   trace;
} vk_texture_cache_t;

#define VK_TEXTURE_BATCH 64u
typedef struct vk_texture_batch_s {
    VkBufferImageCopy regions[VK_TEXTURE_BATCH];
    uint32_t          handles[VK_TEXTURE_BATCH];
    VkDeviceSize      bytes;
    uint32_t          count;
} vk_texture_batch_t;

size_t vk_texture_budget(void);
int  vk_textures_init(vk_texture_cache_t* cache, vk_context_t* ctx);
void vk_textures_shutdown(vk_texture_cache_t* cache, vk_context_t* ctx);
int  vk_textures_begin(vk_texture_cache_t* cache, vk_context_t* ctx, uint32_t level, int anisotropy);
int  vk_textures_resolve(vk_texture_cache_t* cache, vk_context_t* ctx, vk_texture_batch_t* batch,
                         const std3D_sceneMaterial_t* material, int emission, uint32_t* handle);
int  vk_textures_flush(vk_texture_cache_t* cache, vk_context_t* ctx, vk_texture_batch_t* batch);

#ifdef __cplusplus
}
#endif
#endif
