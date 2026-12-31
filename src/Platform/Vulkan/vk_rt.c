/*
 * OpenJKDF2 Phase 3 — Cross-Vendor Hardware Ray Tracing Acceleration Structure Manager.
 * SPDX-License-Identifier: 0BSD
 */
#include "vk_rt.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static float vk_u32_to_f32_bits(uint32_t u)
{
    float f = 0.0f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

static VkDeviceAddress vk_align_up(VkDeviceAddress addr, VkDeviceSize align)
{
    if (align <= 1) return addr;
    return (addr + (align - 1)) & ~(align - 1);
}

static int vk_tri_is_non_opaque(const std3D_sceneFrame_t* scene, const std3D_sceneTri_t* tri)
{
    if (!tri) return 0;
    if ((tri->surfaceFlags & STD3D_SURF_FLAG_ALPHA_TEST) != 0u) return 1;
    if ((tri->surfaceFlags & STD3D_SURF_FLAG_SABER_BLADE) == 0u &&
        scene && scene->materials && tri->matId < scene->materialCount &&
        scene->materials[tri->matId].albedoFactor[3] == 0.0f) {
        return 1;
    }
    return 0;
}

/* Hash every position in BLAS order, directly from CPU memory. Avoid reading
 * the mapped upload buffer, which can be write-combined on discrete GPUs. */
static uint64_t vk_hash_triangle(uint64_t h, const std3D_sceneFrame_t* scene,
                                 const std3D_sceneTri_t* tri, int useOmm)
{
    for (int v = 0; v < 3; ++v) {
        uint32_t pos[3];
        memcpy(pos, tri->v[v].pos, sizeof(pos));
        for (int i = 0; i < 3; ++i)
            h = (h ^ pos[i]) * 1099511628211ull;
    }
    if (useOmm)
        h = (h ^ (uint64_t)(vk_tri_is_non_opaque(scene, tri) ? 1u : 0u)) * 1099511628211ull;
    return h;
}

static int vk_ensure_host_buffer(vk_context_t* ctx, vk_buffer_t* buf, VkDeviceSize needed,
                                 VkBufferUsageFlags usage, int needBDA)
{
    if (needed == 0) needed = 256;
    if (buf->buffer != VK_NULL_HANDLE && buf->size >= needed) {
        return 1;
    }
    vk_backend_destroy_buffer(ctx, buf);
    VkDeviceSize allocSize = needed + (needed / 4u);
    if (allocSize < 256u) allocSize = 256u;
    return vk_backend_create_buffer(ctx, allocSize, usage,
                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                    needBDA, buf);
}

static int vk_ensure_device_buffer(vk_context_t* ctx, vk_buffer_t* buf, VkDeviceSize needed,
                                   VkBufferUsageFlags usage, int needBDA)
{
    if (needed == 0) needed = 256;
    if (buf->buffer != VK_NULL_HANDLE && buf->size >= needed) {
        return 1;
    }
    vk_backend_destroy_buffer(ctx, buf);
    return vk_backend_create_buffer(ctx, needed, usage,
                                    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, needBDA, buf);
}

static void vk_destroy_as(vk_context_t* ctx, vk_accel_struct_t* as)
{
    if (!ctx || !as) return;
    if (as->handle != VK_NULL_HANDLE && ctx->fn.DestroyAccelerationStructureKHR) {
        ctx->fn.DestroyAccelerationStructureKHR(ctx->device, as->handle, NULL);
    }
    vk_backend_destroy_buffer(ctx, &as->storage);
    memset(as, 0, sizeof(*as));
}

static void vk_destroy_omm(vk_context_t* ctx, vk_omm_t* omm)
{
    if (!ctx || !omm) return;
    if (omm->handle != VK_NULL_HANDLE && ctx->fn.DestroyMicromapEXT) {
        ctx->fn.DestroyMicromapEXT(ctx->device, omm->handle, NULL);
    }
    vk_backend_destroy_buffer(ctx, &omm->storage);
    vk_backend_destroy_buffer(ctx, &omm->indexBuf);
    memset(omm, 0, sizeof(*omm));
}

// Added: use one partition rule for shader indices, ray geometry and cutout masks.
// Saber blades remain in the world set even when attached to a POV weapon.
typedef enum vk_tri_group_t {
    VK_TRI_STATIC, VK_TRI_DYNAMIC, VK_TRI_POV
} vk_tri_group_t;

static vk_tri_group_t vk_triangle_group(uint32_t flags)
{
    if ((flags & STD3D_SURF_FLAG_POV_MODEL) && !(flags & STD3D_SURF_FLAG_SABER_BLADE))
        return VK_TRI_POV;
    return (flags & STD3D_SURF_FLAG_DYNAMIC_3DO) ? VK_TRI_DYNAMIC : VK_TRI_STATIC;
}

// Added: upload buffers can be uncached. Read positions from the original
// scene in the same stable order as the partitioned triangle buffer.
static int vk_pack_blas_positions(vk_context_t* ctx, const std3D_sceneFrame_t* scene,
                                  vk_tri_group_t group, uint32_t count, vk_buffer_t* positions)
{
    VkBufferUsageFlags usage = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                               VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    if (!vk_ensure_host_buffer(ctx, positions, (VkDeviceSize)count * 9u * sizeof(float), usage, 1))
        return 0;
    float* dst = (float*)positions->mapped;
    for (uint32_t i = 0; i < scene->triCount; ++i) {
        const std3D_sceneTri_t* tri = &scene->tris[i];
        if (vk_triangle_group(tri->surfaceFlags) != group) continue;
        for (int v = 0; v < 3; ++v) {
            memcpy(dst, tri->v[v].pos, 3u * sizeof(float));
            dst += 3;
        }
    }
    return 1;
}

static int vk_build_static_omm(vk_rt_scene_t* rt, vk_context_t* ctx,
                               const std3D_sceneFrame_t* scene, uint32_t triCount,
                               uint32_t alphaTestCount)
{
    vk_destroy_omm(ctx, &rt->staticOmm);
    if (!ctx->caps.hasOpacityMicromap || alphaTestCount == 0 || triCount == 0) return 0;
    if (!ctx->fn.GetMicromapBuildSizesEXT || !ctx->fn.CreateMicromapEXT || !ctx->fn.CmdBuildMicromapsEXT) {
        return 0;
    }

    /* Each subdivision-0 entry starts at a byte offset. A vertex average
     * cannot determine texture coverage. Keep cutouts in the 4-state
     * unknown-opaque state for per-hit shader testing. */
    uint32_t dataBytes = alphaTestCount;
    if (dataBytes < 16u) dataBytes = 16u;

    vk_buffer_t dataBuf, triArrayBuf;
    memset(&dataBuf, 0, sizeof(dataBuf));
    memset(&triArrayBuf, 0, sizeof(triArrayBuf));

    VkBufferUsageFlags ommInputUsage = VK_BUFFER_USAGE_MICROMAP_BUILD_INPUT_READ_ONLY_BIT_EXT |
                                       VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

    if (!vk_backend_create_buffer(ctx, dataBytes, ommInputUsage,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                  1, &dataBuf) ||
        !vk_backend_create_buffer(ctx, (VkDeviceSize)alphaTestCount * sizeof(VkMicromapTriangleEXT),
                                  ommInputUsage,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                  1, &triArrayBuf) ||
        !vk_backend_create_buffer(ctx, (VkDeviceSize)triCount * sizeof(int32_t),
                                  VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                                  VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                  1, &rt->staticOmm.indexBuf)) {
        vk_backend_destroy_buffer(ctx, &dataBuf);
        vk_backend_destroy_buffer(ctx, &triArrayBuf);
        vk_destroy_omm(ctx, &rt->staticOmm);
        return 0;
    }

    uint8_t* bits = (uint8_t*)dataBuf.mapped;
    memset(bits, 0, dataBytes);
    VkMicromapTriangleEXT* ommTris = (VkMicromapTriangleEXT*)triArrayBuf.mapped;
    int32_t* idxMap = (int32_t*)rt->staticOmm.indexBuf.mapped;

    uint32_t alphaIdx = 0;
    uint32_t staticIdx = 0;
    for (uint32_t i = 0; i < scene->triCount; ++i) {
        const std3D_sceneTri_t* tri = &scene->tris[i];
        if (vk_triangle_group(tri->surfaceFlags) != VK_TRI_STATIC) continue;
        if (vk_tri_is_non_opaque(scene, tri) && alphaIdx < alphaTestCount) {
            bits[alphaIdx] = 3u; /* 0b11 = unknown opaque */
            ommTris[alphaIdx].dataOffset = alphaIdx;
            ommTris[alphaIdx].subdivisionLevel = 0;
            ommTris[alphaIdx].format = (uint16_t)VK_OPACITY_MICROMAP_FORMAT_4_STATE_EXT;
            idxMap[staticIdx] = (int32_t)alphaIdx;
            alphaIdx++;
        } else {
            idxMap[staticIdx] = (int32_t)VK_OPACITY_MICROMAP_SPECIAL_INDEX_FULLY_OPAQUE_EXT;
        }
        staticIdx++;
    }

    VkMicromapUsageEXT usage;
    usage.count = alphaTestCount;
    usage.subdivisionLevel = 0;
    usage.format = VK_OPACITY_MICROMAP_FORMAT_4_STATE_EXT;

    VkMicromapBuildInfoEXT buildInfo;
    memset(&buildInfo, 0, sizeof(buildInfo));
    buildInfo.sType = VK_STRUCTURE_TYPE_MICROMAP_BUILD_INFO_EXT;
    buildInfo.type = VK_MICROMAP_TYPE_OPACITY_MICROMAP_EXT;
    buildInfo.flags = VK_BUILD_MICROMAP_PREFER_FAST_TRACE_BIT_EXT;
    buildInfo.mode = VK_BUILD_MICROMAP_MODE_BUILD_EXT;
    buildInfo.usageCountsCount = 1;
    buildInfo.pUsageCounts = &usage;
    buildInfo.data.deviceAddress = dataBuf.deviceAddress;
    buildInfo.triangleArray.deviceAddress = triArrayBuf.deviceAddress;
    buildInfo.triangleArrayStride = sizeof(VkMicromapTriangleEXT);

    VkMicromapBuildSizesInfoEXT sizes;
    memset(&sizes, 0, sizeof(sizes));
    sizes.sType = VK_STRUCTURE_TYPE_MICROMAP_BUILD_SIZES_INFO_EXT;
    ctx->fn.GetMicromapBuildSizesEXT(ctx->device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
                                     &buildInfo, &sizes);

    VkDeviceSize align = ctx->caps.minAsScratchAlignment ? ctx->caps.minAsScratchAlignment : 256u;
    if (!vk_backend_create_buffer(ctx, sizes.micromapSize, VK_BUFFER_USAGE_MICROMAP_STORAGE_BIT_EXT,
                                  VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, &rt->staticOmm.storage) ||
        !vk_ensure_device_buffer(ctx, &rt->scratchBuf, sizes.buildScratchSize + align,
                                 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, 1)) {
        vk_backend_destroy_buffer(ctx, &dataBuf);
        vk_backend_destroy_buffer(ctx, &triArrayBuf);
        vk_destroy_omm(ctx, &rt->staticOmm);
        return 0;
    }

    VkMicromapCreateInfoEXT mci;
    memset(&mci, 0, sizeof(mci));
    mci.sType = VK_STRUCTURE_TYPE_MICROMAP_CREATE_INFO_EXT;
    mci.buffer = rt->staticOmm.storage.buffer;
    mci.offset = 0;
    mci.size = sizes.micromapSize;
    mci.type = VK_MICROMAP_TYPE_OPACITY_MICROMAP_EXT;

    if (ctx->fn.CreateMicromapEXT(ctx->device, &mci, NULL, &rt->staticOmm.handle) != VK_SUCCESS) {
        vk_backend_destroy_buffer(ctx, &dataBuf);
        vk_backend_destroy_buffer(ctx, &triArrayBuf);
        vk_destroy_omm(ctx, &rt->staticOmm);
        return 0;
    }

    buildInfo.dstMicromap = rt->staticOmm.handle;
    buildInfo.scratchData.deviceAddress = vk_align_up(rt->scratchBuf.deviceAddress, align);

    VkCommandBuffer cmd = vk_backend_begin_oneshot(ctx);
    int ok = 0;
    if (cmd != VK_NULL_HANDLE) {
        ctx->fn.CmdBuildMicromapsEXT(cmd, 1, &buildInfo);
        VkMemoryBarrier mb;
        memset(&mb, 0, sizeof(mb));
        mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_MEMORY_READ_BIT;
        ctx->fn.CmdPipelineBarrier(cmd,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
            VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
            0, 1, &mb, 0, NULL, 0, NULL);
        ok = vk_backend_end_oneshot(ctx, cmd);
    }

    vk_backend_destroy_buffer(ctx, &dataBuf);
    vk_backend_destroy_buffer(ctx, &triArrayBuf);

    if (!ok) {
        vk_destroy_omm(ctx, &rt->staticOmm);
        return 0;
    }
    rt->staticOmm.triCount = alphaTestCount;
    return 1;
}

static int vk_build_blas(vk_rt_scene_t* rt, vk_context_t* ctx,
                         const vk_buffer_t* posBuf, uint32_t triCount,
                         int preferFastTrace, const vk_omm_t* omm,
                         vk_accel_struct_t* outBlas)
{
    if (!ctx || !posBuf || triCount == 0 || !outBlas) return 0;
    vk_destroy_as(ctx, outBlas);

    VkAccelerationStructureTrianglesOpacityMicromapEXT ommLink;
    VkMicromapUsageEXT ommUsage;
    memset(&ommLink, 0, sizeof(ommLink));
    memset(&ommUsage, 0, sizeof(ommUsage));

    VkAccelerationStructureGeometryTrianglesDataKHR triData;
    memset(&triData, 0, sizeof(triData));
    triData.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
    triData.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    triData.vertexData.deviceAddress = posBuf->deviceAddress;
    triData.vertexStride = sizeof(float) * 3u;
    triData.maxVertex = triCount * 3u - 1u;
    triData.indexType = VK_INDEX_TYPE_NONE_KHR;

    if (omm && omm->handle != VK_NULL_HANDLE && omm->triCount > 0) {
        ommUsage.count = omm->triCount;
        ommUsage.subdivisionLevel = 0;
        ommUsage.format = VK_OPACITY_MICROMAP_FORMAT_4_STATE_EXT;

        ommLink.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_TRIANGLES_OPACITY_MICROMAP_EXT;
        ommLink.indexType = VK_INDEX_TYPE_UINT32;
        ommLink.indexBuffer.deviceAddress = omm->indexBuf.deviceAddress;
        ommLink.indexStride = sizeof(int32_t);
        ommLink.baseTriangle = 0;
        ommLink.usageCountsCount = 1;
        ommLink.pUsageCounts = &ommUsage;
        ommLink.micromap = omm->handle;
        triData.pNext = &ommLink;
    }

    VkAccelerationStructureGeometryKHR geom;
    memset(&geom, 0, sizeof(geom));
    geom.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    geom.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
    /* Unknown coverage must reach the ray-query candidate shader. */
    geom.flags = 0;
    geom.geometry.triangles = triData;

    VkAccelerationStructureBuildGeometryInfoKHR bgi;
    memset(&bgi, 0, sizeof(bgi));
    bgi.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    bgi.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    bgi.flags = preferFastTrace ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR
                                : VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
    bgi.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    bgi.geometryCount = 1;
    bgi.pGeometries = &geom;

    VkAccelerationStructureBuildSizesInfoKHR sizes;
    memset(&sizes, 0, sizeof(sizes));
    sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    ctx->fn.GetAccelerationStructureBuildSizesKHR(
        ctx->device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
        &bgi, &triCount, &sizes);

    VkDeviceSize align = ctx->caps.minAsScratchAlignment ? ctx->caps.minAsScratchAlignment : 256u;
    if (!vk_backend_create_buffer(ctx, sizes.accelerationStructureSize,
                                  VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
                                  VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                                  VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 1, &outBlas->storage) ||
        !vk_ensure_device_buffer(ctx, &rt->scratchBuf, sizes.buildScratchSize + align,
                                 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, 1)) {
        vk_destroy_as(ctx, outBlas);
        return 0;
    }

    VkAccelerationStructureCreateInfoKHR asci;
    memset(&asci, 0, sizeof(asci));
    asci.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
    asci.buffer = outBlas->storage.buffer;
    asci.offset = 0;
    asci.size = sizes.accelerationStructureSize;
    asci.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;

    if (ctx->fn.CreateAccelerationStructureKHR(ctx->device, &asci, NULL, &outBlas->handle) != VK_SUCCESS) {
        vk_destroy_as(ctx, outBlas);
        return 0;
    }

    bgi.dstAccelerationStructure = outBlas->handle;
    bgi.scratchData.deviceAddress = vk_align_up(rt->scratchBuf.deviceAddress, align);

    VkAccelerationStructureBuildRangeInfoKHR range;
    memset(&range, 0, sizeof(range));
    range.primitiveCount = triCount;
    const VkAccelerationStructureBuildRangeInfoKHR* pRange = &range;

    VkCommandBuffer cmd = vk_backend_begin_oneshot(ctx);
    if (cmd == VK_NULL_HANDLE) {
        vk_destroy_as(ctx, outBlas);
        return 0;
    }

    ctx->fn.CmdBuildAccelerationStructuresKHR(cmd, 1, &bgi, &pRange);

    VkMemoryBarrier mb;
    memset(&mb, 0, sizeof(mb));
    mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    mb.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
    ctx->fn.CmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
        VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
        0, 1, &mb, 0, NULL, 0, NULL);

    if (!vk_backend_end_oneshot(ctx, cmd)) {
        vk_destroy_as(ctx, outBlas);
        return 0;
    }

    VkAccelerationStructureDeviceAddressInfoKHR adai;
    memset(&adai, 0, sizeof(adai));
    adai.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
    adai.accelerationStructure = outBlas->handle;
    outBlas->deviceAddress = ctx->fn.GetAccelerationStructureDeviceAddressKHR(ctx->device, &adai);
    outBlas->primitiveCount = triCount;
    return 1;
}

