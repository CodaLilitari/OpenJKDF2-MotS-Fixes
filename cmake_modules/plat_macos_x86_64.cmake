include(cmake_modules/target_macos_all.cmake)

macro(plat_initialize)
    message( STATUS "Targeting MacOS x86_64 ${CMAKE_OSX_ARCHITECTURES}" )
    set(BIN_NAME "openjkdf2-64")

    add_definitions(-DARCH_64BIT)

    # macOS specific options
    set(MACOSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum OS X deployment version" FORCE)

    include(cmake_modules/plat_feat_full_sdl2.cmake)
    # Added: JK Zone (jediknight.zone, the jkdf2mp browser build's lobby) as a
    # second multiplayer connection, with its WebRTC direct links, whose
    # library goes in the app beside the game (postcompile_macos). Leave them
    # out with -DOPENJKDF2_JKZONE=OFF or -DOPENJKDF2_JKZONE_RTC=OFF.
    if(NOT DEFINED OPENJKDF2_JKZONE OR OPENJKDF2_JKZONE)
        set(TARGET_USE_JKZONE TRUE)
        if(NOT DEFINED OPENJKDF2_JKZONE_RTC OR OPENJKDF2_JKZONE_RTC)
            set(TARGET_USE_JKZONE_RTC TRUE)
        endif()
    endif()

    set(TARGET_MACOS TRUE)

    set(BUNDLE "${PROJECT_SOURCE_DIR}/OpenJKDF2_x86_64.app")
    set(HOMEBREW_PREFIX "/usr/local")

    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -g -std=c11 -O2 -Wuninitialized -fshort-wchar -fno-builtin-wcslen -Wall -Wno-unused-variable -Wno-parentheses -Wno-missing-braces -Werror=implicit-function-declaration")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -g -fshort-wchar -fno-builtin-wcslen")
    add_link_options(-fshort-wchar)
endmacro()

macro(plat_specific_deps)
    plat_sdl2_deps()
endmacro()
