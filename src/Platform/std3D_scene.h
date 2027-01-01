/*
 * OpenJKDF2 World-Space Scene, Light & PBR Material Snapshot
 *
 * SPDX-License-Identifier: 0BSD
 *
 * Feeds BOTH Phase 2 (OpenGL 4.3+ GPU lighting/shadows/PBR/SSR/SSGI/TAA)
 * and Phase 3 (Vulkan 1.3/1.4 Raster, RT Hybrid, and Path-Traced GI).
 *
 * Coordinate convention:
 * - World space matches Sith/JK: Right-handed Z-up (+X right, +Y forward, +Z up).
 * - Camera view matrix transforms world -> standard right-handed eye space
 *   (+X right, +Y up, -Z forward).
 * - All 4x4 matrices are column-major float[16] matching GLSL/Vulkan mat4.
 */

#ifndef OPENJKDF2_STD3D_SCENE_H
#define OPENJKDF2_STD3D_SCENE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Compatibility tiles for devices without native image indexing and over-budget maps.
#define STD3D_SCENE_ATLAS_TILE 128u

/* Surface bitmask flags carried per world-space triangle */
enum std3D_surfaceFlags_t
{
    STD3D_SURF_FLAG_NONE        = 0u,
    STD3D_SURF_FLAG_ALPHA_TEST  = (1u << 0), /* Cutout grates/railings/foliage (OMM candidate) */
    STD3D_SURF_FLAG_TRANSLUCENT = (1u << 1), /* Blended glass/forcefields/sprites/saber glow */
    STD3D_SURF_FLAG_SKY         = (1u << 2), /* Horizon/ceiling skybox */
    STD3D_SURF_FLAG_WATER       = (1u << 3), /* Water/slime/liquid reflective surface */
    STD3D_SURF_FLAG_METAL       = (1u << 4), /* Metallic surface hint */
    STD3D_SURF_FLAG_FULLBRIGHT  = (1u << 5), /* Fullbright/unshaded or emissive surface */
    STD3D_SURF_FLAG_DYNAMIC_3DO = (1u << 6), /* Moving 3DO (doors, actors, droids, ships, bolts) */
    STD3D_SURF_FLAG_POV_MODEL   = (1u << 7), /* First-person viewmodel / weapon */
    STD3D_SURF_FLAG_TWO_SIDED   = (1u << 8), /* Double-sided geometry */
    STD3D_SURF_FLAG_SABER_BLADE = (1u << 9), /* Active lightsaber blade geometry */
    STD3D_SURF_FLAG_UNLIT       = (1u << 10), /* Skip diffuse lighting */
    STD3D_SURF_FLAG_LIGHT_BLEND = (1u << 11), /* World corners include 70% of point diffuse */
    STD3D_SURF_FLAG_LIGHT_VERTEX = (1u << 12), /* World corners include all point diffuse */
    STD3D_SURF_FLAG_FOG_SKY     = (1u << 13), /* Level fog blends it as sky: its material is in skyMaterials */
    STD3D_SURF_FLAG_FOG_EXEMPT  = (1u << 14)  /* Level fog leaves it clear: its material is in excludeMaterials */
};

/* Material bitmask flags */
enum std3D_materialFlags_t
{
    STD3D_MAT_FLAG_NONE             = 0u,
    STD3D_MAT_FLAG_HAS_EMISSIVE     = (1u << 0),
    STD3D_MAT_FLAG_HAS_NORMAL       = (1u << 1),
    STD3D_MAT_FLAG_HAS_ROUGHNESS    = (1u << 2),
    STD3D_MAT_FLAG_HAS_METALLIC     = (1u << 3),
    STD3D_MAT_FLAG_HAS_DISPLACEMENT = (1u << 4),
    STD3D_MAT_FLAG_ALPHA_TEST       = (1u << 5),
    STD3D_MAT_FLAG_TRANSLUCENT      = (1u << 6),
    STD3D_MAT_FLAG_SKY              = (1u << 7),
    STD3D_MAT_FLAG_WATER            = (1u << 8),
    STD3D_MAT_FLAG_FULLBRIGHT       = (1u << 9),
    STD3D_MAT_FLAG_PBR_INFERRED     = (1u << 10), /* Populated via std3D_sceneInferPbrDefaults() */
    STD3D_MAT_FLAG_PALETTIZED_8BIT  = (1u << 11),
    // Added: JKGM emission scales a map. Stock palette emission uses its own curve.
    STD3D_MAT_FLAG_JKGM_ATLAS       = (1u << 12)
};

