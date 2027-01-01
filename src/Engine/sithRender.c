#include "World/jkTdir.h"
#include "sithRender.h"
#include <limits.h>

#include <math.h>
#include <float.h>
#include <stdlib.h>
#include <string.h>

#include "Cog/sithCog.h"
#include "Main/sithMain.h"
#include "World/sithMaterial.h"
#include "World/sithTemplate.h"
#include "Win95/stdDisplay.h"
#include "World/sithModel.h"
#include "Engine/sithKeyFrame.h"
#include "Engine/rdMaterial.h"
#include "Engine/rdKeyframe.h"
#include "Engine/rdColormap.h"
#include "Engine/rdroid.h"
#include "Engine/sithIntersect.h"
#include "Gameplay/sithTime.h"
#include "Engine/sithCamera.h"
#include "Raster/rdCache.h"
#include "Engine/rdClip.h"
#include "Engine/rdCamera.h"
#include "Engine/sithRenderSky.h"
#include "General/stdMath.h"
#include "General/sithFog.h"
#include "Raster/rdFace.h"
#include "Primitives/rdModel3.h"
#include "Primitives/rdPrimit3.h"
#include "World/jkPlayer.h"
#include "Gameplay/sithPlayer.h"
#include "Gameplay/jkSaber.h"
#include "Gameplay/jkCoopAlert.h"
#include "World/sithSector.h"
#include "World/sithWorld.h"
#include "World/sithArchLighting.h"
#include "World/sithExplosion.h"
#include "Main/Main.h"
#include "Dw/dwLaser.h"
#include "Platform/std3D.h"
#include "Platform/std3D_modern.h"
#include "Platform/std3D_scene.h"
#if defined(OPENJKDF2_VULKAN_BACKEND) && OPENJKDF2_VULKAN_BACKEND
#include "Platform/Vulkan/vk_dispatch.h"
#if defined(SDL2_RENDER) && defined(TARGET_CAN_JKGM)
#include "Platform/GL/jkgm.h"
#include "Platform/GL/jkgm_atlas.h"
#define SITHRENDER_JKGM_ATLAS 1
#endif
#endif
#include "Primitives/rdMath.h"
#include "stdPlatform.h"

#ifdef JKM_LIGHTING
#include "Engine/sithRenderArchLighting.h"
#endif

#if defined(TARGET_TWL)
#include <nds.h>
#endif

#ifdef QOL_IMPROVEMENTS
#if 0
static rdThing* lightDebugThing = NULL;
static rdModel3* lightDebugThing_model3 = NULL;
static rdMatrix34 lightDebugThing_mat;
static int lightDebugNum = 0;
#endif

#ifdef JKM_LIGHTING
int sithRender_008d4094 = 0;
flex_t sithRender_008d4098 = 0.0;
flex_t sithRender_008d409c = 0.0;
#endif

int sithRender_008d1668 = 0;

// Added: safeguard
int sithRender_adjoinSafeguard = 0;
#endif

// Added: colored saber glow. Set when a lit saber added a colored light this frame,
// and when the world's per-channel dynamic light for this frame is ready.
static int sithRender_bColoredLights = 0;
static int sithRender_bColoredWorld = 0;
static flex_t* sithRender_aVertDynamicRGB = NULL; // red, green and blue blocks of numVertices each
static int sithRender_numVertDynamicRGB = 0;

#ifdef SITH_COLORED_ROOMS
// Added: Infernal Machine sorts its sprites, its particles and whatever fades with the see-through surfaces. Foam below a
// waterfall covers the water behind it that way, and shines through the water in front of it.
#define SITHRENDER_MAX_SORTED_THINGS (256)
static struct { SithThing* pThing; flex_t ambientLight; rdRoomLight roomLight; } sithRender_aSortedThings[SITHRENDER_MAX_SORTED_THINGS];
static int sithRender_numSortedThings = 0;

// Keep an object for the see-through surfaces. More of them than the list holds are drawn like in the other games.
static int sithRender_SortThing(SithThing* pThing, const rdRoomLight* pRoomLight)
{
    const int bPicture = pThing->renderData.type == RD_THING_SPRITE3 || pThing->renderData.type == RD_THING_PARTICLE;
    if ((!bPicture && pThing->fading <= 0.0) || sithRender_numSortedThings >= SITHRENDER_MAX_SORTED_THINGS)
        return 0;
    sithRender_aSortedThings[sithRender_numSortedThings].pThing = pThing;
    sithRender_aSortedThings[sithRender_numSortedThings].roomLight = *pRoomLight;
    sithRender_aSortedThings[sithRender_numSortedThings++].ambientLight = rdCamera_g_pCurCamera->ambientLight;
    return 1;
}

static void sithRender_AddSortedThings(void)
{
    if (!sithRender_numSortedThings)
        return;
    rdSetVertexColorMode(0);
    for (int i = 0; i < sithRender_numSortedThings; i++)
    {
        SithThing* pThing = sithRender_aSortedThings[i].pThing;
        rdColormap_SetCurrent(pThing->sector->colormap);
        rdCamera_SetAmbientLight(rdCamera_g_pCurCamera, sithRender_aSortedThings[i].ambientLight);
        rdModel3_pRoomLight = &sithRender_aSortedThings[i].roomLight;
        rdModel3_opacity = 1.0 - pThing->fading;
        if (sithRender_RenderThing(pThing))
            ++sithRender_nongeoThingsDrawn;
    }
    rdModel3_pRoomLight = NULL;
    rdModel3_opacity = 1.0;
    sithRender_numSortedThings = 0;
}
#endif

// Preserve the scalar light's perceived brightness while tinting it towards the emitter.
#define SITHRENDER_EMISSION_TINT (0.6)

static void sithRender_TintLight(rdLight* pLight, const rdVector3* pColor)
{
    if (pColor->x <= 0.0 && pColor->y <= 0.0 && pColor->z <= 0.0) // never worked out
        return;
    if (pColor->x == 1.0 && pColor->y == 1.0 && pColor->z == 1.0)
        return;

    rdVector3 tint;
    tint.x = 1.0 + (pColor->x - 1.0) * SITHRENDER_EMISSION_TINT;
    tint.y = 1.0 + (pColor->y - 1.0) * SITHRENDER_EMISSION_TINT;
    tint.z = 1.0 + (pColor->z - 1.0) * SITHRENDER_EMISSION_TINT;
    flex_t luma = 0.2126 * tint.x + 0.7152 * tint.y + 0.0722 * tint.z;

    // A channel can go over 1; each is capped at full where the light lands.
    rdVector_Scale3(&pLight->rgb, &tint, 1.0 / luma);
    sithRender_bColoredLights = 1;
}

static void sithRender_SetSaberLightColor(rdLight* pLight, SithThing* pThing)
{
    rdVector_Set3(&pLight->rgb, 1.0, 1.0, 1.0);
    if (!rdroid_curAcceleration || !jkPlayer_enableSaberGlow || !pThing->playerInfo)
        return;

    const rdVector3* pColor = &pThing->playerInfo->saberGlowColor;
    rdVector3 bladeOverride;
    if (jkSaber_rgbEnabled && pThing == sithPlayer_g_pLocalPlayerThing)
    {
        rdVector_Set3(&bladeOverride, jkSaber_rgbRed, jkSaber_rgbGreen, jkSaber_rgbBlue);
        pColor = &bladeOverride;
    }
    sithRender_TintLight(pLight, pColor);
}

#ifndef TARGET_RETRO_HOMEBREW
// Read the display palette of the sector containing the shot, falling back to
// the world's normal palette for a sector without an explicit CMP.
static const rdColor24* sithRender_ProjectilePalette(const SithThing* thing)
{
    if (thing->sector && thing->sector->colormap)
        return thing->sector->colormap->colors;
    if (sithWorld_g_pCurrentWorld && sithWorld_g_pCurrentWorld->colormaps)
        return sithWorld_g_pCurrentWorld->colormaps->colors;
    return NULL;
}

typedef struct sithRenderBoltArt {
    const char* model;
    const char* top;
    const char* side;
} sithRenderBoltArt;

static const sithRenderBoltArt sithRender_boltArt[] = {
    {"bow0.3do", "bow0top.mat", "bow0side.mat"},
    {"bow1.3do", "bry1top.mat", "bow1side.mat"},
    {"bry0.3do", "bry0top.mat", "bry0side.mat"},
    {"bry1.3do", "bry1top.mat", "bry1side.mat"},
    {"str0.3do", "str0top.mat", "str0side.mat"},
    {"rpt0.3do", "rpt0top.mat", "con0side.mat"},
    {"con0.3do", "con0top.mat", "con0side.mat"},
    {"eweb0.3do", "eweb0top.mat", "eweb0sid.mat"},
};

static int sithRender_SolidColor(const rdMaterial* mat)
{
    if (!mat || mat->num_texinfo != 1 || mat->num_textures || !mat->texinfos[0])
        return -1;
    const rdTexinfoHeader* h = &mat->texinfos[0]->header;
    return h->texture_type == 0 && h->solidColor < 256 ? (int)h->solidColor : -1;
}

static int sithRender_NormalizeEmission(rdVector3* out, double r, double g, double b)
{
    double top = r > g ? r : g;
    if (b > top) top = b;
    if (top <= 0.0 || (r == g && g == b))
        return 0;
    rdVector_Set3(out, r / top, g / top, b / top);
    return 1;
}

// Both retail con0 meshes have the same vertices, face material bindings and
// indices. Only the original geometry can acquire a light where none existed.
static int sithRender_OriginalConcMesh(const rdModel3* model)
{
    if (model->numGeos != 1 || model->aGeos[0].numMeshes != 1 || !model->aGeos[0].aMeshes)
        return 0;
    const rdMesh* mesh = model->aGeos[0].aMeshes;
    if (mesh->numVertices != 15 || mesh->numFaces != 11 || !mesh->aVertices || !mesh->faces)
        return 0;
    uint32_t hash = UINT32_C(2166136261);
    for (int i = 0; i < mesh->numVertices; ++i) {
        const rdVector3* v = &mesh->aVertices[i];
        const flex_t coords[3] = {v->x, v->y, v->z};
        for (int j = 0; j < 3; ++j) {
            double x = coords[j];
            if (!(x >= -1.0 && x <= 1.0))
                return 0;
            int q = (int)(x * 1000000.0 + (x < 0.0 ? -0.5 : 0.5));
            hash = (hash ^ (uint32_t)q) * UINT32_C(16777619);
        }
    }
    for (int i = 0; i < mesh->numFaces; ++i) {
        const rdFace* face = &mesh->faces[i];
        if (!face->vertexPosIdx || face->numVertices < 3 || face->numVertices > 4 ||
            (face->material != model->aMaterials[0] && face->material != model->aMaterials[1]))
            return 0;
        hash = (hash ^ (uint32_t)(face->material == model->aMaterials[1])) * UINT32_C(16777619);
        hash = (hash ^ face->numVertices) * UINT32_C(16777619);
        for (unsigned j = 0; j < face->numVertices; ++j)
            hash = (hash ^ (uint32_t)face->vertexPosIdx[j]) * UINT32_C(16777619);
    }
    return hash == UINT32_C(0x38d49a8c);
}

// Force Destruction has one indexed sprite cel. Keep the resolved source
// histogram, so simultaneous orbs and palette changes do not re-lock it.
static const rdMaterial* sithRender_orbMaterial;
static const tVBuffer* sithRender_orbBuffer;
static uint32_t sithRender_orbHistogram[256];
static rdVector3 sithRender_orbTrueColor;

static int sithRender_OrbEmission(const rdSprite* sprite, const rdColor24* palette, rdVector3* out)
{
    if (!sprite || __strcmpi(sprite->path, "forcedstruct_150.spr"))
        return 0;
    const rdMaterial* mat = sprite->face.material;
    if (!mat || __strcmpi(mat->mat_fpath, "forcedstruct.mat"))
        return 0;
    int solid = sithRender_SolidColor(mat);
    if (solid >= 0)
        return sithRender_NormalizeEmission(out, palette[solid].r, palette[solid].g, palette[solid].b);
    if (mat->num_texinfo != 1 || mat->num_textures != 1 || !mat->textures || !mat->texinfos[0] ||
        mat->texinfos[0]->texture_ptr != mat->textures)
        return 0;
    const rdTexture* texture = mat->textures;
    if (!texture->num_mipmaps || !texture->texture_struct[0])
        return 0;
#ifdef SDL2_RENDER
    if (texture->has_jkgm_override)
        return 0;
#endif
    tVBuffer* buf = texture->texture_struct[0];
    const int trueColor = buf->format.format.is16bit;
    if (buf->format.width <= 0 || buf->format.height <= 0 || buf->format.width > 1024 || buf->format.height > 1024 ||
        buf->format.rowSize < buf->format.width * (trueColor ? 2 : 1))
        return 0;
    if (mat != sithRender_orbMaterial || buf != sithRender_orbBuffer) {
        if (!stdDisplay_VBufferLock(buf))
            return 0;
        const uint8_t* data = (const uint8_t*)buf->surface_lock_alloc;
        if (!data) {
            stdDisplay_VBufferUnlock(buf);
            return 0;
        }
        memset(sithRender_orbHistogram, 0, sizeof(sithRender_orbHistogram));
        double r = 0, g = 0, b = 0;
        for (int y = 0; y < buf->format.height; ++y) {
            const uint8_t* row = data + (size_t)y * buf->format.rowSize;
            for (int x = 0; x < buf->format.width; ++x) {
                if (!trueColor) {
                    uint8_t index = row[x];
                    if (index && (!(texture->alpha_en & 1) || index != texture->color_transparent))
                        ++sithRender_orbHistogram[index];
                }
                else {
                    uint16_t v;
                    memcpy(&v, row + 2 * x, sizeof(v));
                    const int alpha = texture->alpha_en & 1;
                    if (alpha && !(v & 0x8000)) continue;
                    double cr = ((v >> (alpha ? 10 : 11)) & 31) / 31.0;
                    double cg = ((v >> 5) & (alpha ? 31 : 63)) / (alpha ? 31.0 : 63.0);
                    double cb = (v & 31) / 31.0;
                    double high = cr > cg ? cr : cg, low = cr < cg ? cr : cg;
                    if (cb > high) high = cb;
                    if (cb < low) low = cb;
                    r += cr * (high - low);
                    g += cg * (high - low);
                    b += cb * (high - low);
                }
            }
        }
        if (trueColor) {
            rdVector_Set3(&sithRender_orbTrueColor, 0, 0, 0);
            sithRender_NormalizeEmission(&sithRender_orbTrueColor, r, g, b);
        }
        stdDisplay_VBufferUnlock(buf);
        sithRender_orbMaterial = mat;
        sithRender_orbBuffer = buf;
    }
    if (trueColor) {
        *out = sithRender_orbTrueColor;
        return out->x > 0 || out->y > 0 || out->z > 0;
    }
    double r = 0, g = 0, b = 0;
    for (int i = 1; i < 256; ++i) {
        if (!sithRender_orbHistogram[i]) continue;
        const rdColor24 c = palette[i];
        int high = c.r > c.g ? c.r : c.g, low = c.r < c.g ? c.r : c.g;
        if (c.b > high) high = c.b;
        if (c.b < low) low = c.b;
        double weight = (double)sithRender_orbHistogram[i] * (high - low);
        r += c.r * weight;
        g += c.g * weight;
        b += c.b * weight;
    }
    return sithRender_NormalizeEmission(out, r, g, b);
}

// Existing thing light/flags have already been evaluated by the caller. The
// only new light is the unmodified primary concussion round's in-flight glow.
#include "sithRenderTdir.inc"

static int sithRender_PrepareThingLight(rdLight* light, const SithThing* thing)
{
    flex_t intensity = thing->light;
    if (jkTdir_active && jkPlayer_enableProjectileGlow && rdroid_curAcceleration > 0
        && intensity > 0 && sithRender_TdirLight(light, thing))
        return 1;
    if (!jkPlayer_enableProjectileGlow || rdroid_curAcceleration <= 0 || thing->type != SITH_THING_WEAPON)
        goto scalar;
    const rdColor24* palette = sithRender_ProjectilePalette(thing);
    if (!palette)
        goto scalar;
    rdVector3 color;
    int colored = 0;
    if (thing->renderData.type == RD_THING_MODEL3) {
        const rdModel3* model = thing->renderData.model3;
        if (!model || model->sizeMaterials != 2 || !model->aMaterials ||
            !model->aMaterials[0] || !model->aMaterials[1])
            goto scalar;
        for (size_t i = 0; i < sizeof(sithRender_boltArt) / sizeof(sithRender_boltArt[0]); ++i) {
            const sithRenderBoltArt* art = &sithRender_boltArt[i];
            if (__strcmpi(model->filename, art->model)) continue;
            const rdMaterial* top = model->aMaterials[0], *side = model->aMaterials[1];
            if (__strcmpi(top->mat_fpath, art->top)) {
                top = model->aMaterials[1];
                side = model->aMaterials[0];
            }
            if (__strcmpi(top->mat_fpath, art->top) || __strcmpi(side->mat_fpath, art->side))
                break;
            int index = sithRender_SolidColor(top);
            int core = sithRender_SolidColor(side);
            if (index < 0 || core < 0) break;
            colored = sithRender_NormalizeEmission(&color, palette[index].r, palette[index].g, palette[index].b);
            if (colored && intensity == 0.0 && !thing->bExplicitThingLight && index == 20 && core == 16 &&
                !__strcmpi(model->filename, "con0.3do") && thing->pTemplate &&
                thing->pTemplate == sithTemplate_GetTemplate("+concbullet") && sithRender_OriginalConcMesh(model))
                intensity = 0.30;
            break;
        }
    }
    else if (intensity > 0.0 && thing->renderData.type == RD_THING_SPRITE3)
        colored = sithRender_OrbEmission(thing->renderData.sprite3, palette, &color);
    if (colored && intensity > 0.0)
        sithRender_TintLight(light, &color);
scalar:
    light->intensity = intensity;
    return intensity > 0.0;
}


#else
static int sithRender_PrepareThingLight(rdLight* light, const SithThing* thing)
{
    light->intensity = thing->light;
    return thing->light > 0.0;
}
#endif

// Added: colored saber glow. Room for per-channel dynamic light on every world vertex.
static int sithRender_EnsureDynamicRGB(int numVertices)
{
    if (numVertices <= 0 || numVertices > INT_MAX / 3 || (size_t)numVertices > SIZE_MAX / sizeof(flex_t) / 3)
        return 0;
    if (numVertices <= sithRender_numVertDynamicRGB)
        return 1;

    flex_t* pNew = (flex_t*)SITH_ALLOC(sizeof(flex_t) * 3 * numVertices);
    if (!pNew)
        return 0;
    memset(pNew, 0, sizeof(flex_t) * 3 * numVertices);
    if (sithRender_aVertDynamicRGB)
        SITH_FREE(sithRender_aVertDynamicRGB);
    sithRender_aVertDynamicRGB = pNew;
    sithRender_numVertDynamicRGB = numVertices;
    return 1;
}

#ifdef QOL_IMPROVEMENTS
void sithRender_RenderDebugLight(flex_t intensity, rdVector3* pos)
{
#if 0
    rdVector3 scale_test;

    //intensity *= 10.0;
    
    scale_test.x = intensity * 2.0;
    scale_test.y = intensity * 2.0;
    scale_test.z = intensity * 2.0;

    lightDebugThing_model3->radius = 0;
    lightDebugThing->desiredLightMode = 0;
    lightDebugThing->geosetSelect = 0;
    lightDebugThing_model3->geosetSelect = 0;
    
    /*if (intensity == 1.0)
    {
        scale_test.x = intensity * 2.0;
    }*/
    
    rdMatrix_Identity34(&lightDebugThing_mat);
    rdMatrix_PreScale34(&lightDebugThing_mat, &scale_test);
    
    //printf("light %u: %f %f %f, %f\n", lightDebugNum++, pos->x, pos->y, pos->z, intensity);
    rdVector_Copy3(&lightDebugThing_mat.scale, pos);
    rdThing_Draw(lightDebugThing, &lightDebugThing_mat);
#endif
}

void sithRender_RenderDebugLight2(flex_t intensity, rdVector3* pos, rdVector3* norm)
{
#if 0
    rdVector3 scale_test;

    //intensity *= 10.0;
    
    scale_test.x = stdMath_Max((1.0 - norm->x) * intensity * (flex_t)2.0, (flex_t)1.0);
    scale_test.y = stdMath_Max((1.0 - norm->y) * intensity * (flex_t)2.0, (flex_t)1.0);
    scale_test.z = stdMath_Max((1.0 - norm->z) * intensity * (flex_t)2.0, (flex_t)1.0);

    lightDebugThing_model3->radius = 0;
    lightDebugThing->desiredLightMode = 0;
    lightDebugThing->geosetSelect = 0;
    lightDebugThing_model3->geosetSelect = 0;
    
    /*if (intensity == 1.0)
    {
        scale_test.x = intensity * 2.0;
    }*/
    
    rdMatrix_Identity34(&lightDebugThing_mat);
    rdMatrix_PreScale34(&lightDebugThing_mat, &scale_test);
    
    printf("light %u: %f %f %f, %f\n", lightDebugNum++, pos->x, pos->y, pos->z, intensity);
    rdVector_Copy3(&lightDebugThing_mat.scale, pos);
    rdThing_Draw(lightDebugThing, &lightDebugThing_mat);
#endif
}

void sithRender_RenderDebugLights()
{
    SithSector *sectorIter; // edx
    //rdLight **lightIter; // ebx
    //rdLight **curCamera_lights; // edi
    int *aVertIdxs; // edx
    rdLight **lightIter2; // edi
    //unsigned int v24; // [esp+8h] [ebp-13Ch]
    SithSector **aSectorIter; // [esp+Ch] [ebp-138h]
    flex_t attenuationMax; // [esp+40h] [ebp-104h]
    rdLight *tmpLights[64]; // [esp+44h] [ebp-100h] BYREF

    if (!sithRender_g_numVisibleSectors)
        return;

    aSectorIter = sithRender_aVisibleSectors;
    for (int k = 0; k < sithRender_g_numVisibleSectors; k++)
    {
        sectorIter = aSectorIter[k];
        
        //lightIter = tmpLights;
        //curCamera_lights = rdCamera_g_pCurCamera->aLights;
        
        sithRender_RenderDebugLight(1.0, &sectorIter->center);
        
        //v24 = 0;
        for (int i = 0; i < rdCamera_g_pCurCamera->numLights; i++)
        {
            sithRender_RenderDebugLight(rdCamera_g_pCurCamera->aLights[i]->intensity, &rdCamera_g_pCurCamera->aLightPositions[i]);
        
            /*flex_t distCalc = rdVector_Dist3(&rdCamera_g_pCurCamera->aLightPositions[i], &sectorIter->center);
            if ( (*curCamera_lights)->minRadius + sectorIter->radius > distCalc)
            {
                *lightIter++ = *curCamera_lights;
                ++v24;
            }
            ++curCamera_lights;*/
        }

        /*aVertIdxs = sectorIter->aVertIdxs;
        for (int j = 0; j < sectorIter->numVertices; j++)
        {
            int idx = *aVertIdxs;
            if ( sithWorld_g_pCurrentWorld->alloc_unk9c[idx] != sithRender_lastRenderTick )
            {
                sithWorld_g_pCurrentWorld->aVertDynamicLights[idx] = 0.0;
                lightIter2 = tmpLights;
                for (int i = 0; i < v24; i++)
                {
                    int id = (*lightIter2)->id;
                    flex_t distCalc = rdVector_Dist3(&rdCamera_g_pCurCamera->aLightPositions[id], &sithWorld_g_pCurrentWorld->aVertices[idx]);
                    if ( distCalc < (*lightIter2)->maxRadius )
                        sithWorld_g_pCurrentWorld->aVertDynamicLights[idx] = (*lightIter2)->intensity - distCalc * rdCamera_g_pCurCamera->attenuationMax + sithWorld_g_pCurrentWorld->aVertDynamicLights[idx];
                    if ( sithWorld_g_pCurrentWorld->aVertDynamicLights[idx] >= 1.0 )
                        break;
                    ++lightIter2;
                }
                sithWorld_g_pCurrentWorld->alloc_unk9c[idx] = sithRender_lastRenderTick;
            }
            aVertIdxs++;
        }*/
    }
}
#endif

// Added: Fullbright console cheat
int sithRender_bFullbright = 0;

#ifdef JK_HAS_LEVEL_FOG
static int sithRender_fogActive;

// Added: the modern world pass gets every field of the level's fog that the Classic shader gets.
static void sithRender_CopyFogToScene(std3D_sceneFrame_t* pScene, const std3DFogParams* pFog)
{
    pScene->fogEnabled     = 1;
    pScene->fogMode        = pFog->mode;
    pScene->fogColorRGB[0] = pFog->r;
    pScene->fogColorRGB[1] = pFog->g;
    pScene->fogColorRGB[2] = pFog->b;
    pScene->fogStart       = pFog->start;
    pScene->fogEnd         = pFog->end;
    pScene->fogDensity     = pFog->density;
    pScene->fogMaxOpacity  = pFog->maxOpacity;
    pScene->fogSkyFactor   = pFog->skyFogFactor;
    pScene->fogEmissiveAttenuation = pFog->emissiveAttenuation;
    pScene->fogRadial      = pFog->radial;
}

// Added: a fog file can list a material as sky or as exempt. rdCache.c asks for every face it
// draws with the Classic shader. The modern scene carries the answer on its triangles.
static uint32_t sithRender_FogSurfaceFlags(const rdMaterial* pMaterial)
{
    if (!sithRender_fogActive)
        return STD3D_SURF_FLAG_NONE;

    switch (sithFog_GetMaterialFogClass(pMaterial))
    {
        case SITH_FOG_SURFACE_EXEMPT:
            return STD3D_SURF_FLAG_FOG_EXEMPT;
        case SITH_FOG_SURFACE_SKY:
            return STD3D_SURF_FLAG_FOG_SKY;
        default:
            return STD3D_SURF_FLAG_NONE;
    }
}
#else
#define sithRender_fogActive 0
#define sithRender_FogSurfaceFlags(pMaterial) STD3D_SURF_FLAG_NONE
#endif

int sithRender_Startup()
{
    rdMaterial_RegisterLoader(sithMaterial_Load);
    rdModel3_RegisterLoader(sithModel_Load);
    rdKeyframe_RegisterLoader(sithKeyFrame_LoadEntry);
    sithRender_renderflags = 0;
    sithRender_pExtraThingRenderFunc = 0;

    return 1;
}

// Added: a JK level's own colored surface light. Set at sithRender_Open when a JK-mode level
// stores red, green and blue light for its surface corners (MotS-style four-channel rows),
// so its walls are drawn in that color, as its ARCHLIGHTING models then are.
static int sithRender_bLevelSurfaceRGB = 0;

#ifdef JKM_LIGHTING
// Added: whether a JK-mode world stores red, green and blue light for its surface corners
// (MotS-style four-channel rows, which sithSurface marks SITH_SURFACE_1000000). Stock JK
// levels store one value per corner. MotS draws its stored color through render flag 0x80.
static int sithRender_LevelStoresSurfaceRGB(const SithWorld* pWorld)
{
    if (Main_bIndy) // Added: always, and the flag means something else there
        return 1;
    if (Main_bMotsCompat || !pWorld || !pWorld->surfaces)
        return 0;

    for (int32_t i = 0; i < pWorld->numSurfaces; i++)
    {
        if (pWorld->surfaces[i].flags & SITH_SURFACE_1000000)
            return 1;
    }
    return 0;
}
#endif

// Added: whether a face's rows of red, green and blue light follow the one of plain brightness.
static int sithRender_FaceStoresRGB(const SithSurface* pSurface)
{
    return Main_bIndy || (pSurface->flags & SITH_SURFACE_1000000) != 0;
}

// Added: whether accelerated world surfaces are drawn from their stored red, green and blue
// light: always for MotS (render flag 0x80), and for a JK-mode level that stores its own
// colored surface light. The opaque and translucent world passes share this decision.
static int sithRender_WorldDrawsStoredRGB(void)
{
    return LIKELY(rdroid_curAcceleration) && ((sithRender_renderflags & 0x80) || sithRender_bLevelSurfaceRGB
#ifdef JKM_LIGHTING
        || sithRender_bColoredWorld
#endif
        );
}

// Every world pass can follow a model draw with independent lighting state.
static void sithRender_BindWorldDynamicLight(void)
{
#ifdef JKM_LIGHTING
    if (sithRender_bColoredWorld) {
        int numWorldVertices = sithWorld_g_pCurrentWorld->numVertices;
        sithRender_faceView.paDynamicRed = &sithRender_aVertDynamicRGB[0];
        sithRender_faceView.paDynamicGreen = &sithRender_aVertDynamicRGB[numWorldVertices];
        sithRender_faceView.paDynamicBlue = &sithRender_aVertDynamicRGB[numWorldVertices * 2];
    }
    else {
        sithRender_faceView.paDynamicRed = NULL;
        sithRender_faceView.paDynamicGreen = NULL;
        sithRender_faceView.paDynamicBlue = NULL;
    }
#endif
}

static void sithRender_FreeCpuAlbedoCache(void);