static int vk_build_tlas(vk_rt_scene_t* rt, vk_context_t* ctx,
                         uint32_t staticTriCount, uint32_t dynamicWorldTriCount)
{
    vk_destroy_as(ctx, &rt->tlas);

    VkAccelerationStructureInstanceKHR instances[3];
    uint32_t instCount = 0;
    memset(instances, 0, sizeof(instances));

    if (rt->staticBlas.handle != VK_NULL_HANDLE && rt->staticBlas.primitiveCount > 0) {
        VkAccelerationStructureInstanceKHR* inst = &instances[instCount++];
        inst->transform.matrix[0][0] = 1.0f;
        inst->transform.matrix[1][1] = 1.0f;
        inst->transform.matrix[2][2] = 1.0f;
        inst->instanceCustomIndex = 0;
        inst->mask = 0x01;
        inst->instanceShaderBindingTableRecordOffset = 0;
        inst->flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        inst->accelerationStructureReference = rt->staticBlas.deviceAddress;
    }
    if (rt->dynamicBlas.handle != VK_NULL_HANDLE && rt->dynamicBlas.primitiveCount > 0) {
        VkAccelerationStructureInstanceKHR* inst = &instances[instCount++];
        inst->transform.matrix[0][0] = 1.0f;
        inst->transform.matrix[1][1] = 1.0f;
        inst->transform.matrix[2][2] = 1.0f;
        inst->instanceCustomIndex = staticTriCount & 0x00FFFFFFu;
        inst->mask = 0x01;
        inst->instanceShaderBindingTableRecordOffset = 0;
        inst->flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        inst->accelerationStructureReference = rt->dynamicBlas.deviceAddress;
    }
    if (rt->povBlas.handle != VK_NULL_HANDLE && rt->povBlas.primitiveCount > 0) {
        VkAccelerationStructureInstanceKHR* inst = &instances[instCount++];
        inst->transform.matrix[0][0] = 1.0f;
        inst->transform.matrix[1][1] = 1.0f;
        inst->transform.matrix[2][2] = 1.0f;
        inst->instanceCustomIndex = (staticTriCount + dynamicWorldTriCount) & 0x00FFFFFFu;
        /* Mask 0x02: visible to primary camera rays (0x03), invisible to shadow/AO/reflection/GI rays (0x01) */
        inst->mask = 0x02;
        inst->instanceShaderBindingTableRecordOffset = 0;
        inst->flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        inst->accelerationStructureReference = rt->povBlas.deviceAddress;
    }

    if (instCount == 0) {
        return 0;
    }

    VkDeviceSize instBytes = (VkDeviceSize)instCount * sizeof(VkAccelerationStructureInstanceKHR);
    if (!vk_ensure_host_buffer(ctx, &rt->instanceBuf, instBytes,
                               VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                               VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, 1)) {
        return 0;
    }
    memcpy(rt->instanceBuf.mapped, instances, (size_t)instBytes);

    VkAccelerationStructureGeometryInstancesDataKHR instData;
    memset(&instData, 0, sizeof(instData));
    instData.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    instData.arrayOfPointers = VK_FALSE;
    instData.data.deviceAddress = rt->instanceBuf.deviceAddress;

    VkAccelerationStructureGeometryKHR geom;
    memset(&geom, 0, sizeof(geom));
    geom.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    geom.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    geom.geometry.instances = instData;

    VkAccelerationStructureBuildGeometryInfoKHR bgi;
    memset(&bgi, 0, sizeof(bgi));
    bgi.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    bgi.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    bgi.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
    bgi.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    bgi.geometryCount = 1;
    bgi.pGeometries = &geom;

    VkAccelerationStructureBuildSizesInfoKHR sizes;
    memset(&sizes, 0, sizeof(sizes));
    sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    ctx->fn.GetAccelerationStructureBuildSizesKHR(
        ctx->device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
        &bgi, &instCount, &sizes);

    VkDeviceSize align = ctx->caps.minAsScratchAlignment ? ctx->caps.minAsScratchAlignment : 256u;
    if (!vk_backend_create_buffer(ctx, sizes.accelerationStructureSize,
                                  VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
                                  VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                                  VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 1, &rt->tlas.storage) ||
        !vk_ensure_device_buffer(ctx, &rt->scratchBuf, sizes.buildScratchSize + align,
                                 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, 1)) {
        vk_destroy_as(ctx, &rt->tlas);
        return 0;
    }

    VkAccelerationStructureCreateInfoKHR asci;
    memset(&asci, 0, sizeof(asci));
    asci.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
    asci.buffer = rt->tlas.storage.buffer;
    asci.offset = 0;
    asci.size = sizes.accelerationStructureSize;
    asci.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;

    if (ctx->fn.CreateAccelerationStructureKHR(ctx->device, &asci, NULL, &rt->tlas.handle) != VK_SUCCESS) {
        vk_destroy_as(ctx, &rt->tlas);
        return 0;
    }

    bgi.dstAccelerationStructure = rt->tlas.handle;
    bgi.scratchData.deviceAddress = vk_align_up(rt->scratchBuf.deviceAddress, align);

    VkAccelerationStructureBuildRangeInfoKHR range;
    memset(&range, 0, sizeof(range));
    range.primitiveCount = instCount;
    const VkAccelerationStructureBuildRangeInfoKHR* pRange = &range;

    VkCommandBuffer cmd = vk_backend_begin_oneshot(ctx);
    if (cmd == VK_NULL_HANDLE) {
        vk_destroy_as(ctx, &rt->tlas);
        return 0;
    }

    ctx->fn.CmdBuildAccelerationStructuresKHR(cmd, 1, &bgi, &pRange);

    VkMemoryBarrier mb;
    memset(&mb, 0, sizeof(mb));
    mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    mb.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_SHADER_READ_BIT;
    ctx->fn.CmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0, 1, &mb, 0, NULL, 0, NULL);

    if (!vk_backend_end_oneshot(ctx, cmd)) {
        vk_destroy_as(ctx, &rt->tlas);
        return 0;
    }

    VkAccelerationStructureDeviceAddressInfoKHR adai;
    memset(&adai, 0, sizeof(adai));
    adai.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
    adai.accelerationStructure = rt->tlas.handle;
    rt->tlas.deviceAddress = ctx->fn.GetAccelerationStructureDeviceAddressKHR(ctx->device, &adai);
    rt->tlas.primitiveCount = instCount;
    return 1;
}

