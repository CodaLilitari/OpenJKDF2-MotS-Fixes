/* Asset-free: made-up Infernal Machine levels become worlds of the engine, see run_indy_world_test.py.
 *
 * Checked are the light of every corner and of every room, the pictures, openings, rooms and surroundings, that a
 * world leaves nothing behind when any step runs out of memory, both skies, the smooth pictures and the command line.
 */
#include "Indy/indyGame.h"
#include "Indy/indyLevel.h"
#include "Indy/indyThings.h"
#include "Indy/indyWorld.h"
#include "Engine/rdMaterial.h"
#include "Engine/sithRenderSky.h"
#include "General/stdMath.h"
#include "Platform/Common/std3DTexels.h"
#include "World/sithWorld.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define NEAR(a, b) (fabs((double)(a) - (double)(b)) < 0.0001)

// ---- the command line ----

#define SDL_strtod strtod
#define SDL_arraysize(array) (sizeof(array) / sizeof((array)[0]))
#include "indy_options.inc"

// ---- stand-ins for the rest of the engine ----

int32_t Main_bIndy = 1;

static int allocations, failing = -1, live, locked;
static void* test_alloc(uint32_t size)
{
    if (allocations++ == failing)
        return NULL;
    ++live;
    void* p = malloc(size);
    memset(p, 0xcd, size); // nothing may count on empty memory
    return p;
}
static void test_free(void* p)
{
    live -= p != NULL;
    free(p);
}
static HostServices services;

void* _memset(void* p, int value, size_t size) { return memset(p, value, size); }
int _strcmp(const char* a, const char* b) { return strcmp(a, b); }
int __strcmpi(const char* a, const char* b) { return strcasecmp(a, b); }
int stdPlatform_Printf(const char* pFormat, ...) { return 0; }
void stdPlatform_Memcpy32(void* to, const void* from, size_t size) { memcpy(to, from, size); }
char* _strncpy(char* to, const char* from, size_t size) { return strncpy(to, from, size); }
int stdCalcBitPos(signed int value) { int bits = 0; while (value > 1) { value >>= 1; ++bits; } return bits; }

/* Rows are longer than the picture, and texels are there only while locked. */
typedef struct { tVBuffer buffer; void* texels; } Surface;
tVBuffer* stdDisplay_VBufferNew(tRasterInfo* pFormat, int a, int b, const void* pPalette)
{
    Surface* p = test_alloc(sizeof(*p));
    if (!p) return NULL;
    memset(p, 0, sizeof(*p));
    p->buffer.format = *pFormat;
    p->buffer.format.rowSize = pFormat->width * 2 + 6;
    p->texels = malloc((size_t)p->buffer.format.rowSize * pFormat->height);
    return &p->buffer;
}
int stdDisplay_VBufferLock(tVBuffer* p) { p->surface_lock_alloc = ((Surface*)p)->texels; ++locked; return 1; }
void stdDisplay_VBufferUnlock(tVBuffer* p) { p->surface_lock_alloc = NULL; --locked; }
void stdDisplay_VBufferFree(tVBuffer* p) { free(((Surface*)p)->texels); test_free(p); }
void std3D_PurgeSurfaceRefs(rdDDrawSurface* p) { abort(); }

tHashTable* stdHashtbl_New(int size) { static tHashTable table; return &table; }
int stdHashtbl_Remove(tHashTable* p, const char* pKey) { return 0; }

/* What stands in a level has a test of its own, see indy_things_test.c. Here somebody only asks for his pictures. */
static int handed;
static const char* pThingsError;
const char* ojIndyThings_Add(SithWorld* pWorld, const ojIndyObjects* pObjects)
{
    ++handed;
    CHECK(!pObjects->things.count && !pObjects->models.count);
    sithWorld_g_pLastLoadedWorld = pWorld;
    const rdMaterialLoader_t pfFind = rdMaterial_RegisterLoader(NULL);
    rdMaterial_RegisterLoader(pfFind);
    if (pWorld->numSectors == 2)
    {
        CHECK(pfFind("Wall.MAT", 0, 0) == &pWorld->aMaterials[0]);
        CHECK(pfFind("two.mat", 0, 0) == &sithWorld_g_pStaticWorld->aMaterials[1]);
        CHECK(!pfFind("not_here.mat", 0, 0) && !pfFind("nowhere.mat", 0, 0)); // the first is a name without a picture
    }
    return pThingsError;
}

/* So have its sounds and scripts. Without the sounds the level is as good as before. */
static int heard;
const char* ojIndyAudio_Add(SithWorld* pWorld, const uint8_t* pData, size_t size)
{
    CHECK(pData && size > OJ_INDY_HEADER_SIZE && heard == handed); // before what stands in the level
    return ++heard % 2 ? "no loudspeaker" : NULL;
}
int ojIndyScripts_AreReady(void) { return 1; }
void ojIndyScripts_Link(const ojIndyObjects* pObjects) { abort(); } // there is nobody that they could be about

/* A level without objects brings none of these along. */
#define UNUSED(name) void name(SithWorld* pWorld) { abort(); }
UNUSED(sithAIClass_FreeWorldAIClasses)
UNUSED(sithAnimClass_Free)
UNUSED(sithArchLighting_Free)
UNUSED(sithCog_FreeWorldCogs)
UNUSED(sithKeyFrame_Free)
UNUSED(sithModel_FreeWorldModels)
UNUSED(sithParticle_FreeWorldParticles)
UNUSED(sithSoundClass_FreeWorldSoundClasses)
UNUSED(sithSound_FreeWorldSounds)
UNUSED(sithSprite_FreeWorldSprites)
UNUSED(sithThing_FreeWorldThings)
int sithTemplate_FreeWorldTemplates(SithWorld* pWorld) { abort(); }
void jkRoleplay_OnLevelReset(void) {}
void jkRoleplay_OnStaticWorldFree(void) {}
void jkPlayer_SetPovModel(jkPlayerInfo* pInfo, rdModel3* pModel) {}
jkBubbleInfo jkPlayer_aBubbleInfo[64];