// MOTS altered
int sithRender_Open()
{
    sithRender_geoMode = RD_GEOMETRY_FULL;
    sithRender_lightMode = RD_LIGHTMODE_GOURAUD;
    sithRender_texMode = RD_TEXTUREMODE_PERSPECTIVE;

    for (int i = 0; i < SITHREND_NUM_LIGHTS; i++)
    {
        rdLight_NewEntry(&sithRender_aThingLights[i]);
    }

    // Added: Debugging
    if (!sithWorld_g_pCurrentWorld) {
        stdPlatform_Printf("OpenJKDF2: sithWorld_g_pCurrentWorld is NULL!\n");
    }

    rdColormap_SetCurrent(sithWorld_g_pCurrentWorld->colormaps);
    rdColormap_SetIdentity(sithWorld_g_pCurrentWorld->colormaps);

    sithRenderSky_Open(sithWorld_g_pCurrentWorld->horizontalPixelsPerRev, sithWorld_g_pCurrentWorld->horizonDistance, sithWorld_g_pCurrentWorld->ceilingSkyHeight);
#ifdef JK_HAS_LEVEL_FOG
    sithFog_OnLevelOpen(sithWorld_g_pCurrentWorld->map_jkl_fname);
    sithRender_fogActive = 0;
#endif
#ifdef OPENJKDF2_STD3D_SCENE_H
    std3D_sceneNotifyLevelChange(std3D_sceneGetCurrentFrame());
    sithRender_FreeCpuAlbedoCache();
#endif

    sithRender_lightingIRMode = 0; 
    sithRender_bResetCameraAspect = 0;

#ifdef JKM_LIGHTING
    // MOTS added
    sithRender_008d4094 = 0;
    sithRender_008d4098 = 0.0;
    sithRender_008d409c = 0.0;

    // Added: a JK level's own colored surface light. MotS levels already draw their walls in
    // color through render flag 0x80; a JK-mode level that ships four-channel surface rows
    // is drawn the same way. Stock JK levels store one value per corner and are unaffected.
    sithRender_bLevelSurfaceRGB = sithRender_LevelStoresSurfaceRGB(sithWorld_g_pCurrentWorld);
#endif

#ifdef QOL_IMPROVEMENTS
#if 0
    // Added: Light debug
    lightDebugThing = rdThing_New(NULL);
    if (!lightDebugThing_model3)
        lightDebugThing_model3 = rdModel3_Load("3d0\\lamp.3do");
    rdThing_SetModel3(lightDebugThing, lightDebugThing_model3);
    rdMatrix_Identity34(&lightDebugThing_mat);
#endif
#endif
    
    return 1;
}

void sithRender_Close()
{
#ifndef TARGET_RETRO_HOMEBREW
    sithRender_orbMaterial = NULL;
    sithRender_orbBuffer = NULL;
#endif
    // Added: Light debug
    //rdModel3_Free(lightDebugThing_model3); // TODO figure out weird free issues
    //rdThing_Free(lightDebugThing);

    sithRenderSky_Close();
    rdModel3_FreeColoredLightBuffer();
    if (sithRender_aVertDynamicRGB)
        SITH_FREE(sithRender_aVertDynamicRGB);
    sithRender_aVertDynamicRGB = NULL;
    sithRender_numVertDynamicRGB = 0;
#ifdef JK_HAS_LEVEL_FOG
    sithFog_OnLevelClose();
    sithRender_fogActive = 0;
#endif
#ifdef OPENJKDF2_STD3D_SCENE_H
    std3D_sceneNotifyLevelChange(std3D_sceneGetCurrentFrame());
#endif
#ifdef JKM_LIGHTING
    sithRender_FreeArchLightingBuffers();
#endif
    sithRender_bLevelSurfaceRGB = 0; // Added: a JK level's own colored surface light
#ifdef OPENJKDF2_STD3D_SCENE_H
    sithRender_FreeCpuAlbedoCache();
#endif
}

void sithRender_Shutdown()
{
#ifdef JKM_LIGHTING
    sithRender_FreeArchLightingBuffers();
#endif
#ifdef OPENJKDF2_STD3D_SCENE_H
    sithRender_FreeCpuAlbedoCache();
#endif
}

void sithRender_SetRenderFlags(int flags)
{
    sithRender_renderflags = flags;
}

int sithRender_GetRenderFlags()
{
    return sithRender_renderflags;
}

void sithRender_EnableIRMode(flex_t a, flex_t b)
{
    sithRender_lightingIRMode = 1;
    sithRender_f_83198C = stdMath_Clamp(a, 0.0, 1.0);
    sithRender_f_831990 = stdMath_Clamp(b, 0.0, 1.0);
}

void sithRender_DisableIRMode()
{
    sithRender_lightingIRMode = 0;
}

void sithRender_SetGeoMode(rdGeoMode_t geoMode)
{
    sithRender_geoMode = geoMode;
}

void sithRender_SetLightingMode(rdLightMode_t mode)
{
    sithRender_lightMode = mode;
}

void sithRender_SetTexMode(rdTexMode_t texMode)
{
    sithRender_texMode = texMode;
}

void sithRender_SetPalette(const void *palette)
{
    rdColormap_SetCurrent(sithWorld_g_pCurrentWorld->colormaps);
    rdColormap_SetIdentity(sithWorld_g_pCurrentWorld->colormaps);
    if ( rdroid_curAcceleration > 0 )
    {
        sithMaterial_UnloadAll();
        std3D_UnloadAllTextures();
        std3D_SetCurrentPalette((rdColor24 *)palette, 90);
    }
}

/* ---- Modern Graphics (Phases 2 & 3) Read-Only World-Space Scene Capture ---- */

#define SITHRENDER_CPU_ALBEDO_CACHE_CAP 1024u

typedef struct sithRender_cpuAlbedoEntry_t
{
    const void* packKey; // Added: stable JKGM metadata entry for this level
    const void* vbufKey;
    const void* palKey;
    int         alphaEn;
    uint32_t    transparentIdx;
    uint32_t    width;
    uint32_t    height;
    uint8_t*    rgba;
    uint8_t*    emission;
    uint32_t    emissionW, emissionH, atlasMask;
} sithRender_cpuAlbedoEntry_t;

static sithRender_cpuAlbedoEntry_t sithRender_cpuAlbedoCache[SITHRENDER_CPU_ALBEDO_CACHE_CAP];

// Added: bound the CPU storage added by replacements and oversized MATs.
// Keep the existing stock conversion independent of the native GPU budget.
static size_t sithRender_extraMapBytes;
static size_t sithRender_ExtraMapRoom(void)
{
#if defined(OPENJKDF2_VULKAN_BACKEND) && OPENJKDF2_VULKAN_BACKEND
    size_t budget = vk_dispatch_texture_budget();
    return budget > sithRender_extraMapBytes ? budget - sithRender_extraMapBytes : 0;
#else
    return 0;
#endif
}

static void sithRender_FreeCpuAlbedoCache(void)
{
    for (uint32_t i = 0; i < SITHRENDER_CPU_ALBEDO_CACHE_CAP; ++i) {
        free(sithRender_cpuAlbedoCache[i].rgba);
        free(sithRender_cpuAlbedoCache[i].emission);
    }
    memset(sithRender_cpuAlbedoCache, 0, sizeof(sithRender_cpuAlbedoCache));
    sithRender_extraMapBytes = 0;
}

static uint8_t sithRender_ExpandChannelBits(uint32_t v, uint32_t bits)
{
    if (bits == 0u || bits > 8u) return 0u;
    uint32_t maxV = (1u << bits) - 1u;
    return (uint8_t)((v * 255u + (maxV >> 1)) / maxV);
}

static const uint8_t* sithRender_GetCpuAlbedoRgba(tVBuffer* vbuf,
                                                  const rdColor24* pal,
                                                  const uint8_t* lightTable,
                                                  const uint8_t** outEmission,
                                                  int alphaEn,
                                                  uint32_t transparentIdx,
                                                  uint32_t* outW,
                                                  uint32_t* outH,
                                                  uint32_t* outAtlasMask)
{
    *outAtlasMask = 0;
    *outEmission = NULL;
    if (outW) *outW = 0;
    if (outH) *outH = 0;
    if (!vbuf || vbuf->format.width <= 0 || vbuf->format.height <= 0)
        return NULL;

    const uint32_t srcW = (uint32_t)vbuf->format.width;
    const uint32_t srcH = (uint32_t)vbuf->format.height;

    uintptr_t hVal = (uintptr_t)vbuf ^ ((uintptr_t)pal << 1) ^ ((uintptr_t)alphaEn * 1315423911u);
    uint32_t mask = SITHRENDER_CPU_ALBEDO_CACHE_CAP - 1u;
    uint32_t slot = (uint32_t)((hVal ^ (hVal >> 11) ^ (hVal >> 23)) & mask);

    for (uint32_t probe = 0; probe < SITHRENDER_CPU_ALBEDO_CACHE_CAP; ++probe) {
        sithRender_cpuAlbedoEntry_t* e = &sithRender_cpuAlbedoCache[(slot + probe) & mask];
        if (!e->vbufKey && !e->packKey) {
            uint32_t w = srcW, h = srcH;
            // Altered: admit large MATs by valid backing storage and available
            // bytes instead of dropping them at the old 2048-pixel edge.
            const int large = srcW > 2048u || srcH > 2048u;
            int tile = 0;
            if (large) {
                const unsigned bpp = vbuf->format.format.is16bit ? 2u : 1u;
                if (vbuf->format.rowSize <= 0 || vbuf->format.size <= 0 ||
                    srcW > (uint32_t)vbuf->format.rowSize / bpp ||
                    srcH > (size_t)vbuf->format.size / (size_t)vbuf->format.rowSize)
                    return NULL;
                // Paletted MATs can need a second RGBA allocation for glow.
                size_t maxBytesPerPixel = bpp == 1u && lightTable ? 8u : 4u;
                tile = srcW > sithRender_ExtraMapRoom() / maxBytesPerPixel / srcH;
                if (tile) w = h = STD3D_SCENE_ATLAS_TILE;
            }
            if (!stdDisplay_VBufferLock(vbuf))
                return NULL;
            const uint8_t* srcBase = (const uint8_t*)vbuf->surface_lock_alloc;
            if (!srcBase) {
                stdDisplay_VBufferUnlock(vbuf);
                return NULL;
            }

            uint8_t* dst = (uint8_t*)malloc((size_t)w * (size_t)h * 4u);
            if (!dst && large && !tile) {
                tile = 1;
                w = h = STD3D_SCENE_ATLAS_TILE;
                dst = (uint8_t*)malloc((size_t)w * h * 4u);
            }
            if (!dst) {
                stdDisplay_VBufferUnlock(vbuf);
                return NULL;
            }

            // Only the compatibility tile needs resampling. Index the source
            // using its original pitch, including any SDL row padding.
            uint32_t xs[STD3D_SCENE_ATLAS_TILE], ys[STD3D_SCENE_ATLAS_TILE];
            if (tile) {
                for (uint32_t i = 0; i < STD3D_SCENE_ATLAS_TILE; ++i) {
                    xs[i] = (uint32_t)((2u * i + 1u) * (uint64_t)srcW / (2u * STD3D_SCENE_ATLAS_TILE));
                    ys[i] = (uint32_t)((2u * i + 1u) * (uint64_t)srcH / (2u * STD3D_SCENE_ATLAS_TILE));
                }
            }
            if (vbuf->format.format.is16bit) {
                uint32_t pitch = (vbuf->format.rowSize >= srcW * 2u) ? vbuf->format.rowSize : (srcW * 2u);
#ifndef RDMATERIAL_MINIMIZE_STRUCTS
                uint32_t rBits = vbuf->format.format.r_bits;
                uint32_t gBits = vbuf->format.format.g_bits;
                uint32_t bBits = vbuf->format.format.b_bits;
                uint32_t rShift = vbuf->format.format.r_shift;
                uint32_t gShift = vbuf->format.format.g_shift;
                uint32_t bShift = vbuf->format.format.b_shift;
                int hasFmt = (rBits > 0u && gBits > 0u && bBits > 0u && rBits <= 8u && gBits <= 8u && bBits <= 8u);
#else
                int hasFmt = 0;
                uint32_t rBits = 5u, gBits = 6u, bBits = 5u, rShift = 11u, gShift = 5u, bShift = 0u;
#endif
                for (uint32_t y = 0; y < h; ++y) {
                    const uint16_t* row = (const uint16_t*)(srcBase + (size_t)(tile ? ys[y] : y) * pitch);
                    uint8_t* outRow = dst + (size_t)y * w * 4u;
                    for (uint32_t x = 0; x < w; ++x) {
                        uint16_t px = row[tile ? xs[x] : x];
                        uint8_t r8, g8, b8, a8;
                        if (hasFmt) {
                            uint32_t rv = (px >> rShift) & ((1u << rBits) - 1u);
                            uint32_t gv = (px >> gShift) & ((1u << gBits) - 1u);
                            uint32_t bv = (px >> bShift) & ((1u << bBits) - 1u);
                            r8 = sithRender_ExpandChannelBits(rv, rBits);
                            g8 = sithRender_ExpandChannelBits(gv, gBits);
                            b8 = sithRender_ExpandChannelBits(bv, bBits);
                            a8 = (alphaEn && (rBits + gBits + bBits) <= 15u) ? ((px & 0x8000u) ? 255u : 0u) : 255u;
                        } else if (!alphaEn) {
                            /* The usual case: rdMaterial passes on only the depth of a MAT, not its
                             * channel layout. RGB565 keeps red in the high bits. The GL renderer
                             * uploads it the other way around and swaps in its shader. */
                            r8 = sithRender_ExpandChannelBits((px >> 11u) & 0x1Fu, 5u);
                            g8 = sithRender_ExpandChannelBits((px >> 5u) & 0x3Fu, 6u);
                            b8 = sithRender_ExpandChannelBits((px >> 0u) & 0x1Fu, 5u);
                            a8 = 255u;
                        } else {
                            r8 = sithRender_ExpandChannelBits((px >> 10u) & 0x1Fu, 5u);
                            g8 = sithRender_ExpandChannelBits((px >> 5u) & 0x1Fu, 5u);
                            b8 = sithRender_ExpandChannelBits((px >> 0u) & 0x1Fu, 5u);
                            a8 = (px & 0x8000u) ? 255u : 0u;
                        }
                        outRow[x * 4u + 0u] = r8;
                        outRow[x * 4u + 1u] = g8;
                        outRow[x * 4u + 2u] = b8;
                        outRow[x * 4u + 3u] = a8;
                    }
                }
            } else {
                uint32_t pitch = (vbuf->format.rowSize >= srcW) ? vbuf->format.rowSize : srcW;
                const rdColor24* usePal = pal ? pal : (const rdColor24*)vbuf->palette;
                uint8_t tIdx = (uint8_t)(transparentIdx & 0xFFu);
                int triedGlow = 0;
                for (uint32_t y = 0; y < h; ++y) {
                    const uint8_t* row = srcBase + (size_t)(tile ? ys[y] : y) * pitch;
                    uint8_t* outRow = dst + (size_t)y * w * 4u;
                    for (uint32_t x = 0; x < w; ++x) {
                        uint8_t idx = row[tile ? xs[x] : x];
                        if (usePal) {
                            outRow[x * 4u + 0u] = usePal[idx].r;
                            outRow[x * 4u + 1u] = usePal[idx].g;
                            outRow[x * 4u + 2u] = usePal[idx].b;
                        } else {
                            outRow[x * 4u + 0u] = idx;
                            outRow[x * 4u + 1u] = idx;
                            outRow[x * 4u + 2u] = idx;
                        }
                        outRow[x * 4u + 3u] = (alphaEn && idx == tIdx) ? 0u : 255u;
                        /* Match the GL palette expansion: surviving row-zero colors
                         * carry their own light. Ordinary dark colors stay unlit. */
                        if (lightTable && usePal && idx && outRow[x * 4u + 3u]) {
                            rdColor24 base = usePal[idx], dark = usePal[lightTable[idx]];
                            float luma = .2126f * base.r + .7152f * base.g + .0722f * base.b;
                            float glow = .2126f * dark.r + .7152f * dark.g + .0722f * dark.b;
                            if (glow > 40.0f && glow >= .75f * luma) {
                                if (!triedGlow) {
                                    triedGlow = 1;
                                    e->emission = (uint8_t*)calloc((size_t)w * h, 4);
                                }
                                if (e->emission) {
                                    uint8_t* px = e->emission + 4u * (y * w + x);
                                    px[0] = dark.r; px[1] = dark.g; px[2] = dark.b; px[3] = 255;
                                }
                            }
                        }
                    }
                }
            }

            stdDisplay_VBufferUnlock(vbuf);

            e->atlasMask = tile ? 3u : 0u;
            if (large && !tile)
                sithRender_extraMapBytes += (size_t)w * h * (e->emission ? 8u : 4u);
            e->vbufKey        = (const void*)vbuf;
            e->palKey         = (const void*)pal;
            e->alphaEn        = alphaEn;
            e->transparentIdx = transparentIdx;
            e->width          = w;
            e->height         = h;
            e->rgba           = dst;
            *outEmission = e->emission;
            *outAtlasMask = e->atlasMask;
            if (outW) *outW = w;
            if (outH) *outH = h;
            return dst;
        }
        if (e->vbufKey == (const void*)vbuf && e->palKey == (const void*)pal &&
            e->alphaEn == alphaEn && e->transparentIdx == transparentIdx) {
            if (outW) *outW = e->width;
            if (outH) *outH = e->height;
            *outEmission = e->emission;
            *outAtlasMask = e->atlasMask;
            return e->rgba;
        }
    }
    return NULL;
}

#ifdef SITHRENDER_JKGM_ATLAS
// Vulkan keys its images by pixel address. Keep those addresses
// stable until the level changes even if GL evicts or reuses a surface.
static int sithRender_UsePackMaps(const rdDDrawSurface* dds, std3D_sceneMaterial_t* sm)
{
    const void* key = dds->cache_entry;
    if (!key || !dds->texture_loaded || !dds->texture_id) return 0;
    uintptr_t h = (uintptr_t)key;
    uint32_t mask = SITHRENDER_CPU_ALBEDO_CACHE_CAP - 1u;
    uint32_t slot = (uint32_t)((h ^ (h >> 11) ^ (h >> 23)) & mask);
    for (uint32_t probe = 0; probe < SITHRENDER_CPU_ALBEDO_CACHE_CAP; ++probe) {
        sithRender_cpuAlbedoEntry_t* e = &sithRender_cpuAlbedoCache[(slot + probe) & mask];
        if (!e->vbufKey && !e->packKey) {
            size_t room = sithRender_ExtraMapRoom();
            size_t before = room;
            jkgm_scene_map_t color, glow;
            if (!jkgm_make_scene_maps(dds, &color, &glow, &room)) return 0;
            sithRender_extraMapBytes += before - room;
            e->rgba = color.rgba;
            e->width = color.width;
            e->height = color.height;
            e->emission = glow.rgba;
            e->emissionW = glow.width;
            e->emissionH = glow.height;
            e->atlasMask = color.reduced | (glow.reduced << 1);
            e->packKey = key;
        }
        if (e->packKey == key && !!e->emission == !!dds->emissive_texture_id) {
            sm->cpuAlbedoRgba = e->rgba;
            sm->cpuEmissiveRgba = e->emission;
            sm->cpuAlbedoW = e->width;
            sm->cpuAlbedoH = e->height;
            sm->cpuEmissiveW = e->emissionW;
            sm->cpuEmissiveH = e->emissionH;
            sm->cpuAtlasMask = e->atlasMask;
            sm->flags |= STD3D_MAT_FLAG_JKGM_ATLAS;
            return 1;
        }
    }
    return 0;
}
#endif

static uint32_t sithRender_CaptureMaterialToScene(std3D_sceneFrame_t* scene,
                                                  rdMaterial* mat,
                                                  int wallCel,
                                                  const rdColormap* pSectorColormap,
                                                  uint32_t surfFlags,
                                                  float* outInvW,
                                                  float* outInvH)
{
    const std3D_modernConfig_t* mcfg = std3D_modernGetActiveConfig();
    const rdColor24* pal = NULL;
    if (pSectorColormap) {
        pal = pSectorColormap->colors;
    } else if (sithWorld_g_pCurrentWorld && sithWorld_g_pCurrentWorld->colormaps) {
        pal = sithWorld_g_pCurrentWorld->colormaps->colors;
    } else if (mat && mat->palette_alloc) {
        pal = mat->palette_alloc;
    }

    std3D_sceneMaterial_t sm;
    memset(&sm, 0, sizeof(sm));
    sm.albedoFactor[0] = 1.0f;
    sm.albedoFactor[1] = 1.0f;
    sm.albedoFactor[2] = 1.0f;
    sm.albedoFactor[3] = 1.0f;

    float texW = 64.0f;
    float texH = 64.0f;

    if (mat) {
        {
            const char* srcName = NULL;
#ifdef SITH_DEBUG_STRUCT_NAMES
            if (mat->mat_fpath[0]) srcName = mat->mat_fpath;
#endif
#if defined(SDL2_RENDER) || defined(RDMATERIAL_LRU_LOAD_UNLOAD)
            if ((!srcName || !srcName[0]) && mat->mat_full_fpath[0]) srcName = mat->mat_full_fpath;
#endif
            if (srcName && srcName[0]) {
                const char* slash = strrchr(srcName, '/');
                const char* bslash = strrchr(srcName, '\\');
                const char* base = srcName;
                if (slash && slash + 1 > base) base = slash + 1;
                if (bslash && bslash + 1 > base) base = bslash + 1;
                size_t baseLen = strlen(base);
                if (baseLen >= sizeof(sm.matName)) baseLen = sizeof(sm.matName) - 1;
                memcpy(sm.matName, base, baseLen);
                sm.matName[baseLen] = '\0';
            }
        }
        if (mat->num_texinfo > 0) {
            uint32_t cel = (wallCel < 0 || (uint32_t)wallCel >= mat->num_texinfo)
                ? mat->curCelNum : (uint32_t)wallCel;
            if (cel >= mat->num_texinfo) cel = 0;
            rdTexinfo* ti = mat->texinfos[cel];
            rdTexture* tex = (ti && (ti->header.texture_type & 8)) ? ti->texture_ptr : NULL;
            if (ti && !(ti->header.texture_type & 8) && pal) {
                uint8_t solidIdx = (uint8_t)(ti->header.solidColor & 0xFFu);
                sm.albedoFactor[0] = (float)pal[solidIdx].r / 255.0f;
                sm.albedoFactor[1] = (float)pal[solidIdx].g / 255.0f;
                sm.albedoFactor[2] = (float)pal[solidIdx].b / 255.0f;
            }
            if (tex) {
                int alphaEn = (tex->alpha_en & 1) ? 1 : 0;
                if (alphaEn) {
                    sm.flags |= STD3D_MAT_FLAG_ALPHA_TEST;
                }

                /* UV coordinates in JKL/3DO are always authored in mip-0 MAT texel space
                 * (even when JKGM substitutes a higher-res PNG override). */
                if (tex->texture_struct[0]) {
                    uint32_t w0 = tex->texture_struct[0]->format.width;
                    uint32_t h0 = tex->texture_struct[0]->format.height;
                    if (w0 > 0 && h0 > 0) {
                        sm.texWidth = w0;
                        sm.texHeight = h0;
                        texW = (float)w0;
                        texH = (float)h0;
                    }
                }

                /* Pick the highest-resolution uploaded surface (preferring mip 0, matching alpha_en) */
                rdDDrawSurface* dds = NULL;
                int foundMip = 0;
                uint32_t maxMips = tex->num_mipmaps;
                if (maxMips == 0 || maxMips > 4) maxMips = 4;
                for (uint32_t m = 0; m < maxMips; ++m) {
                    rdDDrawSurface* primary   = alphaEn ? &tex->alphaMats[m] : &tex->opaqueMats[m];
                    rdDDrawSurface* secondary = alphaEn ? &tex->opaqueMats[m] : &tex->alphaMats[m];
                    if (primary->texture_loaded && primary->texture_id != 0) {
                        dds = primary;
                        foundMip = (int)m;
                        break;
                    }
                    if (secondary->texture_loaded && secondary->texture_id != 0) {
                        dds = secondary;
                        foundMip = (int)m;
                        break;
                    }
                }
                if (!dds && rdroid_curAcceleration > 0 && tex->texture_struct[0]) {
                    if (rdMaterial_AddToTextureCache(mat, tex, 0, alphaEn ? 0 : 1, (int)cel)) {
                        dds = alphaEn ? &tex->alphaMats[0] : &tex->opaqueMats[0];
                        foundMip = 0;
                    }
                }
                if (!dds) {
                    dds = alphaEn ? &tex->alphaMats[0] : &tex->opaqueMats[0];
                    foundMip = 0;
                }

                if (dds) {
                    sm.albedoTexId = (uint32_t)dds->texture_id;
                    sm.surfacePtr = (const void*)dds;
#ifdef SDL2_RENDER
                    if (!dds->is_16bit && !tex->has_jkgm_override) {
                        sm.flags |= STD3D_MAT_FLAG_PALETTIZED_8BIT;
                    }
#else
                    if (!dds->is_16bit) {
                        sm.flags |= STD3D_MAT_FLAG_PALETTIZED_8BIT;
                    }
#endif
                    if (sm.texWidth == 0 && dds->width > 0 && dds->height > 0) {
                        sm.texWidth = dds->width << foundMip;
                        sm.texHeight = dds->height << foundMip;
                        texW = (float)sm.texWidth;
                        texH = (float)sm.texHeight;
                    }
#ifdef SDL2_RENDER
                    sm.emissiveTexId = dds->emissive_texture_id;
                    sm.displacementTexId = dds->displacement_texture_id;
                    if (dds->emissive_texture_id != 0) {
                        sm.flags |= STD3D_MAT_FLAG_HAS_EMISSIVE;
                    }
                    if (dds->displacement_texture_id != 0) {
                        sm.flags |= STD3D_MAT_FLAG_HAS_DISPLACEMENT;
                    }
                    // Altered: all zeros is a real setting. JkGfxMod packs use it for a picture
                    // that only glows, or shows nothing, like a muzzle flash at rest.
                    if (dds->texture_loaded) {
                        sm.albedoFactor[0] = (float)dds->albedo_factor[0];
                        sm.albedoFactor[1] = (float)dds->albedo_factor[1];
                        sm.albedoFactor[2] = (float)dds->albedo_factor[2];
                        sm.albedoFactor[3] = (float)dds->albedo_factor[3];
                    }
                    sm.emissiveFactor[0] = (float)dds->emissive_factor[0];
                    sm.emissiveFactor[1] = (float)dds->emissive_factor[1];
                    sm.emissiveFactor[2] = (float)dds->emissive_factor[2];
                    sm.displacementFactor = (float)dds->displacement_factor;
#endif
                }

                // Altered: resolve the uploaded replacement before choosing
                // CPU texels. Keep MAT dimensions above for JKL/3DO UVs.
                if (mcfg && mcfg->rendererBackend == STD3D_BACKEND_VULKAN) {
#ifdef SITHRENDER_JKGM_ATLAS
                    if (dds && tex->has_jkgm_override && !sithRender_UsePackMaps(dds, &sm)) {
                        // Preserve stock palette glow on fallback. A discarded
                        // map's multiplier must never become uniform light.
                        memset(sm.emissiveFactor, 0, sizeof(sm.emissiveFactor));
                        for (int c = 0; c < 4; ++c) sm.albedoFactor[c] = 1.0f;
                    }
#endif
                    if (!sm.cpuAlbedoRgba && tex->texture_struct[0]) {
                        sm.cpuAlbedoRgba = sithRender_GetCpuAlbedoRgba(
                            tex->texture_struct[0], pal,
                            pSectorColormap ? (const uint8_t*)pSectorColormap->lightlevel :
                                (sithWorld_g_pCurrentWorld && sithWorld_g_pCurrentWorld->colormaps ?
                                 (const uint8_t*)sithWorld_g_pCurrentWorld->colormaps->lightlevel : NULL),
                            &sm.cpuEmissiveRgba, alphaEn, tex->color_transparent,
                            &sm.cpuAlbedoW, &sm.cpuAlbedoH, &sm.cpuAtlasMask);
                    }
                }
            }
        }
    }

    if (surfFlags & STD3D_SURF_FLAG_ALPHA_TEST)  sm.flags |= STD3D_MAT_FLAG_ALPHA_TEST;
    if (surfFlags & STD3D_SURF_FLAG_TRANSLUCENT) sm.flags |= STD3D_MAT_FLAG_TRANSLUCENT;
    if (surfFlags & STD3D_SURF_FLAG_SKY)         sm.flags |= STD3D_MAT_FLAG_SKY;
    if (surfFlags & STD3D_SURF_FLAG_WATER)       sm.flags |= STD3D_MAT_FLAG_WATER;
    if (surfFlags & STD3D_SURF_FLAG_FULLBRIGHT)  sm.flags |= STD3D_MAT_FLAG_FULLBRIGHT;

    // Altered: share the stock PBR classification between faces and frames.
    std3D_sceneApplyPbrDefaults(scene, &sm, surfFlags);

    /* rdCache measures a picture through std3D_GetValidDimension, which caps it at 256, so a larger
     * MAT still covers one 256-unit tile. The captured scene has to use the same measure, or its
     * large pictures come out magnified next to the GL renderer's. */
    unsigned int validW = 0, validH = 0;
    std3D_GetValidDimension((unsigned int)texW, (unsigned int)texH, &validW, &validH);
    if (outInvW) *outInvW = validW ? (1.0f / (float)validW) : (1.0f / 64.0f);
    if (outInvH) *outInvH = validH ? (1.0f / (float)validH) : (1.0f / 64.0f);
    return std3D_sceneRegisterMaterial(scene, &sm);
}

static void sithRender_PackMatrix34(const rdMatrix34* m, float out[12])
{
    out[0]  = (float)m->rvec.x;  out[1]  = (float)m->rvec.y;  out[2]  = (float)m->rvec.z;
    out[3]  = (float)m->lvec.x;  out[4]  = (float)m->lvec.y;  out[5]  = (float)m->lvec.z;
    out[6]  = (float)m->uvec.x;  out[7]  = (float)m->uvec.y;  out[8]  = (float)m->uvec.z;
    out[9]  = (float)m->scale.x; out[10] = (float)m->scale.y; out[11] = (float)m->scale.z;
}

static void sithRender_TransformPoint34f(const rdMatrix34* m, const float in[3], float out[3])
{
    float x = in[0], y = in[1], z = in[2];
    out[0] = (float)m->rvec.x * x + (float)m->lvec.x * y + (float)m->uvec.x * z + (float)m->scale.x;
    out[1] = (float)m->rvec.y * x + (float)m->lvec.y * y + (float)m->uvec.y * z + (float)m->scale.y;
    out[2] = (float)m->rvec.z * x + (float)m->lvec.z * y + (float)m->uvec.z * z + (float)m->scale.z;
}

