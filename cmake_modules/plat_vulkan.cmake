# OpenJKDF2 Phase 3 Optional Vulkan 1.3/1.4 + Ray Tracing / Path Tracing Backend
# Strictly 0BSD core: runtime-loaded Vulkan (VK_NO_PROTOTYPES), optional SDK opt-in
# toggles for NVIDIA Streamline and AMD FidelityFX (default OFF -> 0BSD dynamic loader
# + built-in SVGF/TAA/CAS compute fallback).

option(OPENJKDF2_ENABLE_VULKAN "Build optional Vulkan 1.3/1.4 hardware ray-traced renderer backend" ON)
option(OPENJKDF2_ENABLE_STREAMLINE "Reserved for future native Vulkan presentation support" OFF)
set(OPENJKDF2_STREAMLINE_SDK_DIR "" CACHE PATH "Optional path to NVIDIA Streamline SDK root (only used when OPENJKDF2_ENABLE_STREAMLINE=ON)")
option(OPENJKDF2_ENABLE_FIDELITYFX "Enable the optional Windows Vulkan FidelityFX adapter" OFF)
set(OPENJKDF2_FIDELITYFX_SDK_DIR "" CACHE PATH "Optional path to AMD FidelityFX SDK root (only used when OPENJKDF2_ENABLE_FIDELITYFX=ON)")

# Guard: ensure the vulkan shader subdirectory is never passed to globals.c.cog's
# text resource embedder even if a caller globbed resource/shaders/*.
if(DEFINED EMBEDDED_RESOURCES)
    list(REMOVE_ITEM EMBEDDED_RESOURCES "${PROJECT_SOURCE_DIR}/resource/shaders/vulkan")
endif()

# Desktop targets that can load Vulkan at runtime (Linux, Win64, macOS/MoltenVK).
set(_OPENJKDF2_VK_TARGET_SUPPORTED FALSE)
if((TARGET_LINUX OR TARGET_WIN32 OR TARGET_MACOS)
   AND NOT TARGET_TWL
   AND NOT TARGET_DREAMCAST
   AND NOT PLAT_WASM
   AND NOT TARGET_HOOKS
   AND NOT TARGET_IOS
   AND NOT TARGET_ANDROID
   AND NOT PLAT_MINGW_X86_32)
    set(_OPENJKDF2_VK_TARGET_SUPPORTED TRUE)
endif()

set(OPENJKDF2_HAS_VULKAN FALSE)
set(OPENJKDF2_VK_SPV_HEADER "")
set(OPENJKDF2_VK_SHADER_TARGET "")