/* The ceiling is flat. */
int sithIntersect_CheckSphereHit(const rdVector3* pFrom, const rdVector3* pDir, flex_t length, flex_t radius,
                                 const rdVector3* pNormal, const rdVector3* pOnPlane, flex_t* pDist, int flags)
{
    if (pDir->z <= 0.0) return 0;
    *pDist = (pOnPlane->z - pFrom->z) / pDir->z;
    return *pDist < length;
}

// ---- a made-up level ----

enum { NAME_ONLY, RGB565, RGBA5551, RGBA4444, CORNERS = 64, MOST_CORNERS = 48 };

typedef struct { const char* name; int format; uint32_t width, height, cels, mips; } Picture;
typedef struct
{
    int32_t material, adjoin;
    uint32_t flags, faceFlags, geometry, light;
    float extra[3];
    uint32_t corners;
} Face;
typedef struct { uint32_t flags, faces; float extra[3], tint[3], ambient[3], lamp[7]; } Room;
typedef struct { uint32_t flags; float distance; } Opening;
typedef struct
{
    const Picture* aPictures;
    const Face* aFaces;
    const Room* aRooms;
    const Opening* aOpenings; // each with the one next to it on the other side
    uint32_t pictures, faces, rooms, openings;
} Level;

static uint8_t file[4 << 20];
static size_t used, placeEnd;

static void u32(uint32_t v) { CHECK(used + 4 <= sizeof(file)); for (int i = 0; i < 4; i++) file[used++] = (uint8_t)(v >> (8 * i)); }
static void f32(float v) { uint32_t n; memcpy(&n, &v, 4); u32(n); }
static void at(size_t offset, uint32_t v) { const size_t here = used; used = offset; u32(v); used = here; }
static void atf(size_t offset, float v) { const size_t here = used; used = offset; f32(v); used = here; }
static void zeros(size_t n) { CHECK(used + n <= sizeof(file)); memset(file + used, 0, n); used += n; }

/* A texel says which picture, cel and mip it belongs to, and where it is. */
static uint16_t texel(uint32_t picture, uint32_t cel, uint32_t mip, uint32_t x, uint32_t y)
{
    return (uint16_t)(picture * 0x3001u + cel * 0x701u + mip * 0x151u + y * 0x23u + x * 5u + 1u);
}

static void write(const Level* p)
{
    used = 0;
    zeros(OJ_INDY_HEADER_SIZE);
    memcpy(file + 1220, "ndy\\00_CYN.cnd", 15);
    at(1288, 3);
    atf(1292, 4.0f);
    for (int i = 0; i < 10; i++) atf(1296 + 4 * i, 10.0f + i);
    at(1336, 1);
    for (int i = 0; i < 4; i++) atf(1340 + 4 * i, 0.25f * i);
    atf(1356, 16.0f);
    atf(1360, 320.0f);
    at(1368, p->pictures);
    const uint32_t vertices = p->rooms ? CORNERS : 0;
    at(1384, vertices);
    at(1400, vertices);
    at(1416, p->openings);
    at(1424, p->faces);
    at(1432, p->rooms);

    zeros(12); // no sounds
    const size_t pixelCount = used;
    zeros(4);
    for (uint32_t i = 0; i < p->pictures; i++)
    {
        static const uint32_t aBits[][13] = {
            {0},
            {1,16,5,6,5,11,5,0,3,2,3,0,0},
            {2,16,5,5,5,11,6,1,3,3,3,1,0},
            {2,16,4,4,4,12,8,4,4,4,4,4,0},
        };
        const Picture* q = &p->aPictures[i];
        const size_t start = used;
        zeros(136);
        memcpy(file + start, q->name, strlen(q->name));
        if (!q->format) continue;
        at(start + 64, q->width); at(start + 68, q->height); at(start + 72, q->cels); at(start + 76, q->mips);
        for (int k = 0; k < 13; k++) at(start + 80 + 4 * k, aBits[q->format][k]);
    }
    const size_t pixels = used;
    for (uint32_t i = 0; i < p->pictures; i++)
    {
        const Picture* q = &p->aPictures[i];
        for (uint32_t cel = 0; q->format && cel < q->cels; cel++)
            for (uint32_t mip = 0; mip < q->mips; mip++)
                for (uint32_t y = 0; y < q->height >> mip; y++)
                    for (uint32_t x = 0; x < q->width >> mip; x++)
                    {
                        const uint16_t v = texel(i, cel, mip, x, y);
                        CHECK(used + 2 <= sizeof(file));
                        file[used++] = (uint8_t)v;
                        file[used++] = (uint8_t)(v >> 8);
                    }
    }
    at(pixelCount, (uint32_t)(used - pixels));

    for (uint32_t i = 0; i < vertices; i++) { f32(cosf(i * 0.1f)); f32(sinf(i * 0.1f)); f32(i * 0.5f); }
    for (uint32_t i = 0; i < vertices; i++) { f32(i * 0.25f); f32(-1.0f * i); }
    for (uint32_t i = 0; i < p->openings; i++) { u32(p->aOpenings[i].flags); u32(i ^ 1); f32(p->aOpenings[i].distance); }
    uint32_t corners = 0;
    for (uint32_t i = 0; i < p->faces; i++)
    {
        const Face* q = &p->aFaces[i];
        u32((uint32_t)q->material); u32(q->flags); u32(q->faceFlags); u32(q->geometry); u32(q->light); u32((uint32_t)q->adjoin);
        for (int k = 0; k < 3; k++) f32(q->extra[k]);
        f32(1.0f);
        f32(0.0f); f32(0.0f); f32(1.0f);
        u32(q->corners);
        corners += q->corners;
    }
    u32(corners);
    for (uint32_t i = 0; i < p->faces; i++)
        for (uint32_t k = 0; k < p->aFaces[i].corners; k++)
        {
            u32(k);
            u32(k == 1 ? UINT32_MAX : k); // the second one has no place on the picture
            f32(0.01f * k); f32(0.02f * k); f32(0.03f * k); f32(1.0f);
        }
    uint32_t first = 0;
    for (uint32_t i = 0; i < p->rooms; i++)
    {
        const Room* q = &p->aRooms[i];
        const size_t start = used;
        zeros(244);
        at(start, q->flags);
        for (int k = 0; k < 3; k++) atf(start + 4 + 4 * k, q->ambient[k]);
        for (int k = 0; k < 3; k++) atf(start + 20 + 4 * k, q->extra[k]);
        for (int k = 0; k < 3; k++) atf(start + 36 + 4 * k, q->tint[k]);
        for (int k = 0; k < 7; k++) atf(start + (k < 6 ? 48 : 76 - 24) + 4 * k, q->lamp[k]);
        for (int k = 0; k < 12; k++) atf(start + 84 + 4 * k, 100.0f * i + k);
        for (int k = 0; k < 4; k++) atf(start + 200 + 4 * k, 50.0f + 10.0f * i + k);
        at(start + 216, first); at(start + 220, q->faces); at(start + 224, 3);
        first += q->faces;
    }
    u32(3 * p->rooms);
    for (uint32_t i = 0; i < p->rooms; i++) { u32(i); u32(i + 1); u32(i + 2); }
    placeEnd = used;
    zeros(12 + 8 + 44 + 44 + 4); // no animations, scripts, templates or objects, and nothing about who sees whom
    at(0, (uint32_t)used);
}