static void sithRender_TransformDir34f(const rdMatrix34* m, const float in[3], float out[3])
{
    float x = in[0], y = in[1], z = in[2];
    out[0] = (float)m->rvec.x * x + (float)m->lvec.x * y + (float)m->uvec.x * z;
    out[1] = (float)m->rvec.y * x + (float)m->lvec.y * y + (float)m->uvec.y * z;
    out[2] = (float)m->rvec.z * x + (float)m->lvec.z * y + (float)m->uvec.z * z;
}

/* Added: explosions, smoke, sparks and the like are flat pictures which turn to the camera. The captured scene
 * is all that the Modern and Vulkan pictures draw, so without this they had none of them.
 * paCorners: across and up from the middle, in the order of rdSprite_Draw. */
static void sithRender_CapturePictureToScene(std3D_sceneFrame_t* scene, rdMaterial* mat, int cel, const rdColormap* cmp,
                                             const float center[3], const float paCorners[4][2], const rdVector2* paUVs,
                                             uint32_t surfFlags, float light, float alpha,
                                             int32_t objectId, int32_t sectorId)
{
    float invW = 1.0f, invH = 1.0f;
    rdMaterial_EnsureDataForced(mat);
    uint32_t matId = sithRender_CaptureMaterialToScene(scene, mat, cel, cmp, surfFlags, &invW, &invH);
    if (matId < scene->materialCount && (scene->materials[matId].flags & STD3D_MAT_FLAG_ALPHA_TEST))
        surfFlags |= STD3D_SURF_FLAG_ALPHA_TEST;
    // An explosion's own light sits in the middle of its picture. The classic picture is not lit by it either.
    surfFlags |= STD3D_SURF_FLAG_LIGHT_VERTEX;
    surfFlags |= sithRender_FogSurfaceFlags(mat);

    std3D_sceneVertex_t corner[4];
    memset(corner, 0, sizeof(corner));
    for (int i = 0; i < 4; ++i) {
        for (int c = 0; c < 3; ++c) {
            corner[i].pos[c] = center[c] + paCorners[i][0] * scene->camera.camRight[c]
                                         + paCorners[i][1] * scene->camera.camUp[c];
            corner[i].prevPos[c] = corner[i].pos[c];
            corner[i].normal[c] = -scene->camera.camForward[c];
            corner[i].colorRGBA[c] = light;
        }
        corner[i].colorRGBA[3] = alpha;
        corner[i].uv[0] = (float)paUVs[i].x * invW;
        corner[i].uv[1] = (float)paUVs[i].y * invH;
    }
    for (int k = 1; k < 3; ++k) {
        std3D_sceneTri_t tri;
        tri.v[0] = corner[0];
        tri.v[1] = corner[k];
        tri.v[2] = corner[k + 1];
        tri.matId = matId;
        tri.surfaceFlags = surfFlags;
        tri.sectorId = sectorId;
        tri.objectId = objectId;
        std3D_sceneAddTriangle(scene, &tri);
    }
}

static void sithRender_CaptureSpriteOrParticlesToScene(SithThing* pThing, int32_t sectorId, float ambient)
{
    std3D_sceneFrame_t* scene = std3D_sceneGetCurrentFrame();
    rdThing* pRdThing = &pThing->renderData;
    const rdColormap* cmp = sithWorld_g_pCurrentWorld->aSectors[sectorId].colormap;
    int lightMode = sithRender_lightMode;
    if (pRdThing->curLightMode < lightMode) lightMode = pRdThing->curLightMode;

    if (pRdThing->type == RD_THING_SPRITE3 && pRdThing->sprite3) {
        rdSprite* sprite = pRdThing->sprite3;
        if (!sprite->face.material || !sprite->aTexVerticies || sprite->face.geometryMode <= RD_GEOMETRY_NONE)
            return;
        rdVector2* paUVs = sprite->aTexVerticies;
#if defined(QOL_IMPROVEMENTS) && !defined(TARGET_RETRO_HOMEBREW)
        rdVector2 aFitted[4];
        paUVs = rdMaterial_FitWholePicture(sprite->face.material, paUVs, aFitted, 4);
#endif
        float center[3] = { (float)pThing->position.x, (float)pThing->position.y, (float)pThing->position.z };
        for (int c = 0; c < 3; ++c)
            center[c] += (float)sprite->offset.x * scene->camera.camRight[c]
                       + (float)sprite->offset.y * scene->camera.camForward[c]
                       + (float)sprite->offset.z * scene->camera.camUp[c];
        const float w = (float)sprite->widthHalf, h = (float)sprite->heightHalf;
        const float aCorners[4][2] = { {-w, -h}, {w, -h}, {w, h}, {-w, h} };

        if (sprite->face.lightingMode < lightMode) lightMode = sprite->face.lightingMode;
        uint32_t flags = STD3D_SURF_FLAG_NONE;
        float light = (float)sprite->face.extraLight;
        if (light < ambient) light = ambient;
        if (light > 1.0f) light = 1.0f;
        if (lightMode == RD_LIGHTMODE_FULLYLIT || ambient >= 1.0f) {
            light = 1.0f;
            flags |= STD3D_SURF_FLAG_FULLBRIGHT;
        }
        float alpha = (float)sprite->opacity;
        if (sprite->face.type & RD_FF_TEX_TRANSLUCENT) alpha *= 0.5f;
        if (alpha < 1.0f) flags |= STD3D_SURF_FLAG_TRANSLUCENT;
        sithRender_CapturePictureToScene(scene, sprite->face.material, pRdThing->wallCel, cmp, center, aCorners, paUVs,
                                         flags, light, alpha, (int32_t)pThing->idx, sectorId);
    }
    else if (pRdThing->type == RD_THING_PARTICLE && pRdThing->particlecloud) {
        rdParticle* cloud = pRdThing->particlecloud;
        if (!cloud->material || !cloud->aVertices)
            return;
        // Every particle is a square of one color.
        const rdVector2 aUVs[4] = { {0.5, 0.5}, {0.5, 0.5}, {0.5, 0.5}, {0.5, 0.5} };
        const float r = (float)cloud->radius;
        const float aCorners[4][2] = { {-r, -r}, {r, -r}, {r, r}, {-r, r} };

        if ((int)cloud->lightingMode < lightMode) lightMode = cloud->lightingMode;
        int bFullyLit = lightMode == RD_LIGHTMODE_FULLYLIT || ambient >= 1.0f;
        rdMatrix34 place = pThing->orient;
        place.scale = pThing->position;
        for (uint32_t i = 0; i < cloud->numVertices; ++i) {
            const float local[3] = { (float)cloud->aVertices[i].x, (float)cloud->aVertices[i].y, (float)cloud->aVertices[i].z };
            float center[3];
            sithRender_TransformPoint34f(&place, local, center);
            sithRender_CapturePictureToScene(scene, cloud->material, cloud->aVertMatCelNums ? cloud->aVertMatCelNums[i] : 0,
                                             cmp, center, aCorners, aUVs,
                                             bFullyLit ? STD3D_SURF_FLAG_FULLBRIGHT : STD3D_SURF_FLAG_NONE,
                                             bFullyLit ? 1.0f : ambient, 1.0f, (int32_t)pThing->idx, sectorId);
        }
    }
}

static float sithRender_GetModernWorldFlash(void)
{
#ifdef JKM_LIGHTING
    if (sithRender_008d4094) {
        return (float)sithRender_008d4098;
    }
#endif
    return 0.0f;
}

static void sithRender_CaptureModel3ToSceneInternal(rdThing* pRdThing,
                                                    const SithThing* pThing,
                                                    const rdMatrix34* pRootOrient,
                                                    int32_t objectId,
                                                    int32_t sectorId,
                                                    float sectorAmb,
                                                    uint32_t extraSurfFlags)
{
    if (!std3D_modernNeedsSceneCapture(std3D_modernGetActiveConfig()))
        return;
    if (!pRdThing || pRdThing->type != RD_THING_MODEL3 || !pRdThing->model3)
        return;

    std3D_sceneFrame_t* scene = std3D_sceneGetCurrentFrame();
    rdModel3* model = pRdThing->model3;
    uint32_t geosetIdx = (pRdThing->geosetSelect == (uint32_t)-1) ? model->geosetSelect : pRdThing->geosetSelect;
    if (geosetIdx >= model->numGeos)
        return;

    rdGeoset* geoset = &model->aGeos[geosetIdx];
    if (!geoset->aMeshes || !model->aHierarchyNodes || model->numHNodes == 0)
        return;

    SithWorld* world = sithWorld_g_pCurrentWorld;
    const rdColormap* secCmp = (world && sectorId >= 0 && (uint32_t)sectorId < world->numSectors)
        ? world->aSectors[sectorId].colormap : NULL;
    int applyCmpTint = (secCmp && world && world->colormaps && secCmp != world->colormaps &&
                        (secCmp->tint.x > 0.0 || secCmp->tint.y > 0.0 || secCmp->tint.z > 0.0));

    float effFloor = sectorAmb;
    if (effFloor < 0.0f) effFloor = 0.0f;
    if (effFloor > 1.0f) effFloor = 1.0f;

#ifdef JKM_LIGHTING
    const sithArchLight* arch = NULL;
    int bArchRgb = 0;
    if (pThing && (pThing->flags & SITH_TF_LEVELGEO) && world &&
        pThing->archlightIdx >= 0 && pThing->archlightIdx < world->numArchLights && world->aArchlights) {
        const sithArchLight* cand = &world->aArchlights[pThing->archlightIdx];
        if (cand->numMeshes > 0 && cand->aMeshes && geoset->numMeshes <= (uint32_t)cand->numMeshes) {
            int archValid = 1;
            for (uint32_t mi = 0; mi < geoset->numMeshes; ++mi) {
                const rdMesh* gm = &geoset->aMeshes[mi];
                const sithArchLightMesh* am = &cand->aMeshes[mi];
                if (gm->numVertices < 0 || am->numVertices < gm->numVertices ||
                    (gm->numVertices > 0 && (!am->aMono || !am->aRed || !am->aGreen || !am->aBlue))) {
                    archValid = 0;
                    break;
                }
            }
            if (archValid) {
                arch = cand;
                bArchRgb = sithRender_WorldDrawsStoredRGB() || !Main_bMotsCompat;
                float secExtra = (sectorId >= 0 && (uint32_t)sectorId < world->numSectors)
                    ? (float)world->aSectors[sectorId].extraLight : 0.0f;
                effFloor = secExtra + sithRender_GetModernWorldFlash();
                if (effFloor < 0.0f) effFloor = 0.0f;
                if (effFloor > 1.0f) effFloor = 1.0f;
            }
        }
    }
#endif

    int thingLightCap = (int)sithRender_lightMode;
    if (pRdThing->curLightMode < thingLightCap && pRdThing->curLightMode >= 0) {
        thingLightCap = (int)pRdThing->curLightMode;
    }

    rdHierarchyNode* nodeStack[128];
    int stackTop = 0;
    nodeStack[stackTop++] = &model->aHierarchyNodes[0];

    while (stackTop > 0) {
        rdHierarchyNode* node = nodeStack[--stackTop];
        if (!node) continue;

        if (node->meshIdx != (uint32_t)-1 && node->meshIdx < geoset->numMeshes) {
            rdMesh* mesh = &geoset->aMeshes[node->meshIdx];
            if (mesh->geometryMode > 0 && mesh->aVertices && mesh->faces && mesh->numFaces > 0) {
                const rdMatrix34* jointMat = (pRdThing->paJointMatrices && node->idx < model->numHNodes)
                    ? &pRdThing->paJointMatrices[node->idx] : pRootOrient;
                if (jointMat) {
                    int32_t subObjId = (objectId >= 0) ? (objectId * 64 + (int32_t)node->idx) : -1;
                    float curMat[12];
                    sithRender_PackMatrix34(jointMat, curMat);
                    std3D_sceneRecordObjectTransform(scene, subObjId, curMat);

#ifdef JKM_LIGHTING
                    const sithArchLightMesh* archMesh = (arch && node->meshIdx < (uint32_t)arch->numMeshes)
                        ? &arch->aMeshes[node->meshIdx] : NULL;
#endif
                    int meshLightCap = thingLightCap;
                    if (mesh->lightingMode < meshLightCap && mesh->lightingMode >= 0) {
                        meshLightCap = (int)mesh->lightingMode;
                    }

                    for (int fi = 0; fi < mesh->numFaces; ++fi) {
                        rdFace* face = &mesh->faces[fi];
                        if (!face->geometryMode || face->numVertices < 3 || !face->vertexPosIdx)
                            continue;

                        uint32_t sFlags = extraSurfFlags | STD3D_SURF_FLAG_DYNAMIC_3DO;
                        if (face->type & RD_FF_DOUBLE_SIDED)    sFlags |= STD3D_SURF_FLAG_TWO_SIDED;
                        if (face->type & RD_FF_TEX_TRANSLUCENT) sFlags |= STD3D_SURF_FLAG_TRANSLUCENT;

                        int effMode = (int)face->lightingMode;
                        if (effMode > meshLightCap) effMode = meshLightCap;
                        if (sithRender_bFullbright) effMode = RD_LIGHTMODE_FULLYLIT;

                        float invW = 1.0f / 64.0f, invH = 1.0f / 64.0f;
                        uint32_t matId = sithRender_CaptureMaterialToScene(scene, face->material, (int)face->wallCel, secCmp, sFlags, &invW, &invH);
                        if (matId < scene->materialCount && (scene->materials[matId].flags & STD3D_MAT_FLAG_ALPHA_TEST)) {
                            sFlags |= STD3D_SURF_FLAG_ALPHA_TEST;
                        }
                        sFlags |= sithRender_FogSurfaceFlags(face->material);

                        int nVerts = (int)face->numVertices;
                        if (nVerts > 32) nVerts = 32;
                        std3D_sceneVertex_t polyVerts[32];
                        int validPoly = 1;

                        float faceNLocal[3] = { (float)face->normal.x, (float)face->normal.y, (float)face->normal.z };
                        float faceNWorld[3];
                        sithRender_TransformDir34f(jointMat, faceNLocal, faceNWorld);
                        float faceExtra = (float)face->extraLight;

                        for (int vi = 0; vi < nVerts; ++vi) {
                            int vIdx = face->vertexPosIdx[vi];
                            if (vIdx < 0 || vIdx >= mesh->numVertices) {
                                validPoly = 0;
                                break;
                            }
                            memset(&polyVerts[vi], 0, sizeof(polyVerts[vi]));
                            float localP[3] = {
                                (float)mesh->aVertices[vIdx].x,
                                (float)mesh->aVertices[vIdx].y,
                                (float)mesh->aVertices[vIdx].z
                            };
                            sithRender_TransformPoint34f(jointMat, localP, polyVerts[vi].pos);
                            std3D_sceneComputePrevPos(scene, subObjId, localP, polyVerts[vi].pos, polyVerts[vi].prevPos);

                            if (mesh->vertexNormals) {
                                float ln[3] = {
                                    (float)mesh->vertexNormals[vIdx].x,
                                    (float)mesh->vertexNormals[vIdx].y,
                                    (float)mesh->vertexNormals[vIdx].z
                                };
                                sithRender_TransformDir34f(jointMat, ln, polyVerts[vi].normal);
                            } else {
                                polyVerts[vi].normal[0] = faceNWorld[0];
                                polyVerts[vi].normal[1] = faceNWorld[1];
                                polyVerts[vi].normal[2] = faceNWorld[2];
                            }

                            if (face->vertexUVIdx && mesh->aTexVerticies) {
                                int uvIdx = face->vertexUVIdx[vi];
                                if (uvIdx >= 0 && (mesh->numUVs == 0 || uvIdx < mesh->numUVs)) {
                                    polyVerts[vi].uv[0] = ((float)mesh->aTexVerticies[uvIdx].x + (float)face->texVertOffset.x) * invW;
                                    polyVerts[vi].uv[1] = ((float)mesh->aTexVerticies[uvIdx].y + (float)face->texVertOffset.y) * invH;
                                }
                            }

                            float r = effFloor, g = effFloor, b = effFloor;
                            if (effMode == RD_LIGHTMODE_FULLYLIT) {
                                r = g = b = 1.0f;
                            } else if (effMode == RD_LIGHTMODE_NOTLIT) {
                                float c = faceExtra;
                                if (c < 0.0f) c = 0.0f;
                                if (c > 1.0f) c = 1.0f;
                                if (c < effFloor) c = effFloor;
                                r = g = b = c;
                            } else if (effMode == RD_LIGHTMODE_DIFFUSE) {
                                float c = 1.0f + faceExtra;
                                if (c < 0.0f) c = 0.0f;
                                if (c > 1.0f) c = 1.0f;
                                if (c < effFloor) c = effFloor;
                                r = g = b = c;
                            } else {
#ifdef JKM_LIGHTING
                                if (archMesh) {
                                    if (bArchRgb) {
                                        r = (float)archMesh->aRed[vIdx] + faceExtra;
                                        g = (float)archMesh->aGreen[vIdx] + faceExtra;
                                        b = (float)archMesh->aBlue[vIdx] + faceExtra;
                                    } else {
                                        float m = (float)archMesh->aMono[vIdx] + faceExtra;
                                        r = g = b = m;
                                    }
                                } else
#endif
                                if (mesh->vertices_i) {
                                    float m = (float)mesh->vertices_i[vIdx] + faceExtra;
                                    r = g = b = m;
                                } else {
                                    r = g = b = faceExtra;
                                }
                                if (r < 0.0f) r = 0.0f;
                                if (r > 1.5f) r = 1.5f;
                                if (g < 0.0f) g = 0.0f;
                                if (g > 1.5f) g = 1.5f;
                                if (b < 0.0f) b = 0.0f;
                                if (b > 1.5f) b = 1.5f;
                                if (r < effFloor) r = effFloor;
                                if (g < effFloor) g = effFloor;
                                if (b < effFloor) b = effFloor;
                            }

                            if (applyCmpTint) {
                                r *= (float)secCmp->tint.x;
                                g *= (float)secCmp->tint.y;
                                b *= (float)secCmp->tint.z;
                            }

                            polyVerts[vi].colorRGBA[0] = r;
                            polyVerts[vi].colorRGBA[1] = g;
                            polyVerts[vi].colorRGBA[2] = b;
                            polyVerts[vi].colorRGBA[3] = (sFlags & STD3D_SURF_FLAG_TRANSLUCENT) ? 0.5f : 1.0f;
                        }

                        if (!validPoly) continue;

                        for (int k = 1; k + 1 < nVerts; ++k) {
                            std3D_sceneTri_t tri;
                            tri.v[0] = polyVerts[0];
                            tri.v[1] = polyVerts[k];
                            tri.v[2] = polyVerts[k + 1];
                            tri.matId = matId;
                            tri.surfaceFlags = sFlags;
                            tri.sectorId = sectorId;
                            tri.objectId = objectId;
                            std3D_sceneAddTriangle(scene, &tri);
                        }
                    }
                }
            }
        }

        rdHierarchyNode* child = node->child;
        for (uint32_t ci = 0; ci < node->numChildren && child; ++ci) {
            int amputated = (pRdThing->paJointAmputationFlags && child->idx < model->numHNodes)
                ? pRdThing->paJointAmputationFlags[child->idx] : 0;
            if (!amputated && stackTop < 128) {
                nodeStack[stackTop++] = child;
            }
            child = child->nextSibling;
        }
    }
}

void sithRender_CaptureModel3ToScene(rdThing* pRdThing,
                                     const rdMatrix34* pRootOrient,
                                     int32_t objectId,
                                     int32_t sectorId,
                                     float sectorAmb,
                                     uint32_t extraSurfFlags)
{
    sithRender_CaptureModel3ToSceneInternal(pRdThing,
                                            pRdThing ? pRdThing->pThing : NULL,
                                            pRootOrient,
                                            objectId,
                                            sectorId,
                                            sectorAmb,
                                            extraSurfFlags);
}

static void sithRender_BeginModernSceneFrame(void)
{
    const std3D_modernConfig_t* mcfg = std3D_modernGetActiveConfig();
    if (!std3D_modernNeedsSceneCapture(mcfg))
        return;
    if (Main_bIndy) // Added: this path has no place for the level's own fog and sky yet, so classic lighting stays
        return;
    if (!rdCamera_g_pCurCamera || !rdCamera_g_pCurCamera->pClipFrustum)
        return;

    std3D_sceneFrame_t* scene = std3D_sceneGetCurrentFrame();
    std3D_sceneBeginFrame(scene, (uint32_t)rdroid_frameTrue);

    int vw = 640, vh = 480;
    if (rdCamera_g_pCurCamera->pCanvas) {
        int cw = rdCamera_g_pCurCamera->pCanvas->widthMinusOne - rdCamera_g_pCurCamera->pCanvas->xStart + 1;
        int ch = rdCamera_g_pCurCamera->pCanvas->heightMinusOne - rdCamera_g_pCurCamera->pCanvas->yStart + 1;
        if (cw > 0 && ch > 0) { vw = cw; vh = ch; }
    }
    float aspect = (vh > 0) ? ((float)vw / (float)vh) : (16.0f / 9.0f);
    float fovXDeg = (float)rdCamera_g_pCurCamera->fov;
    if (fovXDeg < 10.0f) fovXDeg = 90.0f;
    float fovXRad = fovXDeg * (3.14159265358979323846f / 180.0f);
    float fovYRad = 2.0f * atanf(tanf(fovXRad * 0.5f) / aspect);

    float nearP = (float)rdCamera_g_pCurCamera->pClipFrustum->nearPlane;
    float farP  = (float)rdCamera_g_pCurCamera->pClipFrustum->farPlane;
    if (nearP < 0.005f) nearP = 0.005f;
    if (!rdCamera_g_pCurCamera->pClipFrustum->bClipFar && farP < 64.0f) farP = 64.0f;
    if (farP < nearP + 10.0f) farP = nearP + 64.0f;

    float jx = 0.0f, jy = 0.0f;
    if (std3D_modernNeedsMotionVectors(mcfg)) {
        std3D_modernGetHaltonJitter((uint32_t)rdroid_frameTrue, vw, vh, &jx, &jy);
    }

    float camPos[3]   = { (float)rdCamera_g_camMatrix.scale.x, (float)rdCamera_g_camMatrix.scale.y, (float)rdCamera_g_camMatrix.scale.z };
    float camRight[3] = { (float)rdCamera_g_camMatrix.rvec.x,  (float)rdCamera_g_camMatrix.rvec.y,  (float)rdCamera_g_camMatrix.rvec.z };
    float camFwd[3]   = { (float)rdCamera_g_camMatrix.lvec.x,  (float)rdCamera_g_camMatrix.lvec.y,  (float)rdCamera_g_camMatrix.lvec.z };
    float camUp[3]    = { (float)rdCamera_g_camMatrix.uvec.x,  (float)rdCamera_g_camMatrix.uvec.y,  (float)rdCamera_g_camMatrix.uvec.z };

    std3D_sceneSetCamera(scene, camPos, camRight, camFwd, camUp,
                         fovYRad, aspect, nearP, farP, vw, vh, jx, jy);

    if (sithCamera_g_pCurCamera && sithCamera_g_pCurCamera->sector) {
        float amb = (float)(sithCamera_g_pCurCamera->sector->ambientLight + sithCamera_g_pCurCamera->sector->extraLight);
        amb *= 0.28f;
        if (amb < 0.025f) amb = 0.025f;
        if (amb > 0.25f) amb = 0.25f;
        scene->ambientRGB[0] = amb;
        scene->ambientRGB[1] = amb;
        scene->ambientRGB[2] = amb * 1.05f;
    }

#ifdef JK_HAS_LEVEL_FOG
    if (sithRender_fogActive) {
        std3DFogParams fp;
        if (sithFog_GetCurrentParams(&fp) && fp.enabled) {
            sithRender_CopyFogToScene(scene, &fp);
        }
    }
#endif
}

