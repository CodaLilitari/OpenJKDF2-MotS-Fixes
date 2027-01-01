/* Vulkan material texture cache. SPDX-License-Identifier: 0BSD
 *
 * Set 0 keeps the compatible 128px atlas. On capable devices set 1 holds
 * independent repeating images, including non-square glow and cutout maps.
 * The frame fence is waited before returning from vk_pathtrace_render_frame.
 * Only update descriptors and release old level resources between frames.
 */
#include "vk_textures.h"
#include "Platform/GL/jkgm_atlas.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VK_TEXTURE_SLOTS 4096u
#define MIB (1024u * 1024u)

typedef struct vk_texture_slot {
    const uint8_t* pixels;
    uint32_t width, height;
    uint32_t handle;
} vk_texture_slot_t;

size_t vk_texture_budget(void)
{
    const char* value = getenv("OPENJKDF2_VK_TEXTURE_MB");
    if (value && *value >= '0' && *value <= '9') {
        char* end;
        unsigned long mb = strtoul(value, &end, 10);
        if (!*end && mb <= 2048u) return (size_t)mb * MIB;
    }
    return 512u * MIB;
}

static void vk_clear_level(vk_texture_cache_t* cache, vk_context_t* ctx)
{
    for (uint32_t i = 0; i < cache->nativeCount; ++i)
        vk_backend_destroy_image(ctx, &cache->images[i]);
    if (cache->slots) memset(cache->slots, 0, VK_TEXTURE_SLOTS * sizeof(*cache->slots));
    cache->nativeCount = cache->atlasCount = cache->uploadBatches = 0;
    cache->allocated = 0;
}

static void vk_free_native(vk_texture_cache_t* cache, vk_context_t* ctx)
{
    if (cache->pool) ctx->fn.DestroyDescriptorPool(ctx->device, cache->pool, NULL);
    if (cache->layout) ctx->fn.DestroyDescriptorSetLayout(ctx->device, cache->layout, NULL);
    if (cache->sampler) ctx->fn.DestroySampler(ctx->device, cache->sampler, NULL);
    vk_clear_level(cache, ctx);
    free(cache->images);
    cache->images = NULL;
    cache->layout = VK_NULL_HANDLE;
    cache->pool = VK_NULL_HANDLE;
    cache->set = VK_NULL_HANDLE;
    cache->sampler = VK_NULL_HANDLE;
    cache->budget = 0;
}

void vk_textures_shutdown(vk_texture_cache_t* cache, vk_context_t* ctx)
{
    vk_free_native(cache, ctx);
    if (cache->atlasSampler) ctx->fn.DestroySampler(ctx->device, cache->atlasSampler, NULL);
    vk_backend_destroy_image(ctx, &cache->atlas);
    vk_backend_destroy_buffer(ctx, &cache->staging);
    free(cache->slots);
    memset(cache, 0, sizeof(*cache));
}

static int vk_native_sampler(vk_texture_cache_t* cache, vk_context_t* ctx, int anisotropy)
{
    float requested = anisotropy > 1 ? (float)anisotropy : 1.0f;
    if (requested > ctx->caps.maxTextureAnisotropy) requested = ctx->caps.maxTextureAnisotropy;
    if (cache->sampler && requested == cache->anisotropy) return 1;

    VkSamplerCreateInfo info = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    info.magFilter = info.minFilter = VK_FILTER_LINEAR;
    info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    info.addressModeU = info.addressModeV = info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    info.maxLod = VK_LOD_CLAMP_NONE;
    info.anisotropyEnable = requested > 1.0f;
    info.maxAnisotropy = requested;
    VkSampler sampler;
    if (ctx->fn.CreateSampler(ctx->device, &info, NULL, &sampler) != VK_SUCCESS)
        return cache->sampler != VK_NULL_HANDLE;

    VkDescriptorImageInfo desc = { sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED };
    VkWriteDescriptorSet write = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    write.dstSet = cache->set;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
    write.pImageInfo = &desc;
    ctx->fn.UpdateDescriptorSets(ctx->device, 1, &write, 0, NULL);
    if (cache->sampler) ctx->fn.DestroySampler(ctx->device, cache->sampler, NULL);
    cache->sampler = sampler;
    cache->anisotropy = requested;
    return 1;
}