static SithWorld* build(const Level* p, const SithWorld* pShared, const char** ppError)
{
    write(p);
    uint8_t* copy = malloc(used); // of exactly this size, and gone afterwards
    memcpy(copy, file, used);
    SithWorld* pWorld = ojIndyWorld_New(copy, used, pShared, ppError);
    free(copy);
    CHECK(!pWorld == !!*ppError);
    CHECK(!locked);
    return pWorld;
}

// ---- checks ----

static const Picture aPictures[] = {
    {"wall.mat", RGB565, 8, 4, 1, 3},
    {"grate.mat", RGBA5551, 4, 4, 2, 1},
    {"water.mat", RGBA4444, 4, 8, 1, 2},
    {"not_here.mat", NAME_ONLY},
};
static const Opening aOpenings[] = {{3, 0.5f}, {1, 0.25f}, {1, 0}, {2, 0}, {1, 0}, {1, 0}};
static const Face aFaces[] = {
    {0, -1, 4, 0, 4, 3, {0.1f, 0.2f, 0.3f}, 4},      // a wall
    {0, -1, 4, 0, 4, 2, {0.1f, 0.2f, 0.3f}, 3},      // the same, lit evenly
    {0, -1, 4, 0, 4, 0, {0, 0, 0}, 3},               // as bright as its picture
    {0, -1, 0x200, 0, 4, 3, {0, 0, 0}, 3},           // sky
    {2, 0, 0x1000004, 2 | 8, 4, 3, {0, 0, 0}, 3},    // the water's surface, an opening
    {-1, 2, 0, 0, 4, 3, {0, 0, 0}, 3},               // an open opening
    {0, 4, 0, 0, 4, 3, {0, 0, 0}, 3},                // an opening behind a wall
    {2, 1, 4, 2, 4, 3, {0, 0, 0}, 3},                // the surface from below
    {-1, 3, 0, 0, 0, 3, {0, 0, 0}, 3},               // an opening that shows nothing
    {1, 5, 0, 1, 4, 3, {0, 0, 0}, 3},                // a grate, seen from both sides
    {3, -1, 4, 0, 4, 3, {0, 0, 0}, 3},               // a picture that isn't there
    {0x8001, -1, 4, 0, 4, 3, {0, 0, 0}, 3},          // a picture of the shared world
};
static const Room aRooms[] = {
    {0x1000, 7, {0.05f, 0, 0.1f}, {0, 0, 0}, {0.3f, 0.5f, 2.0f}, {1, 2, 3, 0.5f, 0.25f, 0.125f, 6}},
    {2, 5, {0, 0, 0}, {0.4f, 0.8f, 1.0f}},
};
static const Level level = {aPictures, aFaces, aRooms, aOpenings, 4, 12, 2, 6};

static const Picture aShared[] = {{"one.mat", RGB565, 2, 2, 1, 1}, {"two.mat", RGB565, 2, 2, 1, 1}};
static const Level shared = {aShared, NULL, NULL, NULL, 2};

static uint16_t stored(const rdMaterial* pMaterial, uint32_t cel, uint32_t mip, uint32_t x, uint32_t y)
{
    const tVBuffer* p = pMaterial->texinfos[cel]->texture_ptr->texture_struct[mip];
    return ((const uint16_t*)((const uint8_t*)((const Surface*)p)->texels + (size_t)y * p->format.rowSize))[x];
}

static void pictures(const SithWorld* pWorld)
{
    CHECK(pWorld->numMaterials == 4);
    for (uint32_t i = 0; i < 3; i++)
    {
        const Picture* q = &aPictures[i];
        const rdMaterial* p = &pWorld->aMaterials[i];
        CHECK(p->num_texinfo == q->cels && p->num_textures == q->cels && p->texFormat.is16bit && p->texFormat.bpp == 16);
        CHECK(!strcmp(p->mat_full_fpath, q->name) && p->id == i);
        for (uint32_t cel = 0; cel < q->cels; cel++)
        {
            const rdTexinfo* pTexinfo = p->texinfos[cel];
            const rdTexture* pTexture = pTexinfo->texture_ptr;
            CHECK((pTexinfo->header.texture_type & 8) && pTexture == &p->textures[cel]);
            CHECK(pTexture->num_mipmaps == q->mips && pTexture->width_minus_1 == q->width - 1 && pTexture->height_minus_1 == q->height - 1);
            CHECK(1u << pTexture->width_bitcnt == q->width && (pTexture->alpha_en & 1) == (q->format != RGB565));
            for (uint32_t mip = 0; mip < q->mips; mip++)
            {
                const tRasterInfo* pFormat = &pTexture->texture_struct[mip]->format;
                CHECK(pFormat->width == q->width >> mip && pFormat->height == q->height >> mip && pFormat->format.bpp == 16);
                CHECK((pFormat->format.unk_40 == 4) == (q->format == RGBA4444));
                for (uint32_t y = 0; y < q->height >> mip; y++)
                    for (uint32_t x = 0; x < q->width >> mip; x++)
                    {
                        uint16_t v = texel(i, cel, mip, x, y);
                        if (q->format == RGBA5551) v = (uint16_t)((v >> 1) | (v << 15)); // solid is the top bit here
                        CHECK(stored(p, cel, mip, x, y) == v);
                    }
            }
        }
    }
    CHECK(!pWorld->aMaterials[3].num_texinfo && !strcmp(pWorld->aMaterials[3].mat_full_fpath, "not_here.mat"));
}

