/*
 * OpenJedaii. Builds the engine's own world from an Infernal Machine level.
 *
 * The game grew out of Jedi Knight's engine, so rooms, faces and openings have
 * the same meaning and mostly the same flags. What differs is what this file is
 * about: light has a color at every corner, pictures are 16-bit, and texture
 * coordinates count whole pictures instead of texels (see Main_bIndy in
 * rdCache_GetTextureSpan).
 */
#include "Indy/indyWorld.h"
#include "Indy/indyAudio.h"
#include "Indy/indyLevel.h"
#include "Indy/indyObjects.h"
#include "Indy/indyScripts.h"
#include "Indy/indyThings.h"

#include "Engine/rdMaterial.h"
#include "General/stdMath.h"
#include "General/stdString.h"
#include "Primitives/rdVector.h"
#include "Raster/rdFace.h"
#include "Win95/std.h"
#include "Win95/stdDisplay.h"
#include "World/sithMaterial.h"
#include "World/sithSurface.h"
#include "World/sithWorld.h"
#include "stdPlatform.h"
#include "jk.h"

enum
{
    OJ_INDY_TEXINFO_TEXTURE = 8,  // a picture, not a plain color
    OJ_INDY_MATERIAL_TEXTURED = 2,
    OJ_INDY_FACE_CORNERS = RDCLIP_WORK_VERTICES - 16, // clipping can add some. The original has up to 42.
};

// The menus' and the console's 8-bit pictures need a palette. The level itself has none.
static int ojIndyWorld_AddPalette(SithWorld* pWorld)
{
    pWorld->colormaps = (rdColormap*)SITH_ALLOC(sizeof(rdColormap));
    if (!pWorld->colormaps)
        return 0;
    _memset(pWorld->colormaps, 0, sizeof(rdColormap));
    pWorld->numColormaps = 1;

    rdColormap* pColormap = pWorld->colormaps;
    rdVector_Set3(&pColormap->tint, 1.0, 1.0, 1.0);
    pColormap->lightlevelAlloc = RDROID_ALLOC(256 * 64);
    if (!pColormap->lightlevelAlloc)
        return 0;
    pColormap->lightlevel = (uint8_t*)pColormap->lightlevelAlloc;
    for (int i = 0; i < 256; i++)
    {
        pColormap->colors[i].r = pColormap->colors[i].g = pColormap->colors[i].b = (uint8_t)i;
        for (int level = 0; level < 64; level++)
            pColormap->lightlevel[level * 256 + i] = (uint8_t)(i * level / 63);
    }
    return 1;
}

// The engine keeps see-through and solid texels as 1555 with the see-through bit on top. Here it is at the bottom.
static uint16_t ojIndyWorld_Texel(const uint8_t* pTexel, int bCutout)
{
    uint16_t texel = (uint16_t)(pTexel[0] | (pTexel[1] << 8));
    return bCutout ? (uint16_t)((texel >> 1) | (texel << 15)) : texel;
}