if(OPENJKDF2_ENABLE_VULKAN AND _OPENJKDF2_VK_TARGET_SUPPORTED)
    # Locate Khronos Vulkan C headers (pure C headers, no link-time libvulkan needed
    # because vk_backend.c defines VK_NO_PROTOTYPES and loads libvulkan.so.1 / vulkan-1.dll dynamically).
    set(_OPENJKDF2_VK_INC "")
    if(DEFINED ENV{VULKAN_SDK} AND EXISTS "$ENV{VULKAN_SDK}/include/vulkan/vulkan.h")
        set(_OPENJKDF2_VK_INC "$ENV{VULKAN_SDK}/include")
    elseif(CMAKE_CROSSCOMPILING AND PLAT_MINGW_X86_64)
        # Check target MinGW sysroot only (never add host /usr/include to MinGW);
        # otherwise stage ONLY Khronos vulkan/ and vk_video/ headers into the build tree.
        if(DEFINED _OPENJKDF2_MINGW_VK_INC AND "${_OPENJKDF2_MINGW_VK_INC}" STREQUAL "/usr/include")
            unset(_OPENJKDF2_MINGW_VK_INC CACHE)
        endif()
        find_path(_OPENJKDF2_MINGW_VK_INC vulkan/vulkan.h
            PATHS /usr/x86_64-w64-mingw32/include /usr/share/mingw-w64/include
            NO_DEFAULT_PATH
        )
        if(_OPENJKDF2_MINGW_VK_INC AND NOT "${_OPENJKDF2_MINGW_VK_INC}" STREQUAL "/usr/include")
            set(_OPENJKDF2_VK_INC "${_OPENJKDF2_MINGW_VK_INC}")
        elseif(EXISTS "/usr/include/vulkan/vulkan.h")
            set(_OPENJKDF2_STAGED_VK "${CMAKE_CURRENT_BINARY_DIR}/generated/vk_headers")
            file(MAKE_DIRECTORY "${_OPENJKDF2_STAGED_VK}")
            file(COPY "/usr/include/vulkan" DESTINATION "${_OPENJKDF2_STAGED_VK}")
            if(EXISTS "/usr/include/vk_video")
                file(COPY "/usr/include/vk_video" DESTINATION "${_OPENJKDF2_STAGED_VK}")
            endif()
            set(_OPENJKDF2_VK_INC "${_OPENJKDF2_STAGED_VK}")
        endif()
    else()
        find_path(_OPENJKDF2_HOST_VK_INC vulkan/vulkan.h
            HINTS /usr/include /usr/local/include /opt/homebrew/include
        )
        if(_OPENJKDF2_HOST_VK_INC)
            set(_OPENJKDF2_VK_INC "${_OPENJKDF2_HOST_VK_INC}")
        endif()
    endif()

    find_program(OPENJKDF2_GLSLC glslc
        HINTS
            "$ENV{VULKAN_SDK}/bin"
            /usr/bin
            /usr/local/bin
            /opt/homebrew/bin
    )

    if(_OPENJKDF2_VK_INC AND OPENJKDF2_GLSLC)
        set(OPENJKDF2_HAS_VULKAN TRUE)
        message(STATUS "OpenJKDF2 Vulkan 1.3/1.4 backend: ENABLED (headers: ${_OPENJKDF2_VK_INC}, glslc: ${OPENJKDF2_GLSLC})")

        include_directories(${_OPENJKDF2_VK_INC})
        include_directories(${CMAKE_CURRENT_BINARY_DIR}/generated)

        add_compile_definitions(
            OPENJKDF2_VULKAN_BACKEND=1
            VK_NO_PROTOTYPES
        )
        if(TARGET_WIN32)
            add_compile_definitions(VK_USE_PLATFORM_WIN32_KHR)
        endif()

        # Optional proprietary SDK compile-time opt-in (strictly OFF by default).
        if(OPENJKDF2_ENABLE_STREAMLINE)
            message(WARNING "Streamline requires native Vulkan presentation. This build uses the offscreen bridge and cannot activate DLSS.")
        endif()

        if(OPENJKDF2_ENABLE_FIDELITYFX)
            if(NOT TARGET_WIN32 OR NOT EXISTS "${OPENJKDF2_FIDELITYFX_SDK_DIR}/api/include/vk/ffx_api_vk.h"
               OR NOT EXISTS "${OPENJKDF2_FIDELITYFX_SDK_DIR}/upscalers/include/ffx_upscale.h")
                message(FATAL_ERROR "FidelityFX requires Win64 and OPENJKDF2_FIDELITYFX_SDK_DIR pointing to Kits/FidelityFX (SDK 2.4)")
            endif()
            include_directories("${OPENJKDF2_FIDELITYFX_SDK_DIR}")
            add_compile_definitions(OPENJKDF2_FFX=1)
            message(STATUS "OpenJKDF2 optional FidelityFX Vulkan upscaling enabled")
        endif()

        # Compile all Vulkan GLSL shaders -> SPIR-V 1.6 (Vulkan 1.3) and generate an
        # aligned uint32_t C header (generated/vk_shaders_spv.h) for zero-file-dependency loading.
        set(_OPENJKDF2_VK_SHADER_SRC_DIR "${PROJECT_SOURCE_DIR}/resource/shaders/vulkan")
        set(_OPENJKDF2_VK_SPV_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders/vulkan")
        file(MAKE_DIRECTORY "${_OPENJKDF2_VK_SPV_OUT_DIR}")
        file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")

        set(_OPENJKDF2_VK_SHADERS
            "gbuffer.vert.glsl:vert:gbuffer_vert"
            "gbuffer.frag.glsl:frag:gbuffer_frag"
            "gbuffer.frag.glsl:frag:gbuffer_frag_native"
            "gbuffer.frag.glsl:frag:glow_frag"
            "gbuffer.frag.glsl:frag:glow_frag_native"
            "rt_hybrid.comp.glsl:comp:rt_hybrid_comp"
            "rt_hybrid.comp.glsl:comp:rt_hybrid_comp_native"
            "pathtrace.comp.glsl:comp:pathtrace_comp"
            "pathtrace.comp.glsl:comp:pathtrace_comp_native"
            "svgf_temporal.comp.glsl:comp:svgf_temporal_comp"
            "svgf_atrous.comp.glsl:comp:svgf_atrous_comp"
            "cas_tonemap.comp.glsl:comp:cas_tonemap_comp"
            "ui_overlay.vert.glsl:vert:ui_overlay_vert"
            "ui_overlay.frag.glsl:frag:ui_overlay_frag"
        )

        set(_OPENJKDF2_VK_SPV_OUTPUTS "")
        set(_OPENJKDF2_VK_EMBED_ARGS "")

        foreach(_spec IN LISTS _OPENJKDF2_VK_SHADERS)
            string(REPLACE ":" ";" _parts "${_spec}")
            list(GET _parts 0 _fname)
            list(GET _parts 1 _stage)
            list(GET _parts 2 _sym)

            set(_src "${_OPENJKDF2_VK_SHADER_SRC_DIR}/${_fname}")
            string(REGEX REPLACE "\\.glsl$" ".spv" _spv_name "${_fname}")
            set(_shader_defines "")
            if(_sym MATCHES "_native$")
                list(APPEND _shader_defines "-DOJ_NATIVE_TEXTURES=1")
            endif()
            if(_sym MATCHES "^glow_")
                list(APPEND _shader_defines "-DOJ_GLOW_PASS=1")
            endif()
            if(_shader_defines)
                set(_spv_name "${_sym}.spv")
            endif()
            set(_dst "${_OPENJKDF2_VK_SPV_OUT_DIR}/${_spv_name}")

            add_custom_command(
                OUTPUT "${_dst}"
                COMMAND "${OPENJKDF2_GLSLC}"
                    --target-env=vulkan1.3
                    --target-spv=spv1.6
                    -O
                    ${_shader_defines}
                    "-fshader-stage=${_stage}"
                    "${_src}"
                    -o "${_dst}"
                DEPENDS "${_src}" "${_OPENJKDF2_VK_SHADER_SRC_DIR}/direct_lighting.inc"
                        "${_OPENJKDF2_VK_SHADER_SRC_DIR}/material_textures.inc"
                COMMENT "Compiling Vulkan SPIR-V 1.6 shader ${_sym}"
                VERBATIM
            )
            list(APPEND _OPENJKDF2_VK_SPV_OUTPUTS "${_dst}")
            list(APPEND _OPENJKDF2_VK_EMBED_ARGS "${_sym}=${_dst}")
        endforeach()

        set(_OPENJKDF2_EMBED_PY "${CMAKE_CURRENT_BINARY_DIR}/generated/embed_vk_spv.py")
        file(WRITE "${_OPENJKDF2_EMBED_PY}"
"import struct, sys\n"
"out_path = sys.argv[1]\n"
"entries = [a.split('=', 1) for a in sys.argv[2:]]\n"
"lines = [\n"
"    '/* Auto-generated by cmake_modules/plat_vulkan.cmake - do not edit */',\n"
"    '#ifndef OPENJKDF2_VK_SHADERS_SPV_H',\n"
"    '#define OPENJKDF2_VK_SHADERS_SPV_H',\n"
"    '#include <stddef.h>',\n"
"    '#include <stdint.h>',\n"
"    ''\n"
"]\n"
"for sym, spv_path in entries:\n"
"    data = open(spv_path, 'rb').read()\n"
"    assert len(data) % 4 == 0 and len(data) > 0, f'Invalid SPIR-V size for {spv_path}'\n"
"    words = struct.unpack('<' + 'I' * (len(data) // 4), data)\n"
"    lines.append(f'static const uint32_t vk_spv_{sym}[{len(words)}] = {{')\n"
"    for i in range(0, len(words), 8):\n"
"        chunk = ', '.join(f'0x{w:08x}u' for w in words[i:i+8])\n"
"        lines.append('    ' + chunk + ',')\n"
"    lines.append('};')\n"
"    lines.append(f'static const size_t vk_spv_{sym}_size = {len(data)}u;')\n"
"    lines.append('')\n"
"lines.append('#endif /* OPENJKDF2_VK_SHADERS_SPV_H */')\n"
"with open(out_path, 'w', encoding='utf-8') as f:\n"
"    f.write('\\n'.join(lines) + '\\n')\n"
        )

        find_program(OPENJKDF2_VK_PYTHON NAMES python3 python REQUIRED)
        set(OPENJKDF2_VK_SPV_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/vk_shaders_spv.h")
        add_custom_command(
            OUTPUT "${OPENJKDF2_VK_SPV_HEADER}"
            COMMAND "${OPENJKDF2_VK_PYTHON}" "${_OPENJKDF2_EMBED_PY}" "${OPENJKDF2_VK_SPV_HEADER}" ${_OPENJKDF2_VK_EMBED_ARGS}
            DEPENDS ${_OPENJKDF2_VK_SPV_OUTPUTS} "${_OPENJKDF2_EMBED_PY}"
            COMMENT "Generating embedded Vulkan SPIR-V header vk_shaders_spv.h"
            VERBATIM
        )

        add_custom_target(openjkdf2_vulkan_shaders DEPENDS "${OPENJKDF2_VK_SPV_HEADER}" ${_OPENJKDF2_VK_SPV_OUTPUTS})
        set(OPENJKDF2_VK_SHADER_TARGET openjkdf2_vulkan_shaders)

        set(OPENJKDF2_VK_SRCS
            "${PROJECT_SOURCE_DIR}/src/Platform/Vulkan/vk_backend.c"
            "${PROJECT_SOURCE_DIR}/src/Platform/Vulkan/vk_upscalers.c"
            "${PROJECT_SOURCE_DIR}/src/Platform/Vulkan/vk_rt.c"
            "${PROJECT_SOURCE_DIR}/src/Platform/Vulkan/vk_textures.c"
            "${PROJECT_SOURCE_DIR}/src/Platform/Vulkan/vk_pathtrace.c"
            "${PROJECT_SOURCE_DIR}/src/Platform/Vulkan/vk_dispatch.c"
        )
        set_source_files_properties(
            "${PROJECT_SOURCE_DIR}/src/Platform/Vulkan/vk_pathtrace.c"
            PROPERTIES OBJECT_DEPENDS "${OPENJKDF2_VK_SPV_HEADER}"
        )
        list(APPEND ENGINE_SOURCE_FILES ${OPENJKDF2_VK_SRCS})
    else()
        message(STATUS "OpenJKDF2 Vulkan 1.3/1.4 backend: DISABLED (vulkan.h='${_OPENJKDF2_VK_INC}', glslc='${OPENJKDF2_GLSLC}'); compiling graceful OpenGL fallback stub.")
        add_compile_definitions(OPENJKDF2_VULKAN_BACKEND=0)
        list(APPEND ENGINE_SOURCE_FILES "${PROJECT_SOURCE_DIR}/src/Platform/Vulkan/vk_dispatch.c")
    endif()
else()
    add_compile_definitions(OPENJKDF2_VULKAN_BACKEND=0)
    if(EXISTS "${PROJECT_SOURCE_DIR}/src/Platform/Vulkan/vk_dispatch.c")
        list(APPEND ENGINE_SOURCE_FILES "${PROJECT_SOURCE_DIR}/src/Platform/Vulkan/vk_dispatch.c")
    endif()
endif()

macro(plat_vulkan_attach_deps target_name)
    if(OPENJKDF2_HAS_VULKAN AND TARGET openjkdf2_vulkan_shaders)
        add_dependencies(${target_name} openjkdf2_vulkan_shaders)
    endif()
endmacro()
