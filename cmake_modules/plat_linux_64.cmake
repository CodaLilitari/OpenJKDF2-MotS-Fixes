include(cmake_modules/target_linux_all.cmake)

macro(plat_initialize)
    message( STATUS "Targeting Linux 64-bit" )
    set(BIN_NAME "openjkdf2")

    add_definitions(-DARCH_64BIT)
    add_definitions(-D_XOPEN_SOURCE=500)
    add_definitions(-D_DEFAULT_SOURCE)

    include(cmake_modules/plat_feat_full_sdl2.cmake)

    set(TARGET_LINUX TRUE)
    # Added: JK Zone (jediknight.zone, the jkdf2mp browser build's lobby) as a
    # second multiplayer connection, and its WebRTC direct links
    # (cmake_modules/build_libdatachannel.cmake). Turn either off with
    # -DOPENJKDF2_JKZONE=OFF or -DOPENJKDF2_JKZONE_RTC=OFF.
    if(NOT DEFINED OPENJKDF2_JKZONE OR OPENJKDF2_JKZONE)
        set(TARGET_USE_JKZONE TRUE)
        if(NOT DEFINED OPENJKDF2_JKZONE_RTC OR OPENJKDF2_JKZONE_RTC)
            set(TARGET_USE_JKZONE_RTC TRUE)
        endif()
    endif()

    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -std=c11 -fshort-wchar -Werror=implicit-function-declaration -Wno-unused-variable -Wno-parentheses  -Wno-incompatible-pointer-types")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fshort-wchar -Werror=implicit-function-declaration -Wno-unused-variable -Wno-parentheses ")
    add_link_options(-fshort-wchar)

    if(CMAKE_BUILD_TYPE STREQUAL Debug)
        add_compile_options(-g -O0)
    else()
        add_compile_options(-O2)
    endif()
endmacro()

macro(plat_specific_deps)
    plat_sdl2_deps()
endmacro()