static const char* ojIndyWorld_AddMaterial(rdMaterial* pMaterial, uint32_t id, const ojIndyMaterial* pSource, const uint8_t* pPixels)
{
    const int bCutout = !_strcmp(pSource->format, "rgba5551");
    const int bSmooth = !_strcmp(pSource->format, "rgba4444");

    // A name alone, without a picture, stands for something that this level doesn't draw.
    _memset(pMaterial, 0, sizeof(*pMaterial));
    pMaterial->id = id;
    stdString_SafeStrCopy(pMaterial->mat_full_fpath, pSource->name, sizeof(pMaterial->mat_full_fpath));
    if (!pSource->pixelBytes)
        return NULL;
    if (!bCutout && !bSmooth && _strcmp(pSource->format, "rgb565"))
        return "a picture has a format that this engine doesn't know";

    uint32_t cels = pSource->cels;
    if (cels > RDMATERIAL_MAX_TEXINFOS)
    {
        stdPlatform_Printf("OpenJedaii Indy: `%s` has %u pictures, the last %u are left out.\n",
                           pSource->name, cels, cels - RDMATERIAL_MAX_TEXINFOS);
        cels = RDMATERIAL_MAX_TEXINFOS;
    }

    pMaterial->tex_type = OJ_INDY_MATERIAL_TEXTURED;
    pMaterial->texFormat.is16bit = 1;
    pMaterial->texFormat.bpp = 16;
    pMaterial->textures = (rdTexture*)RDROID_ALLOC(sizeof(rdTexture) * cels);
    if (!pMaterial->textures)
        return "out of memory for the pictures";
    _memset(pMaterial->textures, 0, sizeof(rdTexture) * cels);
    pMaterial->num_textures = cels;

    for (uint32_t cel = 0; cel < cels; cel++)
    {
        rdTexinfo* pTexinfo = (rdTexinfo*)RDROID_ALLOC(sizeof(rdTexinfo));
        if (!pTexinfo)
            return "out of memory for the pictures";
        _memset(pTexinfo, 0, sizeof(*pTexinfo));
        rdTexture* pTexture = &pMaterial->textures[cel];
        pTexinfo->header.texture_type = OJ_INDY_TEXINFO_TEXTURE;
        pTexinfo->texture_ptr = pTexture;
        pMaterial->texinfos[cel] = pTexinfo;
        pMaterial->num_texinfo = cel + 1;

        pTexture->alpha_en = bCutout || bSmooth;
        pTexture->width_bitcnt = stdCalcBitPos(pSource->width);
        pTexture->width_minus_1 = pSource->width - 1;
        pTexture->height_minus_1 = pSource->height - 1;

        for (uint32_t mip = 0; mip < pSource->mips; mip++)
        {
            const uint32_t width = pSource->width >> mip, height = pSource->height >> mip;
            if (mip < sizeof(pTexture->texture_struct) / sizeof(pTexture->texture_struct[0]))
            {
                tRasterInfo format;
                _memset(&format, 0, sizeof(format));
                format.width = width;
                format.height = height;
                format.format.is16bit = 1;
                format.format.bpp = 16;
                format.format.unk_40 = bSmooth ? 4 : 0; // how many bits say how solid a texel is, see std3D_AddToTextureCache
                tVBuffer* pMip = stdDisplay_VBufferNew(&format, 0, 0, NULL);
                if (!pMip)
                    return "out of memory for the pictures";
                pTexture->texture_struct[mip] = pMip;
                pTexture->num_mipmaps = mip + 1;
                for (int i = 0; i < 4; i++)
                    pTexture->alphaMats[mip].albedo_factor[i] = 1.0;

                stdDisplay_VBufferLock(pMip);
                for (uint32_t y = 0; y < height; y++)
                {
                    uint16_t* pRow = (uint16_t*)((uint8_t*)pMip->surface_lock_alloc + (size_t)y * pMip->format.rowSize);
                    for (uint32_t x = 0; x < width; x++)
                        pRow[x] = ojIndyWorld_Texel(pPixels + 2 * ((size_t)y * width + x), bCutout);
                }
                stdDisplay_VBufferUnlock(pMip);
            }
            pPixels += 2 * (size_t)width * height;
        }
    }
    return NULL;
}

static const char* ojIndyWorld_AddMaterials(SithWorld* pWorld, const ojIndyLevel* pLevel, const ojIndyTables* pTables)
{
    if (!pLevel->materials)
        return NULL;
    if (!sithMaterial_AllocWorldMaterials(pWorld, pLevel->materials))
        return "out of memory for the pictures";

    uint32_t end = 0;
    for (uint32_t i = 0; i < pLevel->materials; i++)
    {
        ojIndyMaterial source;
        end = ojIndy_GetMaterial(pTables, i, end, &source);
        pWorld->numMaterials = i + 1; // so that a failure frees this one too
        const uint32_t id = i | (pWorld->level_type_maybe & 1 ? 0x8000 : 0);
        const char* pError = ojIndyWorld_AddMaterial(&pWorld->aMaterials[i], id, &source, pTables->pixels + source.firstByte);
        if (pError)
            return pError;
    }
    return NULL;
}

// Models and sprites name their pictures. All of them are in the level's file or in the shared one's, and some names
// are longer than the engine's own list of materials takes.
rdMaterial* ojIndyWorld_FindMaterial(const char* pName, int unused, int unused2)
{
    SithWorld* const apWorlds[] = {sithWorld_g_pLastLoadedWorld, sithWorld_g_pStaticWorld};
    for (int i = 0; i < 2; i++)
    {
        for (int32_t k = 0; apWorlds[i] && k < (int32_t)apWorlds[i]->numMaterials; k++)
        {
            rdMaterial* pMaterial = &apWorlds[i]->aMaterials[k];
            if (pMaterial->num_texinfo && !__strcmpi(pMaterial->mat_full_fpath, pName))
                return pMaterial;
        }
    }
    stdPlatform_Printf("OpenJedaii Indy: there is no picture `%s`.\n", pName);
    return NULL;
}