static int vk_native_init(vk_texture_cache_t* cache, vk_context_t* ctx)
{
    if (!ctx->caps.hasNativeTextures) return 0;
    VkDeviceSize largest = 0;
    for (uint32_t i = 0; i < ctx->memProps.memoryHeapCount; ++i) {
        const VkMemoryHeap* heap = &ctx->memProps.memoryHeaps[i];
        if ((heap->flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && heap->size > largest)
            largest = heap->size;
    }
    cache->budget = vk_texture_budget();
    if (cache->budget > largest / 8) cache->budget = largest / 8;
    if (!cache->budget) return 0;
    cache->images = (vk_image_t*)calloc(VK_NATIVE_TEXTURE_COUNT, sizeof(*cache->images));
    if (!cache->images) return 0;

    const VkShaderStageFlags stages = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorSetLayoutBinding bindings[] = {
        { 0, VK_DESCRIPTOR_TYPE_SAMPLER, 1, stages, NULL },
        { 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_NATIVE_TEXTURE_COUNT, stages, NULL }
    };
    VkDescriptorBindingFlags flags[] = { 0, VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT };
    VkDescriptorSetLayoutBindingFlagsCreateInfo bindingFlags = {
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, NULL, 2, flags
    };
    VkDescriptorSetLayoutCreateInfo layout = {
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, &bindingFlags, 0, 2, bindings
    };
    VkDescriptorPoolSize sizes[] = {
        { VK_DESCRIPTOR_TYPE_SAMPLER, 1 },
        { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_NATIVE_TEXTURE_COUNT }
    };
    VkDescriptorPoolCreateInfo pool = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 2, sizes };
    if (ctx->caps.useTextureUpdateAfterBind) {
        flags[1] |= VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
        layout.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
        pool.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    }
    if (ctx->fn.CreateDescriptorSetLayout(ctx->device, &layout, NULL, &cache->layout) != VK_SUCCESS ||
        ctx->fn.CreateDescriptorPool(ctx->device, &pool, NULL, &cache->pool) != VK_SUCCESS)
        return 0;
    VkDescriptorSetAllocateInfo alloc = {
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, cache->pool, 1, &cache->layout
    };
    return ctx->fn.AllocateDescriptorSets(ctx->device, &alloc, &cache->set) == VK_SUCCESS &&
           vk_native_sampler(cache, ctx, 1);
}