static void sithRender_CaptureModernSceneGeometryAndLights(void)
{
    const std3D_modernConfig_t* mcfg = std3D_modernGetActiveConfig();
    if (!std3D_modernNeedsSceneCapture(mcfg))
        return;
    if (!sithWorld_g_pCurrentWorld || !sithWorld_g_pCurrentWorld->aVertices)
        return;

    std3D_sceneFrame_t* scene = std3D_sceneGetCurrentFrame();
    SithWorld* world = sithWorld_g_pCurrentWorld;
    int bStoredRGB = sithRender_WorldDrawsStoredRGB();
    int hasSkySurface = 0;
    int camSectorHasSky = 0;
    SithSector* camSec = sithCamera_g_pCurCamera ? sithCamera_g_pCurCamera->sector : NULL;
    float worldFlash = sithRender_GetModernWorldFlash();

    /* Preserve the corner lighting designed into large polygons, keeping a
     * per-pixel share for local falloff and traced contact shadows. Coloured
     * weapon lights stay analytical so a blade never supplies both terms. */
    float cornerShare = mcfg->lightBalance == 1 ? 1.0f : mcfg->lightBalance == 2 ? 0.0f : 0.70f;
    if (!(sithRender_renderflags & 2) || !world->aVertDynamicLights || !world->alloc_unk9c ||
        !rdCamera_g_pCurCamera || !rdCamera_g_pCurCamera->numLights || scene->lightCount)
        cornerShare = 0.0f;
    if (!mcfg->gpuLighting && mcfg->rendererBackend != STD3D_BACKEND_VULKAN)
        cornerShare = 0.0f;

    /* 1. Capture visible world-space sector geometry (static walls/floors/ceilings/water/sky) */
    for (int si = 0; si < sithRender_g_numVisibleSectors; ++si) {
        SithSector* sec = sithRender_aVisibleSectors[si];
        if (!sec) continue;

        /* Classic Sith: sec->ambientLight is ONLY for 3DO Things; world sector surfaces
         * strictly use Clamp(sec->extraLight + worldFlash, 0, 1) as their floor (sithRender.c:3300). */
        float secExtraFloor = (float)sec->extraLight + worldFlash;
        if (secExtraFloor < 0.0f) secExtraFloor = 0.0f;
        if (secExtraFloor > 1.0f) secExtraFloor = 1.0f;

        float secThingAmb = (float)(sec->ambientLight + sec->extraLight) + worldFlash;
        if (secThingAmb < 0.0f) secThingAmb = 0.0f;
        if (secThingAmb > 1.0f) secThingAmb = 1.0f;

        int applyCmpTint = (sec->colormap && world->colormaps && sec->colormap != world->colormaps &&
                            (sec->colormap->tint.x > 0.0 || sec->colormap->tint.y > 0.0 || sec->colormap->tint.z > 0.0));

        if (sec->surfaces) {
            for (uint32_t fi = 0; fi < sec->numSurfaces; ++fi) {
                SithSurface* s = &sec->surfaces[fi];
                rdFace* face = &s->surfaceInfo.face;
                if (!face->geometryMode || face->numVertices < 3 || !face->vertexPosIdx)
                    continue;
                if (s->pAdjoin && (!face->material || face->geometryMode == RD_GEOMETRY_NONE))
                    continue;

                uint32_t sFlags = STD3D_SURF_FLAG_NONE;
                if (s->flags & (SITH_SURFACE_CEILING_SKY | SITH_SURFACE_HORIZON_SKY)) {
                    sFlags |= STD3D_SURF_FLAG_SKY;
                    hasSkySurface = 1;
                    if (sec == camSec) {
                        camSectorHasSky = 1;
                    }
                }
                if (s->flags & (SITH_SURFACE_WATER | SITH_SURFACE_PUDDLE | SITH_SURFACE_VERYDEEPWATER)) {
                    sFlags |= STD3D_SURF_FLAG_WATER;
                }
                if (s->flags & SITH_SURFACE_METAL) {
                    sFlags |= STD3D_SURF_FLAG_METAL;
                }
                if (face->type & RD_FF_DOUBLE_SIDED) {
                    sFlags |= STD3D_SURF_FLAG_TWO_SIDED;
                }
                if (face->type & RD_FF_TEX_TRANSLUCENT) {
                    sFlags |= STD3D_SURF_FLAG_TRANSLUCENT;
                }

                int effMode = (int)face->lightingMode;
                if (effMode > (int)sithRender_lightMode) {
                    effMode = (int)sithRender_lightMode;
                }
                if (sithRender_bFullbright) {
                    effMode = RD_LIGHTMODE_FULLYLIT;
                }

                float invW = 1.0f / 64.0f, invH = 1.0f / 64.0f;
                uint32_t matId = sithRender_CaptureMaterialToScene(scene, face->material, (int)face->wallCel, sec->colormap, sFlags, &invW, &invH);
                if (matId < scene->materialCount && (scene->materials[matId].flags & STD3D_MAT_FLAG_ALPHA_TEST)) {
                    sFlags |= STD3D_SURF_FLAG_ALPHA_TEST;
                }
                sFlags |= sithRender_FogSurfaceFlags(face->material);

                int nVerts = (int)face->numVertices;
                if (nVerts > 32) nVerts = 32;
                std3D_sceneVertex_t polyVerts[32];
                int validPoly = 1;

                int hasRowRGB = (bStoredRGB && (s->flags & SITH_SURFACE_1000000) && s->surfaceInfo.intensities);
                float faceExtra = (float)face->extraLight;

                for (int vi = 0; vi < nVerts; ++vi) {
                    int vIdx = face->vertexPosIdx[vi];
                    if (vIdx < 0 || vIdx >= (int)world->numVertices) {
                        validPoly = 0;
                        break;
                    }
                    memset(&polyVerts[vi], 0, sizeof(polyVerts[vi]));
                    polyVerts[vi].pos[0] = (float)world->aVertices[vIdx].x;
                    polyVerts[vi].pos[1] = (float)world->aVertices[vIdx].y;
                    polyVerts[vi].pos[2] = (float)world->aVertices[vIdx].z;
                    polyVerts[vi].prevPos[0] = polyVerts[vi].pos[0];
                    polyVerts[vi].prevPos[1] = polyVerts[vi].pos[1];
                    polyVerts[vi].prevPos[2] = polyVerts[vi].pos[2];

                    polyVerts[vi].normal[0] = (float)face->normal.x;
                    polyVerts[vi].normal[1] = (float)face->normal.y;
                    polyVerts[vi].normal[2] = (float)face->normal.z;

                    if (face->vertexUVIdx && world->aTexVerticies) {
                        int uvIdx = face->vertexUVIdx[vi];
                        if (uvIdx >= 0 && (world->numTexVertices == 0 || uvIdx < (int)world->numTexVertices)) {
                            polyVerts[vi].uv[0] = ((float)world->aTexVerticies[uvIdx].x + (float)face->texVertOffset.x) * invW;
                            polyVerts[vi].uv[1] = ((float)world->aTexVerticies[uvIdx].y + (float)face->texVertOffset.y) * invH;
                        }
                    }

                    float r = secExtraFloor, g = secExtraFloor, b = secExtraFloor;
                    if ((sFlags & STD3D_SURF_FLAG_SKY) || effMode == RD_LIGHTMODE_FULLYLIT) {
                        r = g = b = 1.0f;
                    } else if (effMode == RD_LIGHTMODE_NOTLIT) {
                        float c = faceExtra;
                        if (c < 0.0f) c = 0.0f;
                        if (c > 1.0f) c = 1.0f;
                        if (c < secExtraFloor) c = secExtraFloor;
                        r = g = b = c;
                    } else if (effMode == RD_LIGHTMODE_DIFFUSE) {
                        float c = 1.0f + faceExtra;
                        if (c < 0.0f) c = 0.0f;
                        if (c > 1.0f) c = 1.0f;
                        if (c < secExtraFloor) c = secExtraFloor;
                        r = g = b = c;
                    } else {
                        if (hasRowRGB) {
                            r = (float)s->surfaceInfo.intensities[face->numVertices + vi] + faceExtra;
                            g = (float)s->surfaceInfo.intensities[face->numVertices * 2 + vi] + faceExtra;
                            b = (float)s->surfaceInfo.intensities[face->numVertices * 3 + vi] + faceExtra;
                        } else if (s->surfaceInfo.intensities) {
                            float lv = (float)s->surfaceInfo.intensities[vi] + faceExtra;
                            r = g = b = lv;
                        } else {
                            r = g = b = faceExtra;
                        }
                        if (cornerShare > 0 && world->alloc_unk9c[vIdx] == sithRender_lastRenderTick) {
                            float red = (float)world->aVertDynamicLights[vIdx], green = red, blue = red;
#ifdef JKM_LIGHTING
                            if (sithRender_bColoredWorld) {
                                red = (float)sithRender_aVertDynamicRGB[vIdx];
                                green = (float)sithRender_aVertDynamicRGB[world->numVertices + vIdx];
                                blue = (float)sithRender_aVertDynamicRGB[2 * world->numVertices + vIdx];
                            }
#endif
                            sFlags |= cornerShare == 1.0f ? STD3D_SURF_FLAG_LIGHT_VERTEX : STD3D_SURF_FLAG_LIGHT_BLEND;
                            /* Split the contribution after the original per-corner
                             * clamp. Saturated corners must not leak extra light. */
                            r += cornerShare * fminf(red, 1.0f - r);
                            g += cornerShare * fminf(green, 1.0f - g);
                            b += cornerShare * fminf(blue, 1.0f - b);
                        }
                        if (r < 0.0f) { r = 0.0f; }
                        if (r > 1.0f) { r = 1.0f; }
                        if (g < 0.0f) { g = 0.0f; }
                        if (g > 1.0f) { g = 1.0f; }
                        if (b < 0.0f) { b = 0.0f; }
                        if (b > 1.0f) { b = 1.0f; }
                        if (r < secExtraFloor) { r = secExtraFloor; }
                        if (g < secExtraFloor) { g = secExtraFloor; }
                        if (b < secExtraFloor) { b = secExtraFloor; }
                    }

                    if (applyCmpTint && !(sFlags & STD3D_SURF_FLAG_SKY)) {
                        r *= (float)sec->colormap->tint.x;
                        g *= (float)sec->colormap->tint.y;
                        b *= (float)sec->colormap->tint.z;
                    }

                    polyVerts[vi].colorRGBA[0] = r;
                    polyVerts[vi].colorRGBA[1] = g;
                    polyVerts[vi].colorRGBA[2] = b;
                    polyVerts[vi].colorRGBA[3] = (sFlags & STD3D_SURF_FLAG_TRANSLUCENT) ? 0.55f : 1.0f;

                    if (sFlags & STD3D_SURF_FLAG_SKY) {
                        /* The picture hangs on the view and not on the face. A sky isn't lit,
                         * so red carries the divisor of its coordinates. */
                        rdVector3 place;
                        sithRenderSky_WorldToPicture(&place, s, &world->aVertices[vIdx]);
                        polyVerts[vi].uv[0] = (float)place.x * invW;
                        polyVerts[vi].uv[1] = (float)place.y * invH;
                        polyVerts[vi].colorRGBA[0] = (float)place.z;

                        if (scene->camera.hasPrevViewProj) {
                            sithRenderSky_WorldToLastWorld(&place, s, &world->aVertices[vIdx]);
                            polyVerts[vi].prevPos[0] = (float)place.x;
                            polyVerts[vi].prevPos[1] = (float)place.y;
                            polyVerts[vi].prevPos[2] = (float)place.z;
                        }
                    }
                }

                if (!validPoly) continue;

                /* Match the Classic world strip in sithRender_RenderSectors.
                 * Its first diagonal joins corners 1 and n-1. A fan from 0
                 * changes the interpolation of baked light across the face,
                 * especially on quads with two opposite bright corners. */
                int pivot = 0, left = 1, right = nVerts - 1;
                for (int k = 0; k < nVerts - 2; ++k) {
                    std3D_sceneTri_t tri;
                    tri.v[0] = polyVerts[pivot];
                    tri.v[1] = polyVerts[left];
                    tri.v[2] = polyVerts[right];
                    if (k & 1)
                        pivot = right--;
                    else
                        pivot = left++;
                    tri.matId = matId;
                    tri.surfaceFlags = sFlags;
                    tri.sectorId = (int32_t)sec->id;
                    tri.objectId = -1;
                    std3D_sceneAddTriangle(scene, &tri);
                }
            }
        }

        /* Capture SITH_TF_LEVELGEO 3DOs across all visible sectors (with MotS ARCHLIGHT RGB support) */
        int lgSafeguard = 0;
        for (SithThing* th = sec->pFirstThingInSector; th && lgSafeguard < SITH_MAX_THINGS; th = th->pNextThingInSector, ++lgSafeguard) {
            if (!(th->flags & SITH_TF_LEVELGEO))
                continue;
            if (th->flags & (SITH_TF_DISABLED | SITH_TF_10 | SITH_TF_DESTROYED))
                continue;
            if (sithCamera_g_pCurCamera && !(sithCamera_g_pCurCamera->type & 0x1FC) &&
                th == sithCamera_g_pCurCamera->pPrimaryFocusThing) {
                continue;
            }
            if (th->renderData.type == RD_THING_MODEL3 && th->renderData.model3 &&
                th->renderData.curGeoMode > RD_GEOMETRY_NONE) {
                rdMatrix34 worldOrient = th->orient;
                worldOrient.scale = th->position;
                sithRender_CaptureModel3ToSceneInternal(&th->renderData, th, &worldOrient,
                                                        (int32_t)th->idx, (int32_t)sec->id,
                                                        secThingAmb, STD3D_SURF_FLAG_NONE);
            }
        }
    }

    /* 2. Capture visible things: 3DO models (actors, droids, ships, doors, items), sprites and particles */
    for (int si = 0; si < sithRender_numThingSectors; ++si) {
        SithSector* sec = sithRender_aThingSectors[si];
        if (!sec) continue;
        float secAmb = (float)(sec->ambientLight + sec->extraLight) + worldFlash;
        if (secAmb < 0.0f) secAmb = 0.0f;
        if (secAmb > 1.0f) secAmb = 1.0f;

        int safeguard = 0;
        for (SithThing* th = sec->pFirstThingInSector; th && safeguard < SITH_MAX_THINGS; th = th->pNextThingInSector, ++safeguard) {
            if (th->flags & SITH_TF_LEVELGEO)
                continue;
            if (th->flags & (SITH_TF_DISABLED | SITH_TF_10 | SITH_TF_DESTROYED))
                continue;
            if (sithCamera_g_pCurCamera && !(sithCamera_g_pCurCamera->type & 0x1FC) &&
                th == sithCamera_g_pCurCamera->pPrimaryFocusThing) {
                continue;
            }
            if (th->renderData.curGeoMode <= RD_GEOMETRY_NONE)
                continue;
            float thingFloor = secAmb;
            if ((th->flags & SITH_TF_EMITLIGHT) && th->light > 0.0) {
                float tl = (float)th->light;
                if (tl > 1.0f) tl = 1.0f;
                if (tl > thingFloor) thingFloor = tl;
            }
            if (th->renderData.type == RD_THING_SPRITE3 || th->renderData.type == RD_THING_PARTICLE) {
                sithRender_CaptureSpriteOrParticlesToScene(th, (int32_t)sec->id, thingFloor);
            }
            else if (th->renderData.type == RD_THING_MODEL3 && th->renderData.model3) {
                rdMatrix34 worldOrient = th->orient;
                worldOrient.scale = th->position;
                sithRender_CaptureModel3ToSceneInternal(&th->renderData, th, &worldOrient,
                                                        (int32_t)th->idx, (int32_t)sec->id,
                                                        thingFloor, STD3D_SURF_FLAG_NONE);
            }
        }
    }

    /* 3. Capture dynamic GPU point lights (blasters, explosions, sector/thing lights) */
    if (rdCamera_g_pCurCamera) {
        uint32_t existingCapsules = scene->lightCount;
        int nLights = rdCamera_g_pCurCamera->numLights;
        if (nLights > 64) nLights = 64;
        for (int li = 0; li < nLights; ++li) {
            rdLight* rl = rdCamera_g_pCurCamera->aLights[li];
            if (!rl || rl->intensity <= 0.0) continue;

            /* Models, specular and unbaked faces need the whole light.
             * World shaders apportion only the diffuse component. */
            float lp[3] = {
                (float)rdCamera_g_pCurCamera->aLightPositions[li].x,
                (float)rdCamera_g_pCurCamera->aLightPositions[li].y,
                (float)rdCamera_g_pCurCamera->aLightPositions[li].z
            };

            /* Skip point light if already represented by a more accurate lightsaber capsule emitter */
            int coveredByCapsule = 0;
            for (uint32_t ci = 0; ci < existingCapsules; ++ci) {
                const std3D_sceneLight_t* cl = &scene->lights[ci];
                if (cl->type != STD3D_LIGHT_CAPSULE_SABER) continue;
                float mx = 0.5f * (cl->posA[0] + cl->posB[0]) - lp[0];
                float my = 0.5f * (cl->posA[1] + cl->posB[1]) - lp[1];
                float mz = 0.5f * (cl->posA[2] + cl->posB[2]) - lp[2];
                if (mx * mx + my * my + mz * mz < 1.44f) {
                    coveredByCapsule = 1;
                    break;
                }
            }
            if (coveredByCapsule) continue;

            float col[3] = { (float)rl->rgb.x, (float)rl->rgb.y, (float)rl->rgb.z };
            if (col[0] <= 0.0f && col[1] <= 0.0f && col[2] <= 0.0f) {
                col[0] = col[1] = col[2] = 1.0f;
            }
            float radius = (float)rl->maxRadius;
            if (radius <= 0.0f) continue;
            std3D_sceneAddPointLight(scene, lp, col, (float)rl->intensity,
                                     radius, (li < 4) ? 1 : 0, -1, -1);
        }
    }

    /* 4. Configure outdoor sky sun/sky tint vs enclosed indoor ambient fill.
     * Only add a directional sun light when the camera sector itself is outdoors (camSectorHasSky),
     * so distant sky windows never fire an unoccluded sun beam through indoor rooms/corridors! */
    if (camSectorHasSky) {
        scene->skyColorRGB[0] = 0.20f;
        scene->skyColorRGB[1] = 0.28f;
        scene->skyColorRGB[2] = 0.42f;
        float sunDir[3] = { 0.35f, -0.45f, 0.82f };
        float sunCol[3] = { 1.0f, 0.96f, 0.88f };
        std3D_sceneAddDirectionalSkyLight(scene, sunDir, sunCol, 0.55f, 1);
    } else if (hasSkySurface) {
        scene->skyColorRGB[0] = 0.14f;
        scene->skyColorRGB[1] = 0.19f;
        scene->skyColorRGB[2] = 0.28f;
    } else {
        /* Closed indoor room/corridor: dark ambient sky bounce prevents PT whiteout */
        scene->skyColorRGB[0] = scene->ambientRGB[0] * 0.20f;
        scene->skyColorRGB[1] = scene->ambientRGB[1] * 0.20f;
        scene->skyColorRGB[2] = scene->ambientRGB[2] * 0.25f;
    }
    sithRenderSky_KeepView();
}

void sithRender_Draw()
{
    SithSector *v2; // edi
    SithSector *v4; // eax
    flex_t a2; // [esp+0h] [ebp-28h]
    flex_t v7; // [esp+8h] [ebp-20h]
    flex_t v9; // [esp+8h] [ebp-20h]
    flex_t a3; // [esp+1Ch] [ebp-Ch] BYREF
    flex_t a4; // [esp+24h] [ebp-4h] BYREF

    //printf("%x %x %x\n", sithRender_texMode, rdroid_curTextureMode, sithRender_lightMode);

    //lightDebugNum = 0; // Added

#ifdef TARGET_TWL
    //sithRender_geoMode = RD_GEOMETRY_SOLID;
    //sithRender_lightMode = RD_LIGHTMODE_DIFFUSE;
    //sithRender_texMode = RD_TEXTUREMODE_PERSPECTIVE;
    //rdroid_curVertexColorMode = 0;
#endif

    // Keeping this here in case I need to check for weird corruption again
#if 0
    for (int i = 0; i < sithWorld_g_pCurrentWorld->numThingsLoaded; i++)
    {
        SithThing* v16 = &sithWorld_g_pCurrentWorld->aThings[i];
        if (v16->moveType == SITH_MT_PATH)
        {
            if (v16->trackParams.loadedFrames < 0) {
                stdPlatform_Printf("OpenJKDF2: Track thing 0x%x %s has corrupted loadedFrames %x %x\n", i, v16->aName, v16->trackParams.loadedFrames, v16->trackParams.sizeFrames);
            }
        }
    }

    for (int i = 0; i < sithWorld_g_pCurrentWorld->numThingTemplates; i++)
    {
        SithThing* v16 = &sithWorld_g_pCurrentWorld->aThingTemplates[i];
        if (v16->moveType == SITH_MT_PATH)
        {
            if (v16->trackParams.loadedFrames < 0 || v16->trackParams.sizeFrames <= 0) {
                stdPlatform_Printf("OpenJKDF2: Template track thing 0x%x %s has corrupted loadedFrames %x %x\n", i, v16->aName, v16->trackParams.loadedFrames, v16->trackParams.sizeFrames);
            }
        }
    }
#endif

    sithRenderSky_Update();
    if (!sithRender_geoMode)
        return;

    rdSetGeometryMode(sithRender_geoMode);

    // Added: Fullbright console cheat
    if (sithRender_bFullbright)
        rdSetLightingMode(RD_LIGHTMODE_FULLYLIT);
    else if (sithRender_lightingIRMode)
        rdSetLightingMode(2);
    else
        rdSetLightingMode(sithRender_lightMode);

    rdSetTextureMode(sithRender_texMode);
    rdSetRenderOptions(rdGetRenterOptions() | 2);

    // Somehow backface culling on aModels got unset...?
#ifdef QOL_IMPROVEMENTS
    rdSetRenderOptions(rdGetRenterOptions() | 1);
#endif

    if (!sithCamera_g_pCurCamera || !sithCamera_g_pCurCamera->sector)
        return;

    sithPlayer_SetScreenTint(sithCamera_g_pCurCamera->sector->tint.x, sithCamera_g_pCurCamera->sector->tint.y, sithCamera_g_pCurCamera->sector->tint.z);
#ifdef JK_HAS_LEVEL_FOG
    sithFog_UpdateFrame(sithCamera_g_pCurCamera->sector, &sithCamera_g_pCurCamera->lookPos, sithTime_g_frameTimeFlex);
    sithRender_fogActive = sithFog_IsActive() || Main_bIndy; // Altered: Infernal Machine levels bring fog along
#endif

    // TODO: Verify this is expensive
#ifndef TARGET_TWL
    if ( (sithCamera_g_pCurCamera->sector->flags & 2) != 0 )
    {
        flex_t fov = sithCamera_g_pCurCamera->fov;
        flex_t aspect = sithCamera_g_pCurCamera->aspectRatio;

#ifdef QOL_IMPROVEMENTS
        if (!Main_bIndy) // Altered: a scene of Infernal Machine chooses its own
            fov = jkPlayer_fov;
        aspect = sithMain_lastAspect;
#endif
        stdMath_SinCos(sithTime_g_secGameTime * 70.0, &a3, &a4);
        rdCamera_SetFOV(&sithCamera_g_pCurCamera->rdCamera, a3 + fov);
        stdMath_SinCos(sithTime_g_secGameTime * 100.0, &a3, &a4);
        rdCamera_SetAspectRatio(&sithCamera_g_pCurCamera->rdCamera, a3 * 0.016666668 + aspect);
        sithRender_bResetCameraAspect = 1;
    }
    else if ( sithRender_bResetCameraAspect )
    {
        rdCamera_SetFOV(&sithCamera_g_pCurCamera->rdCamera, sithCamera_g_pCurCamera->fov);
        rdCamera_SetAspectRatio(&sithCamera_g_pCurCamera->rdCamera, sithCamera_g_pCurCamera->aspectRatio);
        sithRender_bResetCameraAspect = 0;
    }
#endif

    rdSetSortingMethod(0);
    rdSetMipDistances(&sithWorld_g_pCurrentWorld->mipmapDistance);
    rdSetCullFlags(1);
    sithRender_g_numVisibleSectors = 0;
    sithRender_numThingSectors = 0;
    sithRender_numThingLights = 0;
    sithRender_numSecorFrustrums = 0;

    // Added: colored saber glow. Every light starts white; saber lights set their color as they're added.
    sithRender_bColoredLights = 0;
    sithRender_bColoredWorld = 0;
    for (int i = 0; i < SITHREND_NUM_LIGHTS; i++) {
        rdVector_Set3(&sithRender_aThingLights[i].rgb, 1.0, 1.0, 1.0);
    }
    sithRender_numAlphaAdjoins = 0;
    sithRender_numSpritesToDraw = 0;
    sithRender_numRenderedSectors = 0;
    sithRender_nongeoThingsDrawn = 0;
    sithRender_geoThingsDrawn = 0;
    rdCamera_ClearLights(rdCamera_g_pCurCamera);
    sithRender_BeginModernSceneFrame();
    //printf("------\n");
    sithRender_adjoinSafeguard = 0; // Added: safeguard

    // Added: noclip
    if (!(g_debugmodeFlags & DEBUGFLAG_NOCLIP)) {
        sithPlayer_bNoClippingRend = 0;
    }

#ifdef TARGET_TWL
    int testClip = stdPlatform_GetTimeMsec();

    // Added: noclip
    if (!sithPlayer_bNoClippingRend) {
        //sithRender_BuildVisibleSectorList(sithCamera_g_pCurCamera->sector, rdCamera_g_pCurCamera->pClipFrustum, 0.0, 0);
        sithRender_renderflags |= 4;
        sithRender_f_82F4B0 = rdCamera_g_pCurCamera->pClipFrustum->farPlane * 1.5;
        sithRender_KindaClipAssignFrustum(sithCamera_g_pCurCamera->sector, rdCamera_g_pCurCamera->pClipFrustum, 0, 0);
        sithRender_KindaClip(sithCamera_g_pCurCamera->sector, rdCamera_g_pCurCamera->pClipFrustum, 0.0, 0);
        sithRender_renderflags &= ~4;
    }
    else {
        sithPlayer_bNoClippingRend = 0;
        sithRender_renderflags |= 4;
        sithRender_f_82F4B0 = 3.0;
        sithRender_NoClip(sithCamera_g_pCurCamera->sector, rdCamera_g_pCurCamera->pClipFrustum, 0.0, 0);
        sithRender_renderflags &= ~4;
        sithPlayer_bNoClippingRend = 1;

        rdVector3 camPos = sithCamera_g_pCurCamera->lookPos;
        for (int i = 0; i < sithWorld_g_pCurrentWorld->numSectors; i++)
        {
            SithSector* pSectorIter = &sithWorld_g_pCurrentWorld->aSectors[i];
            if (pSectorIter == sithCamera_g_pCurCamera->sector) {
                //continue;
            }
            if (pSectorIter->clipVisited == sithRender_lastRenderTick || pSectorIter->renderTick == sithRender_lastRenderTick) {
                continue;
            }
            /*flex_t dist = rdMath_DistancePointToPlane(&sithCamera_g_pCurCamera->lookPos, &rdCamera_g_pCurCamera->orient.lvec, &pSectorIter->center);
            if (dist + (pSectorIter->radius * 3.5) < 0.0) {
                continue;
            }
            if (dist - (pSectorIter->radius * 3.5) > SITHCAMERA_ZFAR * 2) {
                continue;
            }*/

            rdVector3 centerTrans = pSectorIter->center;
            rdMatrix_TransformPoint34Acc(&centerTrans, &rdCamera_g_pCurCamera->orient);
            int clipTestA = rdClip_SphereInFrustrum(rdCamera_g_pCurCamera->pClipFrustum, &centerTrans, 0.0);
            int clipTestB = rdClip_SphereInFrustrum(rdCamera_g_pCurCamera->pClipFrustum, &centerTrans, pSectorIter->radius);
            if (clipTestA == SPHERE_FULLY_INSIDE) {

            }
            else if (clipTestB == SPHERE_FULLY_OUTSIDE) {
                continue;
            }

            sithPlayer_bNoClippingRend = 0;
            sithRender_NoClip(pSectorIter, rdCamera_g_pCurCamera->pClipFrustum, 0.0, 0);
            sithPlayer_bNoClippingRend = 1;
        }
    }

#else
    // Added: noclip
    if (!sithPlayer_bNoClippingRend) {
        //sithRender_BuildVisibleSectorList(sithCamera_g_pCurCamera->sector, rdCamera_g_pCurCamera->pClipFrustum, 0.0, 0);
#if 0
        sithRender_KindaClipAssignFrustum(sithCamera_g_pCurCamera->sector, rdCamera_g_pCurCamera->pClipFrustum, 0, 0);
        sithRender_KindaClip(sithCamera_g_pCurCamera->sector, rdCamera_g_pCurCamera->pClipFrustum, 0.0, 0);
#else
        sithRender_BuildVisibleSectorList(sithCamera_g_pCurCamera->sector, rdCamera_g_pCurCamera->pClipFrustum, 0.0, 0);
#endif
    }
    else {
        rdVector3 camPos = sithCamera_g_pCurCamera->lookPos;
        for (int i = 0; i < sithWorld_g_pCurrentWorld->numSectors; i++)
        {
            SithSector* pSectorIter = &sithWorld_g_pCurrentWorld->aSectors[i];
            if (pSectorIter == sithCamera_g_pCurCamera->sector) {
                //continue;
            }
            if (pSectorIter->clipVisited == sithRender_lastRenderTick || pSectorIter->renderTick == sithRender_lastRenderTick) {
                continue;
            }

            // Only render aSectors that are in front of the camera near plane
            /*flex_t dist = rdMath_DistancePointToPlane(&sithCamera_g_pCurCamera->lookPos, &rdCamera_g_pCurCamera->orient.uvec, &pSectorIter->center);
            if (dist + (pSectorIter->radius * 3.5) < 0.0) {
                continue;
            }
            if (dist - (pSectorIter->radius) > SITHCAMERA_ZFAR) {
                continue;
            }*/

            rdVector3 centerTrans = pSectorIter->center;
            rdMatrix_TransformPoint34Acc(&centerTrans, &rdCamera_g_pCurCamera->orient);
            if (rdClip_SphereInFrustrum(rdCamera_g_pCurCamera->pClipFrustum, &centerTrans, pSectorIter->radius * 3.5) == SPHERE_FULLY_OUTSIDE) {
                flex_t dist = rdVector_Dist3(&sithCamera_g_pCurCamera->lookPos, &pSectorIter->center);
                if (dist + (pSectorIter->radius * 3.5) < 0.0) {
                    continue;
                }
            }

            sithRender_BuildVisibleSectorList(pSectorIter, rdCamera_g_pCurCamera->pClipFrustum, 0.0, 0);
        }
    }
#endif
#ifdef TARGET_TWL
    int testClipEnd = stdPlatform_GetTimeMsec();
#endif

#ifdef TARGET_TWL
    int testLights = stdPlatform_GetTimeMsec();
#endif
    // TWL: 0ms
    sithRender_BuildVisibleSectorsThingList();
    
    if ( (sithRender_renderflags & 2) != 0 )
        sithRender_BuildDynamicLights();

    // Added: colored saber glow. Models drawn this frame (players, items, your
    // first-person hands) take colored lights per channel.
    rdModel3_bAllowColoredLights = sithRender_bColoredLights;

#ifdef JKM_LIGHTING
    // MOTS added
    if (sithRender_008d4094 != 0) {
        int local_8, iVar6, iVar5;

        if (0.0 <= sithRender_008d4098) {
            local_8 = 1;
            if (sithRender_008d4098 < 0.0) {
                local_8 = 0;
            }
        }
        else {
            local_8 = 0xffffffff;
        }
        flex_t fVar3 = sithRender_008d4098 - (flex_t)local_8 * sithRender_008d409c * sithTime_g_frameTimeFlex;
        if (0.0 <= sithRender_008d4098) {
            if (sithRender_008d4098 < 0.0) {
                iVar6 = 0;
            }
            else {
                iVar6 = 1;
            }
        }
        else {
            iVar6 = -1;
        }
        if (0.0 <= fVar3) {
            if (fVar3 > 0.0) {
                iVar5 = 1;
            }
            else {
                iVar5 = 0;
            }
        }
        else {
            iVar5 = -1;
        }
        sithRender_008d4098 = fVar3;
        if (iVar6 != iVar5) {
            sithRender_008d4098 = 0.0;
        }
        if (sithRender_008d4098 == 0.0) {
            sithRender_008d4094 = 0;
            sithRender_008d4098 = 0.0;
            sithRender_008d409c = 0.0;
        }
    }
#endif
#ifdef TARGET_TWL
    int testLightsEnd = stdPlatform_GetTimeMsec();

    int testLevelGeo = stdPlatform_GetTimeMsec();
#endif

    // TWL: 16ms
    sithRender_RenderSectors();

#ifdef TARGET_TWL
    int testLevelGeoEnd = stdPlatform_GetTimeMsec();

    int testThings = stdPlatform_GetTimeMsec();
#endif

    // TWL: 10-20ms
    if ( sithRender_numThingSectors )
        sithRender_RenderThings();

#ifdef TARGET_TWL
    int testThingsEnd = stdPlatform_GetTimeMsec();

    int testAlpha = stdPlatform_GetTimeMsec();
#endif

#ifdef DW_LASERS
    // Added: DroidWorks laser/beam pass
    if ( Main_bDwCompat )
        dwLaser_DrawAll();
#endif

    // TWL: 0ms
    if ( sithRender_numAlphaAdjoins
#ifdef SITH_COLORED_ROOMS
      || sithRender_numSortedThings // Added
#endif
    )
        sithRender_RenderAlphaAdjoins();

    sithRender_CaptureModernSceneGeometryAndLights();

    rdSetCullFlags(3);
#ifdef QOL_IMPROVEMENTS
    //sithRender_RenderDebugLights();
#endif

#ifdef TARGET_TWL
    int testAlphaEnd = stdPlatform_GetTimeMsec();
    char resetConsole[16];
    int consoleX, consoleY;
    consoleGetCursor(NULL, &consoleX, &consoleY);
    snprintf(resetConsole, sizeof(resetConsole)-1, "\x1b[%d;%dH", consoleY, consoleX);
    printf("\x1b[8;0H                               \rclp=%d lts=%d geo=%d thg=%d al=%d %d \n                        \n", testClipEnd - testClip, testLightsEnd - testLights, testLevelGeoEnd - testLevelGeo, testThingsEnd - testThings, testAlphaEnd - testAlpha, sithRender_g_numVisibleSectors);
    stdPlatform_Printf(resetConsole);
#endif
}

