/* How sprites and particles are placed in front of the camera, see run_indy_world_test.py. The drawing functions are the
 * real files.
 * The camera of this test looks along y from the origin, so its space is the world's.
 */
#include "Engine/rdCamera.h"
#include "Engine/rdClip.h"
#include "Engine/rdThing.h"
#include "Engine/rdroid.h"
#include "Primitives/rdPrimit3.h"
#include "Primitives/rdParticle.h"
#include "Primitives/rdSprite.h"
#include "Raster/rdCache.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

// ---- stand-ins for the rest of the engine ----

int32_t Main_bIndy = 1;

char* _strncpy(char* to, const char* from, size_t size) { return strncpy(to, from, size); }
void stdPlatform_Memcpy32(void* to, const void* from, uint32_t size) { memcpy(to, from, size); }
int jk_printf(const char* pFormat, ...) { return 0; }

static HostServices services;
static void* test_alloc(uint32_t size) { return malloc(size); }
static void test_free(void* p) { free(p); }

static rdMaterial material;
static rdTexinfo texinfo;
static rdTexture texture;
static tVBuffer picture;
rdMaterial* rdMaterial_Load(char* pName, int a, int b) { return strcmp(pName, "gone.mat") ? &material : NULL; }
int rdMaterial_EnsureDataForced(rdMaterial* pMaterial) { return 1; }
rdVector2* rdMaterial_FitWholePicture(const rdMaterial* p, rdVector2* paTexVertices, rdVector2* paScaled, int count) { return paTexVertices; }

static int clipped;
int rdClip_SphereInFrustrum(const rdClipFrustum* pFrustum, const rdVector3* pCenter, flex_t radius) { return clipped; }

static rdProcEntry entry;
static int added;
rdProcEntry* rdCache_GetProcEntry() { memset(&entry, 0xcd, sizeof(entry)); return &entry; }
int rdCache_AddProcFace(int a1, unsigned int count, char flags) { added++; return 1; }

static rdVector3 corners[4];
static rdVector2 pictureCorners[4];
static int left = 4; // corners after the picture was cut off at the screen's edge
static void take(rdMeshinfo* pFrom, rdMeshinfo* pTo, int light)
{
    CHECK(pFrom->numVertices == 4 && (light < RD_LIGHTMODE_GOURAUD || pFrom->paDynamicLight)); // nobody has a light for every corner
    for (int i = 0; i < 4; i++) corners[i] = pFrom->aVertices[pFrom->vertexPosIdx[i]];
    for (int i = 0; i < 4; i++) pictureCorners[i] = pFrom->aTexVerticies[pFrom->vertexUVIdx[i]];
    pTo->numVertices = left;
}
void rdPrimit3_ClipFace(const rdClipFrustum* pFrustum, rdGeoMode_t geo, signed int light, int tex, rdMeshinfo* pFrom, rdMeshinfo* pTo, rdVector2* pOffset) { take(pFrom, pTo, light); }
void rdPrimit3_NoClipFace(rdGeoMode_t geo, signed int light, int tex, rdMeshinfo* pFrom, rdMeshinfo* pTo, rdVector2* pOffset) { take(pFrom, pTo, light); }
static void project(rdVector3* pOut, rdVector3* pIn, unsigned int count) {}

static int dots;
int rdClip_Face3S(const rdClipFrustum* pFrustum, rdVector3* paVertices, int count)
{
    for (int i = 0; i < 4; i++) corners[i] = paVertices[i];
    dots++;
    return count;
}

static int isAt(int corner, double x, double y, double z)
{
    return fabs(corners[corner].x - x) < 1e-5 && fabs(corners[corner].y - y) < 1e-5 && fabs(corners[corner].z - z) < 1e-5;
}

static SithThing* pOwner;
static void draw(rdSprite* pSprite, double x, double y, double z, double pitch, double yaw, double roll)
{
    rdThing thing = {0};
    thing.pThing = pOwner;
    rdMatrix34 place;
    rdVector3 turn = {pitch, yaw, roll};
    thing.sprite3 = pSprite;
    rdMatrix_BuildRotate34(&place, &turn);
    rdVector_Set3(&place.scale, x, y, z);
    const int before = added;
    CHECK(rdSprite_Draw(&thing, &place) == 1 && added == before + 1);
}

