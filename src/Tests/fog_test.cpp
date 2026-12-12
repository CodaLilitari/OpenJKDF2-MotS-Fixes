#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>

#include "General/sithFog.h"
#include "Platform/std3D.h"
#include "stdPlatform.h"

// Minimal host stubs so sithFog.cpp can be compiled and exercised directly.
extern "C" {

int jkPlayer_bEnableFog = 1;
HostServices* pSithHS = NULL;

static std3DFogParams g_lastPushed = {0};
static int g_pushCount = 0;

static const char* g_mockVfsJson = NULL;
static size_t g_mockVfsOffset = 0;
static int g_mockVfsOpenCount = 0;
static int g_mockVfsCloseCount = 0;

static stdFile_t mock_fileOpen(const char* path, const char* mode)
{
    (void)mode;
    if (g_mockVfsJson && path && std::strcmp(path, "misc\\fog.json") == 0) {
        g_mockVfsOffset = 0;
        ++g_mockVfsOpenCount;
        return (stdFile_t)1;
    }
    return (stdFile_t)0;
}

static size_t mock_fileRead(stdFile_t fd, void* dst, size_t n)
{
    if (fd != (stdFile_t)1 || !g_mockVfsJson) return 0;
    size_t total = std::strlen(g_mockVfsJson);
    if (g_mockVfsOffset >= total) return 0;
    size_t rem = total - g_mockVfsOffset;
    // Deliberately return small chunks to exercise multi-iteration streaming.
    size_t take = rem < n ? rem : n;
    if (take > 17) take = 17;
    std::memcpy(dst, g_mockVfsJson + g_mockVfsOffset, take);
    g_mockVfsOffset += take;
    return take;
}

static int mock_fileClose(stdFile_t fd)
{
    if (fd == (stdFile_t)1) ++g_mockVfsCloseCount;
    return 0;
}

void std3D_SetFogParams(const std3DFogParams* pParams)
{
    ++g_pushCount;
    if (pParams) {
        g_lastPushed = *pParams;
    } else {
        std::memset(&g_lastPushed, 0, sizeof(g_lastPushed));
    }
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

    // 1. Malformed JSON must never crash and must leave fog disabled.
    CHECK(sithFog_LoadJsonString("{ not valid json", "bad.json", 1) == 0, "malformed json rejected");
    sithFog_BindLevel("alpine.jkl");
    std3DFogParams out = {0};
    float trans = 0.0f;
    CHECK(sithFog_EvaluateForState(0, 0, 0.0f, &out, &trans) == 0, "no fog on failed parse");
    CHECK(out.enabled == 0, "disabled params on failed parse");

    // 2. Unsupported schemaVersion rejected cleanly.
    CHECK(sithFog_LoadJsonString("{\"schemaVersion\": 99, \"levels\": {\"alpine.jkl\": {\"color\": [220,220,230]}}}", "v99.json", 1) == 0, "unsupported schemaVersion rejected");

    // 3. Valid multi-level JSON with 0..255 and 0..1 RGB, heightZones, sector ranges, underwater, skyMaterials, excludeMaterials.
    const char* sampleJson = R"JSON({
        "schemaVersion": 1,
        "levels": {
            "ALPINE.JKL": {
                "enabled": true,
                "mode": "linear",
                "radial": true,
                "color": [220, 220, 230],
                "start": 8.0,
                "end": 65.0,
                "maxOpacity": 0.90,
                "skyFogFactor": 0.28,
                "emissiveAttenuation": 0.65,
                "transitionSec": 0.40,
                "skyMaterials": ["ALPSKY.MAT", "mat\\skybox.mat"],
                "excludeMaterials": ["cockpit_glass.mat"]
            },
            "cistern.jkl": {
                "enabled": true,
                "mode": "linear",
                "color": [32, 47, 17],
                "start": 0.8,
                "end": 9.5,
                "maxOpacity": 0.88,
                "transitionSec": 0.30,
                "underwater": {
                    "color": [31, 41, 10],
                    "start": 0.2,
                    "end": 3.4,
                    "maxOpacity": 0.96,
                    "skyFogFactor": 0.96,
                    "transitionSec": 0.25
                },
                "sectors": {
                    "10-15": { "color": [0.5, 0.25, 0.75], "start": 2.0, "end": 12.0 },
                    "12": { "color": [38, 14, 98], "start": 1.2, "end": 10.5 }
                },
                "heightZones": [
                    { "maxZ": -2.0, "color": [201, 3, 3], "start": 0.5, "end": 4.0 }
                ]
            },
            "orbit.jkl": {
                "enabled": false,
                "color": [255, 255, 255]
            }
        }
    })JSON";

    CHECK(sithFog_LoadJsonString(sampleJson, "custom.json", 1) == 1, "valid json parsed");

    // 4. Case-insensitive path stripping + 0..255 normalization + material fog classes.
    sithFog_BindLevel("jkl\\AlPiNe.JKL");
    CHECK(sithFog_EvaluateForState(0, 0, 0.0f, &out, &trans) == 1, "alpine enabled");
    CHECK(out.mode == SITH_FOG_MODE_LINEAR && out.radial == 1, "alpine linear radial");
    CHECK_NEAR(out.r, 220.0f / 255.0f, 1e-4, "alpine r");
    CHECK_NEAR(out.g, 220.0f / 255.0f, 1e-4, "alpine g");
    CHECK_NEAR(out.b, 230.0f / 255.0f, 1e-4, "alpine b");
    CHECK_NEAR(out.start, 8.0f, 1e-4, "alpine start");
    CHECK_NEAR(out.end, 65.0f, 1e-4, "alpine end");
    CHECK_NEAR(out.skyFogFactor, 0.28f, 1e-4, "alpine skyFogFactor");
    CHECK(sithFog_HasMaterialOverrides() == 1, "alpine has material overrides");

    rdMaterial matSky = {0};
    std::strcpy(matSky.mat_full_fpath, "mat\\alpsky.mat");
    rdMaterial matExempt = {0};
    std::strcpy(matExempt.mat_full_fpath, "cockpit_glass.mat");
    rdMaterial matNormal = {0};
    std::strcpy(matNormal.mat_full_fpath, "snow01.mat");
    CHECK(sithFog_GetMaterialFogClass(&matSky) == SITH_FOG_SURFACE_SKY, "alpine sky 3do material classified");
    CHECK(sithFog_GetMaterialFogClass(&matExempt) == SITH_FOG_SURFACE_EXEMPT, "exempt material classified");
    CHECK(sithFog_GetMaterialFogClass(&matNormal) == SITH_FOG_SURFACE_NORMAL, "normal material classified");

    // 5. Space mission explicitly disabled + vanilla JK level absent -> zero fog.
    sithFog_BindLevel("orbit.jkl");
    CHECK(sithFog_EvaluateForState(0, 0, 0.0f, &out, &trans) == 0 && out.enabled == 0, "orbit disabled");
    sithFog_BindLevel("01narshadda.jkl");
    CHECK(sithFog_EvaluateForState(0, 0, 0.0f, &out, &trans) == 0 && out.enabled == 0, "vanilla jk untouched");

    // 6. Precedence: base < heightZones < sectorRange < exactSector < underwater.
    sithFog_BindLevel("cistern.jkl");
    CHECK(sithFog_EvaluateForState(5, 0, 0.0f, &out, &trans) == 1, "cistern base");
    CHECK_NEAR(out.g, 47.0f / 255.0f, 1e-4, "cistern base g");

    CHECK(sithFog_EvaluateForState(5, 0, -3.0f, &out, &trans) == 1, "cistern heightZone");
    CHECK_NEAR(out.r, 201.0f / 255.0f, 1e-4, "cistern heightZone overrides base");

    CHECK(sithFog_EvaluateForState(11, 0, 0.0f, &out, &trans) == 1, "cistern sector range");
    CHECK_NEAR(out.r, 0.5f, 1e-4, "cistern normalized 0..1 sector range r");

    CHECK(sithFog_EvaluateForState(12, 0, 0.0f, &out, &trans) == 1, "cistern exact sector overrides range");
    CHECK_NEAR(out.b, 98.0f / 255.0f, 1e-4, "cistern exact sector b");

    CHECK(sithFog_EvaluateForState(12, 1, -3.0f, &out, &trans) == 1, "cistern underwater wins");
    CHECK_NEAR(out.end, 3.4f, 1e-4, "cistern underwater end");
    CHECK_NEAR(out.skyFogFactor, 0.96f, 1e-4, "cistern underwater skyFogFactor");

    // 7. Smooth transition + reset + r_enableFog=0 kill switch.
    SithSector drySec = {0};
    drySec.id = 5;
    drySec.flags = 0;
    SithSector wetSec = {0};
    wetSec.id = 193;
    wetSec.flags = SITH_SECTOR_UNDERWATER;
    rdVector3 camPos = {0.0f, 0.0f, 0.0f};

    sithFog_ResetTransition();
    sithFog_UpdateFrame(&drySec, &camPos, 0.016f);
    CHECK(g_lastPushed.enabled == 1, "first frame snaps enabled");
    CHECK_NEAR(g_lastPushed.end, 9.5f, 1e-4, "first frame snaps to dry end");

    // Step 1 frame into underwater: must be strictly between 3.4 and 9.5 (smooth lerp!).
    sithFog_UpdateFrame(&wetSec, &camPos, 0.05f);
    CHECK(g_lastPushed.end > 3.5f && g_lastPushed.end < 9.4f, "smooth underwater lerp mid-transition");

    // After many steps, converges closely to underwater end 3.4.
    for (int i = 0; i < 40; ++i) {
        sithFog_UpdateFrame(&wetSec, &camPos, 0.05f);
    }
    CHECK_NEAR(g_lastPushed.end, 3.4f, 0.02f, "underwater converged");

    // ResetTransition (savegame reload) snaps immediately back to dry without lag.
    sithFog_ResetTransition();
    sithFog_UpdateFrame(&drySec, &camPos, 0.016f);
    CHECK_NEAR(g_lastPushed.end, 9.5f, 1e-4, "ResetTransition snaps immediately on save load");

    // Cvar kill switch r_enableFog = 0 disables immediately.
    jkPlayer_bEnableFog = 0;
    sithFog_UpdateFrame(&drySec, &camPos, 0.016f);
    CHECK(g_lastPushed.enabled == 0, "r_enableFog=0 disables immediately");
    CHECK(sithFog_HasMaterialOverrides() == 0, "r_enableFog=0 disables material checks");

    // 8. Layer override precedence (later loadJsonString with bClearExisting=0 overrides specific level).
    jkPlayer_bEnableFog = 1;
    CHECK(sithFog_LoadJsonString("{\"schemaVersion\": 1, \"levels\": {\"alpine.jkl\": {\"color\": [18, 9, 37], \"start\": 5.0, \"end\": 40.0}}}", "override.json", 0) == 1, "override json merged");
    sithFog_BindLevel("alpine.jkl");
    CHECK(sithFog_EvaluateForState(0, 0, 0.0f, &out, &trans) == 1, "alpine overridden");
    CHECK_NEAR(out.r, 18.0f / 255.0f, 1e-4, "override r took precedence");
    // Unmentioned level cistern.jkl must remain intact.
    sithFog_BindLevel("cistern.jkl");
    CHECK(sithFog_EvaluateForState(5, 0, 0.0f, &out, &trans) == 1, "non-overridden level preserved");

    // 9. VFS streaming loader works even when HostServices.fileSize is NULL (PLATFORM_POSIX contract).
    HostServices mockHS = {0};
    mockHS.fileOpen = mock_fileOpen;
    mockHS.fileRead = mock_fileRead;
    mockHS.fileClose = mock_fileClose;
    mockHS.fileSize = NULL;
    pSithHS = &mockHS;
    g_mockVfsJson = "{\"schemaVersion\": 1, \"levels\": {\"vfs_test.jkl\": {\"color\": [128, 64, 32], \"start\": 2.0, \"end\": 16.0}}}";
    jkPlayer_bEnableFog = 0;
    sithFog_OnLevelOpen("vfs_test.jkl");
    const int pushesAtOpen = g_pushCount;
    sithFog_UpdateFrame(&drySec, &camPos, 0.016f);
    CHECK(!sithFog_IsActive() && !g_lastPushed.enabled, "off on level entry");
    CHECK(!g_mockVfsOpenCount && g_pushCount == pushesAtOpen, "disabled skips profile reads and frame uploads");
    jkPlayer_bEnableFog = 1;
    sithFog_UpdateFrame(&drySec, &camPos, 0.016f);
    sithFog_UpdateFrame(&drySec, &camPos, 0.016f);
    CHECK(sithFog_IsActive() && g_lastPushed.enabled, "first enable during play loads the current level");
    CHECK(g_mockVfsOpenCount == 1 && g_mockVfsCloseCount == 1, "vfs file opened and closed cleanly with NULL fileSize");
    CHECK(sithFog_EvaluateForState(0, 0, 0.0f, &out, &trans) == 1, "vfs level loaded");
    CHECK_NEAR(out.r, 128.0f / 255.0f, 1e-4, "vfs color r");
    CHECK_NEAR(out.g, 64.0f / 255.0f, 1e-4, "vfs color g");
    sithFog_ResetTransition();
    CHECK(!sithFog_IsActive() && !g_lastPushed.enabled, "no previous camera state during a reload");
    sithFog_UpdateFrame(&drySec, &camPos, 0.016f);
    CHECK(sithFog_IsActive(), "same level after reload");
    sithFog_OnLevelClose();
    sithFog_UpdateFrame(&drySec, &camPos, 0.016f);
    CHECK(!g_lastPushed.enabled && g_mockVfsOpenCount == 1, "level close clears profile without reloading");
    sithFog_OnLevelOpen("01narshadda.jkl");
    sithFog_UpdateFrame(&drySec, &camPos, 0.016f);
    sithFog_UpdateFrame(&wetSec, &camPos, 0.016f);
    CHECK(g_mockVfsOpenCount == 2 && !sithFog_IsActive(), "unlisted map checked once and left clear");
    pSithHS = NULL;
    g_mockVfsJson = NULL;
    CHECK(!sithFog_LoadJsonString(R"({"schemaVersion":"2","levels":{"example.jkl":{}}})", "string", 1),
          "string version rejected");
    CHECK(!sithFog_LoadJsonString(R"({"schemaVersion":4294967297,"levels":{"example.jkl":{}}})", "wide", 1),
          "large version cannot wrap into version one");

    // Signed linear starts represent partial haze already present at the camera.
    const char* signedJson = R"JSON({"schemaVersion":1,"levels":{"signed.jkl":{
        "enabled":true, "mode":"linear", "radial":false, "start":-4.2162844, "end":3.2185377,
        "transitionSec":1, "maxOpacity":1,
        "heightZones":[{"maxZ":-1,"start":-77.2449055,"end":9.3337594}],
        "sectors":{"10-15":{"start":-9.0119056},"12":{"start":2.5},
                   "20":{"start":-1e100},"21":{"start":1e100},"22":{"start":0}},
        "underwater":{"start":-4.2162844,"end":3.2185377}
    }}})JSON";
    CHECK(sithFog_LoadJsonString(signedJson, "signed.json", 1) == 1, "signed profile");
    sithFog_BindLevel("signed.jkl");
    CHECK(sithFog_EvaluateForState(0, 0, 1.0f, &out, &trans) == 1, "signed active");
    CHECK_NEAR(out.start, -4.2162844f, 1e-5, "signed base start");
    CHECK_NEAR(out.end, 3.2185377f, 1e-5, "real far plane preserved");
    CHECK_NEAR(-out.start / (out.end - out.start), 131.0f/231.0f, 1e-5, "PC sewer near opacity");
    CHECK(out.mode == SITH_FOG_MODE_LINEAR && !out.radial, "linear camera depth");
    sithFog_EvaluateForState(0, 0, -2, &out, &trans);
    CHECK_NEAR(out.start, -77.2449055f, 1e-5, "low zone height start");
    CHECK_NEAR(-out.start / (out.end - out.start), 2400.0f/2690.0f, 1e-5, "low zone near opacity");
    sithFog_EvaluateForState(11, 0, -2, &out, &trans);
    CHECK_NEAR(out.start, -9.0119056f, 1e-5, "signed range overrides height");
    sithFog_EvaluateForState(12, 0, -2, &out, &trans);
    CHECK_NEAR(out.start, 2.5f, 1e-6, "positive exact override");
    sithFog_ResetTransition();
    std3DFogParams step = {};
    sithFog_StepInterpolator(&out, trans, .016f, &step);
    sithFog_EvaluateForState(12, 1, -2, &out, &trans);
    CHECK_NEAR(out.start, -4.2162844f, 1e-5, "water overrides exact sector");
    sithFog_StepInterpolator(&out, trans, .35f, &step);
    CHECK(step.start < 0 && step.start > out.start && step.end > step.start, "smooth across zero");
    sithFog_EvaluateForState(20, 0, 0, &out, &trans);
    CHECK_NEAR(out.start, -10000, 1e-4, "huge finite negative signed limit");
    sithFog_EvaluateForState(21, 0, 0, &out, &trans);
    CHECK_NEAR(out.start, 10000, 1e-4, "huge finite positive stays positive");
    CHECK(out.end > out.start, "nonempty range at upper limit");
    sithFog_EvaluateForState(22, 0, 0, &out, &trans);
    CHECK_NEAR(out.start, 0, 1e-6, "zero start preserved");
    jkPlayer_bEnableFog = 0;
    sithFog_UpdateFrame(NULL, NULL, .016f);
    CHECK(!g_lastPushed.enabled, "disable signed fog");
    jkPlayer_bEnableFog = 1;
    sithFog_UpdateFrame(NULL, NULL, .016f);
    CHECK_NEAR(g_lastPushed.start, -4.2162844f, 1e-5, "signed start after toggle");

    sithFog_Shutdown();

    if (g_failures > 0) {
        std::fprintf(stderr, "FAIL fog_test: %d/%d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PASS fog_test: %d checks, 0 failures\n", g_checks);
    return 0;
}