static void faces(const SithWorld* pWorld, const SithWorld* pShared)
{
    CHECK(pWorld->numSurfaces == 12 && pWorld->numVertices == CORNERS && pWorld->numTexVertices == CORNERS + 1);
    for (uint32_t i = 0; i < 12; i++)
    {
        const Face* q = &aFaces[i];
        const Room* pRoom = &aRooms[i >= 7];
        const SithSurface* p = &pWorld->surfaces[i];
        const rdFace* f = &p->surfaceInfo.face;
        const uint32_t n = q->corners;
        CHECK(p->index == i && p->flags == q->flags && p->pSector == &pWorld->aSectors[i >= 7]);
        CHECK(f->numVertices == n && f->normal.z == 1.0 && f->wallCel == -1);
        CHECK(p->pAdjoin == (q->adjoin < 0 ? NULL : &pWorld->adjoins[q->adjoin]));
        CHECK(!p->pAdjoin || p->pAdjoin->surface == p);
        for (uint32_t k = 0; k < n; k++)
        {
            CHECK(f->vertexPosIdx[k] == (int)k);
            const rdVector2* pPlace = &pWorld->aTexVerticies[f->vertexUVIdx[k]];
            CHECK(NEAR(pPlace->x, k == 1 ? 0 : 0.25 * k) && NEAR(pPlace->y, k == 1 ? 0 : -1.0 * k));
            double sum = 0;
            for (int c = 0; c < 3; c++)
            {
                const double light = q->extra[c] + pRoom->extra[c] + (q->light == 3 ? 0.01 * (c + 1) * k : 0);
                CHECK(NEAR(p->surfaceInfo.intensities[(c + 1) * n + k], light));
                sum += light / 3;
            }
            CHECK(NEAR(p->surfaceInfo.intensities[k], sum));
        }
    }
    const SithSurface* s = pWorld->surfaces;
#define FACE(i) s[i].surfaceInfo.face
    CHECK(FACE(0).material == &pWorld->aMaterials[0] && FACE(0).geometryMode == RD_GEOMETRY_FULL && !FACE(0).type);
    CHECK(FACE(0).lightingMode == RD_LIGHTMODE_GOURAUD && FACE(1).lightingMode == RD_LIGHTMODE_GOURAUD);
    CHECK(FACE(2).lightingMode == RD_LIGHTMODE_FULLYLIT && FACE(3).lightingMode == RD_LIGHTMODE_FULLYLIT);
    CHECK(FACE(4).type == RD_FF_TEX_TRANSLUCENT && FACE(9).type == RD_FF_DOUBLE_SIDED);
    CHECK(!FACE(5).material && FACE(5).geometryMode == RD_GEOMETRY_NONE);
    CHECK(!FACE(10).material && FACE(10).geometryMode == RD_GEOMETRY_NONE);
    CHECK(FACE(11).material == &pShared->aMaterials[1]);
#undef FACE

    // Rooms behind a wall stay out of sight, and so do those behind an opening that the level says shows nothing.
    CHECK(pWorld->numAdjoins == 6 && pWorld->adjoins[0].mirror == &pWorld->adjoins[1] && pWorld->adjoins[1].mirror == &pWorld->adjoins[0]);
    CHECK(pWorld->adjoins[0].flags == 3 && pWorld->adjoins[0].dist == 0.5 && pWorld->adjoins[1].dist == 0.25);
    CHECK(!(pWorld->adjoins[1].flags & SITHSURF_ADJOIN_80) && !(pWorld->adjoins[2].flags & SITHSURF_ADJOIN_80));
    CHECK((pWorld->adjoins[3].flags & SITHSURF_ADJOIN_80) && (pWorld->adjoins[4].flags & SITHSURF_ADJOIN_80));
    CHECK(!(pWorld->adjoins[5].flags & SITHSURF_ADJOIN_80));
}