/* Three small pictures in Infernal Machine. The other games have dots of one color. */
static void particles(void)
{
    rdVector3 aPlaces[3] = {{1.0, 3.0, 0.0}, {0.0, 2.0, 0.5}, {-1.0, 4.0, 0.0}};
    flex_t aIntensities[3] = {0};
    int aCels[3] = {5, 6, 7};
    rdParticle cloud = {0};
    rdThing thing = {0};
    rdMatrix34 place;
    cloud.numVertices = 3;
    cloud.aVertices = aPlaces;
    cloud.aVertMatCelNums = aCels;
    cloud.material = &material;
    cloud.radius = 0.1;
    cloud.lightingMode = RD_LIGHTMODE_DIFFUSE;
    thing.type = RD_THING_PARTICLE;
    thing.particlecloud = &cloud;
    rdMatrix_Identity34(&place);
    clipped = 0;

    Main_bIndy = 1;
    dots = 0;
    int before = added;
    CHECK(rdParticle_Draw(&thing, &place) && added == before + 3 && !dots);
    CHECK(isAt(0, -1.1, 4.0, -0.1) && isAt(1, -0.9, 4.0, -0.1) && isAt(2, -0.9, 4.0, 0.1) && isAt(3, -1.1, 4.0, 0.1));
    CHECK(pictureCorners[0].x == 0.0 && pictureCorners[0].y == 1.0 && pictureCorners[2].x == 1.0 && pictureCorners[2].y == 0.0);
    CHECK(entry.geometryMode == RD_GEOMETRY_FULL && entry.textureMode == 1 && entry.wallCel == 7 && entry.material == &material);
    left = 0; // out of the picture
    before = added;
    CHECK(rdParticle_Draw(&thing, &place) && added == before);
    left = 4;

    Main_bIndy = 0;
    before = added;
    CHECK(rdParticle_Draw(&thing, &place) && added == before + 3 && dots == 3);
    CHECK(entry.geometryMode == 3 && entry.wallCel == 7 && isAt(0, -1.1, 4.0, -0.1));
}