// MOTS altered?
// Added: depth safety
void sithRender_BuildVisibleSectorList(SithSector *pSector, rdClipFrustum *pFrustrum, flex_t prevAdjoinDistAdd, int depth)
{
    int v5; // ecx
    rdClipFrustum *frustum; // edx
    SithThing *thing; // esi
    unsigned int lightIdx; // ecx
    SithSurfaceAdjoin *adjoinIter; // ebx
    SithSurface *adjoinSurface; // esi
    rdMaterial *adjoinMat; // eax
    rdVector3 *v20; // eax
    int v25; // eax
    unsigned int v27; // edi
    rdClipFrustum *v31; // ecx
    rdClipFrustum outClip; // [esp+Ch] [ebp-74h] BYREF
    rdVector3 vertex_out; // [esp+40h] [ebp-40h] BYREF
    int v45; // [esp+4Ch] [ebp-34h]
    rdTexinfo *v51; // [esp+64h] [ebp-1Ch]

    // Clip visited hardening
    // Does not help much, but no visual harm either
#ifdef QOL_IMPROVEMENTS
    if (pSector->clipVisited == sithRender_lastRenderTick) {
        pSector->pClipFrustum = rdCamera_g_pCurCamera->pClipFrustum;
        return;
    }
#endif

    if ( pSector->renderTick == sithRender_lastRenderTick )
    {
        pSector->pClipFrustum = rdCamera_g_pCurCamera->pClipFrustum;
    }
    else
    {
        pSector->renderTick = sithRender_lastRenderTick;
        // Added: Prevent crashing
        if (sithRender_g_numVisibleSectors >= SITH_MAX_VISIBLE_SECTORS) {
            jk_printf("OpenJKDF2: Hit max visible sectors.\n");
            return;
        }
        // Added: Prevent crashing
        if (sithRender_numSecorFrustrums >= SITH_MAX_VISIBLE_SECTORS) {
            jk_printf("OpenJKDF2: Hit max visible sector clip frustums.\n");
            return;
        }
        // Added: Prevent crashing
        if (sithRender_numThingSectors >= SITH_MAX_VISIBLE_SECTORS_2) {
            jk_printf("OpenJKDF2: Hit max visible sectors (2).\n");
            return;
        }

        sithRender_aVisibleSectors[sithRender_g_numVisibleSectors++] = pSector;
        if (!(pSector->flags & SITH_SECTOR_SEEN) && !(g_debugmodeFlags & DEBUGFLAG_NOCLIP)) // Added: don't send sighted stuff in noclip, otherwise the whole map reveals
        {
            pSector->flags |= SITH_SECTOR_SEEN;
            if ( (pSector->flags & SITH_SECTOR_COGLINKED) != 0 )
                sithCog_SectorSendMessage(pSector, 0, SITH_MESSAGE_SIGHTED);
        }
        frustum = &sithRender_aSectorFrustrums[sithRender_numSecorFrustrums++];
        _memcpy(frustum, pFrustrum, sizeof(rdClipFrustum));
        thing = pSector->pFirstThingInSector;
        pSector->pClipFrustum = frustum;
        lightIdx = sithRender_numThingLights;

        // Added: safety
        int safeguard = 0;
        while ( thing )
        {
            if ( lightIdx >= 0x20 )
                break;

            // Added: safety
            if (++safeguard >= SITH_MAX_THINGS)
                break;

            // Debug, add extra light from player
#if 0
            if (thing->type == SITH_THING_PLAYER)
            {
                rdMatrix_TransformPoint34(&vertex_out, &thing->actorParams.lightOffset, &thing->orient);
                rdVector_Add3Acc(&vertex_out, &thing->position);
                sithRender_aThingLights[sithRender_numThingLights].intensity = 1.0;//thing->actorParams.lightIntensity;
                rdCamera_AddLight(rdCamera_g_pCurCamera, &sithRender_aThingLights[sithRender_numThingLights], &vertex_out);
                lightIdx = ++sithRender_numThingLights;
            }
#endif

            if ((thing->flags & SITH_TF_EMITLIGHT)
                 && !(thing->flags & (SITH_TF_DISABLED|SITH_TF_10|SITH_TF_DESTROYED)))
            {
                if (sithRender_PrepareThingLight(&sithRender_aThingLights[lightIdx], thing))
                {
                    rdCamera_AddLight(rdCamera_g_pCurCamera, &sithRender_aThingLights[lightIdx], &thing->position);
                    lightIdx = ++sithRender_numThingLights;
                }

                if ( (thing->type == SITH_THING_ACTOR || thing->type == SITH_THING_PLAYER) && lightIdx < 0x20 )
                {
                    if ( (thing->actorParams.flags & SITH_AF_HEADLIGHT) != 0 && thing->actorParams.lightIntensity > 0.0 )
                    {
                        rdMatrix_TransformPoint34(&vertex_out, &thing->actorParams.lightOffset, &thing->orient);
                        rdVector_Add3Acc(&vertex_out, &thing->position);
                        sithRender_aThingLights[sithRender_numThingLights].intensity = thing->actorParams.lightIntensity;
                        rdCamera_AddLight(rdCamera_g_pCurCamera, &sithRender_aThingLights[sithRender_numThingLights], &vertex_out);
                        lightIdx = ++sithRender_numThingLights;
                    }
                    if (lightIdx < SITHREND_NUM_LIGHTS && thing->actorParams.timeLeftLengthChange > 0.0)
                    {
                        sithRender_aThingLights[lightIdx].intensity = thing->actorParams.timeLeftLengthChange;
                        sithRender_SetSaberLightColor(&sithRender_aThingLights[lightIdx], thing); // Added
                        rdCamera_AddLight(rdCamera_g_pCurCamera, &sithRender_aThingLights[lightIdx], &thing->actorParams.saberBladePos);
                        lightIdx = ++sithRender_numThingLights;
                    }
                }
            }
            thing = thing->pNextThingInSector;
        }
        sithRender_aThingSectors[sithRender_numThingSectors++] = pSector;
    }

    // Added: noclip
    if (sithPlayer_bNoClippingRend) return;
    
    v45 = pSector->clipVisited;

    // Clip visited hardening
#ifdef QOL_IMPROVEMENTS
    pSector->clipVisited = sithRender_lastRenderTick;
#else
    pSector->clipVisited = 1;
#endif

    // Added: safeguard
    for (adjoinIter = pSector->adjoins ; adjoinIter != NULL; adjoinIter = adjoinIter->next)
    {
        // Clip visited hardening
#ifdef QOL_IMPROVEMENTS
        if (adjoinIter->sector->clipVisited == sithRender_lastRenderTick)
#else
        if (adjoinIter->sector->clipVisited)
#endif
        {
            continue;
        }

        // Added
        if (++sithRender_adjoinSafeguard >= 0x100000) {
            stdPlatform_Printf("Hit safeguard...\n");
            break;
        }

        adjoinSurface = adjoinIter->surface;

        adjoinMat = adjoinSurface->surfaceInfo.face.material;
        if ( adjoinMat )
        {
            int v19 = adjoinSurface->surfaceInfo.face.wallCel;
            if ( v19 == -1 )
                v19 = adjoinMat->curCelNum;
            v51 = adjoinMat->texinfos[v19]; 
        }
        else {
            v51 = NULL; // Added. TODO: does setting this to NULL cause issues?
        }

        v20 = &sithWorld_g_pCurrentWorld->aVertices[*adjoinSurface->surfaceInfo.face.vertexPosIdx];
        flex_t dist = rdMath_DistancePointToPlane(&sithCamera_g_pCurCamera->lookPos, &adjoinSurface->surfaceInfo.face.normal, v20);
        flex_t adjoinDistAdd = adjoinIter->dist + adjoinIter->mirror->dist + prevAdjoinDistAdd;

        // Avoid rendering adjoins if they're far enough away
#ifdef TARGET_TWL
        // adjoinDistAdd compare GREATLY reduces recursion issues 
        // TODO: Test against TODOA and verify if this is QOL-worthy
        if (dist > SITHCAMERA_ZFAR /*|| dist < sector->pClipFrustum->nearPlane*/) {
            // Doesn't help, causes visual issues
            //adjoinIter->sector->clipVisited = sithRender_lastRenderTick;

            continue;
        }
        if ((sithRender_renderflags & 4) && adjoinDistAdd >= sithRender_f_82F4B0) {
            continue;
        }
#endif

        if ( dist > 0.0 || (dist == 0.0 && pSector == sithCamera_g_pCurCamera->sector))
        {
            int bAdjoinIsTransparent = (((!adjoinSurface->surfaceInfo.face.material ||
                        (adjoinSurface->surfaceInfo.face.geometryMode == 0)) ||
                       ((adjoinSurface->surfaceInfo.face.type & 2))) ||
                      (v51 && (v51->header.texture_type & 8) && (v51->texture_ptr && v51->texture_ptr->alpha_en & 1)) // Added: v51->texture_ptr check
                      );

#ifdef QOL_IMPROVEMENTS
            // Added: Somehow the clipping changed enough to cause a bug in MoTS Lv12.
            // The ground under the water surface somehow renders.
            // As a mitigation, if a mirror surface is transparent but the top-layer isn't,
            // we will render underneath anyways.
            SithSurface* adjoinMirrorSurface = adjoinIter->mirror->surface;
            rdMaterial* adjoinMirrorMat = adjoinMirrorSurface->surfaceInfo.face.material;
            rdTexinfo* adjoinMirrorTexinfo = NULL;
            if ( adjoinMirrorMat )
            {
                int v19 = adjoinMirrorSurface->surfaceInfo.face.wallCel;
                if ( v19 == -1 )
                    v19 = adjoinMirrorMat->curCelNum;
                adjoinMirrorTexinfo = adjoinMirrorMat->texinfos[v19]; 
            }
            else {
                adjoinMirrorTexinfo = NULL; // Added. TODO: does setting this to NULL cause issues?
            }

            int bMirrorAdjoinIsTransparent = (((!adjoinMirrorSurface->surfaceInfo.face.material ||
                        (adjoinMirrorSurface->surfaceInfo.face.geometryMode == RD_GEOMETRY_NONE)) ||
                       ((adjoinMirrorSurface->surfaceInfo.face.type & 2))) ||
                      (adjoinMirrorTexinfo && (adjoinMirrorTexinfo->header.texture_type & 8) && (adjoinMirrorTexinfo->texture_ptr && adjoinMirrorTexinfo->texture_ptr->alpha_en & 1))
                      );

            bAdjoinIsTransparent |= bMirrorAdjoinIsTransparent;

            // Added: When swimming, sometimes the camera dips below the water. Consider the pAdjoin transparent if we are very close to it.
            bAdjoinIsTransparent |= (dist < 0.05);
#endif

            if ( adjoinSurface->field_4 != sithRender_lastRenderTick )
            {
                for (int i = 0; i < adjoinSurface->surfaceInfo.face.numVertices; i++)
                {
                    v25 = adjoinSurface->surfaceInfo.face.vertexPosIdx[i];
                    if ( sithWorld_g_pCurrentWorld->alloc_unk98[v25] != sithRender_lastRenderTick )
                    {
                        rdMatrix_TransformPoint34(&sithWorld_g_pCurrentWorld->aTransformedVertices[v25], &sithWorld_g_pCurrentWorld->aVertices[v25], &rdCamera_g_pCurCamera->orient);
                        sithWorld_g_pCurrentWorld->alloc_unk98[v25] = sithRender_lastRenderTick;
                    }
                }
                adjoinSurface->field_4 = sithRender_lastRenderTick;
            }

            sithRender_faceView.aVertices = sithWorld_g_pCurrentWorld->aTransformedVertices;
            sithRender_faceView.aTexVerticies = sithWorld_g_pCurrentWorld->aTexVerticies;
            sithRender_faceView.paDynamicLight = sithWorld_g_pCurrentWorld->aVertDynamicLights;
            sithRender_faceView.numVertices = adjoinSurface->surfaceInfo.face.numVertices;
            sithRender_faceView.vertexPosIdx = adjoinSurface->surfaceInfo.face.vertexPosIdx;
            meshinfo_out.aVertices = sithRender_aClipVertices;
            sithRender_faceView.vertexUVIdx = adjoinSurface->surfaceInfo.face.vertexUVIdx;

            rdPrimit3_ClipFace(pFrustrum, RD_GEOMETRY_WIREFRAME, RD_LIGHTMODE_NOTLIT, RD_TEXTUREMODE_AFFINE, &sithRender_faceView, &meshinfo_out, &adjoinSurface->surfaceInfo.face.texVertOffset);

            if ((((unsigned int)meshinfo_out.numVertices >= 3u) || (rdClip_g_faceStatus & CLIPSTAT_NONE_VISIBLE)) 
                && ((rdClip_g_faceStatus & (CLIPSTAT_NEAR|CLIPSTAT_NONE_VISIBLE)) || ((adjoinIter->flags & 1) && bAdjoinIsTransparent))) 
            {
#ifdef TARGET_TWL
                rdCamera_g_pCurCamera->fnProjectLstClip(sithRender_aTransformedClipVertices, sithRender_aClipVertices, meshinfo_out.numVertices);
#else
                rdCamera_g_pCurCamera->pfProjectList(sithRender_aTransformedClipVertices, sithRender_aClipVertices, meshinfo_out.numVertices);
#endif
                
                v31 = pFrustrum;

                // no frustum culling if forced
                if (rdClip_g_faceStatus & (CLIPSTAT_NEAR|CLIPSTAT_NONE_VISIBLE))
                {
                    v31 = pFrustrum;
                }
                else
                {
                    flex_t minX = FLT_MAX;
                    flex_t minY = FLT_MAX;
                    flex_t maxX = -FLT_MAX;
                    flex_t maxY = -FLT_MAX;
#ifdef TARGET_TWL
                    //flex_t minZ = FLT_MAX;
                    //flex_t maxZ = -FLT_MAX;
#endif
                    for (int i = 0; i < meshinfo_out.numVertices; i++)
                    {
                        flex_t v34 = sithRender_aTransformedClipVertices[i].x;
                        flex_t v57 = sithRender_aTransformedClipVertices[i].y;
                        flex_t v_z = sithRender_aTransformedClipVertices[i].z;
                        if (v34 < minX)
                            minX = v34;
                        if (v34 > maxX)
                            maxX = v34;

                        if (v57 < minY)
                            minY = v57;
                        if (v57 > maxY)
                            maxY = v57;
#ifdef TARGET_TWL
                        //minZ = stdMath_Min(v_z, minZ);
                        //maxZ = stdMath_Max(v_z, maxZ);
#endif
                    }

                    // Causes random black lines?
#ifdef RENDER_ROUND_VERTICES
                    flex_t v46 = stdMath_Ceil(minX);
                    flex_t v47 = stdMath_Ceil(minY);
                    flex_t v48 = stdMath_Ceil(maxX);
                    flex_t v49 = stdMath_Ceil(maxY);
#else
                    // Fixed
                    flex_t v46 = minX - 2.0;//stdMath_Ceil(minX);
                    flex_t v47 = minY - 2.0;//stdMath_Ceil(minY);
                    flex_t v48 = maxX + 1.5;
                    flex_t v49 = maxY + 1.5;
#endif

                    rdCamera_SetFrustrum(rdCamera_g_pCurCamera, &outClip, (int)(v46 - -0.5), (int)(v47 - -0.5), (int)v48, (int32_t)v49);
                    v31 = &outClip;

                    // TODO: Test against TODOA and verify if this is QOL-worthy
#ifdef TARGET_TWL
                    //v31->nearPlane = minZ - 0.1;
#endif
                }
                
                // Block backward traversal during depth-first search
                // TODO: Test against TODOA and verify if this is QOL-worthy
#ifdef TARGET_TWL
                // wtf is with this float?
                if (!(sithRender_renderflags & 4) || adjoinDistAdd < sithRender_f_82F4B0 ) {
                    if (depth > 2) {
                        sithRender_KindaClip(adjoinIter->sector, v31, adjoinDistAdd, depth+1);    
                    }
                    else {
                        sithRender_BuildVisibleSectorList(adjoinIter->sector, v31, adjoinDistAdd, depth+1);
                    }
                }
#else
                // wtf is with this float?
                if (!(sithRender_renderflags & 4) || adjoinDistAdd < sithRender_f_82F4B0 ) {
                    sithRender_BuildVisibleSectorList(adjoinIter->sector, v31, adjoinDistAdd, depth+1);
                }
#endif
            }
        }
    }
    pSector->clipVisited = v45;
}

#ifdef TARGET_TWL
// TODO: clean this up of ifdefs
void sithRender_NoClip(SithSector *sector, rdClipFrustum *frustumArg, flex_t prevAdjoinDistAdd, int depth)
{
    int v5; // ecx
    rdClipFrustum *frustum; // edx
    SithThing *thing; // esi
    unsigned int lightIdx; // ecx
    SithSurfaceAdjoin *adjoinIter; // ebx
    SithSurface *adjoinSurface; // esi
    rdMaterial *adjoinMat; // eax
    rdVector3 *v20; // eax
    int v25; // eax
    unsigned int v27; // edi
    rdClipFrustum *v31; // ecx
    rdClipFrustum outClip; // [esp+Ch] [ebp-74h] BYREF
    rdVector3 vertex_out; // [esp+40h] [ebp-40h] BYREF
    int v45; // [esp+4Ch] [ebp-34h]
    rdTexinfo *v51; // [esp+64h] [ebp-1Ch]

    // Clip visited hardening
    // Does not help much, but no visual harm either
#ifdef QOL_IMPROVEMENTS
    if (sector->clipVisited == sithRender_lastRenderTick || sector->renderTick == sithRender_lastRenderTick) {
        sector->pClipFrustum = rdCamera_g_pCurCamera->pClipFrustum;
        return;
    }
#endif

    if ( sector->renderTick == sithRender_lastRenderTick )
    {
        sector->pClipFrustum = rdCamera_g_pCurCamera->pClipFrustum;
    }
    else
    {
        //stdPlatform_Printf("Render sector %u %x %u\n", sector->id, sithRender_lastRenderTick, depth);

        sector->renderTick = sithRender_lastRenderTick;
        sector->clipVisited = 0;

        // Added: Prevent crashing
        if (sithRender_g_numVisibleSectors >= SITH_MAX_VISIBLE_SECTORS) {
            jk_printf("OpenJKDF2: Hit max visible sectors.\n");
            return;
        }

        // Added: Prevent crashing
        if (sithRender_numSecorFrustrums >= SITH_MAX_VISIBLE_SECTORS) {
            jk_printf("OpenJKDF2: Hit max visible sector clip frustums.\n");
            return;
        }

        // Added: Prevent crashing
        if (sithRender_numThingSectors >= SITH_MAX_VISIBLE_SECTORS_2) {
            jk_printf("OpenJKDF2: Hit max visible sectors (2).\n");
            return;
        }

        sithRender_aVisibleSectors[sithRender_g_numVisibleSectors++] = sector;
        if (!(sector->flags & SITH_SECTOR_SEEN) && !(g_debugmodeFlags & DEBUGFLAG_NOCLIP)) // Added: don't send sighted stuff in noclip, otherwise the whole map reveals
        {
            sector->flags |= SITH_SECTOR_SEEN;
            if ( (sector->flags & SITH_SECTOR_COGLINKED) != 0 )
                sithCog_SectorSendMessage(sector, 0, SITH_MESSAGE_SIGHTED);
        }
        frustum = &sithRender_aSectorFrustrums[sithRender_numSecorFrustrums++];
        _memcpy(frustum, frustumArg, sizeof(rdClipFrustum));
        thing = sector->pFirstThingInSector;
        //sector->pClipFrustum = frustum;
        sector->pClipFrustum = rdCamera_g_pCurCamera->pClipFrustum;
        lightIdx = sithRender_numThingLights;

        // Added: safety
        int safeguard = 0;
        while ( thing )
        {
            if ( lightIdx >= 0x20 )
                break;

            // Added: safety
            if (++safeguard >= SITH_MAX_THINGS)
                break;

            // Debug, add extra light from player
#if 0
            if (thing->type == SITH_THING_PLAYER)
            {
                rdMatrix_TransformPoint34(&vertex_out, &thing->actorParams.lightOffset, &thing->orient);
                rdVector_Add3Acc(&vertex_out, &thing->position);
                sithRender_aThingLights[sithRender_numThingLights].intensity = 1.0;//thing->actorParams.lightIntensity;
                rdCamera_AddLight(rdCamera_g_pCurCamera, &sithRender_aThingLights[sithRender_numThingLights], &vertex_out);
                lightIdx = ++sithRender_numThingLights;
            }
#endif

            if ((thing->flags & SITH_TF_EMITLIGHT)
                 && !(thing->flags & (SITH_TF_DISABLED|SITH_TF_10|SITH_TF_DESTROYED)))
            {
                if (sithRender_PrepareThingLight(&sithRender_aThingLights[lightIdx], thing))
                {
                    rdCamera_AddLight(rdCamera_g_pCurCamera, &sithRender_aThingLights[lightIdx], &thing->position);
                    lightIdx = ++sithRender_numThingLights;
                }

                if ( (thing->type == SITH_THING_ACTOR || thing->type == SITH_THING_PLAYER) && lightIdx < 0x20 )
                {
                    if ( (thing->actorParams.flags & SITH_AF_HEADLIGHT) != 0 && thing->actorParams.lightIntensity > 0.0 )
                    {
                        rdMatrix_TransformPoint34(&vertex_out, &thing->actorParams.lightOffset, &thing->orient);
                        rdVector_Add3Acc(&vertex_out, &thing->position);
                        sithRender_aThingLights[sithRender_numThingLights].intensity = thing->actorParams.lightIntensity;
                        rdCamera_AddLight(rdCamera_g_pCurCamera, &sithRender_aThingLights[sithRender_numThingLights], &vertex_out);
                        lightIdx = ++sithRender_numThingLights;
                    }
                    if (lightIdx < SITHREND_NUM_LIGHTS && thing->actorParams.timeLeftLengthChange > 0.0)
                    {
                        sithRender_aThingLights[lightIdx].intensity = thing->actorParams.timeLeftLengthChange;
                        sithRender_SetSaberLightColor(&sithRender_aThingLights[lightIdx], thing); // Added
                        rdCamera_AddLight(rdCamera_g_pCurCamera, &sithRender_aThingLights[lightIdx], &thing->actorParams.saberBladePos);
                        lightIdx = ++sithRender_numThingLights;
                    }
                }
            }
            thing = thing->pNextThingInSector;
        }
        sithRender_aThingSectors[sithRender_numThingSectors++] = sector;
    }

    // Added: noclip
    if (sithPlayer_bNoClippingRend) return;
    
    //v45 = sector->clipVisited;

    // Clip visited hardening
#ifdef QOL_IMPROVEMENTS
    sector->clipVisited = sithRender_lastRenderTick;
#else
    sector->clipVisited = 1;
#endif

    // Added: safeguard
    for (adjoinIter = sector->adjoins ; adjoinIter != NULL; adjoinIter = adjoinIter->next)
    {
        // Clip visited hardening
        if (adjoinIter->sector->clipVisited == sithRender_lastRenderTick)
        {
            continue;
        }

        // Added: safeguard
        if (++sithRender_adjoinSafeguard >= 0x100000) {
            stdPlatform_Printf("Hit safeguard...\n");
            break;
        }

        adjoinSurface = adjoinIter->surface;

        v20 = &sithWorld_g_pCurrentWorld->aVertices[*adjoinSurface->surfaceInfo.face.vertexPosIdx];
        flex_t dist = rdMath_DistancePointToPlane(&sithCamera_g_pCurCamera->lookPos, &adjoinSurface->surfaceInfo.face.normal, v20);
        flex_t adjoinDistAdd = adjoinIter->dist + adjoinIter->mirror->dist + prevAdjoinDistAdd;

        // Avoid rendering adjoins if they're far enough away
#ifdef TARGET_TWL
        // adjoinDistAdd compare GREATLY reduces recursion issues 
        // TODO: Test against TODOA and verify if this is QOL-worthy
        if (/*(adjoinDistAdd > 3.5) ||*/ (dist > SITHCAMERA_ZFAR) /*|| dist < sector->pClipFrustum->nearPlane*/) {
            // Doesn't help, causes visual issues
            //adjoinIter->sector->clipVisited = sithRender_lastRenderTick;

            continue;
        }
        if ((sithRender_renderflags & 4) && adjoinDistAdd >= sithRender_f_82F4B0) {
            continue;
        }
#endif

        if ( dist > 0.0 || (dist == 0.0 && sector == sithCamera_g_pCurCamera->sector))
        {
            adjoinMat = adjoinSurface->surfaceInfo.face.material;
            if ( adjoinMat )
            {
                int v19 = adjoinSurface->surfaceInfo.face.wallCel;
                if ( v19 == -1 )
                    v19 = adjoinMat->curCelNum;
                v51 = adjoinMat->texinfos[v19]; 
            }
            else {
                v51 = NULL; // Added. TODO: does setting this to NULL cause issues?
            }

            int bAdjoinIsTransparent = (((!adjoinSurface->surfaceInfo.face.material ||
                        (adjoinSurface->surfaceInfo.face.geometryMode == 0)) ||
                       ((adjoinSurface->surfaceInfo.face.type & 2))) ||
                      (v51 && (v51->header.texture_type & 8) && (v51->texture_ptr && v51->texture_ptr->alpha_en & 1)) // Added: v51->texture_ptr check
                      );

#ifdef QOL_IMPROVEMENTS
            // Added: Somehow the clipping changed enough to cause a bug in MoTS Lv12.
            // The ground under the water surface somehow renders.
            // As a mitigation, if a mirror surface is transparent but the top-layer isn't,
            // we will render underneath anyways.
            SithSurface* adjoinMirrorSurface = adjoinIter->mirror->surface;
            rdMaterial* adjoinMirrorMat = adjoinMirrorSurface->surfaceInfo.face.material;
            rdTexinfo* adjoinMirrorTexinfo = NULL;
            if ( adjoinMirrorMat )
            {
                int v19 = adjoinMirrorSurface->surfaceInfo.face.wallCel;
                if ( v19 == -1 )
                    v19 = adjoinMirrorMat->curCelNum;
                adjoinMirrorTexinfo = adjoinMirrorMat->texinfos[v19]; 
            }
            else {
                adjoinMirrorTexinfo = NULL; // Added. TODO: does setting this to NULL cause issues?
            }

            int bMirrorAdjoinIsTransparent = (((!adjoinMirrorSurface->surfaceInfo.face.material ||
                        (adjoinMirrorSurface->surfaceInfo.face.geometryMode == RD_GEOMETRY_NONE)) ||
                       ((adjoinMirrorSurface->surfaceInfo.face.type & 2))) ||
                      (adjoinMirrorTexinfo && (adjoinMirrorTexinfo->header.texture_type & 8) && (adjoinMirrorTexinfo->texture_ptr && adjoinMirrorTexinfo->texture_ptr->alpha_en & 1))
                      );

            bAdjoinIsTransparent |= bMirrorAdjoinIsTransparent;
#endif

            if ((adjoinIter->flags & 1) && bAdjoinIsTransparent) 
            {
                v31 = frustumArg;
                
                v31 = &outClip;
                outClip = *frustumArg;
                
                // wtf is with this float?
                if (!(sithRender_renderflags & 4) || adjoinDistAdd < sithRender_f_82F4B0 ) {
                    //stdPlatform_Printf("Render sector %u %x %u\n", adjoinIter->sector->id, sithRender_lastRenderTick, depth);
                    sithRender_NoClip(adjoinIter->sector, v31, adjoinDistAdd, depth+1);
                }
            }
        }
    }
    //sector->clipVisited = v45;
}
#endif

void sithRender_KindaClipAssignFrustum(SithSector *sector, rdClipFrustum *frustumArg, int depth, int parentSector)
{
    int v5; // ecx
    rdClipFrustum *frustum; // edx
    SithThing *thing; // esi
    unsigned int lightIdx; // ecx
    SithSurfaceAdjoin *adjoinIter; // ebx
    SithSurface *adjoinSurface; // esi
    rdMaterial *adjoinMat; // eax
    rdVector3 *v20; // eax
    int v25; // eax
    unsigned int v27; // edi
    rdClipFrustum *v31; // ecx
    rdClipFrustum outClip; // [esp+Ch] [ebp-74h] BYREF
    rdVector3 vertex_out; // [esp+40h] [ebp-40h] BYREF
    int v45; // [esp+4Ch] [ebp-34h]
    rdTexinfo *v51; // [esp+64h] [ebp-1Ch]

#if 0
    for (int i = 0; i < depth; i++) {
        printf("    ");
    }
    printf("- %d (%d)\n", sector->id, parentSector);
#endif

    if ( sector->renderTick == sithRender_lastRenderTick )
    {
        return;
    }
    
    sector->renderTick = sithRender_lastRenderTick;
    sector->clipVisited = 0;

    // Added: Prevent crashing
    if (sithRender_g_numVisibleSectors >= SITH_MAX_VISIBLE_SECTORS) {
        jk_printf("OpenJKDF2: Hit max visible sectors.\n");
        return;
    }

    // Added: Prevent crashing
    if (sithRender_numSecorFrustrums >= SITH_MAX_VISIBLE_SECTORS) {
        jk_printf("OpenJKDF2: Hit max visible sector clip frustums.\n");
        return;
    }

    // Added: Prevent crashing
    if (sithRender_numThingSectors >= SITH_MAX_VISIBLE_SECTORS_2) {
        jk_printf("OpenJKDF2: Hit max visible sectors (2).\n");
        return;
    }

    sithRender_aVisibleSectors[sithRender_g_numVisibleSectors++] = sector;
    if (!(sector->flags & SITH_SECTOR_SEEN) && !(g_debugmodeFlags & DEBUGFLAG_NOCLIP)) // Added: don't send sighted stuff in noclip, otherwise the whole map reveals
    {
        sector->flags |= SITH_SECTOR_SEEN;
        if ( (sector->flags & SITH_SECTOR_COGLINKED) != 0 )
            sithCog_SectorSendMessage(sector, 0, SITH_MESSAGE_SIGHTED);
    }
    frustum = &sithRender_aSectorFrustrums[sithRender_numSecorFrustrums++];
    _memcpy(frustum, frustumArg, sizeof(rdClipFrustum));
    thing = sector->pFirstThingInSector;
    sector->pClipFrustum = frustum;
    //sector->pClipFrustum = rdCamera_g_pCurCamera->pClipFrustum;
    lightIdx = sithRender_numThingLights;

    // Added: safety
    int safeguard = 0;
    while ( thing )
    {
        if ( lightIdx >= 0x20 )
            break;

        // Added: safety
        if (++safeguard >= SITH_MAX_THINGS)
            break;

        if ((thing->flags & SITH_TF_EMITLIGHT)
             && !(thing->flags & (SITH_TF_DISABLED|SITH_TF_10|SITH_TF_DESTROYED)))
        {
            if (sithRender_PrepareThingLight(&sithRender_aThingLights[lightIdx], thing))
            {
                rdCamera_AddLight(rdCamera_g_pCurCamera, &sithRender_aThingLights[lightIdx], &thing->position);
                lightIdx = ++sithRender_numThingLights;
            }

            if ( (thing->type == SITH_THING_ACTOR || thing->type == SITH_THING_PLAYER) && lightIdx < 0x20 )
            {
                if ( (thing->actorParams.flags & SITH_AF_HEADLIGHT) != 0 && thing->actorParams.lightIntensity > 0.0 )
                {
                    rdMatrix_TransformPoint34(&vertex_out, &thing->actorParams.lightOffset, &thing->orient);
                    rdVector_Add3Acc(&vertex_out, &thing->position);
                    sithRender_aThingLights[sithRender_numThingLights].intensity = thing->actorParams.lightIntensity;
                    rdCamera_AddLight(rdCamera_g_pCurCamera, &sithRender_aThingLights[sithRender_numThingLights], &vertex_out);
                    lightIdx = ++sithRender_numThingLights;
                }
                if (lightIdx < SITHREND_NUM_LIGHTS && thing->actorParams.timeLeftLengthChange > 0.0)
                {
                    sithRender_aThingLights[lightIdx].intensity = thing->actorParams.timeLeftLengthChange;
                    sithRender_SetSaberLightColor(&sithRender_aThingLights[lightIdx], thing); // Added
                    rdCamera_AddLight(rdCamera_g_pCurCamera, &sithRender_aThingLights[lightIdx], &thing->actorParams.saberBladePos);
                    lightIdx = ++sithRender_numThingLights;
                }
            }
        }
        thing = thing->pNextThingInSector;
    }
    sithRender_aThingSectors[sithRender_numThingSectors++] = sector;
}