static const char* ojIndyWorld_AddCorners(SithWorld* pWorld, const ojIndyLevel* pLevel, const ojIndyTables* pTables)
{
    pWorld->aVertices = (rdVector3*)SITH_ALLOC(sizeof(rdVector3) * pLevel->vertices);
    pWorld->aTexVerticies = (rdVector2*)SITH_ALLOC(sizeof(rdVector2) * (pLevel->texVertices + 1));
    if (!pWorld->aVertices || !pWorld->aTexVerticies)
        return "out of memory for the corners";

    for (uint32_t i = 0; i < pLevel->vertices; i++)
    {
        float v[3];
        ojIndy_GetVertex(pTables, i, v);
        rdVector_Set3(&pWorld->aVertices[i], v[0], v[1], v[2]);
    }
    for (uint32_t i = 0; i < pLevel->texVertices; i++)
    {
        float v[2];
        ojIndy_GetTexVertex(pTables, i, v);
        rdVector_Set2(&pWorld->aTexVerticies[i], v[0], v[1]);
    }
    rdVector_Set2(&pWorld->aTexVerticies[pLevel->texVertices], 0.0, 0.0); // for corners without one
    pWorld->numVertices = pLevel->vertices;
    pWorld->numTexVertices = pLevel->texVertices + 1;
    return NULL;
}

// The engine looks through an opening only if nothing solid fills it.
static int ojIndyWorld_IsSeeThrough(const rdFace* pFace)
{
    if (!pFace->material || !pFace->geometryMode || (pFace->type & RD_FF_TEX_TRANSLUCENT))
        return 1;
    const rdTexinfo* pTexinfo = pFace->material->texinfos[0];
    return pTexinfo && pTexinfo->texture_ptr && (pTexinfo->texture_ptr->alpha_en & 1);
}

// What the original shows, measured: the light of the corners, the face and the room add up. A face with flat
// light leaves out its corners, and one without any light setting is as bright as its picture.
static void ojIndyWorld_LightFace(SithSurface* pSurface, const ojIndyFace* pSource, const ojIndySector* pRoom, const ojIndyCorner* aCorners)
{
    const uint32_t n = pSource->corners;
    for (uint32_t i = 0; i < n; i++)
    {
        flex_t* pLight = &pSurface->surfaceInfo.intensities[i];
        pLight[0] = 0.0;
        for (int channel = 0; channel < 3; channel++)
        {
            flex_t light = pSource->extraLight[channel] + pRoom->extraLight[channel];
            if (pSource->light >= RD_LIGHTMODE_GOURAUD)
                light += aCorners[i].light[channel];
            pLight[(channel + 1) * n] = light;
            pLight[0] += light / 3.0;
        }
    }
}

