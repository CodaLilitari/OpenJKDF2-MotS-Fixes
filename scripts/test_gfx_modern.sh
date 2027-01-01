#!/usr/bin/env bash
# OpenJKDF2 Modern Graphics Phases 1-3 Reproducible Verification Harness
# SPDX-License-Identifier: 0BSD
#
# Usage:
#   scripts/test_gfx_modern.sh [--unit] [--egl] [--spirv] [--vulkan] [--linux-build]
#                              [--win64-build] [--win64-probe] [--regressions] [--audit] [--all]
# Default (no flags): --unit --egl --spirv --vulkan --audit

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_LINUX="${OPENJKDF2_GFX_BUILD_LINUX:-${REPO_ROOT}/../openjkdf2-gfx-build}"
BUILD_WIN64="${OPENJKDF2_GFX_BUILD_WIN64:-${REPO_ROOT}/../openjkdf2-gfx-build-win64}"
WORK_DIR="${OPENJKDF2_GFX_TEST_TMP:-$(mktemp -d -t openjkdf2-gfx-test-XXXXXX)}"
mkdir -p "$WORK_DIR"
CC_BIN="${CC:-clang}"
CXX_BIN="${CXX:-clang++}"

# Explicit scope also covers committed files and worktrees without a local main.
# Avoid scanning the entire checkout or trusting an empty Git status as evidence.
GFX_ENGINE=(
    src/Engine/sithRender.c src/Gameplay/jkSaber.c src/Main/{Main,jkMain}.c
    src/Platform/GL/{gl_modern_pbr,gl_modern_post,std3D}.c src/Platform/GL/jkgm.cpp
    src/Platform/SDL2/jkGUIDisplay.c src/Platform/std3D_{modern,scene}.c
    src/Platform/Vulkan/vk_{backend,dispatch,pathtrace,rt,textures,upscalers}.c
    src/Raster/rdCache.c src/World/jkPlayer.c
)

RUN_UNIT=0
RUN_EGL=0
RUN_SPIRV=0
RUN_VULKAN=0
RUN_LINUX_BUILD=0
RUN_WIN64_BUILD=0
RUN_WIN64_PROBE=0
RUN_REGRESSIONS=0
RUN_AUDIT=0

if [ $# -eq 0 ]; then
    RUN_UNIT=1
    RUN_EGL=1
    RUN_SPIRV=1
    RUN_VULKAN=1
    RUN_AUDIT=1
else
    while [ $# -gt 0 ]; do
        case "$1" in
            --unit)        RUN_UNIT=1 ;;
            --egl)         RUN_EGL=1 ;;
            --spirv)       RUN_SPIRV=1 ;;
            --vulkan)      RUN_VULKAN=1 ;;
            --linux-build) RUN_LINUX_BUILD=1 ;;
            --win64-build) RUN_WIN64_BUILD=1 ;;
            --win64-probe) RUN_WIN64_PROBE=1 ;;
            --regressions) RUN_REGRESSIONS=1 ;;
            --audit)       RUN_AUDIT=1 ;;
            --all)
                RUN_UNIT=1; RUN_EGL=1; RUN_SPIRV=1; RUN_VULKAN=1
                RUN_LINUX_BUILD=1; RUN_WIN64_BUILD=1; RUN_WIN64_PROBE=1
                RUN_REGRESSIONS=1; RUN_AUDIT=1
                ;;
            *)
                echo "Unknown option: $1" >&2
                exit 2
                ;;
        esac
        shift
    done
fi

cleanup() {
    if [ -z "${OPENJKDF2_GFX_TEST_TMP:-}" ] && [ -d "$WORK_DIR" ]; then
        rm -rf "$WORK_DIR"
    fi
}
trap cleanup EXIT

section() {
    echo ""
    echo "================================================================"
    echo " $1"
    echo "================================================================"
}

# 1. Phase 1 & 2 Unit Tests with ASan + UBSan
if [ "$RUN_UNIT" -eq 1 ]; then
    section "1. Phase 1 & 2 Unit Tests (C11 + ASan + UBSan)"
    # Exercise the same scene material cache as the desktop game under both sanitizers.
    "$CC_BIN" -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -DQOL_IMPROVEMENTS \
        -I"$REPO_ROOT/src" \
        "$REPO_ROOT/tests/gfx_modern_tests.c" \
        "$REPO_ROOT/src/Platform/std3D_modern.c" \
        "$REPO_ROOT/src/Platform/std3D_scene.c" \
        -lm -o "$WORK_DIR/gfx_modern_tests_asan"
    ASAN_OPTIONS=detect_leaks=1 "$WORK_DIR/gfx_modern_tests_asan"