void sithRender_KindaClip(SithSector *sector, rdClipFrustum *frustumArg, flex_t prevAdjoinDistAdd, int depth)
{
    int v5; // ecx
    rdClipFrustum *frustum; // edx
    SithThing *thing; // esi
    unsigned int lightIdx; // ecx
    SithSurfaceAdjoin *adjoinIter; // ebx
    SithSurface *adjoinSurface; // esi
    rdMaterial *adjoinMat; // eax
    rdVector3 *v20; // eax
    int v25; // eax
    unsigned int v27; // edi
    rdClipFrustum *v31; // ecx
    rdClipFrustum outClip; // [esp+Ch] [ebp-74h] BYREF
    rdVector3 vertex_out; // [esp+40h] [ebp-40h] BYREF
    int v45; // [esp+4Ch] [ebp-34h]
    rdTexinfo *v51; // [esp+64h] [ebp-1Ch]

    /*for (int i = 0; i < depth; i++) {
        printf("    ");
    }
    printf("- %d\n", sector->id);*/
    
    v45 = sector->clipVisited;

    // Clip visited hardening
    sector->clipVisited = sithRender_lastRenderTick;

    // Added: safeguard
    for (adjoinIter = sector->adjoins ; adjoinIter != NULL; adjoinIter = adjoinIter->next)
    {
        if (adjoinIter->sector->clipVisited == sithRender_lastRenderTick)
        {
            //*adjoinIter->sector->pClipFrustum = *rdCamera_g_pCurCamera->pClipFrustum;
            continue;
        }

        // Added: safeguard
        if (++sithRender_adjoinSafeguard >= 0x100000) {
            stdPlatform_Printf("Hit safeguard...\n");
            break;
        }

        adjoinSurface = adjoinIter->surface;

        v20 = &sithWorld_g_pCurrentWorld->aVertices[*adjoinSurface->surfaceInfo.face.vertexPosIdx];
        flex_t dist = rdMath_DistancePointToPlane(&sithCamera_g_pCurCamera->lookPos, &adjoinSurface->surfaceInfo.face.normal, v20);
        flex_t adjoinDistAdd = adjoinIter->dist /*+ adjoinIter->mirror->dist*/ + prevAdjoinDistAdd;

        // Avoid rendering adjoins if they're far enough away
#ifdef TARGET_TWL
        // adjoinDistAdd compare GREATLY reduces recursion issues 
        // TODO: Test against TODOA and verify if this is QOL-worthy
        if (/*(adjoinDistAdd > 3.5) ||*/ (dist > SITHCAMERA_ZFAR) /*|| dist < sector->pClipFrustum->nearPlane*/) {
            // Doesn't help, causes visual issues
            //adjoinIter->sector->clipVisited = sithRender_lastRenderTick;

            // Assume the frustums have gone to shit
            adjoinIter->sector->pClipFrustum = rdCamera_g_pCurCamera->pClipFrustum;
            continue;
        }
        if ((sithRender_renderflags & 4) && adjoinDistAdd >= sithRender_f_82F4B0 && depth > 4) {
            // Assume the frustums have gone to shit
            *frustumArg = *rdCamera_g_pCurCamera->pClipFrustum;
            adjoinIter->sector->pClipFrustum = rdCamera_g_pCurCamera->pClipFrustum;
            continue;
        }
#endif

        if ( dist > 0.0 || (dist == 0.0 && sector == sithCamera_g_pCurCamera->sector))
        {
            adjoinMat = adjoinSurface->surfaceInfo.face.material;
            if ( adjoinMat )
            {
                int v19 = adjoinSurface->surfaceInfo.face.wallCel;
                if ( v19 == -1 )
                    v19 = adjoinMat->curCelNum;
                v51 = adjoinMat->texinfos[v19]; 
            }
            else {
                v51 = NULL; // Added. TODO: does setting this to NULL cause issues?
            }

            int bAdjoinIsTransparent = (((!adjoinSurface->surfaceInfo.face.material ||
                        (adjoinSurface->surfaceInfo.face.geometryMode == 0)) ||
                       ((adjoinSurface->surfaceInfo.face.type & 2))) ||
                      (v51 && (v51->header.texture_type & 8) && (v51->texture_ptr && v51->texture_ptr->alpha_en & 1)) // Added: v51->texture_ptr check
                      );

#ifdef QOL_IMPROVEMENTS
            // Added: Somehow the clipping changed enough to cause a bug in MoTS Lv12.
            // The ground under the water surface somehow renders.
            // As a mitigation, if a mirror surface is transparent but the top-layer isn't,
            // we will render underneath anyways.
            SithSurface* adjoinMirrorSurface = adjoinIter->mirror->surface;
            rdMaterial* adjoinMirrorMat = adjoinMirrorSurface->surfaceInfo.face.material;
            rdTexinfo* adjoinMirrorTexinfo = NULL;
            if ( adjoinMirrorMat )
            {
                int v19 = adjoinMirrorSurface->surfaceInfo.face.wallCel;
                if ( v19 == -1 )
                    v19 = adjoinMirrorMat->curCelNum;
                adjoinMirrorTexinfo = adjoinMirrorMat->texinfos[v19]; 
            }
            else {
                adjoinMirrorTexinfo = NULL; // Added. TODO: does setting this to NULL cause issues?
            }

            int bMirrorAdjoinIsTransparent = (((!adjoinMirrorSurface->surfaceInfo.face.material ||
                        (adjoinMirrorSurface->surfaceInfo.face.geometryMode == RD_GEOMETRY_NONE)) ||
                       ((adjoinMirrorSurface->surfaceInfo.face.type & 2))) ||
                      (adjoinMirrorTexinfo && (adjoinMirrorTexinfo->header.texture_type & 8) && (adjoinMirrorTexinfo->texture_ptr && adjoinMirrorTexinfo->texture_ptr->alpha_en & 1))
                      );

            bAdjoinIsTransparent |= bMirrorAdjoinIsTransparent;

            // Added: When swimming, sometimes the camera dips below the water. 
            // Consider the pAdjoin transparent if we are very close to it.
            bAdjoinIsTransparent |= (dist < 0.01);
#endif

            if (LIKELY((adjoinIter->flags & 1) && bAdjoinIsTransparent))
            {
#ifdef SITHRENDER_SPHERE_TEST_SURFACES
                BOOL bKeepFullFrustum = 0;
                flex_t radius = adjoinSurface->radius;
                rdVector3 centerTrans = adjoinSurface->center;
                rdClipFrustum* pSphereFrustum = frustumArg;//rdCamera_g_pCurCamera->pClipFrustum;//frustumArg;
                rdMatrix_TransformPoint34Acc(&centerTrans, &rdCamera_g_pCurCamera->orient);

                int clipResult = rdClip_SphereInFrustrum(pSphereFrustum, &centerTrans, radius);

                // Try to guess if the sphere is actually encapsulating the camera
                if (UNLIKELY((dist - radius) < 0.0 || (dist + radius) >= rdCamera_g_pCurCamera->pClipFrustum->farPlane || (radius * 2.0) >= 2.5 || dist < 0.01)) {
                    clipResult = SPHERE_CLIPPING_EDGE;
                    bKeepFullFrustum = 1;
                }

                // Just in case?
                if (radius == 0.0) {
                    clipResult = SPHERE_CLIPPING_EDGE;
                }

                if (LIKELY(clipResult == SPHERE_FULLY_OUTSIDE)) {

#if 0
                    // Double-check if the sphere is encapsulating the frustum
                    clipResult = rdClip_SphereInFrustrum(pSphereFrustum, &centerTrans, 0.0);
                    if (clipResult == SPHERE_FULLY_OUTSIDE) {
#if 0
                        for (int i = 0; i < depth+1; i++) {
                            printf("    ");
                        }
                        printf("- toss %d (%d)\n", adjoinIter->sector->id, sector->id);
#endif
                        continue;
                    }
                    else {
                        clipResult = SPHERE_CLIPPING_EDGE;
                        bKeepFullFrustum = 1;
                    }
#endif

#if 0
                    for (int i = 0; i < depth+1; i++) {
                        printf("    ");
                    }
                    printf("- toss %d (%d)\n", adjoinIter->sector->id, sector->id);
#endif
                    continue;
                    
                }

                //sithRender_RenderDebugLight2(adjoinSurface->radius * 50.0, &adjoinSurface->center, &adjoinSurface->surfaceInfo.face.normal);

                v31 = &outClip;
                outClip = *frustumArg;

                // no frustum culling if forced
                if (bKeepFullFrustum)
                {
                    //v31 = frustumArg;
                    v31 = &outClip;
                    outClip = *rdCamera_g_pCurCamera->pClipFrustum;//*frustumArg;
                }

                if (LIKELY(adjoinSurface->field_4 != sithRender_lastRenderTick))
                {
                    for (int i = 0; i < adjoinSurface->surfaceInfo.face.numVertices; i++)
                    {
                        v25 = adjoinSurface->surfaceInfo.face.vertexPosIdx[i];
                        if (LIKELY(sithWorld_g_pCurrentWorld->alloc_unk98[v25] != sithRender_lastRenderTick))
                        {
                            rdMatrix_TransformPoint34(&sithWorld_g_pCurrentWorld->aTransformedVertices[v25], &sithWorld_g_pCurrentWorld->aVertices[v25], &rdCamera_g_pCurCamera->orient);
                            sithWorld_g_pCurrentWorld->alloc_unk98[v25] = sithRender_lastRenderTick;
                        }
                    }
                    adjoinSurface->field_4 = sithRender_lastRenderTick;
                }

                flex_t viewportWidth = rdCamera_g_pCurCamera->pCanvas->half_screen_width*2;
                flex_t viewportHeight = rdCamera_g_pCurCamera->pCanvas->half_screen_height*2;
                flex_t minX = FLT_MAX;
                flex_t minY = FLT_MAX;
                flex_t maxX = -FLT_MAX;
                flex_t maxY = -FLT_MAX;

                flex_t leftLimit = outClip.farLeft;
                flex_t rightLimit = outClip.right;
                flex_t bottomLimit = outClip.bottom;
                flex_t topLimit = outClip.farTop;

                // If we've visited before, grow the frustum
                if (UNLIKELY(adjoinIter->sector->renderTick == sithRender_lastRenderTick))
                {
                    leftLimit = stdMath_Min(adjoinIter->sector->pClipFrustum->farLeft, leftLimit);
                    rightLimit = stdMath_Max(adjoinIter->sector->pClipFrustum->right, rightLimit);
                    bottomLimit = stdMath_Min(adjoinIter->sector->pClipFrustum->bottom, bottomLimit);
                    topLimit = stdMath_Max(adjoinIter->sector->pClipFrustum->farTop, topLimit);
                }

                for (int i = 0; i < adjoinSurface->surfaceInfo.face.numVertices; i++) {
                    v25 = adjoinSurface->surfaceInfo.face.vertexPosIdx[i];
                    rdVector3* pVertIter = &sithWorld_g_pCurrentWorld->aTransformedVertices[v25];
                    flex_t iterX = pVertIter->x;
                    flex_t iterY = pVertIter->y;
                    flex_t iterZ = pVertIter->z;

                    iterY = stdMath_Max(iterY, (flex_t)0.001);
                    flex_t fov_y_calc = (1.0 / iterY);
                    flex_t projX = (iterX * fov_y_calc);
                    flex_t projY =  (iterZ * fov_y_calc);
                    
                    projX = stdMath_Clamp(projX, leftLimit, rightLimit);
                    projY = stdMath_Clamp(projY, bottomLimit, topLimit);

                    minX = stdMath_Min(minX, projX);
                    maxX = stdMath_Max(maxX, projX);
                    minY = stdMath_Min(minY, projY);
                    maxY = stdMath_Max(maxY, projY);
                }

                if (UNLIKELY(minX == maxX || minY == maxY)) {
                    *v31 = *rdCamera_g_pCurCamera->pClipFrustum;
#if 0
                    printf("aaaaaa2 %d in %d, depth %d, %f %f %f %f\n", adjoinIter->sector->id, sector->id, depth, minX, maxX, minY, maxY);
#endif

                    if (UNLIKELY(adjoinIter->sector->renderTick == sithRender_lastRenderTick && !bKeepFullFrustum))
                    {
                        int lastClipVisited = adjoinIter->sector->clipVisited;
                        adjoinIter->sector->clipVisited = 0;
                        sithRender_KindaClip(adjoinIter->sector, adjoinIter->sector->pClipFrustum, adjoinDistAdd, depth+1);
                        adjoinIter->sector->clipVisited = sithRender_lastRenderTick;
                    }
                }
                else {
                    v31->farLeft = minX;
                    v31->nearLeft = minX;
                    v31->right = maxX;

                    v31->farTop = maxY;
                    v31->nearTop = maxY;
                    v31->bottom = minY;
                }
#else // SITHRENDER_SPHERE_TEST_SURFACES
                v31 = &outClip;
                outClip = *frustumArg;
#endif

                // Assign the grown frustum and don't iterate deeper
                if (UNLIKELY(adjoinIter->sector->renderTick == sithRender_lastRenderTick))
                {
                    rdClipFrustum* pFrustumPrior = adjoinIter->sector->pClipFrustum;
                    v31->farTop   = stdMath_Max(v31->farTop, pFrustumPrior->farTop);
                    v31->bottom   = stdMath_Min(v31->bottom, pFrustumPrior->bottom);
                    v31->farLeft  = stdMath_Min(v31->farLeft, pFrustumPrior->farLeft);
                    v31->right    = stdMath_Max(v31->right, pFrustumPrior->right);
                    v31->nearTop  = stdMath_Max(v31->nearTop, pFrustumPrior->nearTop);
                    v31->nearLeft = stdMath_Min(v31->nearLeft, pFrustumPrior->nearLeft);
                    //printf("     %f %f %f %f -> %f %f %f %f\n", (flex32_t)adjoinIter->sector->pClipFrustum->farLeft, (flex32_t)adjoinIter->sector->pClipFrustum->right, (flex32_t)adjoinIter->sector->pClipFrustum->bottom, (flex32_t)adjoinIter->sector->pClipFrustum->farTop, (flex32_t)v31->farLeft, (flex32_t)v31->right, (flex32_t)v31->bottom, (flex32_t)v31->farTop);
                    
                    //*adjoinIter->sector->pClipFrustum = *rdCamera_g_pCurCamera->pClipFrustum;
                    
                    BOOL hasChanged =  v31->farTop != pFrustumPrior->farTop ||
                        v31->bottom != pFrustumPrior->bottom ||
                        v31->farLeft != pFrustumPrior->farLeft ||
                        v31->right != pFrustumPrior->right ||
                        v31->nearTop != pFrustumPrior->nearTop ||
                        v31->nearLeft != pFrustumPrior->nearLeft;

#if 0
                    for (int i = 0; i < depth+1; i++) {
                        printf("    ");
                    }
                    printf("- %d again (%d) %f %f %f %f -> %f %f %f %f, %s\n", adjoinIter->sector->id, sector->id, (flex32_t)adjoinIter->sector->pClipFrustum->farLeft, (flex32_t)adjoinIter->sector->pClipFrustum->right, (flex32_t)adjoinIter->sector->pClipFrustum->bottom, (flex32_t)adjoinIter->sector->pClipFrustum->farTop, (flex32_t)v31->farLeft, (flex32_t)v31->right, (flex32_t)v31->bottom, (flex32_t)v31->farTop, hasChanged ? "yes" : "no");
#endif

                    *adjoinIter->sector->pClipFrustum = *v31;
                    if (!hasChanged && depth > 3) {
                        adjoinIter->sector->clipVisited = sithRender_lastRenderTick;
                    }
                    else {
                        //if (depth > 3) {
                            *adjoinIter->sector->pClipFrustum = *rdCamera_g_pCurCamera->pClipFrustum;
                            //continue;
                        //}
                        //int lastClipVisited = adjoinIter->sector->clipVisited;
                        adjoinIter->sector->clipVisited = 0;
                        sithRender_KindaClip(adjoinIter->sector, adjoinIter->sector->pClipFrustum, adjoinDistAdd, depth+1);
                        //adjoinIter->sector->clipVisited = lastClipVisited;
                        adjoinIter->sector->clipVisited = sithRender_lastRenderTick;
                    }
                    continue;
                }
                
                sithRender_KindaClipAssignFrustum(adjoinIter->sector, v31, depth+1, sector->id);
                sithRender_KindaClip(adjoinIter->sector, adjoinIter->sector->pClipFrustum, adjoinDistAdd, depth+1);
            }
        }
    }

    sector->clipVisited = v45;
}

#ifdef SITHRENDER_SPHERE_TEST_SURFACES
// TODO: Non-DSi maximums
const flex_t frustMaxCoord = 1.5;
rdClipFrustum sithRender_absoluteMaxFrustum = {
    .bClipFar = 1,
    .nearPlane = SITHCAMERA_ZNEAR_FIRSTPERSON,
    .farPlane = SITHCAMERA_ZFAR,
    
    .orthoLeftPlane = -frustMaxCoord,
    .orthoTopPlane = frustMaxCoord,
    .orthoRightPlane = frustMaxCoord,
    .orthoBottomPlane = -frustMaxCoord,

    .farTop = frustMaxCoord,
    .bottom = -frustMaxCoord,
    .farLeft = -frustMaxCoord,
    .right = frustMaxCoord,
    .nearTop = frustMaxCoord,
    .nearLeft = -frustMaxCoord,
};
#endif

// MOTS altered
#ifdef JKM_LIGHTING

#endif