static const char* ojIndyWorld_AddFaces(SithWorld* pWorld, const ojIndyLevel* pLevel, const ojIndyTables* pTables, const SithWorld* pShared)
{
    pWorld->surfaces = (SithSurface*)SITH_ALLOC(sizeof(SithSurface) * pLevel->surfaces);
    if (!pWorld->surfaces)
        return "out of memory for the faces";
    _memset(pWorld->surfaces, 0, sizeof(SithSurface) * pLevel->surfaces);
    pWorld->numSurfaces = pLevel->surfaces;

    if (pLevel->adjoins)
    {
        pWorld->adjoins = (SithSurfaceAdjoin*)SITH_ALLOC(sizeof(SithSurfaceAdjoin) * pLevel->adjoins);
        if (!pWorld->adjoins)
            return "out of memory for the openings";
        _memset(pWorld->adjoins, 0, sizeof(SithSurfaceAdjoin) * pLevel->adjoins);
        pWorld->numAdjoins = pWorld->numAdjoinsLoaded = pLevel->adjoins;
        for (uint32_t i = 0; i < pLevel->adjoins; i++)
        {
            ojIndyAdjoin source;
            ojIndy_GetAdjoin(pTables, i, &source);
            pWorld->adjoins[i].flags = source.flags;
            pWorld->adjoins[i].mirror = &pWorld->adjoins[source.mirror];
            pWorld->adjoins[i].dist = source.distance;
        }
    }

    uint32_t corner = 0, roomIdx = 0;
    ojIndySector room;
    ojIndy_GetSector(pTables, 0, &room);
    for (uint32_t i = 0; i < pLevel->surfaces; i++)
    {
        // Every room's faces follow those of the one before it.
        while (i >= room.firstFace + room.faces)
            ojIndy_GetSector(pTables, ++roomIdx, &room);

        SithSurface* pSurface = &pWorld->surfaces[i];
        rdFace* pFace = &pSurface->surfaceInfo.face;
        ojIndyFace source;
        ojIndy_GetFace(pTables, i, &source);
        if (source.corners > OJ_INDY_FACE_CORNERS)
            return "a face has more corners than this engine can draw";

        rdFace_NewEntry(pFace);
        pSurface->index = i;
        pSurface->flags = source.flags;
        pFace->num = i;
        pFace->type = source.faceFlags & (RD_FF_DOUBLE_SIDED | RD_FF_TEX_TRANSLUCENT);
        pFace->textureMode = RD_TEXTUREMODE_PERSPECTIVE;
        rdVector_Set3(&pFace->normal, source.normal[0], source.normal[1], source.normal[2]);

        if (source.material >= OJ_INDY_SHARED_BIT)
        {
            const uint32_t slot = source.material - OJ_INDY_SHARED_BIT;
            if (!pShared || slot >= (uint32_t)pShared->numMaterials)
                return "a face uses a picture that the shared world doesn't have";
            pFace->material = &pShared->aMaterials[slot];
        }
        else if (source.material >= 0)
        {
            pFace->material = &pWorld->aMaterials[source.material];
        }
        // An opening is empty. A picture without texels can't be drawn either.
        if (pFace->material && !pFace->material->num_texinfo)
            pFace->material = NULL;
        pFace->geometryMode = pFace->material ? (rdGeoMode_t)stdMath_ClampInt(source.geometry, RD_GEOMETRY_NONE, RD_GEOMETRY_FULL) : RD_GEOMETRY_NONE;
        pFace->lightingMode = (source.flags & (SITH_SURFACE_HORIZONSKY | SITH_SURFACE_CEILINGSKY)) || source.light == RD_LIGHTMODE_FULLYLIT
                                  ? RD_LIGHTMODE_FULLYLIT
                                  : RD_LIGHTMODE_GOURAUD;

        // One row of plain brightness, then one each for red, green and blue, like Mysteries of the Sith's levels.
        const uint32_t n = source.corners;
        pFace->vertexPosIdx = (int*)SITH_ALLOC(sizeof(int) * n);
        pFace->vertexUVIdx = (int*)SITH_ALLOC(sizeof(int) * n);
        pSurface->surfaceInfo.intensities = (flex_t*)SITH_ALLOC(sizeof(flex_t) * n * 4);
        if (!pFace->vertexPosIdx || !pFace->vertexUVIdx || !pSurface->surfaceInfo.intensities)
            return "out of memory for the faces";
        pFace->numVertices = n;

        rdVector3 middle = {0};
        ojIndyCorner aCorners[OJ_INDY_FACE_CORNERS];
        for (uint32_t j = 0; j < n; j++, corner++)
        {
            ojIndy_GetCorner(pTables, corner, &aCorners[j]);
            pFace->vertexPosIdx[j] = aCorners[j].vertex;
            pFace->vertexUVIdx[j] = aCorners[j].texVertex < 0 ? (int)pLevel->texVertices : aCorners[j].texVertex;
            rdVector_Add3Acc(&middle, &pWorld->aVertices[aCorners[j].vertex]);
        }
        ojIndyWorld_LightFace(pSurface, &source, &room, aCorners);
#ifdef SITHRENDER_SPHERE_TEST_SURFACES
        rdVector_Scale3(&pSurface->center, &middle, 1.0 / (flex_t)n);
        for (uint32_t j = 0; j < n; j++)
            pSurface->radius = stdMath_Max(pSurface->radius, rdVector_Dist3(&pSurface->center, &pWorld->aVertices[pFace->vertexPosIdx[j]]));
#endif

        if (source.adjoin >= 0)
        {
            pSurface->pAdjoin = &pWorld->adjoins[source.adjoin];
            pSurface->pAdjoin->surface = pSurface;
            if (!(pSurface->pAdjoin->flags & SITHSURF_ADJOIN_VISIBLE) || !ojIndyWorld_IsSeeThrough(pFace))
                pSurface->pAdjoin->flags |= SITHSURF_ADJOIN_80;
        }
    }
    return NULL;
}