static void rooms(const SithWorld* pWorld)
{
    CHECK(pWorld->numSectors == 2 && pWorld->numThings == -1 && !pWorld->aThings);
    for (int i = 0; i < 2; i++)
    {
        const SithSector* p = &pWorld->aSectors[i];
        CHECK(p->id == i && p->flags == aRooms[i].flags && p->numSurfaces == aRooms[i].faces);
        CHECK(p->surfaces == &pWorld->surfaces[i ? 7 : 0] && p->colormap == pWorld->colormaps);
        CHECK(p->tint.x == aRooms[i].tint[0] && p->tint.y == aRooms[i].tint[1] && p->tint.z == aRooms[i].tint[2]);
        CHECK(p->collidebox_onecorner.x == 100.0f * i && p->collidebox_othercorner.z == 100.0f * i + 5);
        CHECK(p->boundingbox_onecorner.x == 100.0f * i + 6 && p->boundingbox_othercorner.z == 100.0f * i + 11);
        CHECK(p->center.x == 50.0f + 10 * i && p->center.z == 52.0f + 10 * i && p->radius == 53.0f + 10 * i);
        CHECK(p->numVertices == 3 && p->aVertIdxs[0] == i && p->aVertIdxs[2] == i + 2);
    }
    // What the rooms give to objects.
    const rdRoomLight* pLight = &pWorld->aSectors[0].roomLight;
    CHECK(NEAR(pLight->everywhere.x, 0.35) && NEAR(pLight->everywhere.y, 0.5) && NEAR(pLight->everywhere.z, 2.1));
    CHECK(pLight->lampPos.x == 1.0 && pLight->lampPos.z == 3.0 && pLight->lamp.x == 0.5 && pLight->lamp.z == 0.125 && pLight->lampReach == 6.0);
    CHECK(NEAR(pWorld->aSectors[0].ambientLight, (0.35 + 0.5 + 1.0) / 3) && !pWorld->aSectors[1].ambientLight);
    CHECK(!strcmp(pWorld->map_jkl_fname, "00_cyn.cnd") && pWorld->gravity == 4.0);
    CHECK(pWorld->ceilingSkyHeight == 10.0 && pWorld->horizonDistance == 11.0 && pWorld->horizontalPixelsPerRev == 768.0);
    CHECK(pWorld->horizonSkyOffset.x == 12.0 && pWorld->horizonSkyOffset.y == 13.0);
    CHECK(pWorld->ceilingSkyOffset.x == 14.0 && pWorld->ceilingSkyOffset.y == 15.0);
    CHECK(pWorld->distancesLOD.x == 16.0 && pWorld->distancesLOD.w == 19.0);

    std3DFogParams fog;
    ojIndyWorld_GetFog(&fog);
    CHECK(fog.enabled && fog.mode == 1 && fog.r == 0.0f && fog.g == 0.25f && fog.b == 0.5f);
    CHECK(fog.start == 0.5f && fog.end == 10.0f && fog.maxOpacity == 1.0f);
}

static void worlds(void)
{
    const char* pError;
    SithWorld* pShared = build(&shared, NULL, &pError);
    CHECK(pShared && pShared->numMaterials == 2 && !pShared->numSectors && !pShared->surfaces && (pShared->level_type_maybe & 1));
    sithWorld_g_pStaticWorld = pShared;
    allocations = 0;
    SithWorld* pWorld = build(&level, pShared, &pError);
    CHECK(pWorld);
    const int needed = allocations;
    pictures(pWorld);
    faces(pWorld, pShared);
    rooms(pWorld);
    sithWorld_FreeEntry(pWorld);

    // Whatever runs out of memory, there is a reason and nothing stays behind.
    const int before = live;
    for (int i = 0; i < needed; i++)
    {
        allocations = 0;
        failing = i;
        CHECK(!build(&level, pShared, &pError));
        CHECK(live == before);
    }
    failing = -1;

    CHECK(!build(&level, NULL, &pError) && strstr(pError, "shared world"));

    // Without objects that can be read there is still the place. When there is no room for them, there isn't.
    const int handedBefore = handed;
    write(&level);
    at(0, (uint32_t)placeEnd);
    pWorld = ojIndyWorld_New(file, placeEnd, pShared, &pError);
    CHECK(pWorld && !pError && pWorld->numSectors == 2 && handed == handedBefore);
    sithWorld_FreeEntry(pWorld);
    pThingsError = "no room for them";
    CHECK(!build(&level, pShared, &pError) && pError == pThingsError && live == before);
    pThingsError = NULL;

    // As many corners as there is room for, and one more.
    Face big = {0, -1, 4, 0, 4, 3, {0, 0, 0}, MOST_CORNERS};
    const Room room = {0, 1};
    const Level one = {aPictures, &big, &room, NULL, 1, 1, 1, 0};
    CHECK(pWorld = build(&one, NULL, &pError));
    CHECK(pWorld->surfaces[0].surfaceInfo.face.numVertices == MOST_CORNERS);
    sithWorld_FreeEntry(pWorld);
    big.corners++;
    CHECK(!build(&one, NULL, &pError) && strstr(pError, "corners"));

    // More pictures in one material than the engine keeps. The next material still starts at its own texels.
    const Picture aLong[] = {{"river.mat", RGB565, 4, 4, RDMATERIAL_MAX_TEXINFOS + 2, 2}, {"next.mat", RGB565, 2, 2, 1, 1}};
    const Level film = {aLong, NULL, NULL, NULL, 2};
    CHECK(pWorld = build(&film, NULL, &pError));
    CHECK(pWorld->aMaterials[0].num_texinfo == RDMATERIAL_MAX_TEXINFOS);
    CHECK(stored(&pWorld->aMaterials[0], RDMATERIAL_MAX_TEXINFOS - 1, 1, 1, 1) == texel(0, RDMATERIAL_MAX_TEXINFOS - 1, 1, 1, 1));
    CHECK(stored(&pWorld->aMaterials[1], 0, 0, 1, 1) == texel(1, 0, 0, 1, 1));
    sithWorld_FreeEntry(pWorld);

    sithWorld_FreeEntry(pShared);
    sithWorld_g_pStaticWorld = NULL;
    CHECK(!live);
}