int vk_textures_init(vk_texture_cache_t* cache, vk_context_t* ctx)
{
    memset(cache, 0, sizeof(*cache));
    const char* trace = getenv("OPENJKDF2_VK_TEXTURE_TRACE");
    cache->trace = trace && !strcmp(trace, "1");
    cache->slots = (vk_texture_slot_t*)calloc(VK_TEXTURE_SLOTS, sizeof(*cache->slots));
    if (!cache->slots) return 0;
    if (!vk_native_init(cache, ctx)) vk_free_native(cache, ctx);
    if (cache->trace)
        fprintf(stderr, "vk-textures: enabled=%d budget=%llu device=%s\n", cache->layout != VK_NULL_HANDLE,
                (unsigned long long)cache->budget, ctx->caps.deviceName);

    /* A single bounded staging allocation. Larger images are sent in strips. */
    VkMemoryPropertyFlags host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    if ((!cache->layout || !vk_backend_create_buffer(ctx, 16u * MIB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                                     host, 0, &cache->staging)) &&
        !vk_backend_create_buffer(ctx, 4u * MIB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, host, 0, &cache->staging)) {
        vk_textures_shutdown(cache, ctx);
        return 0;
    }

    /* Set 0 needs a valid binding even when all maps are native. Allocate
     * the 64 MiB compatibility image only if a tile is actually needed. */
    uint32_t side = cache->layout ? 1u : VK_RT_ATLAS_SIZE;
    if (!vk_backend_create_image(ctx, side, side, VK_FORMAT_R8G8B8A8_UNORM,
                                 VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                 VK_IMAGE_ASPECT_COLOR_BIT, &cache->atlas)) {
        vk_textures_shutdown(cache, ctx);
        return 0;
    }

    VkSamplerCreateInfo sci;
    memset(&sci, 0, sizeof(sci));
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (ctx->fn.CreateSampler(ctx->device, &sci, NULL, &cache->atlasSampler) != VK_SUCCESS) {
        vk_textures_shutdown(cache, ctx);
        return 0;
    }

    /* Initialize atlas to solid white and SHADER_READ_ONLY_OPTIMAL */
    VkCommandBuffer cmd = vk_backend_begin_oneshot(ctx);
    if (cmd != VK_NULL_HANDLE) {
        VkClearColorValue whiteClear = { { 1.0f, 1.0f, 1.0f, 1.0f } };
        VkImageSubresourceRange rng = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        vk_backend_cmd_transition_image(ctx, cmd, &cache->atlas,
                                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        ctx->fn.CmdClearColorImage(cmd, cache->atlas.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   &whiteClear, 1, &rng);
        vk_backend_cmd_transition_image(ctx, cmd, &cache->atlas,
                                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        if (!vk_backend_end_oneshot(ctx, cmd)) {
            vk_textures_shutdown(cache, ctx);
            return 0;
        }
    } else {
        vk_textures_shutdown(cache, ctx);
        return 0;
    }
    return 1;
}

int vk_textures_begin(vk_texture_cache_t* cache, vk_context_t* ctx, uint32_t level, int anisotropy)
{
    if (level != cache->levelRevision) {
        vk_clear_level(cache, ctx);
        cache->levelRevision = level;
    }
    return !cache->layout || vk_native_sampler(cache, ctx, anisotropy);
}

static void vk_atlas_resample_tile(const uint8_t* src, uint32_t sw, uint32_t sh, uint8_t* dstTile)
{
    if (sw == VK_RT_ATLAS_TILE && sh == VK_RT_ATLAS_TILE) {
        memcpy(dstTile, src, (size_t)VK_RT_ATLAS_TILE * VK_RT_ATLAS_TILE * 4u);
        return;
    }
    /* Preserve crisp 1997 texel edges by nearest-neighbor upscaling when source axis <= 128,
     * and wrapped bilinear downsampling only when source axis > 128 (e.g. 256 -> 128). */
    for (uint32_t y = 0; y < VK_RT_ATLAS_TILE; ++y) {
        uint32_t y0, y1;
        float ty;
        if (sh <= VK_RT_ATLAS_TILE) {
            y0 = (y * sh) / VK_RT_ATLAS_TILE;
            if (y0 >= sh) y0 = sh - 1u;
            y1 = y0;
            ty = 0.0f;
        } else {
            float fy = ((float)y + 0.5f) * (float)sh / (float)VK_RT_ATLAS_TILE - 0.5f;
            if (fy < 0.0f) {
                y0 = sh - 1u;
                y1 = 0u;
                ty = fy + 1.0f;
            } else {
                y0 = (uint32_t)fy;
                if (y0 >= sh) y0 = sh - 1u;
                y1 = (y0 + 1u) % sh;
                ty = fy - (float)y0;
            }
        }

        for (uint32_t x = 0; x < VK_RT_ATLAS_TILE; ++x) {
            uint32_t x0, x1;
            float tx;
            if (sw <= VK_RT_ATLAS_TILE) {
                x0 = (x * sw) / VK_RT_ATLAS_TILE;
                if (x0 >= sw) x0 = sw - 1u;
                x1 = x0;
                tx = 0.0f;
            } else {
                float fx = ((float)x + 0.5f) * (float)sw / (float)VK_RT_ATLAS_TILE - 0.5f;
                if (fx < 0.0f) {
                    x0 = sw - 1u;
                    x1 = 0u;
                    tx = fx + 1.0f;
                } else {
                    x0 = (uint32_t)fx;
                    if (x0 >= sw) x0 = sw - 1u;
                    x1 = (x0 + 1u) % sw;
                    tx = fx - (float)x0;
                }
            }

            const uint8_t* p00 = src + ((size_t)y0 * sw + x0) * 4u;
            const uint8_t* p10 = src + ((size_t)y0 * sw + x1) * 4u;
            const uint8_t* p01 = src + ((size_t)y1 * sw + x0) * 4u;
            const uint8_t* p11 = src + ((size_t)y1 * sw + x1) * 4u;

            uint8_t* out = dstTile + ((size_t)y * VK_RT_ATLAS_TILE + x) * 4u;
            for (int c = 0; c < 4; ++c) {
                float top = (float)p00[c] * (1.0f - tx) + (float)p10[c] * tx;
                float bot = (float)p01[c] * (1.0f - tx) + (float)p11[c] * tx;
                float v   = top * (1.0f - ty) + bot * ty + 0.5f;
                if (v < 0.0f) v = 0.0f;
                if (v > 255.0f) v = 255.0f;
                out[c] = (uint8_t)v;
            }
        }
    }
}

/* Initially every mip is TRANSFER_DST. Promote each completed level before
 * reading it for the next blit, then transition the entire chain together. */
static void vk_finish_mips(vk_context_t* ctx, VkCommandBuffer cmd, vk_image_t* img)
{
    int32_t w = (int32_t)img->width, h = (int32_t)img->height;
    VkImageMemoryBarrier barrier = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.image = img->image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = barrier.subresourceRange.layerCount = 1;
    for (uint32_t mip = 0; mip < img->mipLevels; ++mip) {
        barrier.subresourceRange.baseMipLevel = mip;
        ctx->fn.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                   0, 0, NULL, 0, NULL, 1, &barrier);
        if (mip + 1u == img->mipLevels) break;
        VkImageBlit blit = {0};
        blit.srcSubresource.aspectMask = blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.srcSubresource.layerCount = blit.dstSubresource.layerCount = 1;
        blit.srcSubresource.mipLevel = mip;
        blit.dstSubresource.mipLevel = mip + 1u;
        blit.srcOffsets[1].x = w;
        blit.srcOffsets[1].y = h;
        blit.srcOffsets[1].z = blit.dstOffsets[1].z = 1;
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
        blit.dstOffsets[1].x = w;
        blit.dstOffsets[1].y = h;
        ctx->fn.CmdBlitImage(cmd, img->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                             img->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
    }
    img->layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vk_backend_cmd_transition_image(ctx, cmd, img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                    VK_IMAGE_ASPECT_COLOR_BIT);
}

/* A failed submission must not expose cached handles whose descriptors
 * were never written. The next frame can upload the same pixels afresh. */
static int vk_abort_upload(vk_texture_cache_t* cache, vk_context_t* ctx, vk_texture_batch_t* batch)
{
    batch->bytes = batch->count = 0;
    vk_clear_level(cache, ctx);
    if (cache->atlas.width != 1u) cache->atlas.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return 0;
}

int vk_textures_flush(vk_texture_cache_t* cache, vk_context_t* ctx, vk_texture_batch_t* batch)
{
    if (!batch->count && cache->atlas.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) return 1;
    VkCommandBuffer cmd = vk_backend_begin_oneshot(ctx);
    if (!cmd) return vk_abort_upload(cache, ctx, batch);
    VkDescriptorImageInfo ready[VK_TEXTURE_BATCH];
    uint32_t first = 0, count = 0;
    for (uint32_t i = 0; i < batch->count; ++i) {
        uint32_t handle = batch->handles[i];
        const VkBufferImageCopy* region = &batch->regions[i];
        int native = (handle & VK_TEXTURE_NATIVE_BIT) != 0;
        uint32_t index = handle & ~VK_TEXTURE_NATIVE_BIT;
        vk_image_t* img = native ? &cache->images[index] : &cache->atlas;
        if (img->layout != VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
            vk_backend_cmd_transition_image(ctx, cmd, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                            VK_IMAGE_ASPECT_COLOR_BIT);
        ctx->fn.CmdCopyBufferToImage(cmd, cache->staging.buffer, img->image,
                                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, region);
        if (native && (uint32_t)region->imageOffset.y + region->imageExtent.height == img->height) {
            vk_finish_mips(ctx, cmd, img);
            /* Native handles are consecutive even in a mixed upload batch. */
            if (!count) first = index;
            ready[count].sampler = VK_NULL_HANDLE;
            ready[count].imageView = img->view;
            ready[count++].imageLayout = img->layout;
        }
    }
    if (cache->atlas.layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        vk_backend_cmd_transition_image(ctx, cmd, &cache->atlas, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                        VK_IMAGE_ASPECT_COLOR_BIT);
    if (!vk_backend_end_oneshot(ctx, cmd)) return vk_abort_upload(cache, ctx, batch);
    if (count) {
        VkWriteDescriptorSet write = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        write.dstSet = cache->set;
        write.dstBinding = 1;
        write.dstArrayElement = first;
        write.descriptorCount = count;
        write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        write.pImageInfo = ready;
        ctx->fn.UpdateDescriptorSets(ctx->device, 1, &write, 0, NULL);
    }
    ++cache->uploadBatches;
    if (cache->trace)
        fprintf(stderr, "vk-textures: level=%u batch=%u native=%u atlas=%u allocated=%llu upload=%llu aniso=%.0f atlasBytes=%llu\n",
                cache->levelRevision, cache->uploadBatches, cache->nativeCount, cache->atlasCount,
                (unsigned long long)cache->allocated, (unsigned long long)batch->bytes, cache->anisotropy,
                (unsigned long long)cache->atlas.allocationSize);
    batch->bytes = batch->count = 0;
    return 1;
}

static int vk_allocate_texture(vk_texture_cache_t* cache, vk_context_t* ctx, uint32_t w, uint32_t h)
{
    if (!cache->layout || cache->nativeCount >= VK_NATIVE_TEXTURE_COUNT ||
        w > ctx->caps.maxTextureDimension || h > ctx->caps.maxTextureDimension ||
        (VkDeviceSize)w * 4u > cache->staging.size) return 0;
    VkDeviceSize available = cache->budget - cache->allocated;
    if ((VkDeviceSize)w * 4u * h > available) return 0;
    uint32_t levels = 1;
    for (uint32_t side = w > h ? w : h; side > 1; side >>= 1) ++levels;
    vk_image_t* img = &cache->images[cache->nativeCount];
    if (!vk_backend_create_mip_image(ctx, w, h, levels, VK_FORMAT_R8G8B8A8_UNORM,
                                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, available, img))
        return 0;
    cache->allocated += img->allocationSize;
    return 1;
}

static int vk_stage_texture(vk_texture_cache_t* cache, vk_context_t* ctx, vk_texture_batch_t* batch,
                            uint32_t handle, const uint8_t* pixels, uint32_t w, uint32_t h, int pack)
{
    int native = (handle & VK_TEXTURE_NATIVE_BIT) != 0;
    uint32_t width = native ? w : VK_RT_ATLAS_TILE;
    uint32_t height = native ? h : VK_RT_ATLAS_TILE;
    size_t stride = (size_t)width * 4u;
    for (uint32_t y = 0; y < height; ) {
        uint32_t rows = height - y;
        /* Keep individual copies intact whenever they fit in one submission. */
        if (batch->count == VK_TEXTURE_BATCH || batch->bytes + rows * stride > cache->staging.size) {
            if (!vk_textures_flush(cache, ctx, batch)) return 0;
        }
        if (rows * stride > cache->staging.size)
            rows = (uint32_t)(cache->staging.size / stride);

        uint8_t* dst = (uint8_t*)cache->staging.mapped + batch->bytes;
        VkBufferImageCopy* copy = &batch->regions[batch->count];
        memset(copy, 0, sizeof(*copy));
        copy->bufferOffset = batch->bytes;
        copy->imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copy->imageSubresource.layerCount = 1;
        copy->imageExtent.width = width;
        copy->imageExtent.height = rows;
        copy->imageExtent.depth = 1;
        if (native) {
            memcpy(dst, pixels + y * stride, rows * stride);
            copy->imageOffset.y = (int32_t)y;
        } else {
            if (pack && (w != width || h != height)) {
                jkgm_write_atlas_tile(dst, pixels, w, h, 1);
            } else {
                vk_atlas_resample_tile(pixels, w, h, dst);
            }
            copy->imageOffset.x = (int32_t)((handle % VK_RT_ATLAS_GRID) * width);
            copy->imageOffset.y = (int32_t)((handle / VK_RT_ATLAS_GRID) * height);
        }
        batch->handles[batch->count++] = handle;
        batch->bytes += rows * stride;
        y += rows;
    }
    return 1;
}

int vk_textures_resolve(vk_texture_cache_t* cache, vk_context_t* ctx, vk_texture_batch_t* batch,
                         const std3D_sceneMaterial_t* material, int emission, uint32_t* handle)
{
    const uint8_t* pixels = emission ? material->cpuEmissiveRgba : material->cpuAlbedoRgba;
    int ownSize = emission && (material->cpuEmissiveW || material->cpuEmissiveH);
    uint32_t w = ownSize ? material->cpuEmissiveW : material->cpuAlbedoW;
    uint32_t h = ownSize ? material->cpuEmissiveH : material->cpuAlbedoH;
    *handle = VK_RT_ATLAS_INVALID;
    if (!pixels || !w || !h || w > INT32_MAX || h > INT32_MAX || (size_t)w > SIZE_MAX / 4u / h)
        return 1;
    uintptr_t key = (uintptr_t)pixels;
    uint32_t start = (uint32_t)((key >> 4) ^ (key >> 16) ^ (key >> 28));
    for (uint32_t probe = 0; probe < VK_TEXTURE_SLOTS; ++probe) {
        vk_texture_slot_t* slot = &cache->slots[(start + probe) & (VK_TEXTURE_SLOTS - 1u)];
        if (slot->pixels) {
            if (slot->pixels != pixels || slot->width != w || slot->height != h) continue;
            *handle = slot->handle;
            return 1;
        }
        int reduced = (material->cpuAtlasMask & (1u << emission)) != 0;
        int pack = (material->flags & STD3D_MAT_FLAG_JKGM_ATLAS) != 0;
        if (!reduced && vk_allocate_texture(cache, ctx, w, h)) {
            *handle = VK_TEXTURE_NATIVE_BIT | cache->nativeCount++;
        } else if (cache->atlasCount < VK_RT_ATLAS_MAX_TILES) {
            if (cache->atlas.width == 1u) {
                vk_image_t atlas;
                if (!vk_backend_create_image(ctx, VK_RT_ATLAS_SIZE, VK_RT_ATLAS_SIZE, VK_FORMAT_R8G8B8A8_UNORM,
                                             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                             VK_IMAGE_ASPECT_COLOR_BIT, &atlas))
                    return vk_abort_upload(cache, ctx, batch);
                /* Set 0 is rewritten every frame, after the texture uploads. */
                vk_backend_destroy_image(ctx, &cache->atlas);
                cache->atlas = atlas;
            }
            *handle = cache->atlasCount++;
        } else {
            return 1;
        }
        if (!vk_stage_texture(cache, ctx, batch, *handle, pixels, w, h, pack)) return 0;
        slot->pixels = pixels;
        slot->width = w;
        slot->height = h;
        slot->handle = *handle;
        if (cache->trace)
            fprintf(stderr, "vk-textures: map=%u pack=%d glow=%d src=%ux%u reduced=%d native=%d levels=%u\n",
                    *handle, pack, emission, w, h, reduced, !!(*handle & VK_TEXTURE_NATIVE_BIT),
                    (*handle & VK_TEXTURE_NATIVE_BIT) ? cache->images[*handle & ~VK_TEXTURE_NATIVE_BIT].mipLevels : 1u);
        return 1;
    }
    return 1;
}
