#include <cassert>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <nlohmann/json.hpp>
#include "stdJSON.h"

static int jkPlayer_enableProjectileGlow = 1;
static int jkPlayer_enableSaberGlow = 1;

static void writeGlowSettings(const char* ext_fpath)
{
#include "write-profile.inc"
}

static void readGlowSettings(const char* ext_fpath)
{
#include "read-profile.inc"
}

int main()
{
    const char* profile = "player/Kyle/openjkdf2.json";
    std::filesystem::create_directories("player/Kyle");

    // Recover a profile created before the projectile option existed.
    std::ofstream(profile) << R"({"saberglow":false})";
    readGlowSettings(profile);
    assert(jkPlayer_enableSaberGlow == 0 && jkPlayer_enableProjectileGlow == 1);

    for (int saber : {0, 1}) {
        jkPlayer_enableSaberGlow = saber;
        jkPlayer_enableProjectileGlow = !saber;
        writeGlowSettings(profile);

        std::ifstream saved(profile);
        const auto keys = nlohmann::json::parse(saved);
        assert(keys.at("saberglow").get<bool>() == bool(saber));
        assert(keys.at("projectileglow").get<bool>() == !saber);
        saved.close();

        jkPlayer_enableSaberGlow = !saber;
        jkPlayer_enableProjectileGlow = saber;
        readGlowSettings(profile);
        assert(jkPlayer_enableSaberGlow == saber && jkPlayer_enableProjectileGlow == !saber);
    }
    std::puts("saber and projectile glow retain independent profile settings");
}