/* Jedi Knight's skies count texels, Infernal Machine's whole pictures. Everything else about them is the same. */
static void skies(void)
{
    static rdCanvas canvas;
    static rdClipFrustum frustum;
    static SithCamera camera;
    static SithWorld world;
    rdTexture texture = {0};
    rdTexinfo texinfo = {0};
    rdMaterial material = {0};
    sithSurfaceInfo surface = {0};
    canvas.half_screen_width = 320.0;
    canvas.half_screen_height = 240.0;
    frustum.farPlane = 100.0;
    camera.rdCamera.pCanvas = &canvas;
    camera.rdCamera.pClipFrustum = &frustum;
    camera.rdCamera.focalLength = 400.0;
    rdMatrix_Identity34(&camera.rdCamera.orient);
    rdMatrix_Identity34(&rdCamera_g_camMatrix);
    rdVector_Set3(&camera.lookPYR, 10.0, 60.0, 0.0);
    rdVector_Set3(&camera.lookPos, 1.0, 2.0, 5.0);
    sithCamera_g_pCurCamera = &camera;
    rdCamera_g_pCurCamera = &camera.rdCamera;
    sithWorld_g_pCurrentWorld = &world;
    rdVector_Set2(&world.horizonSkyOffset, 0.5, 0.25);
    rdVector_Set2(&world.ceilingSkyOffset, 0.125, 0.75);
    texture.width_minus_1 = 255;
    texture.height_minus_1 = 127;
    texinfo.texture_ptr = &texture;
    material.texinfos[0] = &texinfo;
    surface.face.material = &material;
    sithRender_geoMode = RD_GEOMETRY_FULL;

    sithRenderSky_Open(768.0, 200.0, 15.0);
    sithRenderSky_Update();
    for (Main_bIndy = 0; Main_bIndy < 2; Main_bIndy++)
    {
        const double width = Main_bIndy ? 256 : 1, height = Main_bIndy ? 128 : 1;
        rdVector3 corner = {420.0, 140.0, 0.0};
        rdVector2 place;
        rdProcEntry entry = {0};
        entry.aVertices = &corner;
        entry.aTexVerticies = &place;
        sithRenderSky_HorizonFaceToPlane(&entry, &surface, 1);
        CHECK(NEAR(place.x, (100 * 0.5 - 60 * 768 / 360.0) / width + 0.5));
        CHECK(NEAR(place.y, (-100 * 0.5 - 10 * 768 / 360.0) / height + 0.25));

        rdVector3 above = {4.0, 4.0, 10.0}; // half way up from the camera to the ceiling
        sithRenderSky_CeilingFaceToPlane(&entry, &surface, &above, 1);
        CHECK(NEAR(place.x, (1 + 2 * 3) * 16 / width + 0.125) && NEAR(place.y, (2 + 2 * 2) * 16 / height + 0.75));
    }
    Main_bIndy = 1;
    material.texinfos[0] = NULL; // no picture, no measure
    rdVector3 corner = {320.0, 240.0, 0.0};
    rdVector2 place;
    rdProcEntry entry = {0};
    entry.aVertices = &corner;
    entry.aTexVerticies = &place;
    sithRenderSky_HorizonFaceToPlane(&entry, &surface, 1);
    CHECK(NEAR(place.x, -128 + 0.5));
}

/* A renderer that draws whole faces in the world has to see the same skies as the one that clips them on the screen.
 * Its three numbers are interpolated along a face, so they must be linear in space as well. */
