#!/usr/bin/env python3
"""Check graphics profile changes and console edits with the actual JSON backend.

Run with python3 src/Tests/run_modern_profile_test.py --cc gcc --cxx g++.
The fixture replaces the engine's cvar hash table and HUD, and uses temporary profiles.
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from run_cog_locality_test import extract_block, find_compiler

SRC = Path(__file__).resolve().parents[1]

STUBS = r"""
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uchar.h>
#include "Main/sithCvar.h"
#include "Platform/std3D_modern.h"
#include "General/stdJSON.h"
#define QOL_IMPROVEMENTS 1
#define SITHCVAR_MAX_STRLEN 256
#define SITHCVAR_MAX_CVARS 64
#define SITHCVAR_MAX_NAME_STRLEN 64
#define JK_ALLOC malloc
#define _sscanf sscanf
#define __strcmpi strcmp
#define _strtolower(p) ((void)0)
#define stdHashtbl_Add(...) ((void)0)
#define stdString_SafeStrCopy(dst,src,n) snprintf(dst,n,"%s",src)
#define jkHud_bOpened 0
#define jkHud_Close() abort()
#define jkHud_Open() abort()
static flex_t jkPlayer_r_casSharpness, jkPlayer_r_hdrPaperWhiteNits, jkPlayer_r_hdrPeakNits;
static int sithCvar_numRegistered;
static tSithCvar sithCvar_aCvars[SITHCVAR_MAX_CVARS];
tSithCvar* sithCvar_Find(const char* name)
{
    for (int i = 0; i < sithCvar_numRegistered; ++i)
        if (!strcmp(sithCvar_aCvars[i].pName, name)) return &sithCvar_aCvars[i];
    return NULL;
}
"""

CHECKS = r"""
int main(void)
{
    registerGraphics();
    int fog = 0;
    assert(sithCvar_RegisterBool("r_enableFog", 0, &fog, CVARFLAG_LOCAL));
    std3D_modernConfig_t* cfg = std3D_modernGetConfig();
    jkPlayer_ApplyModernGraphicsPreset(STD3D_PRESET_PATHTRACE);
    assert(sithCvar_SetFromString("r_lightBalance", "2"));
    assert(sithCvar_SetFromString("r_upscaler", "6"));
    assert(sithCvar_SetFromString("r_hdrDisplay", "2"));
    assert(sithCvar_SetFromString("r_casSharpness", "0.625"));
    assert(sithCvar_SetFromString("r_hdrPaperWhiteNits", "280"));
    assert(sithCvar_SetFromString("r_hdrPeakNits", "2400"));
    assert(cfg->casSharpness == 0.625f && cfg->hdrPaperWhiteNits == 280);
    assert(cfg->hdrPeakNits == 2000 && sithCvar_Find("r_hdrPeakNits")->flexVal == 2000);

    char* args[] = {"game", "--gfx-preset=classic"};
    std3D_modernCaptureProcessOverrides(2, args);
    assert(std3D_modernIsClassicDefault(std3D_modernGetActiveConfig()));
    jkPlayer_PullModernGraphicsConfig();
    assert(sithCvar_SaveLocals("first.json"));
    assert(stdJSON_GetFloat("first.json", "r_casSharpness", 0) == 0.625f);
    assert(stdJSON_GetInt("first.json", "r_rendererBackend", -1) == STD3D_BACKEND_VULKAN);

    // An old profile has one custom value and an unrelated legacy fog setting.
    assert(sithCvar_SetBool("r_enableFog", 1));
    stdJSON_SaveInt("second.json", "r_anisotropy", 4);
    assert(sithCvar_LoadLocals("second.json"));
    jkPlayer_SyncModernGraphicsConfig();
    std3D_modernConfig_t expected;
    std3D_modernInitDefaults(&expected);
    expected.anisotropy = 4;
    assert(!memcmp(cfg, &expected, sizeof(expected)) && fog == 1);
    assert(stdJSON_GetInt("second.json", "r_rendererBackend", -1) == STD3D_BACKEND_OPENGL);
    assert(stdJSON_GetFloat("second.json", "r_hdrPaperWhiteNits", -1) == 200);
    assert(sithCvar_LoadLocals("first.json"));
    jkPlayer_SyncModernGraphicsConfig();
    assert(cfg->preset == STD3D_PRESET_PATHTRACE && cfg->casSharpness == 0.625f);
    assert(cfg->hdrPaperWhiteNits == 280 && cfg->hdrPeakNits == 2000);
    assert(cfg->lightBalance == 2 && cfg->upscaler == STD3D_UPSCALER_FSR3_QUALITY);
    assert(cfg->hdrDisplay == STD3D_HDR_SCRGB);
    assert(std3D_modernIsClassicDefault(std3D_modernGetActiveConfig()));
    std3D_modernCaptureProcessOverrides(0, NULL);
    for (int i = 0; i < sithCvar_numRegistered; ++i)
        free((void*)sithCvar_aCvars[i].pNameLower);
    puts("PASS graphics profile isolation, console floats, and temporary launch overrides");
}
"""


def fixture(work):
    player = (SRC / "World/jkPlayer.c").read_text()
    cvar = (SRC / "Main/sithCvar.c").read_text()
    enums = (SRC / "types_enums.h").read_text()
    types = (SRC / "types.h").read_text()
    (work / "types.h").write_text("\n".join([
        "#pragma once", "#include <stdint.h>", "typedef float flex_t;",
        "#define CVARFLAG_LOCAL 0",
        extract_block(enums, r"^typedef enum\s*\{\s*CVARTYPE_INVALID", "cvar types") + " tCvarType;",
        extract_block(enums, r"^typedef enum\s*\{\s*CVARFLAG_GLOBAL", "cvar flags") + " tCvarFlags;",
        extract_block(types, r"^typedef struct sSithCvar\b", "cvar") + " tSithCvar;",
        "typedef void (*sithCvarEnumerationFn_t)(tSithCvar*);",
    ]))
    (work / "jk.h").write_text("#include <string>\n#define _strncpy std::strncpy\n"
                               "#define _wcslen std::char_traits<char16_t>::length\n"
                               "#define _wcsncpy std::char_traits<char16_t>::copy\n")
    (work / "stdPlatform.h").write_text("#include <cstdio>\n#define stdPlatform_Printf std::printf\n")
    code = [STUBS]
    for name in ("SyncModernGraphicsConfig", "PullModernGraphicsConfig", "ApplyModernGraphicsPreset"):
        code.append(extract_block(player, rf"^void jkPlayer_{name}\(", name))
    for name in ("Register", "RegisterBool", "RegisterInt", "RegisterFlex", "UpdateValInternal",
                 "UpdateLinkInternal", "SetFromString", "SetBool", "LoadVar", "LoadLocals",
                 "SaveVar", "SaveLocals"):
        code.append(extract_block(cvar, rf"^int sithCvar_{name}\(", name))
    code.append("static void registerGraphics(void)")
    code.append(extract_block(player, r"^    \{\s*std3D_modernConfig_t\* mcfg =", "graphics cvars"))
    (work / "profile.c").write_text("\n".join([*code, CHECKS]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC"))
    parser.add_argument("--cxx", default=os.environ.get("CXX", "c++"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    flags = ["-I.", "-I", str(SRC), "-fno-strict-aliasing"]
    if args.sanitize:
        flags += ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
    with tempfile.TemporaryDirectory(prefix="jk-profile-") as folder:
        work = Path(folder)
        fixture(work)
        subprocess.run([find_compiler(args.cc), "-std=c11", *flags, "-c", "profile.c",
                        str(SRC / "Platform/std3D_modern.c")], cwd=work, check=True, timeout=60)
        exe = work / ("profile.exe" if os.name == "nt" else "profile")
        subprocess.run([find_compiler(args.cxx), "-std=c++17", *flags, "-I",
                        str(SRC.parent / "3rdparty/json/single_include"), "profile.o", "std3D_modern.o",
                        str(SRC / "General/stdJSON.cpp"), "-o", str(exe)], cwd=work, check=True, timeout=120)
        env = {k: v for k, v in os.environ.items() if not k.startswith("OPENJKDF2_")}
        subprocess.run([str(exe)], cwd=work, check=True, env=env, timeout=30)


if __name__ == "__main__":
    main()