static const char* ojIndyWorld_AddRooms(SithWorld* pWorld, const ojIndyLevel* pLevel, const ojIndyTables* pTables)
{
    pWorld->aSectors = (SithSector*)SITH_ALLOC(sizeof(SithSector) * pLevel->sectors);
    if (!pWorld->aSectors)
        return "out of memory for the rooms";
    _memset(pWorld->aSectors, 0, sizeof(SithSector) * pLevel->sectors);
    pWorld->numSectors = pLevel->sectors;

    uint32_t vertex = 0;
    for (uint32_t i = 0; i < pLevel->sectors; i++)
    {
        SithSector* pSector = &pWorld->aSectors[i];
        ojIndySector source;
        ojIndy_GetSector(pTables, i, &source);
        pSector->id = i;
        pSector->flags = source.flags;
        pSector->colormap = pWorld->colormaps;
        rdVector_Set3(&pSector->tint, source.tint[0], source.tint[1], source.tint[2]);
        // What the room gives to objects. Its walls have light of their own, see ojIndyWorld_LightFace.
        rdRoomLight* pLight = &pSector->roomLight;
        rdVector_Set3(&pLight->everywhere, source.ambientLight[0] + source.extraLight[0],
                      source.ambientLight[1] + source.extraLight[1], source.ambientLight[2] + source.extraLight[2]);
        rdVector_Set3(&pLight->lamp, source.lampLight[0], source.lampLight[1], source.lampLight[2]);
        rdVector_Set3(&pLight->lampPos, source.lampPosition[0], source.lampPosition[1], source.lampPosition[2]);
        pLight->lampReach = source.lampReach;
        for (int channel = 0; channel < 3; channel++)
            pSector->ambientLight += stdMath_Clamp(source.ambientLight[channel] + source.extraLight[channel], 0.0, 1.0) / 3.0;
        rdVector_Set3(&pSector->center, source.center[0], source.center[1], source.center[2]);
        pSector->radius = source.radius;
        rdVector_Set3(&pSector->collidebox_onecorner, source.collideBox[0], source.collideBox[1], source.collideBox[2]);
        rdVector_Set3(&pSector->collidebox_othercorner, source.collideBox[3], source.collideBox[4], source.collideBox[5]);
        rdVector_Set3(&pSector->boundingbox_onecorner, source.boundBox[0], source.boundBox[1], source.boundBox[2]);
        rdVector_Set3(&pSector->boundingbox_othercorner, source.boundBox[3], source.boundBox[4], source.boundBox[5]);

        pSector->aVertIdxs = (int32_t*)SITH_ALLOC(sizeof(int32_t) * (source.vertices + 1));
        if (!pSector->aVertIdxs)
            return "out of memory for the rooms";
        pSector->numVertices = source.vertices;
        for (uint32_t j = 0; j < source.vertices; j++)
            pSector->aVertIdxs[j] = ojIndy_GetSectorVertex(pTables, vertex++);

        pSector->surfaces = &pWorld->surfaces[source.firstFace];
        pSector->numSurfaces = source.faces;
        for (uint32_t j = 0; j < source.faces; j++)
            pSector->surfaces[j].pSector = pSector;
    }
    return NULL;
}

static std3DFogParams ojIndyWorld_fog;

void ojIndyWorld_GetFog(std3DFogParams* pFog)
{
    *pFog = ojIndyWorld_fog;
}