static void vk_pack_gpu_tri(const std3D_sceneTri_t* src, vk_gpu_tri_t* dst)
{
    dst->v0[0] = src->v[0].pos[0]; dst->v0[1] = src->v[0].pos[1]; dst->v0[2] = src->v[0].pos[2]; dst->v0[3] = src->v[0].uv[0];
    dst->v1[0] = src->v[1].pos[0]; dst->v1[1] = src->v[1].pos[1]; dst->v1[2] = src->v[1].pos[2]; dst->v1[3] = src->v[1].uv[0];
    dst->v2[0] = src->v[2].pos[0]; dst->v2[1] = src->v[2].pos[1]; dst->v2[2] = src->v[2].pos[2]; dst->v2[3] = src->v[2].uv[0];

    dst->pv0[0] = src->v[0].prevPos[0]; dst->pv0[1] = src->v[0].prevPos[1]; dst->pv0[2] = src->v[0].prevPos[2]; dst->pv0[3] = src->v[0].uv[1];
    dst->pv1[0] = src->v[1].prevPos[0]; dst->pv1[1] = src->v[1].prevPos[1]; dst->pv1[2] = src->v[1].prevPos[2]; dst->pv1[3] = src->v[1].uv[1];
    dst->pv2[0] = src->v[2].prevPos[0]; dst->pv2[1] = src->v[2].prevPos[1]; dst->pv2[2] = src->v[2].prevPos[2]; dst->pv2[3] = src->v[2].uv[1];

    dst->n0[0] = src->v[0].normal[0]; dst->n0[1] = src->v[0].normal[1]; dst->n0[2] = src->v[0].normal[2]; dst->n0[3] = vk_u32_to_f32_bits(src->matId);
    dst->n1[0] = src->v[1].normal[0]; dst->n1[1] = src->v[1].normal[1]; dst->n1[2] = src->v[1].normal[2]; dst->n1[3] = vk_u32_to_f32_bits(src->surfaceFlags);
    dst->n2[0] = src->v[2].normal[0]; dst->n2[1] = src->v[2].normal[1]; dst->n2[2] = src->v[2].normal[2]; dst->n2[3] = (float)src->sectorId;

    memcpy(dst->c0, src->v[0].colorRGBA, sizeof(float) * 4u);
    memcpy(dst->c1, src->v[1].colorRGBA, sizeof(float) * 4u);
    memcpy(dst->c2, src->v[2].colorRGBA, sizeof(float) * 4u);

    dst->emissive[0] = (src->v[0].emissiveRGB[0] + src->v[1].emissiveRGB[0] + src->v[2].emissiveRGB[0]) * (1.0f / 3.0f);
    dst->emissive[1] = (src->v[0].emissiveRGB[1] + src->v[1].emissiveRGB[1] + src->v[2].emissiveRGB[1]) * (1.0f / 3.0f);
    dst->emissive[2] = (src->v[0].emissiveRGB[2] + src->v[1].emissiveRGB[2] + src->v[2].emissiveRGB[2]) * (1.0f / 3.0f);
    dst->emissive[3] = (float)src->objectId;
}

