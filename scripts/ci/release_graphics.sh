#!/usr/bin/env bash
# External, pinned build inputs for the two release jobs. No game data.
set -euo pipefail
case "$1" in windows|linux) ;; *) exit 2 ;; esac
root="$RUNNER_TEMP/release-graphics"
mkdir -p "$root/khronos"
cd "$root"
fetch() {
    curl -fsSL --proto '=https' --retry 3 --max-time 180 "$1" -o "$2"
    printf '%s  %s\n' "$3" "$2" | sha256sum -c -
}
# Vulkan-Headers v1.4.341. Older headers may lack VK_AMD_anti_lag.
vk=b5c8f996196ba4aa6d8f97e52b5d3b6e70f7e4e2
fetch "https://codeload.github.com/KhronosGroup/Vulkan-Headers/tar.gz/$vk" headers.tar.gz \
    7937d8ec21785736436d9ff52564db7d55992070b5ac98324472cce6e425a7ba
tar -xzf headers.tar.gz -C khronos --strip-components=1 \
    "Vulkan-Headers-$vk/include" "Vulkan-Headers-$vk/LICENSE.md" "Vulkan-Headers-$vk/LICENSES"
echo "VULKAN_SDK=$root/khronos" >> "$GITHUB_ENV"
printf 'Vulkan-Headers v1.4.341 %s\n' "$vk" > GRAPHICS_BUILD.txt
glslc --version >> GRAPHICS_BUILD.txt
if [[ "$1" == windows ]]; then
    # AMD FidelityFX SDK 2.4.0. Only the upscaler is distributed.
    amd=7539ae8b6568ad29ed78a753404351daf3b5cca7
    printf 'AMD FidelityFX 2.4.0 %s\n' "$amd" >> GRAPHICS_BUILD.txt
    while read -r digest file; do
        mkdir -p "ffx/$(dirname "$file")"
        fetch "https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/$amd/Kits/FidelityFX/$file" \
            "ffx/$file" "$digest"
        printf '%s  %s\n' "$digest" "$file" >> GRAPHICS_BUILD.txt
    done <<'FILES'
4d9dcf243ef5efbf03340a02f16b51a22053243a22e8a9a0b3ce91c26982b4bf  api/include/ffx_api.h
53f07c113a9ba493f297656e4481b6539aed0afc9f3cc8da682aa477d270c46c  api/include/ffx_api_types.h
09ac1855bc4c2f711243d6982909385072ca3f8d30db44d1a82ee5bd637832ad  api/include/vk/ffx_api_vk.h
13091e7fe5fd9c82b1fb7c044b9f08f664d9653f599d2ea500738709236fca4d  upscalers/include/ffx_upscale.h
38a56a01fb3565c0757d9f5c1e4e69de4b65e5f2e5769b323b200dc1f142bab9  signedbin/amd_fidelityfx_loader_vk.dll
4a7e895af6e0b615d40a84d59eb8c2b1054ad91cdd0c739567940270d51bdab7  signedbin/amd_fidelityfx_upscaler_vk.dll
32357259b965d6a8001e9e508ba60eda6034027c5923a7d226ffbaff813c2bfb  docs/license.md
FILES
fi