static void worldSkies(void)
{
    static rdCanvas canvas;
    static rdClipFrustum frustum;
    static SithCamera camera;
    static SithWorld world;
    SithSurface sky = {0};
    canvas.half_screen_width = 320.0;
    canvas.half_screen_height = 240.0;
    frustum.farPlane = 100.0;
    camera.rdCamera.pCanvas = &canvas;
    camera.rdCamera.pClipFrustum = &frustum;
    camera.rdCamera.focalLength = 400.0;
    sithCamera_g_pCurCamera = &camera;
    rdCamera_g_pCurCamera = &camera.rdCamera;
    sithWorld_g_pCurrentWorld = &world;
    rdVector_Set2(&sky.surfaceInfo.face.texVertOffset, 5.0, 9.0);
    sithRender_geoMode = RD_GEOMETRY_FULL;
    Main_bIndy = 0;

    int compared[2] = {0};
    for (int i = 0; i < 4000; i++)
    {
        rdVector3 point[3], place[3], middle, between, seen, corner;
        rdVector2 classic;
        const double part[3] = {0.2, 0.5, 0.3};
        const double ceiling = 15.0 + i % 7;
        const int horizon = i & 1;
#define RANDOM(from, to) ((from) + ((to) - (from)) * (rand() / (double)RAND_MAX))
        SithCamera last;
        rdMatrix34 lastView;
        rdVector2 lastOffset[2];
        rdVector3 lastPlace[3], lastMiddle = {0.0, 0.0, 0.0};
        sithRenderSky_Open(768.0, 200.0, ceiling);
        for (int now = 0; now < 2; now++) // two pictures in a row, with a small move between them
        {
            if (now)
            {
                camera.lookPYR.x += RANDOM(-3, 3);
                camera.lookPYR.y = stdMath_NormalizeAngleAcute(camera.lookPYR.y + RANDOM(-3, 3));
                camera.lookPYR.z += RANDOM(-3, 3);
                rdVector_Set3(&middle, RANDOM(-0.3, 0.3), RANDOM(-0.3, 0.3), RANDOM(-0.3, 0.3));
                rdVector_Add3Acc(&camera.lookPos, &middle);
            }
            else
            {
                rdVector_Set3(&camera.lookPYR, RANDOM(-80, 80), i % 5 ? RANDOM(-180, 180) : 179.0, i % 3 ? 0.0 : RANDOM(-30, 30));
                rdVector_Set3(&camera.lookPos, RANDOM(-20, 20), RANDOM(-20, 20), RANDOM(-10, 13));
            }
            rdVector_Set2(&world.horizonSkyOffset, 3.5 + 0.5 * now, -7.25 + 0.25 * now);
            rdVector_Set2(&world.ceilingSkyOffset, -2.0 + 0.25 * now, 11.0 - 0.5 * now);
            rdMatrix_Build34(&rdCamera_g_camMatrix, &camera.lookPYR, &camera.lookPos);
            rdMatrix_InvertOrtho34(&camera.rdCamera.orient, &rdCamera_g_camMatrix);
            sithRenderSky_Update();
            if (!now)
            {
                sithRenderSky_KeepView();
                last = camera;
                lastView = rdCamera_g_camMatrix;
                lastOffset[0] = world.ceilingSkyOffset;
                lastOffset[1] = world.horizonSkyOffset;
            }
        }
        sky.flags = horizon ? SITH_SURFACE_HORIZON_SKY : SITH_SURFACE_CEILING_SKY;

        rdVector_Set3(&middle, 0.0, 0.0, 0.0);
        rdVector_Set3(&between, 0.0, 0.0, 0.0);
        for (int k = 0; k < 3; k++)
        {
            // Corners may also lie behind the camera. Only what is drawn has to be before it.
            rdVector_Set3(&point[k], RANDOM(-60, 60), RANDOM(-60, 60), RANDOM(-20, 40));
            sithRenderSky_WorldToPicture(&place[k], &sky, &point[k]);
            rdVector_ScaleAdd3Acc(&middle, &point[k], part[k]);
            rdVector_ScaleAdd3Acc(&between, &place[k], part[k]);
            sithRenderSky_WorldToLastWorld(&lastPlace[k], &sky, &point[k]);
            rdVector_ScaleAdd3Acc(&lastMiddle, &lastPlace[k], part[k]);
        }
        rdMatrix_TransformPoint34(&seen, &middle, &camera.rdCamera.orient);
        const double away = rdVector_Dist3(&middle, &camera.lookPos), up = middle.z - camera.lookPos.z;
        const double texels = horizon ? 200.0 * away / seen.y : 16.0 * away * (ceiling - camera.lookPos.z) / up;
        if (seen.y < 0.2 * away || (!horizon && (up <= 0 || texels > 16.0 * 900))) continue;

        rdProcEntry entry = {0};
        entry.aVertices = &corner;
        entry.aTexVerticies = &classic;
        corner.x = canvas.half_screen_width + seen.x * camera.rdCamera.focalLength / seen.y;
        corner.y = canvas.half_screen_height - seen.z * camera.rdCamera.focalLength / seen.y;
        if (horizon)
            sithRenderSky_HorizonFaceToPlane(&entry, &sky.surfaceInfo, 1);
        else
            sithRenderSky_CeilingFaceToPlane(&entry, &sky.surfaceInfo, &seen, 1);
        CHECK(between.z > 0.0);
        // For the ceiling the other way goes to the camera and back, with sines from a table.
        const double slack = 0.02 + texels * (horizon ? 1e-4 : 1e-3 * away / up);
        CHECK(fabs(between.x / between.z - classic.x) < slack);
        CHECK(fabs(between.y / between.z - classic.y) < slack);
        compared[horizon]++;

        // Where the last camera saw the same spot. The horizon's picture repeats after a turn.
        rdVector2 before;
        const SithCamera camera_ = camera;
        const rdVector2 offset[2] = {world.ceilingSkyOffset, world.horizonSkyOffset};
        const rdMatrix34 view = rdCamera_g_camMatrix;
        camera = last;
        rdCamera_g_camMatrix = lastView;
        world.ceilingSkyOffset = lastOffset[0];
        world.horizonSkyOffset = lastOffset[1];
        sithRenderSky_Update();
        rdMatrix_TransformPoint34(&seen, &lastMiddle, &camera.rdCamera.orient);
        entry.aTexVerticies = &before;
        corner.x = canvas.half_screen_width + seen.x * camera.rdCamera.focalLength / seen.y;
        corner.y = canvas.half_screen_height - seen.z * camera.rdCamera.focalLength / seen.y;
        if (horizon)
            sithRenderSky_HorizonFaceToPlane(&entry, &sky.surfaceInfo, 1);
        else
            sithRenderSky_CeilingFaceToPlane(&entry, &sky.surfaceInfo, &seen, 1);
        const double loose = 3 * slack + texels * 0.002;
        CHECK(fabs(remainder(before.x - classic.x, horizon ? 768.0 : 1e9)) < loose);
        CHECK(fabs(before.y - classic.y) < loose);
        camera = camera_;
        rdCamera_g_camMatrix = view;
        world.ceilingSkyOffset = offset[0];
        world.horizonSkyOffset = offset[1];
    }
    CHECK(compared[0] > 300 && compared[1] > 300);

    // The plane of a ceiling sky is never reached from above it.
    rdVector3 place, point = {1.0, 2.0, 30.0};
    rdVector_Set3(&camera.lookPos, 0.0, 0.0, 25.0);
    sky.flags = SITH_SURFACE_CEILING_SKY;
    sithRenderSky_WorldToPicture(&place, &sky, &point);
    CHECK(place.z == 0.0);
#undef RANDOM
}

static void smooth(void)
{
    // red, green, blue, solid: 4 bits each from the top. Two texels in a row, then two bytes that aren't picture.
    const uint8_t from[] = {0x34, 0x12, 0xf0, 0x0f, 0xee, 0xee, 0x00, 0xf0, 0x0f, 0x00, 0xee, 0xee};
    uint8_t to[17];
    to[16] = 0x55;
    std3D_Expand4444(from, 6, 2, 2, to);
    // The shader trades red and blue.
    static const uint8_t expected[] = {0x33, 0x22, 0x11, 0x44, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0x00, 0xff, 0x55};
    CHECK(!memcmp(to, expected, sizeof(expected)));
}

static int accepts(Request* r, char* const* words)
{
    char* argv[24] = {"openjkdf2", "-indy"};
    int argc = 2;
    while (*words) argv[argc++] = *words++;
    memset(r, 0, sizeof(*r));
    return parse(r, argc, argv);
}
#define ACCEPTS(...) accepts(&r, (char*[]){__VA_ARGS__, NULL})