static void vk_pack_raster_verts(const std3D_sceneTri_t* src, vk_raster_vertex_t* out3)
{
    for (int k = 0; k < 3; ++k) {
        memcpy(out3[k].pos, src->v[k].pos, sizeof(float) * 3u);
        memcpy(out3[k].prevPos, src->v[k].prevPos, sizeof(float) * 3u);
        memcpy(out3[k].normal, src->v[k].normal, sizeof(float) * 3u);
        memcpy(out3[k].uv, src->v[k].uv, sizeof(float) * 2u);
        memcpy(out3[k].color, src->v[k].colorRGBA, sizeof(float) * 4u);
        out3[k].emissive[0] = src->v[k].emissiveRGB[0];
        out3[k].emissive[1] = src->v[k].emissiveRGB[1];
        out3[k].emissive[2] = src->v[k].emissiveRGB[2];
        out3[k].emissive[3] = 0.0f;
        out3[k].matId = src->matId;
        out3[k].surfaceFlags = src->surfaceFlags;
    }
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

static int vk_atlas_flush_batch(vk_rt_scene_t* rt, vk_context_t* ctx,
                                const VkBufferImageCopy* regions, uint32_t count)
{
    if (count == 0 || !rt || !ctx) return 1;
    VkCommandBuffer cmd = vk_backend_begin_oneshot(ctx);
    if (cmd == VK_NULL_HANDLE) return 0;

    vk_backend_cmd_transition_image(ctx, cmd, &rt->albedoAtlasImg,
                                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
    ctx->fn.CmdCopyBufferToImage(cmd, rt->atlasStagingBuf.buffer, rt->albedoAtlasImg.image,
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, count, regions);
    vk_backend_cmd_transition_image(ctx, cmd, &rt->albedoAtlasImg,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
    return vk_backend_end_oneshot(ctx, cmd);
}

int vk_rt_init(vk_rt_scene_t* rt, vk_context_t* ctx)
{
    if (!rt || !ctx) return 0;
    memset(rt, 0, sizeof(*rt));

    rt->stats.hwRtAvailable = (ctx->caps.hasAccelStruct && ctx->caps.hasRayQuery &&
                               ctx->fn.CreateAccelerationStructureKHR &&
                               ctx->fn.GetAccelerationStructureBuildSizesKHR &&
                               ctx->fn.GetAccelerationStructureDeviceAddressKHR &&
                               ctx->fn.CmdBuildAccelerationStructuresKHR) ? 1 : 0;
    rt->stats.rtPipelineAvailable = ctx->caps.hasRayTracingPipeline;

    /* vk_rt_update_scene allocates SSBOs, including placeholders for empty scenes. */
    /* 4096x4096 RGBA8 atlas of 1024 128x128 tiles. */
    if (!vk_backend_create_image(ctx, VK_RT_ATLAS_SIZE, VK_RT_ATLAS_SIZE, VK_FORMAT_R8G8B8A8_UNORM,
                                 VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                 VK_IMAGE_ASPECT_COLOR_BIT, &rt->albedoAtlasImg)) {
        vk_rt_shutdown(rt, ctx);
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
    if (ctx->fn.CreateSampler(ctx->device, &sci, NULL, &rt->albedoAtlasSampler) != VK_SUCCESS) {
        vk_rt_shutdown(rt, ctx);
        return 0;
    }

    /* Staging buffer for batched 128x128 RGBA tile uploads (up to 64 tiles = 4 MiB per batch) */
    if (!vk_backend_create_buffer(ctx, (VkDeviceSize)64u * VK_RT_ATLAS_TILE * VK_RT_ATLAS_TILE * 4u,
                                  VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                  0, &rt->atlasStagingBuf)) {
        vk_rt_shutdown(rt, ctx);
        return 0;
    }

    /* Initialize atlas to solid white and SHADER_READ_ONLY_OPTIMAL */
    VkCommandBuffer cmd = vk_backend_begin_oneshot(ctx);
    if (cmd != VK_NULL_HANDLE) {
        VkClearColorValue whiteClear = { { 1.0f, 1.0f, 1.0f, 1.0f } };
        VkImageSubresourceRange rng = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        vk_backend_cmd_transition_image(ctx, cmd, &rt->albedoAtlasImg,
                                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        ctx->fn.CmdClearColorImage(cmd, rt->albedoAtlasImg.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   &whiteClear, 1, &rng);
        vk_backend_cmd_transition_image(ctx, cmd, &rt->albedoAtlasImg,
                                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        if (!vk_backend_end_oneshot(ctx, cmd)) {
            vk_rt_shutdown(rt, ctx);
            return 0;
        }
    } else {
        vk_rt_shutdown(rt, ctx);
        return 0;
    }

    rt->initialized = 1;
    return 1;
}

void vk_rt_shutdown(vk_rt_scene_t* rt, vk_context_t* ctx)
{
    if (!rt) return;
    if (ctx && ctx->device != VK_NULL_HANDLE) {
        vk_destroy_as(ctx, &rt->tlas);
        vk_destroy_as(ctx, &rt->povBlas);
        vk_destroy_as(ctx, &rt->dynamicBlas);
        vk_destroy_as(ctx, &rt->staticBlas);
        vk_destroy_omm(ctx, &rt->staticOmm);

        if (rt->albedoAtlasSampler != VK_NULL_HANDLE) {
            ctx->fn.DestroySampler(ctx->device, rt->albedoAtlasSampler, NULL);
        }
        vk_backend_destroy_image(ctx, &rt->albedoAtlasImg);
        vk_backend_destroy_buffer(ctx, &rt->atlasStagingBuf);

        vk_backend_destroy_buffer(ctx, &rt->scratchBuf);
        vk_backend_destroy_buffer(ctx, &rt->instanceBuf);
        vk_backend_destroy_buffer(ctx, &rt->povPosBuf);
        vk_backend_destroy_buffer(ctx, &rt->dynamicPosBuf);
        vk_backend_destroy_buffer(ctx, &rt->staticPosBuf);
        vk_backend_destroy_buffer(ctx, &rt->rasterVertBuf);
        vk_backend_destroy_buffer(ctx, &rt->lightBuf);
        vk_backend_destroy_buffer(ctx, &rt->matBuf);
        vk_backend_destroy_buffer(ctx, &rt->triBuf);
    }
    memset(rt, 0, sizeof(*rt));
}

int vk_rt_update_scene(vk_rt_scene_t* rt, vk_context_t* ctx,
                       const std3D_sceneFrame_t* scene, const std3D_modernConfig_t* cfg)
{
    if (!rt || !rt->initialized || !ctx) return 0;

    uint32_t triCount = (scene && scene->tris) ? scene->triCount : 0u;
    uint32_t matCount = (scene && scene->materials) ? scene->materialCount : 0u;
    uint32_t lightCount = (scene && scene->lights) ? scene->lightCount : 0u;

    /* 1. Upload Materials SSBO & update 2D RGBA8 Texture Atlas for any newly seen CPU textures */
    uint32_t curLevelRev = scene ? scene->levelRevision : 0u;
    if (curLevelRev != rt->atlasLevelRevision) {
        rt->atlasSlotCount = 0;
        rt->atlasLevelRevision = curLevelRev;
    }

    uint32_t effMatCount = matCount ? matCount : 1u;
    if (!vk_ensure_host_buffer(ctx, &rt->matBuf, (VkDeviceSize)effMatCount * sizeof(vk_gpu_material_t),
                               VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, 0)) {
        return 0;
    }
    vk_gpu_material_t* gpuMats = (vk_gpu_material_t*)rt->matBuf.mapped;
    if (matCount == 0) {
        memset(&gpuMats[0], 0, sizeof(vk_gpu_material_t));
        gpuMats[0].albedoFactor[0] = 1.0f;
        gpuMats[0].albedoFactor[1] = 1.0f;
        gpuMats[0].albedoFactor[2] = 1.0f;
        gpuMats[0].albedoFactor[3] = 1.0f;
        gpuMats[0].emissiveRough[3] = 0.65f;
        gpuMats[0].metalFlags[3] = vk_u32_to_f32_bits(VK_RT_ATLAS_INVALID);
    } else {
        VkBufferImageCopy batchRegions[64];
        uint32_t batchCount = 0;
        uint8_t* stagePtr = (uint8_t*)rt->atlasStagingBuf.mapped;
        const size_t tileBytes = (size_t)VK_RT_ATLAS_TILE * VK_RT_ATLAS_TILE * 4u;

        // Keep the existing atlas and descriptor layout. Allocate the
        // frame's base colors first, then optional palette emission maps.
        for (int emission = 0; emission <= 1; ++emission) {
            for (uint32_t i = 0; i < matCount; ++i) {
                const std3D_sceneMaterial_t* m = &scene->materials[i];
                const uint8_t* src = emission ? m->cpuEmissiveRgba : m->cpuAlbedoRgba;
                if (emission && (!src || !m->cpuAlbedoRgba)) continue;
                uint32_t tileIdx = VK_RT_ATLAS_INVALID;

                if (src && m->cpuAlbedoW > 0 && m->cpuAlbedoH > 0 && stagePtr) {
                    /* Search cached slots for this level */
                    for (uint32_t s = 0; s < rt->atlasSlotCount; ++s) {
                        if (rt->atlasSlots[s].srcPtr == src &&
                            rt->atlasSlots[s].srcW == m->cpuAlbedoW &&
                            rt->atlasSlots[s].srcH == m->cpuAlbedoH) {
                            tileIdx = s;
                            break;
                        }
                    }
                    if (tileIdx == VK_RT_ATLAS_INVALID && rt->atlasSlotCount < VK_RT_ATLAS_MAX_TILES) {
                        tileIdx = rt->atlasSlotCount++;
                        rt->atlasSlots[tileIdx].srcPtr = src;
                        rt->atlasSlots[tileIdx].srcW   = m->cpuAlbedoW;
                        rt->atlasSlots[tileIdx].srcH   = m->cpuAlbedoH;

                        if (batchCount >= 64u) {
                            if (!vk_atlas_flush_batch(rt, ctx, batchRegions, batchCount)) {
                                rt->atlasSlotCount = 0;
                                return 0;
                            }
                            batchCount = 0;
                        }
                        vk_atlas_resample_tile(src, m->cpuAlbedoW, m->cpuAlbedoH,
                                               stagePtr + (size_t)batchCount * tileBytes);

                        uint32_t tx = tileIdx % VK_RT_ATLAS_GRID;
                        uint32_t ty = tileIdx / VK_RT_ATLAS_GRID;
                        VkBufferImageCopy* r = &batchRegions[batchCount];
                        memset(r, 0, sizeof(*r));
                        r->bufferOffset = (VkDeviceSize)batchCount * (VkDeviceSize)tileBytes;
                        r->imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                        r->imageSubresource.layerCount = 1;
                        r->imageOffset.x = (int32_t)(tx * VK_RT_ATLAS_TILE);
                        r->imageOffset.y = (int32_t)(ty * VK_RT_ATLAS_TILE);
                        r->imageExtent.width  = VK_RT_ATLAS_TILE;
                        r->imageExtent.height = VK_RT_ATLAS_TILE;
                        r->imageExtent.depth  = 1;
                        batchCount++;
                    }
                }

                if (emission) {
                    // Low 16 bits keep the material flags. A zero high half
                    // means no map. Keep alpha testing on the albedo tile.
                    if (tileIdx != VK_RT_ATLAS_INVALID)
                        gpuMats[i].metalFlags[2] = vk_u32_to_f32_bits(m->flags | ((tileIdx + 1u) << 16));
                    continue;
                }
                memcpy(gpuMats[i].albedoFactor, m->albedoFactor, sizeof(float) * 4u);
                gpuMats[i].emissiveRough[0] = m->emissiveFactor[0];
                gpuMats[i].emissiveRough[1] = m->emissiveFactor[1];
                gpuMats[i].emissiveRough[2] = m->emissiveFactor[2];
                gpuMats[i].emissiveRough[3] = m->roughnessFactor;
                gpuMats[i].metalFlags[0]    = m->metallicFactor;
                gpuMats[i].metalFlags[1]    = m->displacementFactor;
                gpuMats[i].metalFlags[2]    = vk_u32_to_f32_bits(m->flags);
                gpuMats[i].metalFlags[3]    = vk_u32_to_f32_bits(tileIdx);
            }
        }

        if (batchCount > 0 && !vk_atlas_flush_batch(rt, ctx, batchRegions, batchCount)) {
            rt->atlasSlotCount = 0;
            return 0;
        }
    }
    rt->stats.atlasTilesCached = rt->atlasSlotCount;

    /* 2. Upload Dynamic Lights SSBO */
    uint32_t effLightCount = lightCount ? lightCount : 1u;
    if (!vk_ensure_host_buffer(ctx, &rt->lightBuf, (VkDeviceSize)effLightCount * sizeof(vk_gpu_light_t),
                               VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, 0)) {
        return 0;
    }
    vk_gpu_light_t* gpuLights = (vk_gpu_light_t*)rt->lightBuf.mapped;
    if (lightCount == 0) {
        memset(&gpuLights[0], 0, sizeof(vk_gpu_light_t));
    } else {
        for (uint32_t i = 0; i < lightCount; ++i) {
            const std3D_sceneLight_t* l = &scene->lights[i];
            gpuLights[i].posAType[0]       = l->posA[0];
            gpuLights[i].posAType[1]       = l->posA[1];
            gpuLights[i].posAType[2]       = l->posA[2];
            gpuLights[i].posAType[3]       = (float)l->type;
            gpuLights[i].posBRadius[0]     = l->posB[0];
            gpuLights[i].posBRadius[1]     = l->posB[1];
            gpuLights[i].posBRadius[2]     = l->posB[2];
            gpuLights[i].posBRadius[3]     = l->radius;
            gpuLights[i].colorIntensity[0] = l->colorRGB[0];
            gpuLights[i].colorIntensity[1] = l->colorRGB[1];
            gpuLights[i].colorIntensity[2] = l->colorRGB[2];
            gpuLights[i].colorIntensity[3] = l->intensity;
            gpuLights[i].extra[0]          = l->capsuleRadius;
            gpuLights[i].extra[1]          = (float)l->castShadows;
            gpuLights[i].extra[2]          = (float)l->ownerThingId;
            gpuLights[i].extra[3]          = (float)l->sectorId;
        }
    }

    /* 3. Partition Triangles:
     *    - Static Sector [0 .. staticCount-1] (RT mask 0x01)
     *    - Dynamic World 3DO + Saber Blades [staticCount .. staticCount+dynWorldCount-1] (RT mask 0x01)
     *    - Non-saber 1st-person POV Weapon [staticCount+dynWorldCount .. triCount-1] (RT mask 0x02) */
    uint32_t staticCount = 0;
    uint32_t dynWorldCount = 0;
    uint32_t povCount = 0;
    uint32_t staticAlphaCount = 0;
    for (uint32_t i = 0; i < triCount; ++i) {
        const std3D_sceneTri_t* t = &scene->tris[i];
        vk_tri_group_t group = vk_triangle_group(t->surfaceFlags);
        if (group == VK_TRI_POV) {
            povCount++;
        } else if (group == VK_TRI_DYNAMIC) {
            dynWorldCount++;
        } else {
            staticCount++;
            if (vk_tri_is_non_opaque(scene, t)) {
                staticAlphaCount++;
            }
        }
    }
    uint32_t dynamicCount = dynWorldCount + povCount;
    int buildRt = rt->stats.hwRtAvailable && triCount && cfg && cfg->rtMode != STD3D_RT_OFF;
    int useOmm = buildRt && cfg->rtOpacityMicromaps && ctx->caps.hasOpacityMicromap && staticAlphaCount;
    uint64_t staticHash = 14695981039346656037ull ^ (uint64_t)useOmm;

    uint32_t effTriCount = triCount ? triCount : 1u;
    if (!vk_ensure_host_buffer(ctx, &rt->triBuf, (VkDeviceSize)effTriCount * sizeof(vk_gpu_tri_t),
                               VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, 0) ||
        !vk_ensure_host_buffer(ctx, &rt->rasterVertBuf, (VkDeviceSize)effTriCount * 3u * sizeof(vk_raster_vertex_t),
                               VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 0)) {
        return 0;
    }

    vk_gpu_tri_t* gpuTris = (vk_gpu_tri_t*)rt->triBuf.mapped;
    vk_raster_vertex_t* rasterVerts = (vk_raster_vertex_t*)rt->rasterVertBuf.mapped;

    if (triCount == 0) {
        memset(gpuTris, 0, sizeof(vk_gpu_tri_t));
        memset(rasterVerts, 0, sizeof(vk_raster_vertex_t) * 3u);
        rt->rasterVertCount = 0;
    } else {
        uint32_t sIdx = 0;
        uint32_t dIdx = staticCount;
        uint32_t pIdx = staticCount + dynWorldCount;
        for (uint32_t i = 0; i < triCount; ++i) {
            const std3D_sceneTri_t* t = &scene->tris[i];
            vk_tri_group_t group = vk_triangle_group(t->surfaceFlags);
            uint32_t dstIdx = group == VK_TRI_POV ? pIdx++ : (group == VK_TRI_DYNAMIC ? dIdx++ : sIdx++);
            if (buildRt && dstIdx < staticCount)
                staticHash = vk_hash_triangle(staticHash, scene, t, useOmm);
            vk_pack_gpu_tri(t, &gpuTris[dstIdx]);
            vk_pack_raster_verts(t, &rasterVerts[dstIdx * 3u]);
        }
        rt->rasterVertCount = triCount * 3u;
    }

    rt->stats.totalTriCount = triCount;
    rt->stats.staticTriCount = staticCount;
    rt->stats.dynamicTriCount = dynamicCount;
    rt->stats.alphaTestTriCount = staticAlphaCount;
    rt->stats.lightCount = lightCount;
    rt->stats.materialCount = matCount;
    /* Ray-query compute shaders do not execute invocation reorder instructions. */
    rt->stats.serEnabled = 0;

    /* 4. Build Hardware Acceleration Structures (only when device supports AS + RayQuery) */
    if (!buildRt) {
        rt->stats.tlasReady = 0;
        rt->stats.ommActive = 0;
        return 1;
    }

    uint32_t levelRev = scene->levelRevision;
    int needStaticRebuild = (staticCount > 0) &&
                            (rt->staticBlas.handle == VK_NULL_HANDLE ||
                             rt->staticBlas.primitiveCount != staticCount ||
                             staticHash != rt->lastStaticHash ||
                             levelRev != rt->lastLevelRevision);

    if (staticCount == 0) {
        vk_destroy_as(ctx, &rt->staticBlas);
        vk_destroy_omm(ctx, &rt->staticOmm);
        rt->stats.ommActive = 0;
    } else if (needStaticRebuild) {
        if (!vk_pack_blas_positions(ctx, scene, VK_TRI_STATIC, staticCount, &rt->staticPosBuf))
            return 0;

        if (!useOmm) vk_destroy_omm(ctx, &rt->staticOmm);
        rt->stats.ommActive = useOmm ? vk_build_static_omm(rt, ctx, scene, staticCount, staticAlphaCount) : 0;

        if (!vk_build_blas(rt, ctx, &rt->staticPosBuf, staticCount, 1,
                           rt->stats.ommActive ? &rt->staticOmm : NULL, &rt->staticBlas)) {
            rt->stats.tlasReady = 0;
            return 0;
        }
        rt->lastStaticHash = staticHash;
        rt->lastLevelRevision = levelRev;
        rt->stats.staticBlasBuilds++;
    } else {
        rt->stats.ommActive = rt->staticOmm.handle != VK_NULL_HANDLE;
    }

    if (dynWorldCount == 0) {
        vk_destroy_as(ctx, &rt->dynamicBlas);
    } else {
        if (!vk_pack_blas_positions(ctx, scene, VK_TRI_DYNAMIC, dynWorldCount, &rt->dynamicPosBuf))
            return 0;

        if (!vk_build_blas(rt, ctx, &rt->dynamicPosBuf, dynWorldCount, 0, NULL, &rt->dynamicBlas)) {
            rt->stats.tlasReady = 0;
            return 0;
        }
        rt->stats.dynamicBlasBuilds++;
    }

    if (povCount == 0) {
        vk_destroy_as(ctx, &rt->povBlas);
    } else {
        if (!vk_pack_blas_positions(ctx, scene, VK_TRI_POV, povCount, &rt->povPosBuf))
            return 0;

        if (!vk_build_blas(rt, ctx, &rt->povPosBuf, povCount, 0, NULL, &rt->povBlas)) {
            rt->stats.tlasReady = 0;
            return 0;
        }
        rt->stats.dynamicBlasBuilds++;
    }

    if (vk_build_tlas(rt, ctx, staticCount, dynWorldCount)) {
        rt->stats.tlasReady = 1;
        rt->stats.tlasBuilds++;
    } else {
        rt->stats.tlasReady = 0;
    }

    return 1;
}

const vk_rt_stats_t* vk_rt_get_stats(const vk_rt_scene_t* rt)
{
    return rt ? &rt->stats : NULL;
}
