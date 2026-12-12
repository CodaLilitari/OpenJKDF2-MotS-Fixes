#include "sithFog.h"

#ifdef JK_HAS_LEVEL_FOG

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <filesystem>
#include <nlohmann/json.hpp>

#include "stdPlatform.h"
#include "jk.h"

extern "C" {
extern int jkPlayer_bEnableFog;
}

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

struct FogProfile {
    bool enabled = false;
    int mode = SITH_FOG_MODE_LINEAR;
    bool radial = true;
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float start = 2.0f;
    float end = 24.0f;
    float density = 0.05f;
    float maxOpacity = 1.0f;
    float skyFogFactor = 0.0f;
    float emissiveAttenuation = 0.75f;
    float transitionSec = 0.4f;
};

struct FogPatch {
    bool hasEnabled = false;
    bool enabled = true;
    bool hasMode = false;
    int mode = SITH_FOG_MODE_LINEAR;
    bool hasRadial = false;
    bool radial = true;
    bool hasColor = false;
    float r = 0.0f, g = 0.0f, b = 0.0f;
    bool hasStart = false;
    float start = 0.0f;
    bool hasEnd = false;
    float end = 1.0f;
    bool hasDensity = false;
    float density = 0.0f;
    bool hasMaxOpacity = false;
    float maxOpacity = 1.0f;
    bool hasSkyFogFactor = false;
    float skyFogFactor = 0.0f;
    bool hasEmissiveAtten = false;
    float emissiveAtten = 0.75f;
    bool hasTransitionSec = false;
    float transitionSec = 0.4f;
};

struct HeightZone {
    bool hasMinZ = false;
    float minZ = 0.0f;
    bool hasMaxZ = false;
    float maxZ = 0.0f;
    FogPatch patch;
};

struct SectorRangeOverride {
    int minSector = 0;
    int maxSector = 0;
    FogPatch patch;
};

struct LevelFogConfig {
    FogProfile base;
    bool hasUnderwater = false;
    FogPatch underwater;
    std::vector<HeightZone> heightZones;
    std::unordered_map<int, FogPatch> sectorOverrides;
    std::vector<SectorRangeOverride> sectorRangeOverrides;
    std::unordered_set<std::string> skyMaterials;
    std::unordered_set<std::string> excludeMaterials;
};

static std::unordered_map<std::string, LevelFogConfig> g_levelConfigs;
static bool g_configLoaded = false;
static const LevelFogConfig* g_pActiveLevel = nullptr;
static std::string g_activeLevelKey;

static bool g_hasCurrentState = false;
static std3DFogParams g_currentParams = {0};

struct MatCacheSlot {
    const rdMaterial* pMat;
    int fogClass;
};

static constexpr size_t MAT_CACHE_SLOTS = 64;
static MatCacheSlot g_matCache[MAT_CACHE_SLOTS] = {{nullptr, 0}};