void sithRender_RenderSectors()
{
    rdVector2 *vertices_uvs; // edx
    rdVector3 *vertices_alloc; // esi
    rdTexinfo *v10; // ecx
    int v18; // ebx
    int v19; // ebp
    rdProcEntry *v20; // esi
    int v21; // eax
    rdLightMode_t lightMode2; // eax
    int v23; // ecx
    int v24; // eax
    unsigned int v28; // ebp
    flex_t v29; // ecx
    flex_t *v31; // eax
    unsigned int v32; // ecx
    flex_t *v33; // edx
    flex_d_t v34; // st7
    int v38; // ecx
    char v39; // al
    rdProcEntry *procEntry; // esi
    rdGeoMode_t geoMode; // eax
    rdLightMode_t lightMode; // eax
    rdTexMode_t texMode; // ecx
    rdTexMode_t texMode2; // eax
    unsigned int num_vertices; // ebp
    flex_t v49; // edx
    flex_t *v51; // eax
    unsigned int v52; // ecx
    flex_t *v53; // edx
    flex_d_t v54; // st7
    int flags; // eax
    int v57; // edx
    rdMaterial *v58; // ecx
    int v59; // ecx
    char rend_flags; // al
    SithThing *i; // esi
    int v63; // eax
    rdTexMode_t texMode3; // [esp-10h] [ebp-74h]
    SithSurface *v65; // [esp+10h] [ebp-54h]
    flex_t v66; // [esp+14h] [ebp-50h]
    flex_t v67; // [esp+14h] [ebp-50h]
    BOOL v68; // [esp+18h] [ebp-4Ch]
    SithSector *level_idk; // [esp+1Ch] [ebp-48h]
    flex_t a2; // [esp+20h] [ebp-44h]
    int v71; // [esp+24h] [ebp-40h]
    int v72; // [esp+28h] [ebp-3Ch]
    rdTexinfo *v73; // [esp+2Ch] [ebp-38h]
    int v74; // [esp+30h] [ebp-34h]
    int v75; // [esp+34h] [ebp-30h]
    signed int v76; // [esp+38h] [ebp-2Ch]
    rdClipFrustum *pFullCameraFrustum; // [esp+3Ch] [ebp-28h]
    int v78[3]; // [esp+40h] [ebp-24h] BYREF
    int v79[3]; // [esp+4Ch] [ebp-18h] BYREF
    flex_t v80[3]; // [esp+58h] [ebp-Ch] BYREF
    flex_t tmpBlue[3];
    flex_t tmpGreen[3];

#ifdef EXPERIMENTAL_FIXED_POINT
    int skip_this_surface = 1;
#endif
#ifdef TARGET_TWL
    rdroid_curAcceleration = 1;
    sithRender_renderflags &= ~0x8; // Drops render time by 2/3 by rendering by n-gons instead of tris
#endif

    if (LIKELY(rdroid_curAcceleration))
    {
        rdSetZBufferMethod(RD_ZBUFFER_READ_WRITE);
        // Altered: was (sithRender_renderflags & 0x80) != 0. Also a JK level's own colored surface light.
        rdSetVertexColorMode(sithRender_WorldDrawsStoredRGB());
    }
    else
    {
        rdSetZBufferMethod(RD_ZBUFFER_NOREAD_WRITE);
        if ( (sithRender_renderflags & 0x20) != 0 )
            rdSetOcclusionMethod(0);
        else
            rdSetOcclusionMethod(1);
        rdSetVertexColorMode(0);
    }
    rdSetSortingMethod(0);

#ifdef TARGET_TWL
    //rdSetVertexColorMode(0);
    //sithRender_SetLightingMode(RD_LIGHTMODE_DIFFUSE);
    //printf("%x %x %x %x\n", rdroid_curVertexColorMode, sithRender_renderflags, rdroid_curAcceleration, sithRender_lightMode);
#endif

    vertices_uvs = sithWorld_g_pCurrentWorld->aTexVerticies;
    sithRender_faceView.aVertices = sithWorld_g_pCurrentWorld->aTransformedVertices;
    sithRender_faceView.paDynamicLight = sithWorld_g_pCurrentWorld->aVertDynamicLights;
    sithRender_BindWorldDynamicLight();
    sithRender_faceView.aTexVerticies = vertices_uvs;


    pFullCameraFrustum = rdCamera_g_pCurCamera->pClipFrustum;

    for (v72 = 0; v72 < sithRender_g_numVisibleSectors; v72++)
    {
        // Surfaces are 13ms on landing terminal spawn
        level_idk = sithRender_aVisibleSectors[v72];
#ifdef TARGET_TWL
        level_idk->clipVisited = 0;
        if (level_idk->geoRenderTick == sithRender_lastRenderTick) {
            continue;
        }
        level_idk->geoRenderTick = sithRender_lastRenderTick;
        //level_idk->pClipFrustum = rdCamera_g_pCurCamera->pClipFrustum;
#endif
        if (UNLIKELY(sithRender_lightingIRMode))
        {
            a2 = sithRender_f_83198C;
            rdCamera_SetAmbientLight(rdCamera_g_pCurCamera, sithRender_f_83198C);
        }
        else
        {
            flex_t baseLight = level_idk->ambientLight + level_idk->extraLight + sithRender_008d4098;
            a2 = stdMath_Clamp(baseLight, 0.0, 1.0);
            rdCamera_SetAmbientLight(rdCamera_g_pCurCamera, a2);
        }
        rdColormap_SetCurrent(level_idk->colormap);
        v68 = level_idk->colormap == sithWorld_g_pCurrentWorld->colormaps;
        rdSetProcFaceUserData(level_idk->id);
        v65 = level_idk->surfaces;

#if defined(TARGET_TWL) || defined(SITHRENDER_SPHERE_TEST_SURFACES) || defined(EXPERIMENTAL_FIXED_POINT)
        BOOL noDistCulling = (level_idk != sithCamera_g_pCurCamera->sector);
#endif
        rdClipFrustum* pSectorFrustum = level_idk->pClipFrustum;

        // Added: Removed the field_4 set?
        for (v75 = 0; v75 < level_idk->numSurfaces; /*v65->field_4 = sithRender_lastRenderTick,*/ ++v65, v75++)
        {
            rdClipFrustum* pSurfaceFrustum = pSectorFrustum;
            if (UNLIKELY(!v65->surfaceInfo.face.geometryMode))
                continue;
            vertices_alloc = sithWorld_g_pCurrentWorld->aVertices;

            BOOL bIsSkySurface = (v65->flags & (SITH_SURFACE_CEILING_SKY|SITH_SURFACE_HORIZON_SKY));
            flex_t dist = rdMath_DistancePointToPlane(&sithCamera_g_pCurCamera->lookPos, &v65->surfaceInfo.face.normal, &vertices_alloc[*v65->surfaceInfo.face.vertexPosIdx]);
            if (UNLIKELY(dist <= 0.0))
                continue;
#ifdef TARGET_TWL
            if (noDistCulling && dist > SITHCAMERA_ZFAR && !bIsSkySurface) {
                continue;
            }
#endif

            rdMaterial* surfaceMat = v65->surfaceInfo.face.material;
            if (LIKELY(surfaceMat))
            {
                if ( v65->surfaceInfo.face.wallCel == -1 )
                    v10 = surfaceMat->texinfos[surfaceMat->curCelNum];
                else
                    v10 = surfaceMat->texinfos[v65->surfaceInfo.face.wallCel];
                v73 = v10;
            }
            else
            {
#ifdef QOL_IMPROVEMENTS
                // Added? Avoid undefined behavior
                v73 = NULL;
#endif
                v10 = v73;
            }

#ifndef TARGET_TWL
            if ( v65->pAdjoin && surfaceMat && ((v65->surfaceInfo.face.type & 2) != 0 || (v10 && (v10->header.texture_type & 8)) && (v10 && v10->texture_ptr && (v10->texture_ptr->alpha_en & 1))) ) // Added: nullptr checks for v10 and v10->texture_ptr
            {
                if (sithRender_numAlphaAdjoins < SITH_MAX_VISIBLE_ALPHA_SURFACES)
                {
                    sithRender_aAlphaAdjoins[sithRender_numAlphaAdjoins++] = v65;
                }
                continue;
            }
#endif

#ifdef SITHRENDER_SPHERE_TEST_SURFACES
            int clipResult = SPHERE_CLIPPING_EDGE; 
            if (LIKELY(/*noDistCulling &&*/ !bIsSkySurface))
            {
                rdVector3 centerTrans = v65->center;
                rdClipFrustum* pSphereFrustum = pSurfaceFrustum;

                rdMatrix_TransformPoint34Acc(&centerTrans, &rdCamera_g_pCurCamera->orient);

                clipResult = rdClip_SphereInFrustrum(pSphereFrustum, &centerTrans, v65->radius);

                /*if (sithRender_lastRenderTick & 1) {
                    clipResult = SPHERE_CLIPPING_EDGE;
                }*/
                if (UNLIKELY(v65->radius * 2.0 > rdCamera_g_pCurCamera->pClipFrustum->farPlane)) {
                    clipResult = SPHERE_CLIPPING_EDGE;
                    //pSurfaceFrustum = rdCamera_g_pCurCamera->pClipFrustum;
                }
                else if (clipResult == SPHERE_CLIPPING_EDGE) {

                    // Run a second check to see if we can have hardware clip for us
                    // (mostly pertinent on fixed-pt 3D hardware like DSi)
                    clipResult = rdClip_SphereInFrustrum(&sithRender_absoluteMaxFrustum, &centerTrans, v65->radius);
                }

                if (LIKELY(clipResult == SPHERE_FULLY_OUTSIDE)) {
                    continue;
                }

                //pSurfaceFrustum = &sithRender_absoluteMaxFrustum;
                pSurfaceFrustum = rdCamera_g_pCurCamera->pClipFrustum;
            }
            else {
                //pSurfaceFrustum = &sithRender_absoluteMaxFrustum;
                pSurfaceFrustum = rdCamera_g_pCurCamera->pClipFrustum;
            }
#endif

            if (LIKELY(v65->field_4 != sithRender_lastRenderTick))
            {
                for (int j = 0; j < v65->surfaceInfo.face.numVertices; j++)
                {
                    int idx = v65->surfaceInfo.face.vertexPosIdx[j];
                    if (LIKELY(sithWorld_g_pCurrentWorld->alloc_unk98[idx] != sithRender_lastRenderTick))
                    {
                        rdMatrix_TransformPoint34(&sithWorld_g_pCurrentWorld->aTransformedVertices[idx], &sithWorld_g_pCurrentWorld->aVertices[idx], &rdCamera_g_pCurCamera->orient);
                        sithWorld_g_pCurrentWorld->alloc_unk98[idx] = sithRender_lastRenderTick;
                    }
                }
                v65->field_4 = sithRender_lastRenderTick;
            }

            // Render with N-Gons instead of triangle strips if flag 0x8 is unset, or if it's sky aVertices
            if (LIKELY((sithRender_renderflags & 8) == 0 || v65->surfaceInfo.face.numVertices <= 3 || bIsSkySurface || !v65->surfaceInfo.face.lightingMode))
            {
                procEntry = rdCache_GetProcEntry();
                if ( !procEntry )
                    continue;
                procEntry->light_level_static = 1.0; // Added?
                if (UNLIKELY(bIsSkySurface))
                {
                    geoMode = sithRender_geoMode;
                    if ( sithRender_geoMode > RD_GEOMETRY_SOLID)
                        geoMode = RD_GEOMETRY_SOLID;
                }
                else
                {
                    geoMode = v65->surfaceInfo.face.geometryMode;
                    if (UNLIKELY(geoMode >= sithRender_geoMode))
                        geoMode = sithRender_geoMode;
                }
                procEntry->geometryMode = geoMode;
                lightMode = v65->surfaceInfo.face.lightingMode;
                if (UNLIKELY(sithRender_lightingIRMode))
                {
                    if ( lightMode >= RD_LIGHTMODE_DIFFUSE)
                        lightMode = RD_LIGHTMODE_DIFFUSE;
                }
                else if (UNLIKELY(lightMode >= sithRender_lightMode))
                {
                    lightMode = sithRender_lightMode;
                }
                texMode = sithRender_texMode;
                procEntry->lightingMode = lightMode;
                texMode2 = v65->surfaceInfo.face.textureMode;
                if (UNLIKELY(texMode2 >= texMode))
                    texMode2 = texMode;
                procEntry->textureMode = texMode2;
                meshinfo_out.aVertices = sithRender_aClipVertices;
                meshinfo_out.paDynamicLight = procEntry->vertexIntensities;
                sithRender_faceView.vertexPosIdx = v65->surfaceInfo.face.vertexPosIdx;
                meshinfo_out.aTexVerticies = procEntry->aTexVerticies;
                sithRender_faceView.numVertices = v65->surfaceInfo.face.numVertices;
                texMode3 = texMode2;
                sithRender_faceView.vertexUVIdx = v65->surfaceInfo.face.vertexUVIdx;

                // MOTS added
                if (rdGetVertexColorMode() == 0) {
                    sithRender_faceView.intensities = v65->surfaceInfo.intensities;

                    // HACK: We adjust the sky Z later
#ifdef TARGET_TWL
                    if (bIsSkySurface) {
                        pSurfaceFrustum->bClipFar = 0;
                    }
#endif
#ifdef SITHRENDER_SPHERE_TEST_SURFACES
                    if (UNLIKELY(clipResult != SPHERE_FULLY_INSIDE)) {
#endif
                    rdPrimit3_ClipFace(pSurfaceFrustum, 
                                       procEntry->geometryMode, 
                                       procEntry->lightingMode, 
                                       texMode3, 
                                       &sithRender_faceView, 
                                       &meshinfo_out, 
                                       &v65->surfaceInfo.face.texVertOffset);
#ifdef SITHRENDER_SPHERE_TEST_SURFACES
                    } else {
                        rdPrimit3_NoClipFace(/*pSurfaceFrustum,*/ 
                                       procEntry->geometryMode, 
                                       procEntry->lightingMode, 
                                       texMode3, 
                                       &sithRender_faceView, 
                                       &meshinfo_out, 
                                       &v65->surfaceInfo.face.texVertOffset);
                    }
#endif
#ifdef TARGET_TWL
                    pSurfaceFrustum->bClipFar = 1;
#endif
                }
                else 
                {
                    if (!sithRender_FaceStoresRGB(v65)) {
                        sithRender_faceView.paRedIntensities = (v65->surfaceInfo).intensities;
                        sithRender_faceView.paGreenIntensities = sithRender_faceView.paRedIntensities;
                        sithRender_faceView.paBlueIntensities = sithRender_faceView.paRedIntensities;
                    }
                    else {
                        sithRender_faceView.paRedIntensities =
                             (v65->surfaceInfo).intensities +
                             sithRender_faceView.numVertices;

                        sithRender_faceView.paGreenIntensities =
                             sithRender_faceView.paRedIntensities +
                             sithRender_faceView.numVertices;

                        sithRender_faceView.paBlueIntensities =
                             sithRender_faceView.paGreenIntensities +
                             sithRender_faceView.numVertices;
                    }
                    meshinfo_out.paGreenIntensities = procEntry->paGreenIntensities;
                    meshinfo_out.paRedIntensities = procEntry->paRedIntensities;
                    meshinfo_out.paBlueIntensities = procEntry->paBlueIntensities;

#ifdef TARGET_TWL
                    pSurfaceFrustum->bClipFar = !bIsSkySurface;
#endif
#ifdef SITHRENDER_SPHERE_TEST_SURFACES
                    if (clipResult != SPHERE_FULLY_INSIDE) {
#endif
                    rdPrimit3_ClipFaceRGBLevel
                              (pSurfaceFrustum,
                               procEntry->geometryMode,
                               procEntry->lightingMode,
                               texMode3,
                               &sithRender_faceView,
                               &meshinfo_out,
                               &(v65->surfaceInfo).face.texVertOffset);
#ifdef SITHRENDER_SPHERE_TEST_SURFACES
                    } else {
                        rdPrimit3_ClipFaceRGBLevel
                              (rdCamera_g_pCurCamera->pClipFrustum,
                               procEntry->geometryMode,
                               procEntry->lightingMode,
                               texMode3,
                               &sithRender_faceView,
                               &meshinfo_out,
                               &(v65->surfaceInfo).face.texVertOffset);

                        // TODO: Bugged?
                        /*rdPrimit3_NoClipFaceRGB
                              (/*pSurfaceFrustum,* /
                               procEntry->geometryMode,
                               procEntry->lightingMode,
                               texMode3,
                               &sithRender_faceView,
                               &meshinfo_out,
                               &(v65->surfaceInfo).face.texVertOffset);*/
                    }
#endif
#ifdef TARGET_TWL
                    pSurfaceFrustum->bClipFar = 1;
#endif
                }
                
                num_vertices = meshinfo_out.numVertices;
                if (UNLIKELY(meshinfo_out.numVertices < 3u))
                {
                    continue;
                }
                rdCamera_g_pCurCamera->pfProjectList(procEntry->aVertices, sithRender_aClipVertices, meshinfo_out.numVertices);

                if (UNLIKELY(sithRender_lightingIRMode))
                {
                    v49 = sithRender_f_83198C;
                    procEntry->light_level_static = 0.0;
                    procEntry->ambientLight = v49;
                }
                else
                {
                    procEntry->ambientLight = stdMath_Clamp(level_idk->extraLight + sithRender_008d4098, 0.0, 1.0);
                }

                // These lighting optimizations are for the software renderer
#ifndef TARGET_TWL
                if ( procEntry->ambientLight >= 1.0 )
                {
                    if ( v68 )
                    {
                        procEntry->lightingMode = RD_LIGHTMODE_FULLYLIT;
                    }
                    else
                    {
                        procEntry->lightingMode = RD_LIGHTMODE_DIFFUSE;
                        procEntry->light_level_static = 1.0;
                    }
                }
                else if ( procEntry->lightingMode == RD_LIGHTMODE_DIFFUSE)
                {
                    if ( procEntry->light_level_static >= 1.0 && v68 )
                    {
                        procEntry->lightingMode = RD_LIGHTMODE_FULLYLIT;
                    }
                    else if ( procEntry->light_level_static <= 0.0 )
                    {
                        procEntry->lightingMode = RD_LIGHTMODE_NOTLIT;
                    }
                }
                else if ( (rdGetVertexColorMode() == 0) && procEntry->lightingMode == RD_LIGHTMODE_GOURAUD)
                {
                    v51 = procEntry->vertexIntensities;
                    v67 = *v51;
                    v52 = 1;
                    if ( num_vertices > 1 )
                    {
                        v53 = v51 + 1;
                        do
                        {
                            v54 = stdMath_Fabs(*v53 - v67);
                            if ( v54 > 0.015625 )
                                break;
                            ++v52;
                            ++v53;
                        }
                        while ( v52 < num_vertices );
                    }
                    if ( v52 != num_vertices )
                    {
                        
                    }
                    else if ( v67 == 1.0 )
                    {
                        if ( v68 )
                        {
                            procEntry->lightingMode = RD_LIGHTMODE_FULLYLIT;
                        }
                        else
                        {
                            procEntry->lightingMode = RD_LIGHTMODE_DIFFUSE;
                            procEntry->light_level_static = 1.0;
                        }
                    }
                    else if ( v67 == 0.0 )
                    {
                        procEntry->lightingMode = RD_LIGHTMODE_NOTLIT;
                        procEntry->light_level_static = 0.0;
                    }
                    else
                    {
                        procEntry->lightingMode = RD_LIGHTMODE_DIFFUSE;
                        procEntry->light_level_static = v67;
                    }
                }
#endif

                flags = v65->flags;
                if (UNLIKELY(flags & SITH_SURFACE_HORIZON_SKY))
                {
                    sithRenderSky_HorizonFaceToPlane(procEntry, &v65->surfaceInfo, num_vertices);
                }
                else if (UNLIKELY(flags & SITH_SURFACE_CEILING_SKY))
                {
                    sithRenderSky_CeilingFaceToPlane(procEntry, &v65->surfaceInfo, sithRender_aClipVertices, num_vertices);
                }
                v57 = v65->surfaceInfo.face.type;
                procEntry->wallCel = v65->surfaceInfo.face.wallCel;
                v58 = v65->surfaceInfo.face.material;
                procEntry->extralight = v65->surfaceInfo.face.extraLight;
                procEntry->material = v58;
                v59 = procEntry->geometryMode;
                procEntry->light_flags = sithRender_fogActive && (flags & (SITH_SURFACE_HORIZON_SKY | SITH_SURFACE_CEILING_SKY)) ? RD_PROC_FLAG_SKY : 0;
                procEntry->type = v57;
                rend_flags = 1;
                if ( v59 >= 4 )
                    rend_flags = 3;
                if ( procEntry->lightingMode >= RD_LIGHTMODE_GOURAUD)
                    rend_flags |= 4u;

                rdCache_AddProcFace(0, num_vertices, rend_flags);
                continue;
            }

            v74 = 0;
            v76 = v65->surfaceInfo.face.numVertices - 2;
            if (v76 > 0)
            {
                v18 = v65->surfaceInfo.face.numVertices - 1;
                v71 = 1;
                v19 = 0;
                while ( 2 )
                {
                    v20 = rdCache_GetProcEntry();
                    if ( !v20 )
                        goto LABEL_92;
                    v20->light_level_static = 1.0; // Added?
                    v21 = v65->surfaceInfo.face.geometryMode;
                    if ( v21 >= sithRender_geoMode )
                        v21 = sithRender_geoMode;
                    v20->geometryMode = v21;
                    lightMode2 = v65->surfaceInfo.face.lightingMode;
                    if ( sithRender_lightingIRMode )
                    {
                        if ( lightMode2 >= RD_LIGHTMODE_DIFFUSE)
                            lightMode2 = RD_LIGHTMODE_DIFFUSE;
                    }
                    else if ( lightMode2 >= sithRender_lightMode )
                    {
                        lightMode2 = sithRender_lightMode;
                    }
                    v23 = sithRender_texMode;
                    v20->lightingMode = lightMode2;
                    v24 = v65->surfaceInfo.face.textureMode;
                    if ( v24 >= v23 )
                        v24 = v23;
                    v20->textureMode = v24;
                    v78[0] = v65->surfaceInfo.face.vertexPosIdx[v19];
                    v78[1] = v65->surfaceInfo.face.vertexPosIdx[v71];
                    v78[2] = v65->surfaceInfo.face.vertexPosIdx[v18];
                    if ( v20->geometryMode >= RD_GEOMETRY_FULL)
                    {
                        v79[0] = v65->surfaceInfo.face.vertexUVIdx[v19];
                        v79[1] = v65->surfaceInfo.face.vertexUVIdx[v71];
                        v79[2] = v65->surfaceInfo.face.vertexUVIdx[v18];
                    }
                    meshinfo_out.aVertices = sithRender_aClipVertices;
                    sithRender_faceView.numVertices = 3;
                    meshinfo_out.aTexVerticies = v20->aTexVerticies;
                    sithRender_faceView.vertexPosIdx = v78;
                    meshinfo_out.paDynamicLight = v20->vertexIntensities;
                    sithRender_faceView.vertexUVIdx = v79;
                    
                    // MOTS added
                    if (rdGetVertexColorMode() == 0) {
                        v80[0] = v65->surfaceInfo.intensities[v19];
                        v80[1] = v65->surfaceInfo.intensities[v71];
                        v80[2] = v65->surfaceInfo.intensities[v18];
                        sithRender_faceView.intensities = v80;
                        rdPrimit3_ClipFace(pSurfaceFrustum, 
                                           v20->geometryMode, 
                                           v20->lightingMode, 
                                           v20->textureMode, 
                                           &sithRender_faceView, 
                                           &meshinfo_out, 
                                           &v65->surfaceInfo.face.texVertOffset);
#if 0
                        rdPrimit3_NoClipFace(/*pSurfaceFrustum,*/
                                       v20->geometryMode, 
                                       v20->lightingMode, 
                                       v20->textureMode, 
                                       &sithRender_faceView, 
                                       &meshinfo_out, 
                                       &v65->surfaceInfo.face.texVertOffset);
#endif
                    }
                    else {
                        

                        if (!sithRender_FaceStoresRGB(v65))
                        {
                            v80[0] = v65->surfaceInfo.intensities[v19];
                            v80[1] = v65->surfaceInfo.intensities[v71];
                            v80[2] = v65->surfaceInfo.intensities[v18];

                            memcpy(tmpBlue, v80, sizeof(flex_t) * 3);
                            memcpy(tmpGreen, v80, sizeof(flex_t) * 3);
                        }
                        else {
                            v80[0] = v65->surfaceInfo.intensities[(v65->surfaceInfo.face.numVertices * 1) + v19];
                            v80[1] = v65->surfaceInfo.intensities[(v65->surfaceInfo.face.numVertices * 1) + v71];
                            v80[2] = v65->surfaceInfo.intensities[(v65->surfaceInfo.face.numVertices * 1) + v18];

                            tmpGreen[0] = v65->surfaceInfo.intensities[(v65->surfaceInfo.face.numVertices * 2) + v19];
                            tmpGreen[1] = v65->surfaceInfo.intensities[(v65->surfaceInfo.face.numVertices * 2) + v71];
                            tmpGreen[2] = v65->surfaceInfo.intensities[(v65->surfaceInfo.face.numVertices * 2) + v18];

                            tmpBlue[0] = v65->surfaceInfo.intensities[(v65->surfaceInfo.face.numVertices * 3) + v19];
                            tmpBlue[1] = v65->surfaceInfo.intensities[(v65->surfaceInfo.face.numVertices * 3) + v71];
                            tmpBlue[2] = v65->surfaceInfo.intensities[(v65->surfaceInfo.face.numVertices * 3) + v18];
                        }

                        sithRender_faceView.paRedIntensities = v80;
                        sithRender_faceView.paGreenIntensities = tmpGreen;
                        sithRender_faceView.paBlueIntensities = tmpBlue;

                        meshinfo_out.paRedIntensities = v20->paRedIntensities;
                        meshinfo_out.paGreenIntensities = v20->paGreenIntensities;
                        meshinfo_out.paBlueIntensities = v20->paBlueIntensities;

                        rdPrimit3_ClipFaceRGBLevel
                                  (pSurfaceFrustum,
                                   v20->geometryMode,
                                   v20->lightingMode,
                                   v20->textureMode, 
                                   &sithRender_faceView,
                                   &meshinfo_out,
                                   &(v65->surfaceInfo).face.texVertOffset);
                    }

                    // Avoid projecting aVertices if they're far away enough, skipping sky
                    // aVertices because they're important for aesthetics
#if 0 //def EXPERIMENTAL_FIXED_POINT
                    skip_this_surface = 0;
                    flags = v65->flags;
                    if (!noDistCulling && !(flags & (SITH_SURFACE_HORIZON_SKY | SITH_SURFACE_CEILING_SKY)))
                    {
                        flex_t zfar = rdCamera_g_pCurCamera->pClipFrustum->farPlane;
                        for (int i = 0; i < meshinfo_out.numVertices; i++) {
                            //printf("%f\n", (float)v20->aVertices[i].y);
                            flex_t verty = sithRender_aClipVertices[i].y;
                            if (verty > zfar || verty < 0.0) {
                                skip_this_surface = 1;
                                break;
                            }
                        }
                        if (skip_this_surface) {
                            goto LABEL_92;
                        }
                    }
                    else {
                        skip_this_surface = 0;
                    }
#endif

                    v28 = meshinfo_out.numVertices;
                    if ( meshinfo_out.numVertices < 3u )
                        goto LABEL_92;

                    rdCamera_g_pCurCamera->pfProjectList(v20->aVertices, sithRender_aClipVertices, meshinfo_out.numVertices);

                    if ( sithRender_lightingIRMode )
                    {
                        v29 = sithRender_f_83198C;
                        v20->light_level_static = 0.0;
                        v20->ambientLight = v29;
                    }
                    else
                    {
                        v20->ambientLight = stdMath_Clamp(level_idk->extraLight + sithRender_008d4098, 0.0, 1.0);
                    }

                    // These lighting optimizations are for the software renderer
#ifndef TARGET_TWL
                    if ( v20->ambientLight >= 1.0 )
                    {
                        if ( v68 )
                        {
                            v20->lightingMode = RD_LIGHTMODE_FULLYLIT;
                        }
                        else
                        {
                            v20->lightingMode = RD_LIGHTMODE_DIFFUSE;
                            v20->light_level_static = 1.0;
                        }
                    }
                    else if ( v20->lightingMode == RD_LIGHTMODE_DIFFUSE)
                    {
                        if ( v20->light_level_static >= 1.0 && v68 )
                        {
                            v20->lightingMode = RD_LIGHTMODE_FULLYLIT;
                        }
                        else if ( v20->light_level_static <= 0.0 )
                        {
                            v20->lightingMode = RD_LIGHTMODE_NOTLIT;
                        }
                    }
                    else if ( (rdGetVertexColorMode() == 0) && v20->lightingMode == RD_LIGHTMODE_GOURAUD )
                    {
                        v31 = v20->vertexIntensities;
                        v32 = 1;
                        v66 = *v31;
                        if ( v28 > 1 )
                        {
                            v33 = v31 + 1;
                            do
                            {
                                v34 = stdMath_Fabs(*v33 - v66);
                                if ( v34 > (1.0/64.0) )
                                    break;
                                ++v32;
                                ++v33;
                            }
                            while ( v32 < v28 );
                        }
                        if ( v32 == v28 )
                        {
                            if ( v66 != 1.0 )
                            {
                                if ( v66 == 0.0 )
                                {
                                    v20->lightingMode = RD_LIGHTMODE_NOTLIT;
                                    v20->light_level_static = 0.0;
                                }
                                else
                                {
                                    v20->lightingMode = RD_LIGHTMODE_DIFFUSE;
                                    v20->light_level_static = v66;
                                }
                            }
                        }
                    }
#endif

                    v20->wallCel = v65->surfaceInfo.face.wallCel;
                    v20->extralight = v65->surfaceInfo.face.extraLight;
                    v20->material = v65->surfaceInfo.face.material;
                    v38 = v20->geometryMode;
                    v20->light_flags = sithRender_fogActive && (v65->flags & (SITH_SURFACE_HORIZON_SKY | SITH_SURFACE_CEILING_SKY)) ? RD_PROC_FLAG_SKY : 0;
                    v20->type = v65->surfaceInfo.face.type;
                    v39 = 1;
                    if ( v38 >= 4 )
                        v39 = 3;
                    if ( v20->lightingMode >= RD_LIGHTMODE_GOURAUD)
                        v39 |= 4u;
                    rdCache_AddProcFace(0, v28, v39);
LABEL_92:
                    if ( (v74 & 1) != 0 )
                    {
                        v19 = v18;
                        v18--;
                    }
                    else
                    {
                        v19 = v71;
                        ++v71;
                    }
                    if ( ++v74 >= v76 )
                        goto LABEL_150;
                    continue;
                }
            }
LABEL_150:
            ;    
        }

        // Surprisingly, this is a fairly minimal cost to the entire render, 3ms on landing terminal spawn
        rdSetProcFaceUserData(level_idk->id | 0x10000);

        // Added: colored saber glow. Jedi Knight's level-geometry models are lit
        // in mono mode as before (the model path adds the color itself).
        int bJKSurfaceRGB = !(sithRender_renderflags & 0x80) && sithRender_WorldDrawsStoredRGB();
        if (bJKSurfaceRGB)
            rdSetVertexColorMode(0);

        int safeguard = 0;
        for ( i = level_idk->pFirstThingInSector; i; i = i->pNextThingInSector )
        {
            // Added: safeguards
            if (++safeguard >= SITH_MAX_THINGS) {
                break;
            }

            if (!(i->flags & SITH_TF_LEVELGEO)) {
                continue;
            }

            if (i->flags & (SITH_TF_DISABLED|SITH_TF_10|SITH_TF_DESTROYED)) {
                continue;
            }

            // Added: 0x1FC (was 0xFC) so the DroidWorks third-person follow
            // camera (type 0x100) also draws its focus thing.
            // 0x100 is only ever set under Main_bDwCompat, so this is
            // a no-op for JK/MOTS/retro cameras.
            if (!((sithCamera_g_pCurCamera->type & 0x1FC) != 0 || i != sithCamera_g_pCurCamera->pPrimaryFocusThing)) {
                continue;
            }

            if (i->renderData.type != RD_THING_MODEL3) {
                continue;
            }

            rdMatrix_TransformPoint34(&i->transformedPos, &i->position, &rdCamera_g_pCurCamera->orient);
            v63 = rdClip_SphereInFrustrum(level_idk->pClipFrustum, &i->transformedPos, i->renderData.model3->radius);
#ifdef SITHRENDER_SPHERE_TEST_SURFACES
            extern rdClipFrustum sithRender_absoluteMaxFrustum;

            if (UNLIKELY(v63 == SPHERE_CLIPPING_EDGE)) {
                v63 = rdClip_SphereInFrustrum(&sithRender_absoluteMaxFrustum, &i->transformedPos, i->renderData.model3->radius);
            }
#endif
            i->renderData.clippingIdk = v63;
            if (LIKELY(v63 == SPHERE_FULLY_OUTSIDE)) {
                continue;
            }

            // REMOVED: This was bugged idk
            //if ( a2 >= 1.0 )
            //    i->renderData.desiredLightMode = RD_LIGHTMODE_FULLYLIT;
            if ( a2 >= 1.0 )
                i->renderData.curLightMode = RD_LIGHTMODE_FULLYLIT;
            else
                i->renderData.curLightMode = i->renderData.desiredLightMode;

#ifdef JKM_LIGHTING
            if (sithRender_DrawLevelGeometryThing(i))
#else
            if (sithRender_RenderThing(i))
#endif
                ++sithRender_geoThingsDrawn;
        }

        if (bJKSurfaceRGB)
            rdSetVertexColorMode(1);

        ++sithRender_numRenderedSectors;
    }
    

//#ifndef TARGET_TWL
    // TWL: 5-27ms
    rdCache_Flush();
//#endif
    rdCamera_g_pCurCamera->pClipFrustum = pFullCameraFrustum;

    // Added: colored saber glow
    if (!(sithRender_renderflags & 0x80))
        rdSetVertexColorMode(0);
}

void sithRender_BuildVisibleSectorsThingList()
{
    SithSurfaceAdjoin *i; // esi

    for (int j = 0; j < sithRender_g_numVisibleSectors; j++)
    {
        for ( i = sithRender_aVisibleSectors[j]->adjoins; i; i = i->next )
        {
            if ( i->sector->renderTick != sithRender_lastRenderTick && (i->flags & 1) != 0 )
            {
                // Allow aThings to peek their light around corners w/o screwing with frustums
#ifndef QOL_IMPROVEMENTS
                i->sector->pClipFrustum = sithRender_aVisibleSectors[j]->pClipFrustum;
#else
                i->sector->pClipFrustum = NULL;
#endif
                sithRender_BuildSectorThingList(i->sector, 0.0, i->dist, 0);
            }
        }
    }
}

// Added: recursion depth
void sithRender_BuildSectorThingList(SithSector *pSector, flex_t curDistance, flex_t extraDistance, int depth)
{
    SithThing *i;
    SithSurfaceAdjoin *j;
    rdVector3 vertex_out;

    // Added: safeguards
    if (depth > SITH_MAX_VISIBLE_SECTORS_2) {
        return;
    }

    if ( pSector->renderTick == sithRender_lastRenderTick )
        return;

    pSector->renderTick = sithRender_lastRenderTick;
    if ( curDistance < 2.0 && sithRender_numThingLights < 0x20)
    {
        int safeguard = 0;
        for ( i = pSector->pFirstThingInSector; i; i = i->pNextThingInSector )
        {
            // Added: safeguards
            if (++safeguard >= SITH_MAX_THINGS) {
                break;
            }

            if ( sithRender_numThingLights >= 0x20 )
                break;

            if ((i->flags & SITH_TF_EMITLIGHT) 
                && !(i->flags & (SITH_TF_DISABLED|SITH_TF_DESTROYED)))
            {
                if (sithRender_PrepareThingLight(&sithRender_aThingLights[sithRender_numThingLights], i))
                {
                    rdCamera_AddLight(rdCamera_g_pCurCamera, &sithRender_aThingLights[sithRender_numThingLights], &i->position);
                    ++sithRender_numThingLights;
                }

                if ( (i->type == SITH_THING_ACTOR || i->type == SITH_THING_PLAYER) && sithRender_numThingLights < 0x20 )
                {
                    // Actors all have a small amount of light
                    if ( (i->actorParams.flags & SITH_AF_HEADLIGHT) && i->actorParams.lightIntensity > 0.0 )
                    {
                        rdMatrix_TransformPoint34(&vertex_out, &i->actorParams.lightOffset, &i->orient);
                        rdVector_Add3Acc(&vertex_out, &i->position);
                        
                        sithRender_aThingLights[sithRender_numThingLights].intensity = i->actorParams.lightIntensity;
                        rdCamera_AddLight(rdCamera_g_pCurCamera, &sithRender_aThingLights[sithRender_numThingLights], &vertex_out);
                        ++sithRender_numThingLights;
                    }
                    
                    // Saber light
                    if (sithRender_numThingLights < SITHREND_NUM_LIGHTS && i->actorParams.timeLeftLengthChange > 0.0)
                    {
                        sithRender_aThingLights[sithRender_numThingLights].intensity = i->actorParams.timeLeftLengthChange;
                        sithRender_SetSaberLightColor(&sithRender_aThingLights[sithRender_numThingLights], i); // Added
                        rdCamera_AddLight(rdCamera_g_pCurCamera, &sithRender_aThingLights[sithRender_numThingLights], &i->actorParams.saberBladePos);
                        ++sithRender_numThingLights;
                    }
                }
            }
        }
    }
    if ( curDistance < 0.8 )
    {
        if ( sithRender_numThingSectors < SITH_MAX_VISIBLE_SECTORS_2 )
        {
            sithRender_aThingSectors[sithRender_numThingSectors++] = pSector;
        }
    }

#ifndef TARGET_TWL
    // What is the point of this anyhow besides wasting time?
    for ( j = pSector->adjoins; j; j = j->next )
    {
        if ( (j->flags & 1) != 0 && j->sector->renderTick != sithRender_lastRenderTick )
        {
            flex_t nextDist = j->mirror->dist + j->dist + extraDistance + curDistance;
            if ( nextDist < 0.8 || nextDist < 2.0 ) // Bug?
            {
                // Allow aThings to peek their light around corners w/o screwing with frustums
#ifndef QOL_IMPROVEMENTS
                j->sector->pClipFrustum = pSector->pClipFrustum;
#else
                j->sector->pClipFrustum = NULL;
#endif
                sithRender_BuildSectorThingList(j->sector, nextDist, 0.0, ++depth);

                // Added: safeguards
                if (depth >= SITH_MAX_VISIBLE_SECTORS_2) break;
            }
        }
    }
#endif
}

void sithRender_BuildDynamicLights()
{
    SithSector *sectorIter;
    rdLight **curCamera_lights;
    unsigned int numSectorLights;
    rdLight *tmpLights[64];

    if (!sithRender_g_numVisibleSectors)
        return;

    // Added: colored saber glow
    int numWorldVertices = sithWorld_g_pCurrentWorld->numVertices;
    int bColored = sithRender_bColoredLights && sithRender_EnsureDynamicRGB(numWorldVertices);
    sithRender_bColoredWorld = bColored;

    for (int k = 0; k < sithRender_g_numVisibleSectors; k++)
    {
        sectorIter = sithRender_aVisibleSectors[k];
        
        curCamera_lights = rdCamera_g_pCurCamera->aLights;
        
        //sithRender_RenderDebugLight(10.0, &sectorIter->center);
        
        numSectorLights = 0;
        for (int i = 0; i < rdCamera_g_pCurCamera->numLights; i++)
        {
            //sithRender_RenderDebugLight(10.0, &rdCamera_g_pCurCamera->aLightPositions[i]);
        
            flex_t distCalc = rdVector_Dist3(&rdCamera_g_pCurCamera->aLightPositions[i], &sectorIter->center);
            if ( curCamera_lights[i]->minRadius + sectorIter->radius > distCalc)
            {
                tmpLights[numSectorLights++] = curCamera_lights[i];
            }
        }

        for (int j = 0; j < sectorIter->numVertices; j++)
        {
            int idx = sectorIter->aVertIdxs[j];
            if ( sithWorld_g_pCurrentWorld->alloc_unk9c[idx] != sithRender_lastRenderTick )
            {
                sithWorld_g_pCurrentWorld->aVertDynamicLights[idx] = 0.0;

                for (int i = 0; i < numSectorLights; i++)
                {
                    int id = tmpLights[i]->id;
                    flex_t distCalc = rdVector_Dist3(&rdCamera_g_pCurCamera->aLightPositions[id], &sithWorld_g_pCurrentWorld->aVertices[idx]);

                    // Light is within distance of the vertex
                    if ( distCalc < tmpLights[i]->maxRadius )
                        sithWorld_g_pCurrentWorld->aVertDynamicLights[idx] += tmpLights[i]->intensity - distCalc * rdCamera_g_pCurCamera->attenuationMax;

                    // This vertex is as lit as it can be, stop adding aLights to it
                    if ( sithWorld_g_pCurrentWorld->aVertDynamicLights[idx] >= 1.0 )
                        break;
                }

                // Added: colored saber glow. The same light per channel, tinted by each light's color.
                if (bColored)
                {
                    flex_t red = 0.0, green = 0.0, blue = 0.0;
                    for (int i = 0; i < numSectorLights; i++)
                    {
                        int id = tmpLights[i]->id;
                        flex_t distCalc = rdVector_Dist3(&rdCamera_g_pCurCamera->aLightPositions[id], &sithWorld_g_pCurrentWorld->aVertices[idx]);
                        if ( distCalc < tmpLights[i]->maxRadius )
                        {
                            flex_t amount = tmpLights[i]->intensity - distCalc * rdCamera_g_pCurCamera->attenuationMax;
                            red += amount * tmpLights[i]->rgb.x;
                            green += amount * tmpLights[i]->rgb.y;
                            blue += amount * tmpLights[i]->rgb.z;
                        }
                        if ( red >= 1.0 && green >= 1.0 && blue >= 1.0 )
                            break;
                    }
                    sithRender_aVertDynamicRGB[idx] = red;
                    sithRender_aVertDynamicRGB[numWorldVertices + idx] = green;
                    sithRender_aVertDynamicRGB[(numWorldVertices * 2) + idx] = blue;
                }
                sithWorld_g_pCurrentWorld->alloc_unk9c[idx] = sithRender_lastRenderTick;
            }
        }
    }
}