/* Dynamic GPU light types */
typedef enum std3D_sceneLightType_t
{
    STD3D_LIGHT_POINT           = 0, /* Point emitter (blasters, explosions, sector/thing lights) */
    STD3D_LIGHT_CAPSULE_SABER   = 1, /* Line-segment/capsule lightsaber emitter from posA to posB */
    STD3D_LIGHT_DIRECTIONAL_SKY = 2, /* Directional sun/sky light (posA = unit vector toward light) */
} std3D_sceneLightType_t;

/* Per-frame camera matrices & jitter state */
typedef struct std3D_sceneCamera_t
{
    float    view[16];               /* Column-major world -> RH eye (-Z forward) */
    float    proj[16];               /* Column-major projection (jittered if TAA/upscaler active) */
    float    projUnjittered[16];     /* Column-major projection without subpixel jitter */
    float    viewProj[16];           /* proj * view (jittered) */
    float    viewProjUnjittered[16]; /* projUnjittered * view */
    float    invViewProj[16];        /* Inverse of viewProjUnjittered */
    float    prevViewProj[16];       /* Previous frame's viewProjUnjittered */

    float    camPos[3];              /* World-space camera position */
    float    camForward[3];          /* Unit world-space forward direction */
    float    camRight[3];            /* Unit world-space right direction */
    float    camUp[3];               /* Unit world-space up direction */

    float    nearPlane;
    float    farPlane;
    float    fovY;                   /* Vertical FOV in radians */
    float    fovX;                   /* Horizontal FOV in radians */
    float    aspect;                 /* Viewport aspect ratio (width / height) */

    int      viewportWidth;
    int      viewportHeight;
    uint32_t frameIndex;
    float    jitterXY[2];            /* Current frame NDC subpixel jitter */
    float    prevJitterXY[2];        /* Previous frame NDC subpixel jitter */
    int      hasPrevViewProj;        /* 0 on first frame or after camera cut/level load */
} std3D_sceneCamera_t;

/* Per-vertex world-space geometry attributes */
typedef struct std3D_sceneVertex_t
{
    float pos[3];         /* Current-frame world-space position */
    float prevPos[3];     /* Previous-frame world-space position (for exact motion vectors) */
    float normal[3];      /* Unit world-space normal */
    float tangent[4];     /* Unit world-space tangent (xyz) + handedness sign (w = +/-1) */
    float uv[2];          /* Normalized texture coordinates. On SKY they are homogeneous, uv / colorRGBA[0] */
    float colorRGBA[4];   /* Linear/sRGB vertex light & alpha tint. A SKY isn't lit, see uv */
    float emissiveRGB[3]; /* Per-vertex emissive radiance (sabers, fullbrights) */
} std3D_sceneVertex_t;

/* World-space triangle */
typedef struct std3D_sceneTri_t
{
    std3D_sceneVertex_t v[3];
    uint32_t matId;        /* Index into std3D_sceneFrame_t::materials */
    uint32_t surfaceFlags; /* Bitmask of STD3D_SURF_FLAG_* */
    int32_t  sectorId;     /* Sith sector id (-1 if unknown/sky) */
    int32_t  objectId;     /* SithThing id (-1 for static sector geometry) */
} std3D_sceneTri_t;