static std::string toLowerAscii(const std::string& in)
{
    std::string out;
    out.reserve(in.size());
    for (unsigned char c : in) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

static std::string normalizeBasename(const char* pName)
{
    if (!pName || !pName[0]) {
        return std::string();
    }
    std::string s(pName);
    size_t pos = s.find_last_of("/\\");
    if (pos != std::string::npos) {
        s = s.substr(pos + 1);
    }
    return toLowerAscii(s);
}

static bool isFiniteFloat(double v)
{
    return std::isfinite(v) != 0;
}

static float clampFloat(float v, float lo, float hi)
{
    if (!std::isfinite(v)) return lo;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

// Negative start means nonzero fog at the eye. Bound the double before the
// float conversion so extreme positive input cannot overflow and change sign.
static float fogStart(double value)
{
    if (!std::isfinite(value)) return 0.0f;
    return static_cast<float>(std::max(-10000.0, std::min(10000.0, value)));
}

static void clearMaterialCache()
{
    std::memset(g_matCache, 0, sizeof(g_matCache));
}

static bool parseFogMode(const json& obj, int& outMode)
{
    if (obj.is_string()) {
        std::string m = toLowerAscii(obj.get<std::string>());
        if (m == "off" || m == "none") {
            outMode = SITH_FOG_MODE_OFF;
            return true;
        }
        if (m == "linear") {
            outMode = SITH_FOG_MODE_LINEAR;
            return true;
        }
        if (m == "exp2" || m == "exp") {
            outMode = SITH_FOG_MODE_EXP2;
            return true;
        }
    }
    else if (obj.is_number_integer()) {
        int v = obj.get<int>();
        if (v >= SITH_FOG_MODE_OFF && v <= SITH_FOG_MODE_EXP2) {
            outMode = v;
            return true;
        }
    }
    return false;
}

static bool parseColor3(const json& arr, float& outR, float& outG, float& outB)
{
    if (!arr.is_array() || arr.size() < 3) {
        return false;
    }
    if (!arr[0].is_number() || !arr[1].is_number() || !arr[2].is_number()) {
        return false;
    }
    double r = arr[0].get<double>();
    double g = arr[1].get<double>();
    double b = arr[2].get<double>();
    if (!isFiniteFloat(r) || !isFiniteFloat(g) || !isFiniteFloat(b)) {
        return false;
    }
    // Accept either 0..255 sRGB integers/floats or normalized 0..1 floats.
    if (r > 1.0 || g > 1.0 || b > 1.0) {
        r /= 255.0;
        g /= 255.0;
        b /= 255.0;
    }
    outR = clampFloat(static_cast<float>(r), 0.0f, 1.0f);
    outG = clampFloat(static_cast<float>(g), 0.0f, 1.0f);
    outB = clampFloat(static_cast<float>(b), 0.0f, 1.0f);
    return true;
}

static void parseFogPatch(const json& obj, FogPatch& patch)
{
    if (!obj.is_object()) return;

    auto it = obj.find("enabled");
    if (it != obj.end() && it->is_boolean()) {
        patch.hasEnabled = true;
        patch.enabled = it->get<bool>();
    }

    it = obj.find("mode");
    if (it != obj.end()) {
        int m = SITH_FOG_MODE_LINEAR;
        if (parseFogMode(*it, m)) {
            patch.hasMode = true;
            patch.mode = m;
        }
    }

    it = obj.find("radial");
    if (it != obj.end() && it->is_boolean()) {
        patch.hasRadial = true;
        patch.radial = it->get<bool>();
    }

    it = obj.find("color");
    if (it != obj.end()) {
        float r = 0.0f, g = 0.0f, b = 0.0f;
        if (parseColor3(*it, r, g, b)) {
            patch.hasColor = true;
            patch.r = r;
            patch.g = g;
            patch.b = b;
        }
    }

    it = obj.find("start");
    if (it != obj.end() && it->is_number()) {
        double v = it->get<double>();
        if (isFiniteFloat(v)) {
            patch.hasStart = true;
            patch.start = fogStart(v);
        }
    }

    it = obj.find("end");
    if (it != obj.end() && it->is_number()) {
        double v = it->get<double>();
        if (isFiniteFloat(v)) {
            patch.hasEnd = true;
            patch.end = clampFloat(static_cast<float>(v), 0.001f, 10000.0f);
        }
    }

    it = obj.find("density");
    if (it != obj.end() && it->is_number()) {
        double v = it->get<double>();
        if (isFiniteFloat(v)) {
            patch.hasDensity = true;
            patch.density = clampFloat(static_cast<float>(v), 0.0f, 10.0f);
        }
    }

    it = obj.find("maxOpacity");
    if (it != obj.end() && it->is_number()) {
        double v = it->get<double>();
        if (isFiniteFloat(v)) {
            patch.hasMaxOpacity = true;
            patch.maxOpacity = clampFloat(static_cast<float>(v), 0.0f, 1.0f);
        }
    }

    it = obj.find("skyFogFactor");
    if (it != obj.end() && it->is_number()) {
        double v = it->get<double>();
        if (isFiniteFloat(v)) {
            patch.hasSkyFogFactor = true;
            patch.skyFogFactor = clampFloat(static_cast<float>(v), 0.0f, 1.0f);
        }
    }

    it = obj.find("emissiveAttenuation");
    if (it != obj.end() && it->is_number()) {
        double v = it->get<double>();
        if (isFiniteFloat(v)) {
            patch.hasEmissiveAtten = true;
            patch.emissiveAtten = clampFloat(static_cast<float>(v), 0.0f, 1.0f);
        }
    }

    it = obj.find("transitionSec");
    if (it != obj.end() && it->is_number()) {
        double v = it->get<double>();
        if (isFiniteFloat(v)) {
            patch.hasTransitionSec = true;
            patch.transitionSec = clampFloat(static_cast<float>(v), 0.0f, 10.0f);
        }
    }
}

static void applyFogPatch(FogProfile& dst, const FogPatch& patch)
{
    if (patch.hasEnabled) dst.enabled = patch.enabled;
    if (patch.hasMode) dst.mode = patch.mode;
    if (patch.hasRadial) dst.radial = patch.radial;
    if (patch.hasColor) {
        dst.r = patch.r;
        dst.g = patch.g;
        dst.b = patch.b;
    }
    if (patch.hasStart) dst.start = patch.start;
    if (patch.hasEnd) dst.end = patch.end;
    if (patch.hasDensity) dst.density = patch.density;
    if (patch.hasMaxOpacity) dst.maxOpacity = patch.maxOpacity;
    if (patch.hasSkyFogFactor) dst.skyFogFactor = patch.skyFogFactor;
    if (patch.hasEmissiveAtten) dst.emissiveAttenuation = patch.emissiveAtten;
    if (patch.hasTransitionSec) dst.transitionSec = patch.transitionSec;
}

static void parseMaterialSet(const json& obj, const char* key, std::unordered_set<std::string>& outSet)
{
    auto it = obj.find(key);
    if (it == obj.end() || !it->is_array()) return;
    for (const auto& item : *it) {
        if (item.is_string()) {
            std::string norm = normalizeBasename(item.get<std::string>().c_str());
            if (!norm.empty()) {
                outSet.insert(norm);
            }
        }
    }
}

static bool parseSectorKey(const std::string& key, int& outMin, int& outMax)
{
    if (key.empty()) return false;
    size_t dash = key.find('-');
    try {
        if (dash == std::string::npos) {
            size_t idx = 0;
            int val = std::stoi(key, &idx);
            if (idx != key.size() || val < 0) return false;
            outMin = val;
            outMax = val;
            return true;
        }
        std::string loStr = key.substr(0, dash);
        std::string hiStr = key.substr(dash + 1);
        if (loStr.empty() || hiStr.empty()) return false;
        size_t idx1 = 0, idx2 = 0;
        int lo = std::stoi(loStr, &idx1);
        int hi = std::stoi(hiStr, &idx2);
        if (idx1 != loStr.size() || idx2 != hiStr.size() || lo < 0 || hi < lo) return false;
        outMin = lo;
        outMax = hi;
        return true;
    }
    catch (...) {
        return false;
    }
}

static void parseLevelEntry(const json& obj, LevelFogConfig& cfg)
{
    if (!obj.is_object()) return;

    // Default enabled=true when an entry exists in "levels" unless explicitly set false.
    cfg.base.enabled = true;
    FogPatch basePatch;
    parseFogPatch(obj, basePatch);
    applyFogPatch(cfg.base, basePatch);

    if (cfg.base.mode == SITH_FOG_MODE_OFF) {
        cfg.base.enabled = false;
    }

    auto uwIt = obj.find("underwater");
    if (uwIt != obj.end() && uwIt->is_object()) {
        cfg.hasUnderwater = true;
        cfg.underwater = FogPatch{};
        parseFogPatch(*uwIt, cfg.underwater);
    }

    auto hzIt = obj.find("heightZones");
    if (hzIt != obj.end() && hzIt->is_array()) {
        cfg.heightZones.clear();
        for (const auto& zoneObj : *hzIt) {
            if (!zoneObj.is_object()) continue;
            HeightZone hz;
            auto minIt = zoneObj.find("minZ");
            if (minIt != zoneObj.end() && minIt->is_number() && isFiniteFloat(minIt->get<double>())) {
                hz.hasMinZ = true;
                hz.minZ = static_cast<float>(minIt->get<double>());
            }
            auto maxIt = zoneObj.find("maxZ");
            if (maxIt != zoneObj.end() && maxIt->is_number() && isFiniteFloat(maxIt->get<double>())) {
                hz.hasMaxZ = true;
                hz.maxZ = static_cast<float>(maxIt->get<double>());
            }
            if (hz.hasMinZ || hz.hasMaxZ) {
                parseFogPatch(zoneObj, hz.patch);
                cfg.heightZones.push_back(hz);
            }
        }
    }

    auto secIt = obj.find("sectors");
    if (secIt != obj.end() && secIt->is_object()) {
        cfg.sectorOverrides.clear();
        cfg.sectorRangeOverrides.clear();
        for (auto it = secIt->begin(); it != secIt->end(); ++it) {
            if (!it.value().is_object()) continue;
            int lo = 0, hi = 0;
            if (!parseSectorKey(it.key(), lo, hi)) continue;
            FogPatch p;
            parseFogPatch(it.value(), p);
            if (lo == hi) {
                cfg.sectorOverrides[lo] = p;
            }
            else {
                cfg.sectorRangeOverrides.push_back(SectorRangeOverride{lo, hi, p});
            }
        }
    }

    cfg.skyMaterials.clear();
    cfg.excludeMaterials.clear();
    parseMaterialSet(obj, "skyMaterials", cfg.skyMaterials);
    parseMaterialSet(obj, "excludeMaterials", cfg.excludeMaterials);
}

constexpr size_t MAX_JSON_BYTES = 4u * 1024u * 1024u;

static bool loadJsonFromText(const char* pText, size_t len, const char* pSourceLabel)
{
    if (!pText || len == 0 || len > MAX_JSON_BYTES) return false;
    try {
        json doc = json::parse(pText, pText + len);
        if (!doc.is_object()) {
            stdPlatform_Printf("sithFog: ignoring `%s` (root is not a JSON object)\n", pSourceLabel ? pSourceLabel : "<memory>");
            return false;
        }

        auto verIt = doc.find("schemaVersion");
        if (verIt != doc.end() && (!verIt->is_number_integer() || *verIt != 1)) {
            stdPlatform_Printf("sithFog: ignoring %s (unsupported schemaVersion)\n", pSourceLabel ? pSourceLabel : "<memory>");
            return false;
        }

        auto levelsIt = doc.find("levels");
        if (levelsIt == doc.end() || !levelsIt->is_object()) {
            return false;
        }

        size_t loadedCount = 0;
        for (auto it = levelsIt->begin(); it != levelsIt->end(); ++it) {
            if (!it.value().is_object()) continue;
            std::string key = normalizeBasename(it.key().c_str());
            if (key.empty()) continue;
            LevelFogConfig cfg;
            parseLevelEntry(it.value(), cfg);
            g_levelConfigs[key] = std::move(cfg);
            ++loadedCount;
        }
        if (loadedCount > 0) {
            stdPlatform_Printf("sithFog: loaded %zu level profile(s) from `%s`\n", loadedCount, pSourceLabel ? pSourceLabel : "<memory>");
        }
        return loadedCount > 0;
    }
    catch (const std::exception& e) {
        stdPlatform_Printf("sithFog: failed to parse `%s`: %s\n", pSourceLabel ? pSourceLabel : "<memory>", e.what());
        return false;
    }
    catch (...) {
        stdPlatform_Printf("sithFog: failed to parse `%s`: unknown error\n", pSourceLabel ? pSourceLabel : "<memory>");
        return false;
    }
}

static void loadJsonFromFile(const fs::path& filePath)
{
    std::error_code ec;
    if (!fs::is_regular_file(filePath, ec)) {
        return;
    }
    std::ifstream ifs(filePath, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) {
        return;
    }
    const auto size = static_cast<std::streamoff>(ifs.tellg());
    if (size <= 0 || size > static_cast<std::streamoff>(MAX_JSON_BYTES)) return;
    std::string content(static_cast<size_t>(size), '\0');
    if (ifs.seekg(0) && ifs.read(content.data(), size)) {
        std::string label = filePath.string();
        loadJsonFromText(content.data(), content.size(), label.c_str());
    }
}

static void loadJsonFromVfs(const char* pVfsPath)
{
    if (!pSithHS || !pSithHS->fileOpen || !pSithHS->fileRead || !pSithHS->fileClose) {
        return;
    }
    stdFile_t fd = pSithHS->fileOpen(pVfsPath, "rb");
    if (!fd) {
        return;
    }
    // Stream via fileRead instead of calling fileSize: on PLATFORM_POSIX,
    // pLowLevelHS->fileSize is NULL for loose files opened through jkRes_FileOpen.
    struct CloseFile {
        stdFile_t handle;
        ~CloseFile() { pSithHS->fileClose(handle); }
    } closer{fd};
    std::string buf;
    char chunk[4096];
    bool truncated = false;
    for (;;) {
        size_t got = pSithHS->fileRead(fd, chunk, sizeof(chunk));
        if (got == 0) {
            break;
        }
        if (got > sizeof(chunk) || got > MAX_JSON_BYTES - buf.size()) {
            truncated = true;
            break;
        }
        buf.append(chunk, got);
    }
    if (!truncated && !buf.empty()) {
        loadJsonFromText(buf.data(), buf.size(), pVfsPath);
    }
}

static void profileToParams(const FogProfile& prof, std3DFogParams& out)
{
    std::memset(&out, 0, sizeof(out));
    out.enabled = (prof.enabled && prof.mode != SITH_FOG_MODE_OFF) ? 1 : 0;
    out.mode = out.enabled ? prof.mode : SITH_FOG_MODE_OFF;
    out.radial = prof.radial ? 1 : 0;
    out.r = clampFloat(prof.r, 0.0f, 1.0f);
    out.g = clampFloat(prof.g, 0.0f, 1.0f);
    out.b = clampFloat(prof.b, 0.0f, 1.0f);
    out.start = fogStart(prof.start);
    out.end = std::max(out.start + 0.001f, clampFloat(prof.end, 0.001f, 10000.0f));
    out.density = clampFloat(prof.density, 0.0f, 10.0f);
    out.maxOpacity = clampFloat(prof.maxOpacity, 0.0f, 1.0f);
    out.skyFogFactor = clampFloat(prof.skyFogFactor, 0.0f, 1.0f);
    out.emissiveAttenuation = clampFloat(prof.emissiveAttenuation, 0.0f, 1.0f);
}

static void bindActiveLevel()
{
    clearMaterialCache();
    g_pActiveLevel = nullptr;
    if (g_activeLevelKey.empty()) return;
    auto it = g_levelConfigs.find(g_activeLevelKey);
    if (it != g_levelConfigs.end()) {
        g_pActiveLevel = &it->second;
    }
}

static float lerpFloat(float a, float b, float t)
{
    return a + (b - a) * t;
}

} // namespace

extern "C" {

void sithFog_Startup(void)
{
    g_levelConfigs.clear();
    g_configLoaded = false;
    g_pActiveLevel = nullptr;
    g_activeLevelKey.clear();
    g_hasCurrentState = false;
    std::memset(&g_currentParams, 0, sizeof(g_currentParams));
    clearMaterialCache();
}

void sithFog_Shutdown(void)
{
    sithFog_OnLevelClose();
}

void sithFog_ReloadConfig(void)
{
    g_levelConfigs.clear();
    g_configLoaded = true;

    g_pActiveLevel = nullptr;
    try {
        // 1. Lowest priority: Sith VFS (loose misc/fog.json or inside episode/mod GOB).
        loadJsonFromVfs("misc\\fog.json");

        // 2. Material pack sidecars: jkgm/materials/*/fog.json (sorted for determinism).
        {
            std::error_code ec;
            const fs::path matsDir("jkgm/materials");
            if (fs::is_directory(matsDir, ec)) {
                std::vector<fs::path> subdirs;
                for (fs::directory_iterator it(matsDir, ec), end; !ec && it != end; it.increment(ec)) {
                    std::error_code entryEc;
                    if (it->is_directory(entryEc)) {
                        subdirs.push_back(it->path());
                    }
                }
                std::sort(subdirs.begin(), subdirs.end());
                for (const auto& dir : subdirs) {
                    loadJsonFromFile(dir / "fog.json");
                }
            }
        }

        // 3. Highest priority: top-level user/mod sidecar jkgm/fog.json (works with HD Pack OFF too).
        loadJsonFromFile(fs::path("jkgm/fog.json"));
    } catch (const std::exception& e) {
        stdPlatform_Printf("sithFog: profile lookup failed: %s\n", e.what());
    }
    bindActiveLevel();
}

void sithFog_OnLevelOpen(const char* pLevelFilename)
{
    // A disabled player never opens profile files or scans material packs.
    // Keep the level name for first use if enabled while playing.
    sithFog_OnLevelClose();
    g_activeLevelKey = normalizeBasename(pLevelFilename);
    if (jkPlayer_bEnableFog && !g_activeLevelKey.empty()) sithFog_ReloadConfig();
}

void sithFog_OnLevelClose(void)
{
    g_pActiveLevel = nullptr;
    g_activeLevelKey.clear();
    g_levelConfigs.clear();
    g_configLoaded = false;
    clearMaterialCache();
    sithFog_ResetTransition();
}

void sithFog_ResetTransition(void)
{
    g_hasCurrentState = false;
    g_currentParams = {};
    std3D_SetFogParams(NULL);
}

int sithFog_IsActive(void)
{
    return g_currentParams.enabled;
}

int sithFog_LoadJsonString(const char* pJsonText, const char* pSourceLabel, int bClearExisting)
{
    if (bClearExisting) {
        g_levelConfigs.clear();
    }
    g_configLoaded = true;
    bool ok = loadJsonFromText(pJsonText, pJsonText ? std::strlen(pJsonText) : 0, pSourceLabel);
    bindActiveLevel();
    return ok ? 1 : 0;
}

void sithFog_BindLevel(const char* pLevelFilename)
{
    g_activeLevelKey = normalizeBasename(pLevelFilename);
    g_hasCurrentState = false;
    std::memset(&g_currentParams, 0, sizeof(g_currentParams));
    bindActiveLevel();
}

int sithFog_EvaluateForState(int sectorId, int bUnderwater, float cameraZ, std3DFogParams* pOut, float* pTransitionSec)
{
    if (!pOut) return 0;
    std::memset(pOut, 0, sizeof(*pOut));
    if (pTransitionSec) *pTransitionSec = 0.0f;

    if (!g_pActiveLevel) {
        return 0;
    }

    FogProfile resolved = g_pActiveLevel->base;

    // Apply height zones in declaration order.
    for (const auto& hz : g_pActiveLevel->heightZones) {
        bool matchMin = !hz.hasMinZ || (cameraZ >= hz.minZ);
        bool matchMax = !hz.hasMaxZ || (cameraZ <= hz.maxZ);
        if (matchMin && matchMax) {
            applyFogPatch(resolved, hz.patch);
        }
    }

    // Apply sector range overrides, then exact sector ID overrides.
    if (sectorId >= 0) {
        for (const auto& sr : g_pActiveLevel->sectorRangeOverrides) {
            if (sectorId >= sr.minSector && sectorId <= sr.maxSector) {
                applyFogPatch(resolved, sr.patch);
            }
        }
        auto secIt = g_pActiveLevel->sectorOverrides.find(sectorId);
        if (secIt != g_pActiveLevel->sectorOverrides.end()) {
            applyFogPatch(resolved, secIt->second);
        }
    }

    // Underwater takes highest priority when camera is inside SITH_SECTOR_UNDERWATER.
    if (bUnderwater && g_pActiveLevel->hasUnderwater) {
        applyFogPatch(resolved, g_pActiveLevel->underwater);
    }

    profileToParams(resolved, *pOut);
    if (pTransitionSec) {
        *pTransitionSec = clampFloat(resolved.transitionSec, 0.0f, 10.0f);
    }
    return pOut->enabled;
}

void sithFog_StepInterpolator(const std3DFogParams* pTarget, float transitionSec, float dtSec, std3DFogParams* pOut)
{
    if (!pTarget) {
        g_hasCurrentState = false;
        std::memset(&g_currentParams, 0, sizeof(g_currentParams));
        if (pOut) *pOut = g_currentParams;
        return;
    }

    if (!g_hasCurrentState || transitionSec <= 0.001f || dtSec <= 0.0f || dtSec > 1.0f) {
        g_currentParams = *pTarget;
        g_hasCurrentState = true;
        if (pOut) *pOut = g_currentParams;
        return;
    }

    // Exponential smoothing: ~95% convergence after transitionSec.
    float tau = transitionSec / 3.0f;
    float alpha = 1.0f - std::exp(-dtSec / tau);
    alpha = clampFloat(alpha, 0.0f, 1.0f);

    if (!g_currentParams.enabled && pTarget->enabled) {
        // Fade in cleanly from 0 opacity using the target color/distances.
        g_currentParams = *pTarget;
        g_currentParams.maxOpacity = lerpFloat(0.0f, pTarget->maxOpacity, alpha);
        g_currentParams.skyFogFactor = lerpFloat(0.0f, pTarget->skyFogFactor, alpha);
    }
    else if (g_currentParams.enabled && !pTarget->enabled) {
        // Fade out cleanly to 0 opacity before disabling.
        g_currentParams.maxOpacity = lerpFloat(g_currentParams.maxOpacity, 0.0f, alpha);
        g_currentParams.skyFogFactor = lerpFloat(g_currentParams.skyFogFactor, 0.0f, alpha);
        if (g_currentParams.maxOpacity < 0.002f && g_currentParams.skyFogFactor < 0.002f) {
            g_currentParams = *pTarget;
        }
    }
    else if (g_currentParams.enabled && pTarget->enabled) {
        g_currentParams.mode = pTarget->mode;
        g_currentParams.radial = pTarget->radial;
        g_currentParams.r = lerpFloat(g_currentParams.r, pTarget->r, alpha);
        g_currentParams.g = lerpFloat(g_currentParams.g, pTarget->g, alpha);
        g_currentParams.b = lerpFloat(g_currentParams.b, pTarget->b, alpha);
        g_currentParams.start = lerpFloat(g_currentParams.start, pTarget->start, alpha);
        g_currentParams.end = std::max(g_currentParams.start + 0.001f, lerpFloat(g_currentParams.end, pTarget->end, alpha));
        g_currentParams.density = lerpFloat(g_currentParams.density, pTarget->density, alpha);
        g_currentParams.maxOpacity = lerpFloat(g_currentParams.maxOpacity, pTarget->maxOpacity, alpha);
        g_currentParams.skyFogFactor = lerpFloat(g_currentParams.skyFogFactor, pTarget->skyFogFactor, alpha);
        g_currentParams.emissiveAttenuation = lerpFloat(g_currentParams.emissiveAttenuation, pTarget->emissiveAttenuation, alpha);
    }
    else {
        g_currentParams = *pTarget;
    }

    if (pOut) *pOut = g_currentParams;
}

void sithFog_UpdateFrame(const SithSector* pCameraSector, const rdVector3* pCameraPos, flex_t dtSec)
{
    if (jkPlayer_bEnableFog && !g_configLoaded && !g_activeLevelKey.empty()) {
        sithFog_ReloadConfig();
    }
    if (!jkPlayer_bEnableFog || !g_pActiveLevel) {
        if (g_hasCurrentState) sithFog_ResetTransition();
        return;
    }

    int sectorId = pCameraSector ? static_cast<int>(pCameraSector->id) : -1;
    int bUnderwater = (pCameraSector && (pCameraSector->flags & SITH_SECTOR_UNDERWATER)) ? 1 : 0;
    float camZ = pCameraPos ? static_cast<float>(pCameraPos->z) : 0.0f;

    std3DFogParams target;
    float transitionSec = 0.0f;
    sithFog_EvaluateForState(sectorId, bUnderwater, camZ, &target, &transitionSec);

    std3DFogParams stepped;
    sithFog_StepInterpolator(&target, transitionSec, static_cast<float>(dtSec), &stepped);
    std3D_SetFogParams(stepped.enabled ? &stepped : NULL);
}

int sithFog_HasMaterialOverrides(void)
{
    if (!jkPlayer_bEnableFog || !g_pActiveLevel) return 0;
    return (!g_pActiveLevel->skyMaterials.empty() || !g_pActiveLevel->excludeMaterials.empty()) ? 1 : 0;
}

int sithFog_GetMaterialFogClass(const rdMaterial* pMaterial)
{
    if (!pMaterial || !jkPlayer_bEnableFog || !g_pActiveLevel) {
        return SITH_FOG_SURFACE_NORMAL;
    }
    if (g_pActiveLevel->skyMaterials.empty() && g_pActiveLevel->excludeMaterials.empty()) {
        return SITH_FOG_SURFACE_NORMAL;
    }

    size_t slot = (reinterpret_cast<uintptr_t>(pMaterial) >> 4) & (MAT_CACHE_SLOTS - 1);
    if (g_matCache[slot].pMat == pMaterial) {
        return g_matCache[slot].fogClass;
    }

    int fogClass = SITH_FOG_SURFACE_NORMAL;
    const char* pMatName = NULL;
#if defined(SDL2_RENDER) || defined(RDMATERIAL_LRU_LOAD_UNLOAD)
    if (pMaterial->mat_full_fpath[0]) {
        pMatName = pMaterial->mat_full_fpath;
    }
#endif
#ifdef SITH_DEBUG_STRUCT_NAMES
    if (!pMatName && pMaterial->mat_fpath[0]) {
        pMatName = pMaterial->mat_fpath;
    }
#endif
    std::string matKey = normalizeBasename(pMatName);
    if (!matKey.empty()) {
        if (g_pActiveLevel->excludeMaterials.find(matKey) != g_pActiveLevel->excludeMaterials.end()) {
            fogClass = SITH_FOG_SURFACE_EXEMPT;
        }
        else if (g_pActiveLevel->skyMaterials.find(matKey) != g_pActiveLevel->skyMaterials.end()) {
            fogClass = SITH_FOG_SURFACE_SKY;
        }
    }

    g_matCache[slot].pMat = pMaterial;
    g_matCache[slot].fogClass = fogClass;
    return fogClass;
}

int sithFog_GetCurrentParams(std3DFogParams* pOut)
{
    if (!pOut) return 0;
    *pOut = g_currentParams;
    return g_currentParams.enabled;
}

} // extern "C"

#endif // JK_HAS_LEVEL_FOG
