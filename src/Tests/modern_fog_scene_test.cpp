// What sithRender.c hands the modern world pass from a level's fog file.
// The helpers are lifted out of the production sithRender.c by run_modern_fog_test.py and
// run here against the production sithFog.cpp. No engine build, window or game assets.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "General/sithFog.h"
#include "Platform/std3D.h"
#include "Platform/std3D_scene.h"
#include "stdPlatform.h"

// Minimal host stubs so sithFog.cpp can be compiled and exercised directly, as in fog_test.cpp.
extern "C" {

int jkPlayer_bEnableFog = 1;
HostServices* pSithHS = NULL;

void std3D_SetFogParams(const std3DFogParams* pParams)
{
    (void)pParams;
}

void std3D_SetFogSuspended(int suspended)
{
    (void)suspended;
}

int stdPlatform_Printf(const char* fmt, ...)
{
    (void)fmt;
    return 0;
}

} // extern "C"

// No texture upload is needed to check the triangles sent for sprites and particles.
static int rdMaterial_EnsureDataForced(rdMaterial*) { return 1; }
static uint32_t sithRender_CaptureMaterialToScene(std3D_sceneFrame_t*, rdMaterial*, int, const rdColormap*,
                                                 uint32_t, float*, float*)
{
    return 0;
}

static int sithRender_fogActive;
#include "modern-fog-scene.inc"

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond, msg) do { \
    ++g_checks; \
    if (!(cond)) { \
        ++g_failures; \
        std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, msg); \
    } \
} while (0)

#define CHECK_NEAR(a, b, eps, msg) CHECK(std::fabs((double)(a) - (double)(b)) <= (eps), msg)