static void options(void)
{
    Request r;
    CHECK(ACCEPTS("--fly", "--data", "game") && r.fly && !r.hasView && !r.shot && !r.level && r.count == 1);
    CHECK(ACCEPTS("--fly", "--data", "game", "--level", "05_LAG.CND", "--view", "1.5,-2,3e1,-10,180", "--shot", "a.png",
                  "--user-dir", "mine", "-windowed"));
    CHECK(!strcmp(r.level, "05_lag.cnd") && !strcmp(r.shot, "a.png") && !strcmp(r.userDir, "mine"));
    CHECK(r.hasView && r.view[0] == 1.5f && r.view[1] == -2.0f && r.view[2] == 30.0f && r.view[3] == -10.0f && r.view[4] == 180.0f);
    CHECK(r.count == 2 && !strcmp(r.args[1], "-windowed"));
    CHECK(ACCEPTS("--fly", "--data", "game", "--file", "copy.cnd"));

    CHECK(ACCEPTS("--walk", "--data", "game") && r.walk && !r.fly && !r.presses);
    CHECK(ACCEPTS("--walk", "--data", "game", "--level", "05_lag.cnd", "--view", "1,2,3,0,90", "--shot", "a.png", "--press",
                  "forward+shift:20,wait:3,up:1"));
    CHECK(r.presses == 3 && r.press[0].keys == (OJ_INDY_KEY_FORWARD | OJ_INDY_KEY_SHIFT) && r.press[0].frames == 20);
    CHECK(!r.press[1].keys && r.press[1].frames == 3 && r.press[2].keys == OJ_INDY_KEY_UP && r.press[2].frames == 1);
    CHECK(ACCEPTS("--fly", "--data", "game", "--shot", "a.png", "--press", "fly:1") && r.press[0].keys == OJ_INDY_KEY_FLY);
    char* const noKeys[] = {"", "forward", "forward:", "forward:0", "forward:1,", ":5", "jump:5", "forward+:5", "+up:5", "up:1:2",
                            "up:-1", "up:99999999", "up: 5"};
    for (size_t i = 0; i < sizeof(noKeys) / sizeof(*noKeys); i++)
        CHECK(!ACCEPTS("--walk", "--data", "game", "--shot", "a.png", "--press", noKeys[i]));
    CHECK(!ACCEPTS("--walk", "--data", "game", "--press", "up:1")); // with a picture only
    CHECK(!ACCEPTS("--walk", "--fly", "--data", "game"));
    CHECK(!ACCEPTS("--walk"));
    CHECK(!ACCEPTS("--walk", "--data", "game", "--headless"));

    CHECK(!ACCEPTS("--fly")); // the shared pictures come from the game
    CHECK(!ACCEPTS("--fly", "--file", "copy.cnd"));
    CHECK(!ACCEPTS("--fly", "--data", "game", "--headless"));
    CHECK(!ACCEPTS("--fly", "--data", "game", "--inspect"));
    CHECK(!ACCEPTS("--fly", "--data", "game", "--list"));
    CHECK(!ACCEPTS("--fly", "--data", "game", "--level", "99_no.cnd"));
    CHECK(!ACCEPTS("--fly", "--data", "game", "--shot"));
    CHECK(!ACCEPTS("--fly", "--data", "game", "--shot", "a.png", "--shot", "b.png"));
    CHECK(!ACCEPTS("--data", "game", "--view", "0,0,0,0,0")); // only for flying
    CHECK(!ACCEPTS("--data", "game", "--shot", "a.png"));
    char* const wrong[] = {"", "1,2,3,4", "1,2,3,4,5,6", "1,2,3,4,5 ", "a,2,3,4,5", "1,2,,4,5", "nan,0,0,0,0", "1e9,0,0,0,0"};
    for (size_t i = 0; i < sizeof(wrong) / sizeof(*wrong); i++)
        CHECK(!ACCEPTS("--fly", "--data", "game", "--view", wrong[i]));

    // The older ways keep working, and the folder still reaches the game that they start.
    CHECK(ACCEPTS("--data", "game", "--level", "00_cyn.cnd", "--user-dir", "mine", "--frames", "9") && !r.fly && r.count == 3);
    CHECK(!strcmp(r.userDir, "mine"));
    CHECK(ACCEPTS("--inspect", "--data", "game", "--surface", "626") && r.inspect && r.selection.surface == 626);
    CHECK(!ACCEPTS("--inspect", "--data", "game", "--user-dir", "mine"));
}

/* A file of the player's own: every level in it. */
static void archive(const char* pPath)
{
    FILE* f = fopen(pPath, "rb");
    uint8_t head[12], n[4];
    CHECK(f && fread(head, 1, 12, f) == 12);
    const uint32_t start = head[8] | head[9] << 8 | head[10] << 16 | (uint32_t)head[11] << 24;
    CHECK(!fseek(f, start, SEEK_SET) && fread(n, 1, 4, f) == 4);
    const uint32_t files = n[0] | n[1] << 8 | n[2] << 16 | (uint32_t)n[3] << 24;
    CHECK(files <= OJ_INDY_MAX_GOB_FILES);
    const size_t bytes = 4 + (size_t)files * OJ_INDY_GOB_ENTRY_SIZE;
    uint8_t* dir = malloc(bytes);
    CHECK(!fseek(f, start, SEEK_SET) && fread(dir, 1, bytes, f) == bytes && !fseek(f, 0, SEEK_END));
    ojIndyDirectory index;
    CHECK(ojIndy_IndexGob(head, (uint64_t)ftell(f), dir, bytes, &index));
    free(dir);
    SithWorld* pShared = NULL;
    for (int i = 0; i <= OJ_INDY_LEVELS; i++)
    {
        const ojIndyEntry e = i ? index.maps[i - 1] : index.shared;
        if (!e.length) continue;
        uint8_t* data = malloc(e.length);
        CHECK(data && !fseek(f, e.offset, SEEK_SET) && fread(data, 1, e.length, f) == e.length);
        const char* pError;
        SithWorld* pWorld = ojIndyWorld_New(data, e.length, pShared, &pError);
        free(data);
        printf("%s: %s, %d rooms, %d faces, %d pictures\n", i ? ojIndy_LevelName(i) : "shared", pWorld ? "built" : pError,
               pWorld ? (int)pWorld->numSectors : 0, pWorld ? (int)pWorld->numSurfaces : 0, pWorld ? (int)pWorld->numMaterials : 0);
        CHECK(pWorld);
        if (i) sithWorld_FreeEntry(pWorld);
        else pShared = pWorld;
    }
    if (pShared) sithWorld_FreeEntry(pShared);
    fclose(f);
    CHECK(!live);
}

int main(int argc, char** argv)
{
    services.alloc = test_alloc;
    services.free = test_free;
    pSithHS = rdroid_g_pHS = std_g_pHS = &services;
    worlds();
    skies();
    worldSkies();
    smooth();
    options();
    for (int i = 1; i < argc; i++) archive(argv[i]);
    puts("Infernal Machine worlds, skies, pictures and options passed");
    return 0;
}