static void ojIndyWorld_AddSurroundings(SithWorld* pWorld, const ojIndyLevel* pLevel, const ojIndyTables* pTables)
{
    ojIndySurroundings source;
    ojIndy_GetSurroundings(pTables, &source);
    pWorld->gravity = pLevel->gravity;
    pWorld->ceilingSkyHeight = source.ceilingHeight;
    pWorld->horizontalPixelsPerRev = 768.0; // the file doesn't say, but the original turns the sky as Jedi Knight's levels do
    pWorld->horizonDistance = source.horizonDistance;
    rdVector_Set2(&pWorld->horizonSkyOffset, source.horizonOffset[0], source.horizonOffset[1]);
    rdVector_Set2(&pWorld->ceilingSkyOffset, source.ceilingOffset[0], source.ceilingOffset[1]);
    rdVector_Set4(&pWorld->mipmapDistance, 1000.0, 1000.0, 1000.0, 1000.0); // the graphics card picks the size, not the distance
    pWorld->perspectiveDistance = pWorld->gouradDistance = 1000.0; // it can also do everything at any distance
    pWorld->distancesLOD.x = source.detailDistances[0];
    pWorld->distancesLOD.y = source.detailDistances[1];
    pWorld->distancesLOD.z = source.detailDistances[2];
    pWorld->distancesLOD.w = source.detailDistances[3];

    // The level's numbers are what the graphics card saw, 32 times the distance. The sky stays clear.
    _memset(&ojIndyWorld_fog, 0, sizeof(ojIndyWorld_fog));
    ojIndyWorld_fog.enabled = source.fog && source.fogEnd > source.fogStart;
    ojIndyWorld_fog.mode = 1;
    ojIndyWorld_fog.r = source.fogColor[0];
    ojIndyWorld_fog.g = source.fogColor[1];
    ojIndyWorld_fog.b = source.fogColor[2];
    ojIndyWorld_fog.start = source.fogStart / 32.0f;
    ojIndyWorld_fog.end = source.fogEnd / 32.0f;
    ojIndyWorld_fog.maxOpacity = 1.0f;
}

static const char* ojIndyWorld_AddContents(SithWorld* pWorld, const uint8_t* pData, size_t size, const ojIndyObjects* pObjects)
{
    const char* pProblem = ojIndyAudio_Add(pWorld, pData, size);
    if (pProblem) // everything else is
        stdPlatform_Printf("OpenJedaii Indy: `%s` isn't heard: %s.\n", pWorld->map_jkl_fname, pProblem);
    pProblem = ojIndyThings_Add(pWorld, pObjects);
    if (!pProblem && pObjects->things.count && ojIndyScripts_AreReady())
        ojIndyScripts_Link(pObjects);
    return pProblem;
}

SithWorld* ojIndyWorld_New(const uint8_t* pData, size_t size, const SithWorld* pShared, const char** ppError)
{
    ojIndyLevel level;
    ojIndyTables tables;
    *ppError = ojIndy_OpenLevel(pData, size, &level, &tables);
    if (*ppError)
        return NULL;

    SithWorld* pWorld = sithWorld_NewEntry();
    if (!pWorld)
    {
        *ppError = "out of memory";
        return NULL;
    }
    if (!level.sectors)
        pWorld->level_type_maybe |= 1; // a shared world: it has no place of its own
    stdString_SafeStrCopy(pWorld->map_jkl_fname, level.name, sizeof(pWorld->map_jkl_fname));
    pWorld->numThings = -1; // the last one in use, so none

    *ppError = ojIndyWorld_AddPalette(pWorld) ? NULL : "out of memory for the palette";
    if (!*ppError)
        *ppError = ojIndyWorld_AddMaterials(pWorld, &level, &tables);
    if (!*ppError && level.sectors)
    {
        *ppError = ojIndyWorld_AddCorners(pWorld, &level, &tables);
        if (!*ppError)
            *ppError = ojIndyWorld_AddFaces(pWorld, &level, &tables, pShared);
        if (!*ppError)
            *ppError = ojIndyWorld_AddRooms(pWorld, &level, &tables);
        ojIndyWorld_AddSurroundings(pWorld, &level, &tables);
    }
    if (!*ppError)
    {
        ojIndyObjects objects;
        const char* pProblem = ojIndy_OpenObjects(pData, size, &level, &objects);
        rdMaterial_RegisterLoader(ojIndyWorld_FindMaterial);
        if (pProblem) // the place itself is fine
            stdPlatform_Printf("OpenJedaii Indy: `%s` shows no objects: %s.\n", level.name, pProblem);
        else
            *ppError = ojIndyWorld_AddContents(pWorld, pData, size, &objects);
    }
    if (*ppError)
    {
        sithWorld_FreeEntry(pWorld);
        return NULL;
    }
    return pWorld;
}