// MoTS altered
void sithRender_RenderThings()
{
    SithSector *v1; // ebp
    flex_d_t v2; // st7
    SithThing *thingIter; // esi
    flex_t radius; // edx
    int clippingVal; // eax
    SithWorld *curWorld; // edx
    rdModel3 *model3; // ecx
    int texMode; // ecx
    int texMode2; // eax
    rdLightMode_t lightMode; // eax
    flex_t v12; // [esp-Ch] [ebp-28h]
    flex_t a2; // [esp+8h] [ebp-14h]
    flex_t clipRadius; // [esp+Ch] [ebp-10h]
    uint32_t i; // [esp+14h] [ebp-8h]
    BOOL v16; // [esp+18h] [ebp-4h]

    // MoTS added
    SithThing* lastDrawn = NULL;
    if (sithRender_008d1668) {
        rdSetCullFlags(0);
    }

    rdSetZBufferMethod(RD_ZBUFFER_READ_WRITE);
    rdSetOcclusionMethod(0);
    rdSetVertexColorMode(0);

    for ( i = 0; i < sithRender_numThingSectors; i++ )
    {
        v1 = sithRender_aThingSectors[i];
        if ( sithRender_lightingIRMode )
        {
            a2 = sithRender_f_831990;
        }
        else
        {
            v2 = v1->ambientLight + v1->extraLight + sithRender_008d4098;
            a2 = stdMath_Clamp(v2, 0.0, 1.0);
        }
        rdColormap_SetCurrent(v1->colormap);
        thingIter = v1->pFirstThingInSector;
        v16 = v1->colormap == sithWorld_g_pCurrentWorld->colormaps;

        int safeguard = 0;
        for (; thingIter; thingIter = thingIter->pNextThingInSector)
        {
            // Added: safeguards
            if (++safeguard >= SITH_MAX_THINGS) {
                break;
            }

            if ( (thingIter->flags & (SITH_TF_DISABLED|SITH_TF_10|SITH_TF_DESTROYED)) == 0
              && (thingIter->flags & SITH_TF_LEVELGEO) == 0
              // Added: 0x1FC (was 0xFC) — draw the focus thing for the DW
              // third-person follow camera (type 0x100) too; see the note above.
              && ((sithCamera_g_pCurCamera->type & 0x1FC) != 0 || thingIter != sithCamera_g_pCurCamera->pPrimaryFocusThing) )
            {
                rdMatrix_TransformPoint34(&thingIter->transformedPos, &thingIter->position, &rdCamera_g_pCurCamera->orient);
                
                //printf("%f %f %f ; %f %f %f\n", thingIter->transformedPos.x, thingIter->transformedPos.y, thingIter->transformedPos.z, thingIter->position.x, thingIter->position.y, thingIter->position.z);
                
                if ( rdroid_curAcceleration > 0 || thingIter->renderData.type != RD_THING_SPRITE3 || sithRender_numSpritesToDraw < 8 )
                {
                    // Allow aThings to peek their light around corners w/o screwing with frustums
#ifdef QOL_IMPROVEMENTS
                    // Added: in a level with baked light on its 3DO architecture, a thing that is not part
                    // of it (a player, a pickup) takes the baked light of the floor where it stands
                    // when that is more than its sector's flat ambient light.
                    flex_t thingAmbient = a2;
#ifdef JKM_LIGHTING
                    if (!sithRender_lightingIRMode)
                        thingAmbient = sithArchLighting_ThingAmbient(thingIter, a2);
#endif
                    if ( (thingIter->flags & SITH_TF_EMITLIGHT) != 0
                      && thingIter->light > 0.0
                      && thingAmbient <= stdMath_Clamp(thingIter->light, 0.0, 1.0) )
                    {
                        rdCamera_SetAmbientLight(rdCamera_g_pCurCamera, stdMath_Clamp(thingIter->light, 0.0, 1.0));
                    }
                    else
                    {
                        rdCamera_SetAmbientLight(rdCamera_g_pCurCamera, thingAmbient);
                    }

                    if (!v1->pClipFrustum) {
#ifdef TARGET_TWL
                        // Preload model textures, if supported
                        rdModel3_EnsureMaterialData(&thingIter->renderData);
                        continue;
#endif
                        v1->pClipFrustum = rdCamera_g_pCurCamera->pClipFrustum;
                    }
#endif
                    clipRadius = 0.0f;
                    switch ( thingIter->renderData.type )
                    {
                        case RD_THING_MODEL3:
                            radius = thingIter->renderData.model3->radius;
                            clipRadius = radius;
                            clippingVal = rdClip_SphereInFrustrum(v1->pClipFrustum, &thingIter->transformedPos, clipRadius);
                            break;

                        case RD_THING_SPRITE3:
                            clipRadius = thingIter->renderData.sprite3->radius;
                            ++sithRender_numSpritesToDraw;
                            clippingVal = rdClip_SphereInFrustrum(v1->pClipFrustum, &thingIter->transformedPos, clipRadius);
                            break;

                        case RD_THING_PARTICLE:
                            clipRadius = thingIter->renderData.particlecloud->cloudRadius;
                            clippingVal = rdClip_SphereInFrustrum(v1->pClipFrustum, &thingIter->transformedPos, clipRadius);
                            break;

                        case RD_THING_POLYLINE:
                            radius = thingIter->renderData.polyline->length;
                            clipRadius = radius;
                            clippingVal = rdClip_SphereInFrustrum(v1->pClipFrustum, &thingIter->transformedPos, clipRadius);
                            break;

                        default:
                            clippingVal = rdClip_SphereInFrustrum(v1->pClipFrustum, &thingIter->transformedPos, clipRadius);
                            break;
                    }
                    //printf("%f %f %f %d\n", (flex32_t)thingIter->transformedPos.x, (flex32_t)thingIter->transformedPos.y, (flex32_t)thingIter->transformedPos.z, clippingVal);
                    thingIter->renderData.clippingIdk = clippingVal;
                    if ( clippingVal == SPHERE_FULLY_OUTSIDE || sithRender_008d1668) // MoTS added: sithRender_008d1668
                        continue;
                    curWorld = sithWorld_g_pCurrentWorld;

                    flex_t yval = thingIter->transformedPos.y;

                    // MoTS added
                    if (sithCamera_g_pCurCamera->zoomScale != 1.0) {
                        yval = sithCamera_g_pCurCamera->invZoomScale * (thingIter->transformedPos).y;
                    }

#ifdef TARGET_TWL
                    // Added: Force corpses to use the lowest geoset possible
                    if (thingIter->type == SITH_THING_CORPSE) {
                        yval = 100.0;
                    }
#endif

                    if ( thingIter->renderData.type == RD_THING_MODEL3 )
                    {
                        model3 = thingIter->renderData.model3;

                        switch ( model3->numGeos )
                        {
                            case 1:
                                break;
                            case 2:
                                if ( yval < (flex_d_t)sithWorld_g_pCurrentWorld->distancesLOD.y )
                                {
                                    model3->geosetSelect = 0;
                                }
                                else
                                {
                                    model3->geosetSelect = 1;
                                }
                                break;
                            case 3:
                                if ( yval < (flex_d_t)sithWorld_g_pCurrentWorld->distancesLOD.x )
                                {
                                    model3->geosetSelect = 0;
                                    
                                }
                                else if ( yval >= (flex_d_t)sithWorld_g_pCurrentWorld->distancesLOD.y )
                                {
                                    model3->geosetSelect = 2;
                                }
                                else
                                {
                                    model3->geosetSelect = 1;
                                }

                                break;
                            default:
                                if ( yval < (flex_d_t)sithWorld_g_pCurrentWorld->distancesLOD.x )
                                {
                                    model3->geosetSelect = 0;
                                }
                                else if ( yval < (flex_d_t)sithWorld_g_pCurrentWorld->distancesLOD.y )
                                    model3->geosetSelect = 1;
                                else if ( yval >= (flex_d_t)sithWorld_g_pCurrentWorld->distancesLOD.z )
                                    model3->geosetSelect = 3;
                                else
                                    model3->geosetSelect = 2;
                                break;
                        }
                    }
                    
                    texMode = thingIter->renderData.desiredTexMode;

                    // These texture optimizations are for the sw renderer
#ifndef TARGET_TWL
                    if ( yval >= (flex_d_t)curWorld->perspectiveDistance )
                    {
                        thingIter->renderData.curTexMode = texMode > RD_TEXTUREMODE_AFFINE ? RD_TEXTUREMODE_AFFINE : texMode;
                    }
                    else
#endif
                    {
                        texMode2 = RD_TEXTUREMODE_PERSPECTIVE;
                        if ( texMode <= RD_TEXTUREMODE_PERSPECTIVE)
                            texMode2 = thingIter->renderData.desiredTexMode;
                        thingIter->renderData.curTexMode = texMode2;
                    }

                    // These texture optimizations are for the sw renderer
#ifndef TARGET_TWL
                    if ( yval >= (flex_d_t)curWorld->perspectiveDistance )
                    {
                        thingIter->renderData.curTexMode = texMode > RD_TEXTUREMODE_AFFINE ? RD_TEXTUREMODE_AFFINE : texMode;
                    }
                    else
#endif
                    {
                        if ( texMode > RD_TEXTUREMODE_PERSPECTIVE)
                            texMode = RD_TEXTUREMODE_PERSPECTIVE;
                        thingIter->renderData.curTexMode = texMode;
                    }

                    // Moved this before culling
#ifndef QOL_IMPROVEMENTS
                    if ( (thingIter->flags & SITH_TF_EMITLIGHT) != 0
                      && thingIter->light > 0.0
                      && a2 <= stdMath_Clamp(thingIter->light, 0.0, 1.0) )
                    {
                        rdCamera_SetAmbientLight(rdCamera_g_pCurCamera, stdMath_Clamp(thingIter->light, 0.0, 1.0));
                    }
                    else
                    {
                        rdCamera_SetAmbientLight(rdCamera_g_pCurCamera, a2);
                    }
#endif

                    lightMode = thingIter->renderData.desiredLightMode;
                    if ( a2 >= 1.0 )
                    {
                        if ( v16 )
                        {
                            lightMode = lightMode > RD_LIGHTMODE_FULLYLIT ? RD_LIGHTMODE_FULLYLIT : lightMode;
                        }
                        else
                        {
                            if ( lightMode > RD_LIGHTMODE_DIFFUSE)
                                lightMode = RD_LIGHTMODE_DIFFUSE;
                        }
                    }
                    else if ( (thingIter->flags & SITH_TF_IGNOREGOURAUDDISTANCE) == 0 && yval >= (flex_d_t)sithWorld_g_pCurrentWorld->gouradDistance )
                    {
                        if ( lightMode > RD_LIGHTMODE_DIFFUSE)
                            lightMode = RD_LIGHTMODE_DIFFUSE;
                    }
                    else
                    {
                        if ( lightMode > RD_LIGHTMODE_GOURAUD)
                            lightMode = RD_LIGHTMODE_GOURAUD;
                    }
                    thingIter->renderData.curLightMode = lightMode;
                    if (thingIter->flags & SITH_TF_80000000) {
                        lastDrawn = thingIter;
                        continue;
                    }

#ifdef SITH_COLORED_ROOMS
                    // Added: an object of Infernal Machine has its own light on top of the room's, and Indy fades away
                    // when the camera gets too close to him
                    rdRoomLight roomLight;
                    if (Main_bIndy)
                    {
                        roomLight = v1->roomLight;
                        rdVector_Add3Acc(&roomLight.everywhere, &thingIter->ownLight);
                        if (thingIter->fading >= 1.0 || sithRender_SortThing(thingIter, &roomLight))
                            continue;
                        rdModel3_pRoomLight = &roomLight;
                        rdModel3_opacity = 1.0 - thingIter->fading;
                    }
#endif
#ifdef JKM_LIGHTING
                    // Added: in a JK level, a static world model drawn in this pass that the level gave
                    // its own ARCHLIGHTING record (a JO/JA import drawn as an ordinary Thing) uses that light.
                    if (!Main_bMotsCompat && thingIter->archlightIdx >= 0 && thingIter->renderData.type == RD_THING_MODEL3) {
                        if (sithRender_DrawLevelGeometryThing(thingIter))
                            ++sithRender_nongeoThingsDrawn;
                    }
                    else
#endif
                    if (sithRender_RenderThing(thingIter) ) // MOTS added: flag check
                        ++sithRender_nongeoThingsDrawn;
#ifdef SITH_COLORED_ROOMS
                    rdModel3_pRoomLight = NULL;
                    rdModel3_opacity = 1.0;
#endif
                }
            }
        }
    }

    // DSi doesn't really have Z buffer options, so just batch everything
//#ifndef TARGET_TWL
    rdCache_Flush();
//#endif

    // MoTS added
    if (lastDrawn) 
    {
        if (sithRender_RenderThing(lastDrawn)) {
            ++sithRender_nongeoThingsDrawn;
        }
    }

    // DSi doesn't really have Z buffer options, so just batch everything
//#ifndef TARGET_TWL
    rdCache_Flush();
//#endif

    if (sithRender_008d1668) {
        rdSetCullFlags(1);
    }
    
}

void sithRender_FirstSight(SithThing *pThing)
{
    if (pThing->flags & SITH_TF_CAPTURED) {
        sithCog_ThingSendMessage(pThing, 0, SITH_MESSAGE_SIGHTED);
    }

    if (pThing->controlType == SITH_CT_AI && pThing->actor)
    {
        pThing->actor->flags &= ~SITHAI_MODE_SLEEPING;
    }
    pThing->flags |= SITH_TF_INCAMFOV;
}

int sithRender_RenderThing(SithThing *pThing)
{
    int ret;

    // Added: Ensure the clipping frustum doesn't get mutated
    //rdClipFrustum* pFullCameraFrustum = rdCamera_g_pCurCamera->pClipFrustum;

    if (!(pThing->flags & SITH_TF_INCAMFOV) && !(g_debugmodeFlags & DEBUGFLAG_NOCLIP)) // Added: don't send sighted stuff in noclip
    {
        sithRender_FirstSight(pThing);
        jkCoopAlert_Saw(pThing); // Added
    }

    pThing->renderFrame = jkPlayer_currentTickIdx;
    pThing->orient.scale = pThing->position;

#ifdef TARGET_TWL
    int skip_this_thing = 0;
    flex_t realDepth = pThing->transformedPos.y - (pThing->renderData.type == RD_THING_MODEL3 ? pThing->renderData.model3->radius : (flex_t)0.0);
    if (realDepth > 3.0) {
        skip_this_thing = 1;
    }
    if (realDepth > 1.5) {
        // geomode
    }
    if (!skip_this_thing) {
#endif

    // Clip aThings against their respective sector clipping bounds
#if 0
    if (pThing->sector) {
        rdCamera_g_pCurCamera->pClipFrustum = pThing->sector->pClipFrustum;
    }
#endif

    ret = rdThing_Draw(&pThing->renderData, &pThing->orient);
    rdVector_Zero3(&pThing->orient.scale);
    if (sithRender_pExtraThingRenderFunc && (pThing->flags & SITH_TF_RENDERWEAPON)) {
        sithRender_pExtraThingRenderFunc(pThing);
    }
#ifdef TARGET_TWL
    }
    else {
        // Preload model textures, if supported
        rdModel3_EnsureMaterialData(&pThing->renderData);
    }
#endif

    if (pThing->type == SITH_THING_EXPLOSION && (pThing->explosionParams.flags & SITHEXPLOSION_FLAG_FLASH_BLINDS_THINGS))
    {
        flex_t cameraDist = stdMath_Dist3D1(pThing->transformedPos.x, pThing->transformedPos.y, pThing->transformedPos.z);
        uint32_t flashG = pThing->explosionParams.flashG;
        uint32_t flashR = pThing->explosionParams.flashR;
        uint32_t flashB = pThing->explosionParams.flashB;
        flex_t flashMagnitude = ((flex_d_t)(flashB + flashR + flashG) * 0.013020833 - rdCamera_g_pCurCamera->attenuationMin * cameraDist) * 0.1;
        if ( flashMagnitude > 0.0 ) {
            sithPlayer_AddDyamicAdd((__int64)((flex_d_t)flashR * flashMagnitude - -0.5), (__int64)((flex_d_t)flashG * flashMagnitude - -0.5), (__int64)((flex_d_t)flashB * flashMagnitude - -0.5));
        }
        pThing->explosionParams.flags &= ~SITHEXPLOSION_FLAG_FLASH_BLINDS_THINGS;
    }

    // Added: Ensure the clipping frustum doesn't get mutated
    //rdCamera_g_pCurCamera->pClipFrustum = pFullCameraFrustum;
    return ret;
}

void sithRender_RenderAlphaAdjoins()
{
    SithSurface *v0; // edi
    SithSector *v1; // esi
    flex_d_t v2; // st7
    unsigned int v4; // ebp
    int v7; // eax
    rdProcEntry *v9; // esi
    flex_t *v20; // eax
    unsigned int v21; // ecx
    flex_t *v22; // edx
    char v23; // bl
    flex_t v31; // [esp+4h] [ebp-10h]
    SithSector *surfaceSector; // [esp+Ch] [ebp-8h]

    // Added: Ensure the clipping frustum doesn't get mutated
    rdClipFrustum* pFullCameraFrustum = rdCamera_g_pCurCamera->pClipFrustum;

#ifdef SDL2_RENDER
    rdCache_Flush();
    rdSetZBufferMethod(RD_ZBUFFER_READ_NOWRITE);
#else
    rdSetZBufferMethod(RD_ZBUFFER_READ_WRITE);
#endif
    rdSetOcclusionMethod(0);
    rdSetSortingMethod(2);

    // The intervening thing pass selects mono lighting. Deferred world faces
    // must use the same explicit mode and world arrays as opaque world faces.
    rdSetVertexColorMode(sithRender_WorldDrawsStoredRGB()); // Altered: also a JK level's own colored surface light
    sithRender_faceView.aVertices = sithWorld_g_pCurrentWorld->aTransformedVertices;
    sithRender_faceView.aTexVerticies = sithWorld_g_pCurrentWorld->aTexVerticies;
    sithRender_faceView.paDynamicLight = sithWorld_g_pCurrentWorld->aVertDynamicLights;
    sithRender_BindWorldDynamicLight();

    for (int i = 0; i < sithRender_numAlphaAdjoins; i++)
    {
        v0 = sithRender_aAlphaAdjoins[i];
        v1 = v0->pSector;
        surfaceSector = v1;
        rdClipFrustum* pSurfaceFrustum = v1->pClipFrustum;

#ifdef TARGET_TWL
        pSurfaceFrustum = pFullCameraFrustum;
#endif

#ifdef SITHRENDER_SPHERE_TEST_SURFACES
        int clipResult = SPHERE_CLIPPING_EDGE; 
        //if (noDistCulling && !bIsSkySurface)
        {
            rdVector3 centerTrans = v0->center;
            rdClipFrustum* pSphereFrustum = pSurfaceFrustum;

            rdMatrix_TransformPoint34Acc(&centerTrans, &rdCamera_g_pCurCamera->orient);

            clipResult = rdClip_SphereInFrustrum(pSphereFrustum, &centerTrans, v0->radius);

            /*if (sithRender_lastRenderTick & 1) {
                clipResult = SPHERE_CLIPPING_EDGE;
            }*/
            if (v0->radius * 2.0 > pFullCameraFrustum->farPlane) {
                clipResult = SPHERE_CLIPPING_EDGE;
                //pSurfaceFrustum = pFullCameraFrustum;
            }
            else if (clipResult == SPHERE_CLIPPING_EDGE) {

                // Run a second check to see if we can have hardware clip for us
                // (mostly pertinent on fixed-pt 3D hardware like DSi)
                clipResult = rdClip_SphereInFrustrum(&sithRender_absoluteMaxFrustum, &centerTrans, v0->radius);
            }

            if (clipResult == SPHERE_FULLY_OUTSIDE) {
                continue;
            }

            //pSurfaceFrustum = &sithRender_absoluteMaxFrustum;
            pSurfaceFrustum = pFullCameraFrustum;
        }
        
#endif

        if ( sithRender_lightingIRMode )
        {
            rdCamera_SetAmbientLight(rdCamera_g_pCurCamera, sithRender_f_83198C);
        }
        else
        {
            v2 = v1->extraLight + v1->ambientLight + sithRender_008d4098;
            rdCamera_SetAmbientLight(rdCamera_g_pCurCamera, stdMath_Clamp(v2, 0.0, 1.0));
        }
        rdColormap_SetCurrent(v1->colormap);

        if (LIKELY(v0->field_4 != sithRender_lastRenderTick))
        {
            for (int j = 0; j < v0->surfaceInfo.face.numVertices; j++)
            {
                int idx = v0->surfaceInfo.face.vertexPosIdx[j];
                if (LIKELY(sithWorld_g_pCurrentWorld->alloc_unk98[idx] != sithRender_lastRenderTick))
                {
                    rdMatrix_TransformPoint34(&sithWorld_g_pCurrentWorld->aTransformedVertices[idx], &sithWorld_g_pCurrentWorld->aVertices[idx], &rdCamera_g_pCurCamera->orient);
                    sithWorld_g_pCurrentWorld->alloc_unk98[idx] = sithRender_lastRenderTick;
                }
            }
            v0->field_4 = sithRender_lastRenderTick;
        }
        
        v9 = rdCache_GetProcEntry();
        if ( !v9 )
        {
            continue;
        }
        v9->light_level_static = 1.0; // Added?
        
        v9->geometryMode = sithRender_geoMode;
        if ( v0->surfaceInfo.face.geometryMode < v9->geometryMode )
        {
            v9->geometryMode = v0->surfaceInfo.face.geometryMode;
        }

        v9->lightingMode = sithRender_lightMode;
        if ( v0->surfaceInfo.face.lightingMode < v9->lightingMode )
        {
            v9->lightingMode = v0->surfaceInfo.face.lightingMode;
        }
        
        v9->textureMode = v0->surfaceInfo.face.textureMode;
        if (sithRender_texMode <= v9->textureMode)
            v9->textureMode = sithRender_texMode;

        sithRender_faceView.intensities = v0->surfaceInfo.intensities;
        meshinfo_out.aTexVerticies = v9->aTexVerticies;
        meshinfo_out.paDynamicLight = v9->vertexIntensities;
        sithRender_faceView.numVertices = v0->surfaceInfo.face.numVertices;
        sithRender_faceView.vertexPosIdx = v0->surfaceInfo.face.vertexPosIdx;
        sithRender_faceView.vertexUVIdx = v0->surfaceInfo.face.vertexUVIdx;
        meshinfo_out.aVertices = sithRender_aClipVertices;

        // Added: Just in case
        if (!sithRender_faceView.vertexUVIdx && v9->geometryMode > RD_GEOMETRY_SOLID) {
            v9->geometryMode = RD_GEOMETRY_SOLID;
        }

#ifdef JKM_LIGHTING
        if (rdGetVertexColorMode() == 1) {
            flex_t* mono = v0->surfaceInfo.intensities;
            uint32_t count = sithRender_faceView.numVertices;
            sithRender_faceView.paRedIntensities = sithRender_FaceStoresRGB(v0) ? mono + count : mono;
            sithRender_faceView.paGreenIntensities = sithRender_FaceStoresRGB(v0) ? mono + count * 2 : mono;
            sithRender_faceView.paBlueIntensities = sithRender_FaceStoresRGB(v0) ? mono + count * 3 : mono;
            meshinfo_out.paRedIntensities = v9->paRedIntensities;
            meshinfo_out.paGreenIntensities = v9->paGreenIntensities;
            meshinfo_out.paBlueIntensities = v9->paBlueIntensities;
            // The model NoClipFaceRGB indexes static light by global vertex,
            // whereas world surfaces store light by local corner. Use the
            // world clipper in both sphere cases, as the opaque pass does.
            rdPrimit3_ClipFaceRGBLevel(pSurfaceFrustum, v9->geometryMode,
                v9->lightingMode, v9->textureMode, &sithRender_faceView,
                &meshinfo_out, &v0->surfaceInfo.face.texVertOffset);
        }
        else
#endif
        {
#ifdef SITHRENDER_SPHERE_TEST_SURFACES
        if (clipResult != SPHERE_FULLY_INSIDE) {
#endif
        rdPrimit3_ClipFace(pSurfaceFrustum,
            v9->geometryMode, 
            v9->lightingMode, 
            v9->textureMode, 
            &sithRender_faceView, 
            &meshinfo_out, 
            &v0->surfaceInfo.face.texVertOffset);
#ifdef SITHRENDER_SPHERE_TEST_SURFACES
        } else {
            rdPrimit3_NoClipFace(/*pSurfaceFrustum,*/
                v9->geometryMode, 
                v9->lightingMode, 
                v9->textureMode, 
                &sithRender_faceView, 
                &meshinfo_out, 
                &v0->surfaceInfo.face.texVertOffset);
        }
#endif
        }
        
        if ( meshinfo_out.numVertices < 3u )
        {
            continue;
        }
        rdCamera_g_pCurCamera->pfProjectList(v9->aVertices, sithRender_aClipVertices, meshinfo_out.numVertices);
        
        v9->ambientLight = stdMath_Clamp(surfaceSector->extraLight + sithRender_008d4098, 0.0, 1.0);

        // These light optimizations are for the sw renderer
#ifndef TARGET_TWL
        if ( v9->ambientLight < 1.0 )
        {
            if ( v9->lightingMode == RD_LIGHTMODE_DIFFUSE)
            {
                if ( v9->light_level_static >= 1.0 && surfaceSector->colormap == sithWorld_g_pCurrentWorld->colormaps )
                {
                    v9->lightingMode = RD_LIGHTMODE_FULLYLIT;
                }
                else if ( v9->light_level_static <= 0.0 )
                {
                    v9->lightingMode = RD_LIGHTMODE_NOTLIT;
                }
            }
            else if ( rdGetVertexColorMode() == 0 && v9->lightingMode == RD_LIGHTMODE_GOURAUD)
            {
                v20 = v9->vertexIntensities;
                v21 = 1;
                v31 = *v20;
                if ( meshinfo_out.numVertices > 1 )
                {
                    v22 = v20 + 1;
                    do
                    {
                        if ( *v22 != v31 )
                            break;
                        ++v21;
                        ++v22;
                    }
                    while ( v21 < meshinfo_out.numVertices );
                }
                if ( v21 != meshinfo_out.numVertices )
                {

                }
                else if ( v31 != 1.0 )
                {
                    if ( v31 == 0.0 )
                    {
                        v9->lightingMode = RD_LIGHTMODE_NOTLIT;
                        v9->light_level_static = 0.0;
                    }
                    else
                    {
                        v9->lightingMode = RD_LIGHTMODE_DIFFUSE;
                        v9->light_level_static = v31;
                    }
                }
                else if ( surfaceSector->colormap != sithWorld_g_pCurrentWorld->colormaps )
                {
                    v9->lightingMode = RD_LIGHTMODE_DIFFUSE;
                    v9->light_level_static = 1.0;
                }
                else
                {
                    v9->lightingMode = RD_LIGHTMODE_FULLYLIT;
                }
            }
        }
        else
        {
            if ( surfaceSector->colormap != sithWorld_g_pCurrentWorld->colormaps )
            {
                v9->lightingMode = RD_LIGHTMODE_DIFFUSE;
                v9->light_level_static = 1.0;
            }
            else
            {
                v9->lightingMode = RD_LIGHTMODE_FULLYLIT;
            }
        }
#endif

        v23 = 1;
        if ( v9->geometryMode >= RD_GEOMETRY_FULL)
            v23 = 3;
        if ( v9->lightingMode >= RD_LIGHTMODE_GOURAUD)
            v23 |= 4u;

        v9->type = v0->surfaceInfo.face.type;
        v9->extralight = v0->surfaceInfo.face.extraLight;
        v9->wallCel = v0->surfaceInfo.face.wallCel;
        v9->light_flags = 0;
        v9->material = v0->surfaceInfo.face.material;
        rdSetProcFaceUserData(surfaceSector->id);
        rdCache_AddProcFace(0, meshinfo_out.numVertices, v23);
    }

#ifdef SITH_COLORED_ROOMS
    sithRender_AddSortedThings(); // Added
#endif

    // DSi doesn't really have Z buffer options, so just batch everything
//#ifndef TARGET_TWL
    rdCache_Flush();
//#endif
#ifdef SDL2_RENDER
    rdSetZBufferMethod(RD_ZBUFFER_READ_WRITE);
#endif

    // Added: Ensure the clipping frustum doesn't get mutated
    rdCamera_g_pCurCamera->pClipFrustum = pFullCameraFrustum;
}

int sithRender_SetExtraThingRenderFunc(sithRender_weapRendFunc_t pfFunc)
{
    sithRender_pExtraThingRenderFunc = pfFunc;
    return 1;
}

// MoTS Added
void sithRender_WorldFlash(flex_t arg1,flex_t arg2)
{
  if ((arg1 != 0.0) && ((uint16_t)((uint16_t)(arg2 < 0.0) << 8 | (uint16_t)(arg2 == 0.0) << 0xe) == 0)) {
    sithRender_008d4094 = 1;
    sithRender_008d4098 = arg1;
    sithRender_008d409c = arg2;
  }
}