/* Dynamic GPU light */
typedef struct std3D_sceneLight_t
{
    std3D_sceneLightType_t type;
    float   posA[3];       /* World pos (POINT), hilt start (CAPSULE_SABER), or unit dir-to-light (SKY) */
    float   posB[3];       /* Blade tip end (CAPSULE_SABER), equals posA for POINT */
    float   colorRGB[3];   /* RGB color (HDR values > 1.0 permitted) */
    float   intensity;     /* Luminous/radiant intensity multiplier */
    float   radius;        /* Attenuation/influence radius in world units */
    float   capsuleRadius; /* Physical emitter radius (e.g. 0.015 for saber blade) */
    int     castShadows;   /* 1 if shadow-casting light */
    int32_t ownerThingId;  /* Owning SithThing id (-1 if sector/world) */
    int32_t sectorId;      /* Owning sector id (-1 if global) */
} std3D_sceneLight_t;

/* Material registry entry */
typedef struct std3D_sceneMaterial_t
{
    uint32_t    albedoTexId;
    uint32_t    emissiveTexId;
    uint32_t    normalTexId;
    uint32_t    roughnessTexId;
    uint32_t    metallicTexId;
    uint32_t    displacementTexId;

    float       albedoFactor[4];    /* Default {1,1,1,1} */
    float       emissiveFactor[3];  /* Default {0,0,0} */
    float       roughnessFactor;    /* 0.04 .. 1.0 */
    float       metallicFactor;     /* 0.0 .. 1.0 */
    float       displacementFactor; /* Parallax occlusion mapping height scale */

    uint32_t    flags;              /* Bitmask of STD3D_MAT_FLAG_* */
    uint32_t    texWidth;
    uint32_t    texHeight;
    const void* surfacePtr;         /* Optional opaque rdDDrawSurface* for backend lookups */
    const uint8_t* cpuAlbedoRgba;   /* Optional non-owning RGBA8 pixels (top-to-bottom) for Vulkan */
    const uint8_t* cpuEmissiveRgba; /* Optional palette or JKGM glow */
    uint32_t    cpuAlbedoW;         /* Width of cpuAlbedoRgba (0 if absent) */
    uint32_t    cpuAlbedoH;         /* Height of cpuAlbedoRgba (0 if absent) */
    uint32_t    cpuEmissiveW;       /* Zero pair inherits the albedo extent (palette emission) */
    uint32_t    cpuEmissiveH;
    uint32_t    cpuAtlasMask;       /* Already reduced to a compatibility tile: bit 0 color, bit 1 glow */
    char        matName[64];
} std3D_sceneMaterial_t;

/* Internal opaque state for previous-frame object transform tracking & material dedup */
typedef struct std3D_sceneInternalState_t std3D_sceneInternalState_t;

/* Complete per-frame world-space scene snapshot */
typedef struct std3D_sceneFrame_t
{
    std3D_sceneCamera_t    camera;

    std3D_sceneTri_t*      tris;
    uint32_t               triCount;
    uint32_t               triCapacity;
    uint32_t               staticTriCount;
    uint32_t               dynamicTriCount;

    std3D_sceneLight_t*    lights;
    uint32_t               lightCount;
    uint32_t               lightCapacity;

    std3D_sceneMaterial_t* materials;
    uint32_t               materialCount;
    uint32_t               materialCapacity;

    /* Global lighting / sky / fog environment for PBR & RT/PT sky bounce */
    float                  ambientRGB[3];
    float                  skyColorRGB[3];
    int                    fogEnabled;
    int                    fogMode;
    float                  fogColorRGB[3];
    float                  fogStart;
    float                  fogEnd;
    float                  fogDensity;
    float                  fogMaxOpacity;          /* Most of a surface's colour that fog replaces, 0..1 */
    float                  fogSkyFactor;           /* Fog blend of sky surfaces and sky materials, 0..1 */
    float                  fogEmissiveAttenuation; /* Share of glow that complete fog takes away, 0..1 */
    int                    fogRadial;              /* 1 = distance from the eye, 0 = depth along the view axis */

    uint32_t               levelRevision; /* Bumped on level open/close for static BLAS rebuild */
    uint32_t               sceneId;       /* Monotonic captured frame sequence number */
    int                    frameValid;    /* 1 if 3D scene was captured this frame */

    std3D_sceneInternalState_t* internal;
} std3D_sceneFrame_t;