fi

# 2. Surfaceless EGL OpenGL Shader & FBO/AF/8-bit Verification
if [ "$RUN_EGL" -eq 1 ]; then
    section "2. Phase 1 & 2 Surfaceless Mesa EGL OpenGL Shader + GL Error Audit"
    "$CC_BIN" -std=c11 -O1 -g -Wall -Wextra -Werror -DGFX_TEST_ENABLE_EGL \
        -I"$REPO_ROOT/src" \
        "$REPO_ROOT/tests/gfx_modern_tests.c" \
        "$REPO_ROOT/src/Platform/std3D_modern.c" \
        "$REPO_ROOT/src/Platform/std3D_scene.c" \
        -lEGL -lGL -lm -o "$WORK_DIR/gfx_modern_tests_egl"
    GFX_TEST_REQUIRE_PHASE2_SHADERS=1 "$WORK_DIR/gfx_modern_tests_egl" \
        --shader-dir "$REPO_ROOT/resource/shaders"
fi

# 3. Phase 3 Vulkan GLSL -> SPIR-V 1.6 Compilation Audit
if [ "$RUN_SPIRV" -eq 1 ]; then
    section "3. Phase 3 Vulkan SPIR-V 1.6 Shader Compilation (glslc)"
    VK_SHADER_DIR="$REPO_ROOT/resource/shaders/vulkan"
    if [ ! -d "$VK_SHADER_DIR" ]; then
        echo "[FAIL] Missing $VK_SHADER_DIR" >&2
        exit 1
    fi
    mkdir -p "$WORK_DIR/spv"
    SPV_COUNT=0
    for src in "$VK_SHADER_DIR"/*.glsl; do
        [ -f "$src" ] || continue
        base="$(basename "$src")"
        stage=""
        case "$base" in
            *.vert.glsl) stage="vert" ;;
            *.frag.glsl) stage="frag" ;;
            *.comp.glsl) stage="comp" ;;
            *.rgen.glsl) stage="rgen" ;;
            *.rchit.glsl) stage="rchit" ;;
            *.rmiss.glsl) stage="rmiss" ;;
            *) echo "[FAIL] Unknown Vulkan shader stage for $base" >&2; exit 1 ;;
        esac
        out_spv="$WORK_DIR/spv/${base%.glsl}.spv"
        glslc --target-env=vulkan1.3 --target-spv=spv1.6 -O -Werror \
            "-fshader-stage=$stage" "$src" -o "$out_spv"
        sz=$(stat -c%s "$out_spv")
        echo "  [OK] $base -> ${base%.glsl}.spv ($sz bytes)"
        SPV_COUNT=$((SPV_COUNT + 1))
        case "$base" in
            gbuffer.frag.glsl|rt_hybrid.comp.glsl|pathtrace.comp.glsl)
                glslc --target-env=vulkan1.3 --target-spv=spv1.6 -O -Werror -DOJ_NATIVE_TEXTURES=1 \
                    "-fshader-stage=$stage" "$src" -o "$WORK_DIR/spv/${base%.glsl}.native.spv"
                SPV_COUNT=$((SPV_COUNT + 1)) ;;
        esac
        if [ "$base" = gbuffer.frag.glsl ]; then
            for variant in glow_frag glow_frag_native; do
                args=(-DOJ_GLOW_PASS=1)
                if [ "$variant" = glow_frag_native ]; then args+=(-DOJ_NATIVE_TEXTURES=1); fi
                glslc --target-env=vulkan1.3 --target-spv=spv1.6 -O -Werror "${args[@]}" \
                    -fshader-stage=frag "$src" -o "$WORK_DIR/spv/$variant.spv"
                SPV_COUNT=$((SPV_COUNT + 1))
            done
        fi
    done
    if [ "$SPV_COUNT" -lt 14 ]; then
        echo "[FAIL] Expected at least 14 Vulkan shader variants, found $SPV_COUNT" >&2
        exit 1
    fi
    echo "[PASS] Compiled $SPV_COUNT Vulkan shaders to SPIR-V 1.6 with 0 warnings/errors"
fi

# 4. Phase 3 Vulkan Headless Lavapipe RT/PT/Upscaler Integration Test
if [ "$RUN_VULKAN" -eq 1 ]; then
    section "4. Phase 3 Vulkan Headless Lavapipe RT/PT/Upscaler Verification"
    VK_DIR="$REPO_ROOT/src/Platform/Vulkan"
    SPV_HDR="$WORK_DIR/generated/vk_shaders_spv.h"
    mkdir -p "$WORK_DIR/generated"

    # Generate vk_shaders_spv.h from compiled SPIR-V (mirrors cmake_modules/plat_vulkan.cmake)
    mkdir -p "$WORK_DIR/spv"
    python3 - "$REPO_ROOT/resource/shaders/vulkan" "$WORK_DIR/spv" "$SPV_HDR" << 'PYEOF'
import os, struct, subprocess, sys
src_dir, spv_dir, hdr_path = sys.argv[1], sys.argv[2], sys.argv[3]
specs = [
    ("gbuffer.vert.glsl", "vert", "gbuffer_vert"),
    ("gbuffer.frag.glsl", "frag", "gbuffer_frag"),
    ("gbuffer.frag.glsl", "frag", "gbuffer_frag_native"),
    ("gbuffer.frag.glsl", "frag", "glow_frag"),
    ("gbuffer.frag.glsl", "frag", "glow_frag_native"),
    ("rt_hybrid.comp.glsl", "comp", "rt_hybrid_comp"),
    ("rt_hybrid.comp.glsl", "comp", "rt_hybrid_comp_native"),
    ("pathtrace.comp.glsl", "comp", "pathtrace_comp"),
    ("pathtrace.comp.glsl", "comp", "pathtrace_comp_native"),
    ("svgf_temporal.comp.glsl", "comp", "svgf_temporal_comp"),
    ("svgf_atrous.comp.glsl", "comp", "svgf_atrous_comp"),
    ("cas_tonemap.comp.glsl", "comp", "cas_tonemap_comp"),
    ("ui_overlay.vert.glsl", "vert", "ui_overlay_vert"),
    ("ui_overlay.frag.glsl", "frag", "ui_overlay_frag"),
]
lines = [
    "/* Generated by scripts/test_gfx_modern.sh */",
    "#ifndef OPENJKDF2_VK_SHADERS_SPV_H",
    "#define OPENJKDF2_VK_SHADERS_SPV_H",
    "#include <stddef.h>",
    "#include <stdint.h>",
    "",
]
for fname, stage, sym in specs:
    src = os.path.join(src_dir, fname)
    native = sym.endswith("_native")
    glow = sym.startswith("glow_")
    dst = os.path.join(spv_dir, sym + ".spv" if native or glow else fname.replace(".glsl", ".spv"))
    defines = ["-DOJ_NATIVE_TEXTURES=1"] if native else []
    if glow: defines.append("-DOJ_GLOW_PASS=1")
    subprocess.run(["glslc", "--target-env=vulkan1.3", "--target-spv=spv1.6", "-O",
                    *defines, f"-fshader-stage={stage}", src, "-o", dst], check=True)
    data = open(dst, "rb").read()
    words = struct.unpack("<" + "I" * (len(data) // 4), data)
    lines.append(f"static const uint32_t vk_spv_{sym}[{len(words)}] = {{")
    for i in range(0, len(words), 8):
        lines.append("    " + ", ".join(f"0x{w:08x}u" for w in words[i:i+8]) + ",")
    lines.append("};")
    lines.append(f"static const size_t vk_spv_{sym}_size = {len(data)}u;")
    lines.append("")
lines.append("#endif")
with open(hdr_path, "w", encoding="utf-8") as f:
    f.write("\n".join(lines) + "\n")
PYEOF

    "$CC_BIN" -std=c11 -O1 -g -Wall -Wextra -Werror \
        -DGFX_TEST_ENABLE_VULKAN -DOPENJKDF2_VULKAN_BACKEND=1 -DVK_NO_PROTOTYPES \
        -I"$REPO_ROOT/src" -I"$WORK_DIR/generated" \
        "$REPO_ROOT/tests/gfx_modern_tests.c" \
        "$REPO_ROOT/src/Platform/std3D_modern.c" \
        "$REPO_ROOT/src/Platform/std3D_scene.c" \
        "$VK_DIR/vk_backend.c" \
        "$VK_DIR/vk_upscalers.c" \
        "$VK_DIR/vk_rt.c" \
        "$VK_DIR/vk_textures.c" \
        "$VK_DIR/vk_pathtrace.c" \
        "$VK_DIR/vk_dispatch.c" \
        -ldl -lpthread -lm -o "$WORK_DIR/gfx_modern_tests_vk"

    VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json "$WORK_DIR/gfx_modern_tests_vk"
fi

# 5. Full Linux Ninja/Clang Build + WCS ABI Symbol Audit
if [ "$RUN_LINUX_BUILD" -eq 1 ]; then
    section "5. Linux x64 GL+Vulkan Build & glibc wcs* ABI Audit"
    mkdir -p "$BUILD_LINUX"
    OPENJKDF2_RELEASE_COMMIT="$(timeout 10 git -C "$REPO_ROOT" rev-parse HEAD)" \
    OPENJKDF2_RELEASE_COMMIT_SHORT="$(timeout 10 git -C "$REPO_ROOT" rev-parse --short=8 HEAD)" \
    TARGET_BUILD_TESTS=1 \
    cmake -S "$REPO_ROOT" -B "$BUILD_LINUX" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_COMPILER="$CC_BIN" \
        -DCMAKE_CXX_COMPILER="$CXX_BIN" \
        -DOPENJKDF2_ENABLE_VULKAN=ON
    cmake --build "$BUILD_LINUX" --target openjkdf2 -j "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"

    echo "Checking graphics engine objects for glibc 4-byte wcs* imports..."
    WCS_HITS=""
    checked=0
    for src_rel in "${GFX_ENGINE[@]}"; do
        obj="$BUILD_LINUX/CMakeFiles/sith_engine.dir/${src_rel}.o"
        [ -f "$obj" ] || continue
        checked=$((checked + 1))
        symbols="$(nm -u "$obj")"
        hit="$(printf '%s\n' "$symbols" | grep -E '\b(wcslen|wcscpy|wcsncpy|wcscat|wcsncat|wcscmp|wcsncmp|wcschr|wcsrchr|wcsstr|swprintf|vswprintf)\b' || true)"
        if [ -n "$hit" ]; then
            WCS_HITS="${WCS_HITS}${src_rel}: ${hit}\n"
        fi
    done
    if [ -n "$WCS_HITS" ]; then
        echo "[FAIL] Found forbidden glibc 4-byte wcs* undefined symbols in touched engine objects:" >&2
        printf "%b" "$WCS_HITS" >&2
        exit 1
    fi
    if [ "$checked" -eq 0 ]; then
        echo "[FAIL] No graphics engine objects found" >&2
        exit 1
    fi
    echo "[PASS] ENGINE_WCS_UNDEF=0 in $checked graphics engine objects"
fi

# 6. MinGW Win64 Cross-Compile
if [ "$RUN_WIN64_BUILD" -eq 1 ]; then
    section "6. MinGW Win64 Cross-Compile (GL + Vulkan)"
    mkdir -p "$BUILD_WIN64"
    OPENJKDF2_RELEASE_COMMIT="$(timeout 10 git -C "$REPO_ROOT" rev-parse HEAD)" \
    OPENJKDF2_RELEASE_COMMIT_SHORT="$(timeout 10 git -C "$REPO_ROOT" rev-parse --short=8 HEAD)" \
    cmake -S "$REPO_ROOT" -B "$BUILD_WIN64" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        --toolchain "$REPO_ROOT/cmake_modules/toolchain_mingw.cmake" \
        -DOPENJKDF2_ENABLE_VULKAN=ON
    cmake --build "$BUILD_WIN64" --target openjkdf2-64 -j "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
    ls -lh "$BUILD_WIN64/openjkdf2-64.exe"
fi

# 7. Read-Only Win64 RTX 5070 Ti Hardware Vulkan Probe (WSL interop)
if [ "$RUN_WIN64_PROBE" -eq 1 ]; then
    section "7. Win64 Real Silicon Vulkan Hardware Probe (WSL Interop)"
    if [ -x /mnt/c/Windows/System32/cmd.exe ] && [ -f /mnt/c/Windows/System32/vulkan-1.dll ]; then
        mkdir -p "$WORK_DIR/vk_headers"
        cp -r /usr/include/vulkan "$WORK_DIR/vk_headers/"
        [ -d /usr/include/vk_video ] && cp -r /usr/include/vk_video "$WORK_DIR/vk_headers/"
        cat > "$WORK_DIR/vk_hw_probe.c" << 'CEOF'
#include <stdio.h>
#include <string.h>
#include "Platform/Vulkan/vk_backend.h"
int main(void) {
    vk_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    vk_init_params_t p;
    memset(&p, 0, sizeof(p));
    p.width = 64; p.height = 64; p.headless = 1;
    p.requestedHdrMode = VK_HDR_MODE_HDR10_ST2084;
    p.paperWhiteNits = 200.0f; p.peakNits = 1000.0f;
    if (!vk_backend_init(&ctx, &p)) {
        fprintf(stderr, "vk_backend_init failed: %s\n", ctx.lastError);
        return 1;
    }
    printf("WIN64_VK_DEVICE=%s\n", ctx.caps.deviceName);
    printf("VENDOR=0x%04x DEVICE=0x%04x ARCH=%d API=%u.%u.%u\n",
           ctx.caps.vendorId, ctx.caps.deviceId, (int)ctx.caps.arch,
           VK_API_VERSION_MAJOR(ctx.caps.apiVersion),
           VK_API_VERSION_MINOR(ctx.caps.apiVersion),
           VK_API_VERSION_PATCH(ctx.caps.apiVersion));
    printf("RT_AS=%d RT_QUERY=%d RT_PIPE=%d OMM=%d SER=%d REFLEX=%d ANTILAG=%d HDR_META=%d COLORSPACE=%d\n",
           ctx.caps.hasAccelStruct, ctx.caps.hasRayQuery, ctx.caps.hasRayTracingPipeline,
           ctx.caps.hasOpacityMicromap, ctx.caps.hasSER,
           ctx.caps.hasNvLowLatency2, ctx.caps.hasAmdAntiLag,
           ctx.caps.hasHdrMetadata, ctx.caps.hasSwapchainColorspace);
    vk_backend_shutdown(&ctx);
    return 0;
}
CEOF
        x86_64-w64-mingw32-gcc -O2 -Wall -Wextra \
            -DVK_NO_PROTOTYPES -DVK_USE_PLATFORM_WIN32_KHR \
            -I"$REPO_ROOT/src" -I"$WORK_DIR/vk_headers" \
            "$WORK_DIR/vk_hw_probe.c" "$REPO_ROOT/src/Platform/Vulkan/vk_backend.c" \
            -o "$WORK_DIR/vk_hw_probe.exe"
        TMP_WIN="/mnt/c/Windows/Temp/openjkdf2_vk_hw_probe_$$.exe"
        cp "$WORK_DIR/vk_hw_probe.exe" "$TMP_WIN"
        timeout 15 "$TMP_WIN"
        rm -f "$TMP_WIN"
    else
        echo "[SKIP] WSL Windows interop / vulkan-1.dll unavailable on this host"
    fi
fi

# 8. Existing OpenJKDF2 Host Regression Suite
if [ "$RUN_REGRESSIONS" -eq 1 ]; then
    section "8. Existing OpenJKDF2 Host Regressions (src/Tests/run_host_regressions.py)"
    python3 "$REPO_ROOT/src/Tests/run_host_regressions.py" run \
        --output "$WORK_DIR/host_regressions"
fi

# 9. Targeted text search only. This does not certify licensing or provenance.
if [ "$RUN_AUDIT" -eq 1 ]; then
    section "9. Graphics source notice checks"
    BAD_LIC=0
    GFX_FILES=(
        "${GFX_ENGINE[@]}" CMakeLists.txt cmake_modules/{config_platform_deps,plat_vulkan}.cmake
        src/Engine/sithRender.h src/Gameplay/jkSaber.h src/World/jkPlayer.h src/Platform/SDL2/jkGraphicsOptions.h
        src/Platform/GL/{gl_modern_pbr,gl_modern_post,jkgm,jkgm_atlas}.h src/Platform/std3D_{modern,scene}.h
        src/Platform/Vulkan/vk_{backend,dispatch,pathtrace,rt,textures,upscalers}.h
        tests/{gfx_modern_tests,gl_pbr_draw,gl_scene_history}.c
        resource/shaders/{bloom_down,bloom_up,cas,default,gtao_blur,gtao,smaa,ssgi,ssr,taa,texfbo}_f.glsl
        resource/shaders/{modern_world,shadow_depth}_{v,f}.glsl
        resource/shaders/vulkan/{direct_lighting,material_textures}.inc resource/shaders/vulkan/{cas_tonemap,pathtrace,rt_hybrid,svgf_atrous,svgf_temporal}.comp.glsl
        resource/shaders/vulkan/{gbuffer,ui_overlay}.{vert,frag}.glsl
    )
    for f in "${GFX_FILES[@]}"; do
        if [ ! -r "$REPO_ROOT/$f" ]; then
            echo "[FAIL] Missing or unreadable graphics source $f" >&2
            exit 1
        fi
        if grep -inE 'GNU General Public License|GPLv[23]|LGPL|NVIDIA CORPORATION.*All rights reserved|Proprietary and Confidential' "$REPO_ROOT/$f"; then
            echo "[FAIL] Forbidden license / proprietary header text in $f" >&2
            BAD_LIC=1
        elif [ "$?" -ne 1 ]; then
            echo "[FAIL] Unable to scan $f" >&2
            exit 1
        fi
    done
    if [ "$BAD_LIC" -ne 0 ]; then
        exit 1
    fi
    echo "[PASS] No matching notices in ${#GFX_FILES[@]} graphics files"
fi

echo ""
echo "[ALL REQUESTED CHECKS PASSED]"
