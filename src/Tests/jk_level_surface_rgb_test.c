/* A JK level's own colored surface light, from the production code: the world
 * scan sithRender_Open runs, the complete sithRender_Open and sithRender_Close
 * bodies, and the stored-color predicate that the opaque and translucent world
 * passes share (mots_lighting_test.c runs both passes with it). Colormap, sky,
 * light-entry and ARCH-buffer calls are counting stubs. Surface rows are heap
 * arrays of exactly numSurfaces entries, so ASan sees any read past the count.
 * No proprietary assets, window, GL context or game process is used.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define JKM_LIGHTING
#define LIKELY(x) (x)
typedef float flex_t;
#include "actual_constants.inc"
#include "actual_surface_constants.inc"

typedef struct { int unused; } rdLight;
typedef struct { int unused; } rdColormap;
typedef struct { uint32_t flags; } SithSurface;
typedef struct {
    rdColormap* colormaps;
    flex_t ceilingSkyHeight, horizonDistance, horizontalPixelsPerRev;
    int32_t numSurfaces;
    SithSurface* surfaces;
} SithWorld;

static unsigned checks;
static void check(int ok, const char* expr, int line) {
    ++checks;
    if (!ok) { fprintf(stderr, "FAIL surface-rgb line %d: %s\n", line, expr); exit(1); }
}
#define CHECK(x) check(!!(x), #x, __LINE__)

static int32_t Main_bMotsCompat, Main_bIndy;
static int rdroid_curAcceleration, sithRender_renderflags;
static int sithRender_geoMode, sithRender_lightMode, sithRender_texMode;
static int sithRender_lightingIRMode = 1, sithRender_bResetCameraAspect = 1;
static int sithRender_008d4094 = 1;
static flex_t sithRender_008d4098 = 1, sithRender_008d409c = 1;
static rdLight sithRender_aThingLights[SITHREND_NUM_LIGHTS];
static SithWorld* sithWorld_g_pCurrentWorld;
static int lightEntries, skyOpens, skyCloses, archFrees, printed;
static rdColormap *currentColormap, *identityColormap;
static void rdLight_NewEntry(rdLight* light) { (void)light; ++lightEntries; }
static int stdPlatform_Printf(const char* format, ...) { (void)format; ++printed; return 0; }
static void rdColormap_SetCurrent(rdColormap* colormap) { currentColormap = colormap; }
static void rdColormap_SetIdentity(rdColormap* colormap) { identityColormap = colormap; }
static int sithRenderSky_Open(flex_t pixelsPerRev, flex_t distance, flex_t ceiling) {
    (void)pixelsPerRev; (void)distance; (void)ceiling; return ++skyOpens;
}
static void sithRenderSky_Close(void) { ++skyCloses; }
static void sithRender_FreeArchLightingBuffers(void) { ++archFrees; }

static const void* sithRender_orbMaterial;
static const void* sithRender_orbBuffer;
static void rdModel3_FreeColoredLightBuffer(void) {}
static int sithRender_bLevelSurfaceRGB, sithRender_bColoredWorld, sithRender_numVertDynamicRGB;
static flex_t* sithRender_aVertDynamicRGB;
#define SITH_FREE free
#ifdef OLD_LEVEL_SCAN
#include "old_level_scan.inc"
#else
#include "actual_level_scan.inc"
#endif
#include "actual_stored_rgb.inc"
#ifdef OLD_RENDER_OPEN
#include "old_render_open.inc"
#else
#include "actual_render_open.inc"
#endif
#ifdef OLD_RENDER_CLOSE
#include "old_render_close.inc"
#else
#include "actual_render_close.inc"
#endif

static rdColormap colormap;

// Three surfaces, exactly sized. Only the last of a colored level stores four channels,
// so the scan has to look past the first rows. The other flag bits stand for the
// ordinary surface flags a stock row carries.
static SithWorld level(int colored) {
    SithSurface* rows = calloc(3, sizeof(*rows));
    if (!rows) { fprintf(stderr, "FAIL surface-rgb: allocation\n"); exit(1); }
    rows[0].flags = 0x4;
    rows[1].flags = 0x2 | 0x10000;
    rows[2].flags = colored ? (0x4 | SITH_SURFACE_1000000) : 0x4;
    return (SithWorld){.colormaps = &colormap, .numSurfaces = 3, .surfaces = rows};
}

static int open_level(SithWorld* world) {
    sithWorld_g_pCurrentWorld = world;
    return sithRender_Open();
}

int main(void) {
    SithWorld stock = level(0), colored = level(1);

    // The scan itself.
    Main_bMotsCompat = 0;
    CHECK(sithRender_LevelStoresSurfaceRGB(NULL) == 0);
    SithWorld unloaded = colored; unloaded.surfaces = NULL;
    CHECK(sithRender_LevelStoresSurfaceRGB(&unloaded) == 0);
    CHECK(sithRender_LevelStoresSurfaceRGB(&stock) == 0);
    CHECK(sithRender_LevelStoresSurfaceRGB(&colored) == 1);
    SithWorld prefix = colored; prefix.numSurfaces = 2;
    CHECK(sithRender_LevelStoresSurfaceRGB(&prefix) == 0);
    SithWorld negative = colored; negative.numSurfaces = -1;
    CHECK(sithRender_LevelStoresSurfaceRGB(&negative) == 0);
    Main_bMotsCompat = 1; // MotS draws its stored color through render flag 0x80 instead.
    CHECK(sithRender_LevelStoresSurfaceRGB(&colored) == 0);
    Main_bMotsCompat = 0; Main_bIndy = 1; // Infernal Machine's always do, whatever the flags say.
    CHECK(sithRender_LevelStoresSurfaceRGB(&stock) == 1);
    Main_bIndy = 0;

    // A JK-mode level with four-channel rows, accelerated: drawn from stored color
    // after the real sithRender_Open, which still does all of its other work.
    Main_bMotsCompat = 0; rdroid_curAcceleration = 1; sithRender_renderflags = 0x2a;
    CHECK(open_level(&colored) == 1);
    CHECK(sithRender_WorldDrawsStoredRGB() == 1);
    CHECK(lightEntries == SITHREND_NUM_LIGHTS); CHECK(skyOpens == 1); CHECK(printed == 0);
    CHECK(currentColormap == &colormap); CHECK(identityColormap == &colormap);
    CHECK(sithRender_geoMode == RD_GEOMETRY_FULL); CHECK(sithRender_lightMode == RD_LIGHTMODE_GOURAUD);
    CHECK(sithRender_texMode == RD_TEXTUREMODE_PERSPECTIVE);
    CHECK(sithRender_lightingIRMode == 0); CHECK(sithRender_bResetCameraAspect == 0);
    CHECK(sithRender_008d4094 == 0); CHECK(sithRender_008d4098 == 0); CHECK(sithRender_008d409c == 0);

    // sithRender_Close leaves nothing for whatever is drawn before the next level opens.
    sithRender_Close();
    CHECK(sithRender_WorldDrawsStoredRGB() == 0);
    CHECK(skyCloses == 1); CHECK(archFrees == 1);

    // A stock JK level stores one value per corner and keeps its single-channel light.
    CHECK(open_level(&stock) == 1);
    CHECK(sithRender_WorldDrawsStoredRGB() == 0);
    sithRender_Close();

    // Reopening the colored level after a stock one selects stored color again.
    CHECK(open_level(&colored) == 1);
    CHECK(sithRender_WorldDrawsStoredRGB() == 1);
    sithRender_Close();

    // The software renderer is unchanged.
    rdroid_curAcceleration = 0;
    CHECK(open_level(&colored) == 1);
    CHECK(sithRender_WorldDrawsStoredRGB() == 0);
    sithRender_Close();

    // MotS keeps its render-flag path, with stock or four-channel rows.
    Main_bMotsCompat = 1; rdroid_curAcceleration = 1; sithRender_renderflags = 0xaa;
    CHECK(open_level(&colored) == 1);
    CHECK(sithRender_WorldDrawsStoredRGB() == 1);
    sithRender_Close();
    CHECK(open_level(&stock) == 1);
    CHECK(sithRender_WorldDrawsStoredRGB() == 1);
    sithRender_Close();
    rdroid_curAcceleration = 0;
    CHECK(open_level(&colored) == 1);
    CHECK(sithRender_WorldDrawsStoredRGB() == 0);
    sithRender_Close();

    CHECK(skyOpens == 7); CHECK(skyCloses == 7); CHECK(archFrees == 7);
    free(stock.surfaces);
    free(colored.surfaces);
    printf("PASS production JK-level surface color: %u checks\n", checks);
    return 0;
}