/* Singleton access & lifecycle */
std3D_sceneFrame_t* std3D_sceneGetCurrentFrame(void);
void std3D_sceneInit(std3D_sceneFrame_t* frame);
void std3D_sceneShutdown(std3D_sceneFrame_t* frame);
void std3D_sceneBeginFrame(std3D_sceneFrame_t* frame, uint32_t frameIndex);
void std3D_sceneEndFrame(std3D_sceneFrame_t* frame);
/* Share the completed capture between early presentation and rdCache_FinishFrame.
 * Returns NULL for a skipped frame or an empty capture. */
std3D_sceneFrame_t* std3D_sceneFrameForPresentation(uint32_t frameIndex);
void std3D_sceneResetHistory(std3D_sceneFrame_t* frame);
void std3D_sceneNotifyLevelChange(std3D_sceneFrame_t* frame);

/* Camera setup (builds column-major view, proj, viewProj, invViewProj) */
void std3D_sceneSetCamera(std3D_sceneFrame_t* frame,
                          const float camPos[3],
                          const float camRight[3],
                          const float camForward[3],
                          const float camUp[3],
                          float fovYRadians,
                          float aspect,
                          float nearPlane,
                          float farPlane,
                          int viewportWidth,
                          int viewportHeight,
                          float jitterX,
                          float jitterY);

/* Material registration & smart 1997 stock PBR heuristic */
void std3D_sceneInferPbrDefaults(const char* matName,
                                 uint32_t surfaceFlags,
                                 float* outRoughness,
                                 float* outMetallic,
                                 float* outDisplacement);

/* Apply the stock defaults to a captured material, retaining any positive displacement. */
void std3D_sceneApplyPbrDefaults(std3D_sceneFrame_t* frame,
                                 std3D_sceneMaterial_t* mat,
                                 uint32_t surfaceFlags);

uint32_t std3D_sceneRegisterMaterial(std3D_sceneFrame_t* frame,
                                     const std3D_sceneMaterial_t* mat);

/* Geometry submission */
int std3D_sceneAddTriangle(std3D_sceneFrame_t* frame, const std3D_sceneTri_t* tri);

/* Previous-frame 3DO transform tracking for exact per-vertex motion vectors
 * mat34 layout: [rvec.xyz, lvec.xyz, uvec.xyz, pos.xyz] (12 floats matching rdMatrix34). */
void std3D_sceneRecordObjectTransform(std3D_sceneFrame_t* frame,
                                      int32_t objectId,
                                      const float mat34[12]);

int  std3D_sceneGetPrevObjectTransform(const std3D_sceneFrame_t* frame,
                                       int32_t objectId,
                                       float outPrevMat34[12]);

void std3D_sceneComputePrevPos(const std3D_sceneFrame_t* frame,
                               int32_t objectId,
                               const float localPos[3],
                               const float curWorldPos[3],
                               float outPrevWorldPos[3]);

/* Dynamic GPU light submission */
int std3D_sceneAddLight(std3D_sceneFrame_t* frame, const std3D_sceneLight_t* light);

int std3D_sceneAddPointLight(std3D_sceneFrame_t* frame,
                             const float pos[3],
                             const float colorRGB[3],
                             float intensity,
                             float radius,
                             int castShadows,
                             int32_t ownerThingId,
                             int32_t sectorId);

int std3D_sceneAddCapsuleSaberLight(std3D_sceneFrame_t* frame,
                                    const float hiltPos[3],
                                    const float tipPos[3],
                                    const float colorRGB[3],
                                    float intensity,
                                    float radius,
                                    float capsuleRadius,
                                    int castShadows,
                                    int32_t ownerThingId,
                                    int32_t sectorId);

int std3D_sceneAddDirectionalSkyLight(std3D_sceneFrame_t* frame,
                                      const float dirToLight[3],
                                      const float colorRGB[3],
                                      float intensity,
                                      int castShadows);

/* Column-major 4x4 matrix math utilities */
void std3D_sceneMat4Identity(float out[16]);
void std3D_sceneMat4Multiply(float out[16], const float a[16], const float b[16]);
int  std3D_sceneMat4Invert(float out[16], const float m[16]);

#ifdef __cplusplus
}
#endif

#endif /* OPENJKDF2_STD3D_SCENE_H */