int main(void)
{
    services.alloc = test_alloc;
    services.free = test_free;
    std_g_pHS = pSithHS = rdroid_g_pHS = &services;

    static rdCamera camera;
    static rdClipFrustum frustum;
    camera.pClipFrustum = &frustum;
    camera.pfProjectList = (void*)project;
    rdMatrix_Identity34(&camera.orient);
    rdCamera_g_pCurCamera = &camera;
    material.num_texinfo = 1;
    material.texinfos[0] = &texinfo;
    texinfo.texture_ptr = &texture;
    texture.texture_struct[0] = &picture;
    picture.format.width = 64;
    picture.format.height = 32;

    rdVector3 none = {0};
    static rdSprite foam, flame;
    CHECK(rdSprite_NewEntry(&foam, "foam.spr", 2, "foam.mat", 0.5, 0.4, 4, 0, 0, 0.0, &none));
    CHECK(rdSprite_NewEntry(&flame, "flame.spr", 0, "flame.mat", 0.5, 0.4, 4, 0, 0, 0.0, &none));

    // The bottom left corner comes first, then around it to the top left. They count whole pictures.
    CHECK(fabs(foam.aTexVerticies[0].x - 0.5 / 64) < 1e-6 && fabs(foam.aTexVerticies[0].y - 31.5 / 32) < 1e-6);
    CHECK(fabs(foam.aTexVerticies[2].x - 63.5 / 64) < 1e-6 && fabs(foam.aTexVerticies[2].y - 0.5 / 32) < 1e-6);
    CHECK(foam.opacity == 1.0);

    // Foam on the water: the object looks up. The top of the picture points to the object's right, which is where
    // the waterfall is, and the picture is the right way round from above.
    draw(&foam, 1.0, 3.0, -0.5, 90.0, 0.0, 0.0);
    CHECK(isAt(0, 0.8, 3.25, -0.5) && isAt(1, 0.8, 2.75, -0.5) && isAt(2, 1.2, 2.75, -0.5) && isAt(3, 1.2, 3.25, -0.5));
    CHECK(!entry.light_flags && entry.opacity == 1.0 && entry.material == &material);
    // Turned a quarter
    draw(&foam, 1.0, 3.0, -0.5, 90.0, 0.0, 90.0);
    CHECK(isAt(0, 0.75, 2.8, -0.5) && isAt(1, 1.25, 2.8, -0.5) && isAt(2, 1.25, 3.2, -0.5) && isAt(3, 0.75, 3.2, -0.5));
    CHECK(!entry.light_flags);
    // From below it is seen from behind, and still there
    draw(&foam, 1.0, 3.0, 0.5, 90.0, 0.0, 0.0);
    CHECK(isAt(0, 0.8, 3.25, 0.5) && isAt(2, 1.2, 2.75, 0.5) && entry.light_flags == 1);

    // Others turn to the camera, however their object stands
    draw(&flame, 1.0, 3.0, -0.5, 90.0, 0.0, 90.0);
    CHECK(isAt(0, 0.75, 3.0, -0.7) && isAt(1, 1.25, 3.0, -0.7) && isAt(2, 1.25, 3.0, -0.3) && isAt(3, 0.75, 3.0, -0.3));
    CHECK(!entry.light_flags);

    // See-through as a whole
    flame.opacity = 0.25;
    draw(&flame, 1.0, 3.0, -0.5, 0.0, 0.0, 0.0);
    CHECK(entry.opacity == 0.25f);

    // A script makes one larger and fades it, and the others with the same picture stay as they are
    static SithThing ring;
    pOwner = &ring;
    draw(&flame, 1.0, 3.0, -0.5, 0.0, 0.0, 0.0);
    CHECK(isAt(0, 0.75, 3.0, -0.7) && entry.opacity == 0.25f);
    rdVector_Set3(&ring.spriteSize, 2.0, 1.0, 0.5);
    draw(&flame, 1.0, 3.0, -0.5, 0.0, 0.0, 0.0);
    CHECK(isAt(0, 0.0, 3.0, -1.0) && isAt(2, 2.0, 3.0, 0.0) && entry.opacity == 0.125f);
    pOwner = NULL;
    draw(&flame, 1.0, 3.0, -0.5, 0.0, 0.0, 0.0);
    CHECK(isAt(0, 0.75, 3.0, -0.7) && entry.opacity == 0.25f);

    // Smoke that asks for a light at every corner, which nobody has for it. See take()
    static rdSprite smoke;
    CHECK(rdSprite_NewEntry(&smoke, "smoke.spr", 0, "smoke.mat", 0.5, 0.4, 4, RD_LIGHTMODE_GOURAUD, 0, 0.0, &none));
    rdroid_g_curLightingMode = RD_LIGHTMODE_GOURAUD;
    rdThing cloud = {0};
    rdMatrix34 there;
    rdMatrix_Identity34(&there);
    cloud.sprite3 = &smoke;
    cloud.curLightMode = RD_LIGHTMODE_GOURAUD;
    CHECK(rdSprite_Draw(&cloud, &there) == 1 && entry.lightingMode <= RD_LIGHTMODE_DIFFUSE && entry.light_level_static == 0.0);
    rdroid_g_curLightingMode = 0;
    rdSprite_FreeEntry(&smoke);

    // Jedi Knight has no such type, and its pictures count their own points
    Main_bIndy = 0;
    draw(&foam, 1.0, 3.0, -0.5, 90.0, 0.0, 0.0);
    CHECK(isAt(0, 0.75, 3.0, -0.7) && isAt(2, 1.25, 3.0, -0.3) && !entry.light_flags);
    rdSprite_FreeEntry(&flame);
    CHECK(rdSprite_NewEntry(&flame, "flame.spr", 0, "flame.mat", 0.5, 0.4, 4, 0, 0, 0.0, &none));
    CHECK(flame.aTexVerticies[0].x == 0.5 && flame.aTexVerticies[0].y == 31.5 && flame.aTexVerticies[2].x == 63.5);

    // A picture that isn't there
    static rdSprite gone;
    CHECK(!rdSprite_NewEntry(&gone, "gone.spr", 0, "gone.mat", 0.5, 0.4, 4, 0, 0, 0.0, &none));

    // Out of sight
    static rdThing unseen;
    static rdMatrix34 anywhere;
    unseen.sprite3 = &flame;
    unseen.clippingIdk = clipped = 2;
    const int before = added;
    CHECK(!rdSprite_Draw(&unseen, &anywhere) && added == before);

    rdSprite_FreeEntry(&foam);
    rdSprite_FreeEntry(&flame);
    particles();
    puts("Infernal Machine sprites and particles passed");
    return 0;
}
