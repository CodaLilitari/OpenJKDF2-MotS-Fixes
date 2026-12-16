/*
 * OpenJKDF2 Phase 3 — Cross-Vendor Hardware Ray Tracing Acceleration Structures
 * (VK_KHR_acceleration_structure + VK_KHR_ray_query + optional VK_KHR_ray_tracing_pipeline,
 *  VK_EXT_opacity_micromap for alpha-cutout grates/railings, and
 *  VK_NV_ray_tracing_invocation_reorder SER support on RTX 40/50 Blackwell).
 *
 * SPDX-License-Identifier: 0BSD
 */
#ifndef OPENJKDF2_VK_RT_H
#define OPENJKDF2_VK_RT_H

#include "vk_backend.h"
#include "Platform/std3D_modern.h"
#include "Platform/std3D_scene.h"

#ifdef __cplusplus
extern "C" {
#endif

#define VK_RT_ATLAS_SIZE      4096u
#define VK_RT_ATLAS_TILE      128u
#define VK_RT_ATLAS_GRID      32u
#define VK_RT_ATLAS_MAX_TILES 1024u
#define VK_RT_ATLAS_INVALID   0xFFFFFFFFu

typedef struct vk_atlas_slot_s {
    const uint8_t* srcPtr;
    uint32_t       srcW;
    uint32_t       srcH;
} vk_atlas_slot_t;

/* std430-aligned GPU triangle (208 bytes, matches rt_hybrid.comp & pathtrace.comp) */
typedef struct vk_gpu_tri_s {
    float v0[4];       /* xyz = pos0, w = uv0.x */
    float v1[4];       /* xyz = pos1, w = uv1.x */
    float v2[4];       /* xyz = pos2, w = uv2.x */
    float pv0[4];      /* xyz = prevPos0, w = uv0.y */
    float pv1[4];      /* xyz = prevPos1, w = uv1.y */
    float pv2[4];      /* xyz = prevPos2, w = uv2.y */
    float n0[4];       /* xyz = normal0, w = bitcast(uint32_t matId) */
    float n1[4];       /* xyz = normal1, w = bitcast(uint32_t surfaceFlags) */
    float n2[4];       /* xyz = normal2, w = (float)sectorId */
    float c0[4];       /* rgba vertex color 0 */
    float c1[4];       /* rgba vertex color 1 */
    float c2[4];       /* rgba vertex color 2 */
    float emissive[4]; /* rgb = avg emissive, w = (float)objectId */
} vk_gpu_tri_t;

/* Raster G-buffer vertex (84 bytes, matches gbuffer.vert.glsl) */
typedef struct vk_raster_vertex_s {
    float    pos[3];
    float    prevPos[3];
    float    normal[3];
    float    uv[2];
    float    color[4];
    float    emissive[4];
    uint32_t matId;
    uint32_t surfaceFlags;
} vk_raster_vertex_t;

/* std430-aligned GPU material (48 bytes) */
typedef struct vk_gpu_material_s {
    float albedoFactor[4];
    float emissiveRough[4]; /* rgb = emissiveFactor, w = roughnessFactor */
    float metalFlags[4];    /* x = metallicFactor, y = displacementFactor, z = bitcast(flags), w = bitcast(albedoTexId) */
} vk_gpu_material_t;

/* std430-aligned GPU dynamic light (64 bytes) */
typedef struct vk_gpu_light_s {
    float posAType[4];       /* xyz = posA, w = (float)type */
    float posBRadius[4];     /* xyz = posB, w = influence radius */
    float colorIntensity[4]; /* rgb = color, w = intensity */
    float extra[4];          /* x = capsuleRadius, y = castShadows, z = ownerThingId, w = sectorId */
} vk_gpu_light_t;

typedef struct vk_accel_struct_s {
    VkAccelerationStructureKHR handle;
    vk_buffer_t                storage;
    VkDeviceAddress            deviceAddress;
    uint32_t                   primitiveCount;
} vk_accel_struct_t;

typedef struct vk_omm_s {
    VkMicromapEXT handle;
    vk_buffer_t   storage;
    vk_buffer_t   indexBuf;
    uint32_t      triCount;
} vk_omm_t;

typedef struct vk_rt_stats_s {
    uint32_t totalTriCount;
    uint32_t staticTriCount;
    uint32_t dynamicTriCount;
    uint32_t alphaTestTriCount;
    uint32_t lightCount;
    uint32_t materialCount;
    uint32_t atlasTilesCached;
    uint64_t staticBlasBuilds;
    uint64_t dynamicBlasBuilds;
    uint64_t tlasBuilds;
    int      hwRtAvailable;
    int      tlasReady;
    int      ommActive;
    int      serEnabled;
    int      rtPipelineAvailable;
} vk_rt_stats_t;

typedef struct vk_rt_scene_s {
    int               initialized;

    /* Unified GPU buffers (shared by Vulkan Raster, RT Hybrid, and Path Tracing) */
    vk_buffer_t       rasterVertBuf;
    vk_buffer_t       triBuf;
    vk_buffer_t       matBuf;
    vk_buffer_t       lightBuf;
    uint32_t          rasterVertCount;

    /* BLAS vertex position buffers + scratch + TLAS instances */
    vk_buffer_t       staticPosBuf;
    vk_buffer_t       dynamicPosBuf;
    vk_buffer_t       povPosBuf;
    vk_buffer_t       instanceBuf;
    vk_buffer_t       scratchBuf;

    /* Acceleration structures (static world=0x01, dynamic world/sabers=0x01, POV weapon=0x02) */
    vk_accel_struct_t staticBlas;
    vk_accel_struct_t dynamicBlas;
    vk_accel_struct_t povBlas;
    vk_accel_struct_t tlas;

    /* Optional VK_EXT_opacity_micromap for static alpha-cutout geometry */
    vk_omm_t          staticOmm;

    /* 2048x2048 2D RGBA8 texture atlas (32x32 = 1024 cached 64x64 level textures) */
    vk_image_t        albedoAtlasImg;
    VkSampler         albedoAtlasSampler;
    vk_buffer_t       atlasStagingBuf;
    vk_atlas_slot_t   atlasSlots[VK_RT_ATLAS_MAX_TILES];
    uint32_t          atlasSlotCount;
    uint32_t          atlasLevelRevision;

    uint64_t          lastStaticHash;
    uint32_t          lastLevelRevision;
    vk_rt_stats_t     stats;
} vk_rt_scene_t;

int  vk_rt_init(vk_rt_scene_t* rt, vk_context_t* ctx);
void vk_rt_shutdown(vk_rt_scene_t* rt, vk_context_t* ctx);

/* Upload std3D_sceneFrame_t to GPU SSBOs, build/cache Static Sector BLAS,
 * rebuild Dynamic 3DO BLAS, optional OMM, and per-frame TLAS. */
int  vk_rt_update_scene(vk_rt_scene_t* rt, vk_context_t* ctx,
                        const std3D_sceneFrame_t* scene, const std3D_modernConfig_t* cfg);

const vk_rt_stats_t* vk_rt_get_stats(const vk_rt_scene_t* rt);

#ifdef __cplusplus
}
#endif

#endif /* OPENJKDF2_VK_RT_H */
