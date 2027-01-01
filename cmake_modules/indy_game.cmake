# Additional, opt-in gameplay target. The regular player and the CND reader
# have no dependency on the Jones game, its toolchain or its downloads.
if(NOT (PLAT_LINUX_64 OR PLAT_MINGW_X86_64))
    message(FATAL_ERROR "Indy gameplay is available for Linux x64 and Windows x64")
endif()
get_filename_component(_oj_source "${OPENJEDAII_INDY_SOURCE}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
if(NOT EXISTS "${_oj_source}/Jones3D/Main/JonesMain.c" OR NOT EXISTS "${_oj_source}/Babylon/LICENSE")
    message(FATAL_ERROR "Point OPENJEDAII_INDY_SOURCE at the Jones3DEX checkout in docs/INDY.md")
endif()

set(OPENJEDAII_INDY_BUILD "${CMAKE_BINARY_DIR}/indy-build" CACHE PATH
    "Separate out-of-tree build directory for the optional Indy module")
set(_oj_toolchain)
if(PLAT_MINGW_X86_64 AND CMAKE_CROSSCOMPILING)
    # This game has a different CRT requirement from the main player.
    set(_oj_toolchain "-DCMAKE_TOOLCHAIN_FILE=${_oj_source}/cmake/mingw-x86_64.cmake")
elseif(PLAT_LINUX_64)
    set(_oj_toolchain "-DCMAKE_C_COMPILER=clang" "-DCMAKE_CXX_COMPILER=clang++")
endif()

# Use a separate CMake invocation to avoid inheriting the player's include
# paths, compiler definitions, SDL, and engine libraries. Avoid nested fan-out.
add_custom_target(openjedaii-indy
    COMMAND "${CMAKE_COMMAND}" -G Ninja -S "${_oj_source}" -B "${OPENJEDAII_INDY_BUILD}"
            "-DCMAKE_PROJECT_OpenJones3D_INCLUDE=${CMAKE_SOURCE_DIR}/tools/indy/Integrate.cmake"
            -DCMAKE_BUILD_TYPE=Release -DJONES3D_PLATFORM_BABYLON=ON
            -DJONES3D_BUILD_TESTS=OFF -DJONES3D_BUILD_PROGRAMS=OFF -DJONES3D_RUNTIME_GUARDS=ON
            ${_oj_toolchain}
    COMMAND "${CMAKE_COMMAND}" --build "${OPENJEDAII_INDY_BUILD}"
            --target Jones3D Jones3D-headless --parallel 3
    COMMAND "${CMAKE_COMMAND}" --install "${OPENJEDAII_INDY_BUILD}"
            --component game --prefix "$<TARGET_FILE_DIR:${BIN_NAME}>/indy"
    COMMAND "${CMAKE_COMMAND}" --install "${OPENJEDAII_INDY_BUILD}"
            --component tools --prefix "$<TARGET_FILE_DIR:${BIN_NAME}>/indy"
    USES_TERMINAL VERBATIM
    COMMENT "Building the optional OpenJedaii Indy game and headless module")
add_dependencies(openjedaii-indy ${BIN_NAME})