int main(void)
{
    sithFog_Startup();
    const char* pJson = R"JSON({
        "schemaVersion": 1,
        "levels": {
            "alpine.jkl": {
                "mode": "exp2",
                "radial": false,
                "color": [51, 102, 204],
                "start": -1.5,
                "end": 40.0,
                "density": 0.125,
                "maxOpacity": 0.6,
                "skyFogFactor": 0.2,
                "emissiveAttenuation": 0.5,
                "skyMaterials": ["alpsky.mat", "listedtwice.mat"],
                "excludeMaterials": ["cockpit_glass.mat", "listedtwice.mat"]
            },
            "plain.jkl": {
                "color": [10, 20, 30]
            }
        }
    })JSON";
    CHECK(sithFog_LoadJsonString(pJson, "modern.json", 1) == 1, "the fog file is read");

    rdMaterial matSky = {0};
    std::strcpy(matSky.mat_full_fpath, "mat\\alpsky.mat");
    rdMaterial matExempt = {0};
    std::strcpy(matExempt.mat_full_fpath, "cockpit_glass.mat");
    rdMaterial matBoth = {0};
    std::strcpy(matBoth.mat_full_fpath, "3do\\mat\\ListedTwice.MAT");
    rdMaterial matNormal = {0};
    std::strcpy(matNormal.mat_full_fpath, "snow01.mat");

    // ---- The class of a face's material becomes a flag on its triangles ----
    sithFog_BindLevel("alpine.jkl");
    sithRender_fogActive = 0;
    CHECK(sithRender_FogSurfaceFlags(&matSky) == STD3D_SURF_FLAG_NONE
          && sithRender_FogSurfaceFlags(&matExempt) == STD3D_SURF_FLAG_NONE, "no flag while the frame has no fog");
    sithRender_fogActive = 1;
    CHECK(sithRender_FogSurfaceFlags(&matSky) == STD3D_SURF_FLAG_FOG_SKY, "a material listed as sky is flagged as sky for fog");
    CHECK(sithRender_FogSurfaceFlags(&matExempt) == STD3D_SURF_FLAG_FOG_EXEMPT, "an excluded material is flagged as exempt");
    CHECK(sithRender_FogSurfaceFlags(&matBoth) == STD3D_SURF_FLAG_FOG_EXEMPT, "exclusion wins for a material in both lists");
    CHECK(sithRender_FogSurfaceFlags(&matNormal) == STD3D_SURF_FLAG_NONE, "a material in neither list gets no flag");
    CHECK(sithRender_FogSurfaceFlags(NULL) == STD3D_SURF_FLAG_NONE, "a face without a material gets no flag");
    CHECK(STD3D_SURF_FLAG_FOG_SKY != STD3D_SURF_FLAG_SKY, "a wall listed as sky is not a sky surface of the level");

    // Both pictures use one material slot. The fog class belongs to the triangles.
    std3D_sceneFrame_t pictures;
    std3D_sceneInit(&pictures);
    const float center[3] = {0, 2, 0};
    const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    const rdVector2 uv[4] = {};
    sithRender_CapturePictureToScene(&pictures, &matExempt, 0, nullptr, center, corners, uv,
                                     STD3D_SURF_FLAG_TRANSLUCENT, 1, 0.5f, 0, 0);
    sithRender_CapturePictureToScene(&pictures, &matSky, 0, nullptr, center, corners, uv, 0, 1, 1, 1, 0);
    CHECK(pictures.triCount == 4, "two triangles per picture");
    if (pictures.triCount == 4)
    {
        for (int i = 0; i < 2; ++i)
        {
            CHECK(pictures.tris[i].surfaceFlags & STD3D_SURF_FLAG_FOG_EXEMPT, "excluded sprite stays clear");
            CHECK(pictures.tris[i].surfaceFlags & STD3D_SURF_FLAG_TRANSLUCENT, "sprite stays translucent");
            CHECK(pictures.tris[i + 2].surfaceFlags & STD3D_SURF_FLAG_FOG_SKY, "particle takes the sky fog");
            CHECK(!(pictures.tris[i + 2].surfaceFlags & STD3D_SURF_FLAG_SKY), "particle retains its depth");
        }
    }
    std3D_sceneShutdown(&pictures);

    jkPlayer_bEnableFog = 0;
    CHECK(sithRender_FogSurfaceFlags(&matSky) == STD3D_SURF_FLAG_NONE, "no flag while the player has level fog off");
    jkPlayer_bEnableFog = 1;

    sithFog_BindLevel("plain.jkl");
    CHECK(sithRender_FogSurfaceFlags(&matSky) == STD3D_SURF_FLAG_NONE
          && sithRender_FogSurfaceFlags(&matExempt) == STD3D_SURF_FLAG_NONE, "no flag in a level whose fog lists no material");

    // ---- Every field of the fog reaches the scene ----
    sithFog_BindLevel("alpine.jkl");
    std3DFogParams fog = {0};
    float transitionSec = 0.0f;
    CHECK(sithFog_EvaluateForState(0, 0, 0.0f, &fog, &transitionSec) == 1, "the level has fog");

    std3D_sceneFrame_t scene;
    std::memset(&scene, 0, sizeof(scene));
    scene.fogRadial = 1;
    sithRender_CopyFogToScene(&scene, &fog);
    CHECK(scene.fogEnabled == 1, "the scene's fog is on");
    CHECK(scene.fogMode == SITH_FOG_MODE_EXP2, "mode");
    CHECK_NEAR(scene.fogColorRGB[0], 51.0f / 255.0f, 1e-5, "red");
    CHECK_NEAR(scene.fogColorRGB[1], 102.0f / 255.0f, 1e-5, "green");
    CHECK_NEAR(scene.fogColorRGB[2], 204.0f / 255.0f, 1e-5, "blue");
    CHECK_NEAR(scene.fogStart, -1.5f, 1e-5, "start");
    CHECK_NEAR(scene.fogEnd, 40.0f, 1e-5, "end");
    CHECK_NEAR(scene.fogDensity, 0.125f, 1e-5, "density");
    CHECK_NEAR(scene.fogMaxOpacity, 0.6f, 1e-5, "maxOpacity");
    CHECK_NEAR(scene.fogSkyFactor, 0.2f, 1e-5, "skyFogFactor");
    CHECK_NEAR(scene.fogEmissiveAttenuation, 0.5f, 1e-5, "emissiveAttenuation");
    CHECK(scene.fogRadial == 0, "radial");

    // The fog file's defaults, for a level that sets a colour and nothing else.
    sithFog_BindLevel("plain.jkl");
    CHECK(sithFog_EvaluateForState(0, 0, 0.0f, &fog, &transitionSec) == 1, "the plain level has fog");
    sithRender_CopyFogToScene(&scene, &fog);
    CHECK(scene.fogMode == SITH_FOG_MODE_LINEAR && scene.fogRadial == 1, "linear from the eye by default");
    CHECK_NEAR(scene.fogMaxOpacity, 1.0f, 1e-5, "maxOpacity is 1 by default");
    CHECK_NEAR(scene.fogSkyFactor, 0.0f, 1e-5, "the sky is clear by default");
    CHECK_NEAR(scene.fogEmissiveAttenuation, 0.75f, 1e-5, "emissiveAttenuation is 0.75 by default");

    sithFog_Shutdown();
    if (g_failures)
    {
        std::fprintf(stderr, "FAILED: %d of %d checks\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PASS: %d checks of the fog that sithRender.c hands the modern scene\n", g_checks);
    return 0;
}
