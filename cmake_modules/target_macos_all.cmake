function(macos_target_add_standard_deps target_name)
    if(TARGET_MACOS)
        set_target_properties(${target_name} PROPERTIES
          LINK_SEARCH_START_STATIC ON
          LINK_SEARCH_END_STATIC ON
        )
        target_link_libraries(${target_name} PRIVATE "-framework AppKit")
        target_link_libraries(${target_name} PRIVATE "-framework Carbon")
        target_link_libraries(${target_name} PRIVATE "-framework SystemConfiguration")
        target_link_libraries(${target_name} PRIVATE "-framework CoreAudio")
        target_link_libraries(${target_name} PRIVATE "-framework AudioToolbox")
        target_link_libraries(${target_name} PRIVATE "-framework CoreVideo")
        target_link_libraries(${target_name} PRIVATE "-framework Cocoa")
        target_link_libraries(${target_name} PRIVATE "-framework Metal")
        target_link_libraries(${target_name} PRIVATE "-framework CoreHaptics")
        target_link_libraries(${target_name} PRIVATE "-framework IOKit")
        target_link_libraries(${target_name} PRIVATE "-framework ForceFeedback")
        target_link_libraries(${target_name} PRIVATE "-framework GameController")
        # SDL3 added a camera subsystem (AVFoundation/CoreMedia), Vulkan-via-Metal
        # support (CAMetalLayer, part of QuartzCore -- Metal.framework alone doesn't
        # provide it), and UTType-based clipboard type queries (UniformTypeIdentifiers) --
        # none of these existed as SDL2 link requirements.
        target_link_libraries(${target_name} PRIVATE "-framework AVFoundation")
        target_link_libraries(${target_name} PRIVATE "-framework CoreMedia")
        target_link_libraries(${target_name} PRIVATE "-framework QuartzCore")
        target_link_libraries(${target_name} PRIVATE "-framework UniformTypeIdentifiers")
        target_link_libraries(${target_name} PRIVATE iconv GLEW::GLEW)
    endif()
endfunction()

macro(postcompile_macos)
    # An out-of-tree build may keep the generated app beside its other products.
    if(OPENJKDF2_MACOS_BUNDLE_DIR)
        get_filename_component(_app_name "${BUNDLE}" NAME)
        set(BUNDLE "${OPENJKDF2_MACOS_BUNDLE_DIR}/${_app_name}")
    endif()
    set(_icon_work "${CMAKE_CURRENT_BINARY_DIR}/bundle-icon")
    # JK Zone's WebRTC library goes beside the game, which loads it from there
    # (jkzone_rtc.cpp), with the notices for what's built into it.
    set(_jkzone_rtc_bundle "")
    if(TARGET JKZONE_LIBDATACHANNEL)
        set(_rtc_licenses ${BUNDLE}/Contents/Resources/licenses)
        list(APPEND _jkzone_rtc_bundle
            COMMAND cp ${CMAKE_CURRENT_BINARY_DIR}/libdatachannel.dylib ${BUNDLE}/Contents/MacOS
            COMMAND chmod 774 ${BUNDLE}/Contents/MacOS/libdatachannel.dylib
            COMMAND mkdir -p ${_rtc_licenses}
            COMMAND cp ${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md ${_rtc_licenses}/
            COMMAND cp ${PROJECT_SOURCE_DIR}/lib/libdatachannel/LICENSE ${_rtc_licenses}/libdatachannel-LICENSE-MPL-2.0.txt
            COMMAND cp ${PROJECT_SOURCE_DIR}/lib/libdatachannel/deps/libjuice/LICENSE ${_rtc_licenses}/libjuice-LICENSE-MPL-2.0.txt
            COMMAND cp ${PROJECT_SOURCE_DIR}/lib/libdatachannel/deps/usrsctp/LICENSE.md ${_rtc_licenses}/usrsctp-LICENSE-BSD-3-Clause.md
            COMMAND cp ${PROJECT_SOURCE_DIR}/lib/libdatachannel/deps/plog/LICENSE ${_rtc_licenses}/plog-LICENSE-MIT.txt
            COMMAND cp ${PROJECT_SOURCE_DIR}/lib/mbedtls/LICENSE ${_rtc_licenses}/Mbed-TLS-LICENSE.txt
        )
    endif()
    # OpenDPlay is linked into the game; its license asks for its notices.
    if(OPENJKDF2_ENABLE_DIRECTPLAY AND EXISTS "${PROJECT_SOURCE_DIR}/lib/OpenDPlay/NOTICE")
        set(_odp_licenses ${BUNDLE}/Contents/Resources/licenses)
        list(APPEND _jkzone_rtc_bundle
            COMMAND mkdir -p ${_odp_licenses}
            COMMAND cp ${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md ${_odp_licenses}/
            COMMAND cp ${PROJECT_SOURCE_DIR}/lib/OpenDPlay/LICENSE ${_odp_licenses}/OpenDPlay-LICENSE-Apache-2.0.txt
            COMMAND cp ${PROJECT_SOURCE_DIR}/lib/OpenDPlay/LICENSE-ADDENDUM.md ${_odp_licenses}/OpenDPlay-LICENSE-ADDENDUM.md
            COMMAND cp ${PROJECT_SOURCE_DIR}/lib/OpenDPlay/NOTICE ${_odp_licenses}/OpenDPlay-NOTICE.txt
        )
    endif()
    add_custom_command(TARGET ${BIN_NAME}
        POST_BUILD
        COMMAND dsymutil ${CMAKE_CURRENT_BINARY_DIR}/${BIN_NAME} -o ${CMAKE_CURRENT_BINARY_DIR}/${BIN_NAME}.dsym
        COMMAND rm -rf ${BUNDLE}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${_icon_work}
        COMMAND ${CMAKE_COMMAND} -E rm -rf ${_icon_work}/icon.iconset
        COMMAND ${CMAKE_COMMAND} -E rm -f ${_icon_work}/icon.icns
        COMMAND mkdir -p ${BUNDLE}
        COMMAND cp -r ${PROJECT_SOURCE_DIR}/packaging/macos/* ${BUNDLE}/
        COMMAND mkdir -p ${BUNDLE}/Contents/MacOS/
        COMMAND cp ${CMAKE_CURRENT_BINARY_DIR}/${BIN_NAME} ${BUNDLE}/Contents/MacOS
        
        
        COMMAND cp ${CMAKE_CURRENT_BINARY_DIR}/GameNetworkingSockets/bin/libGameNetworkingSockets.dylib ${BUNDLE}/Contents/MacOS
        COMMAND install_name_tool -change @rpath/libGameNetworkingSockets.dylib @executable_path/libGameNetworkingSockets.dylib ${BUNDLE}/Contents/MacOS/${BIN_NAME}

        # zlib
        COMMAND cp ${CMAKE_CURRENT_BINARY_DIR}/zlib/*/*/libz.1.dylib ${BUNDLE}/Contents/MacOS
        COMMAND install_name_tool -change libz.1.dylib @executable_path/libz.1.dylib ${BUNDLE}/Contents/MacOS/${BIN_NAME}

        # openal
        COMMAND cp ${CMAKE_CURRENT_BINARY_DIR}/openal/*/libopenal.1.dylib ${BUNDLE}/Contents/MacOS
        COMMAND install_name_tool -change libopenal.1.dylib @executable_path/libopenal.1.dylib ${BUNDLE}/Contents/MacOS/${BIN_NAME}
        COMMAND install_name_tool -change @rpath/libopenal.1.dylib @executable_path/libopenal.1.dylib ${BUNDLE}/Contents/MacOS/${BIN_NAME}

        COMMAND install_name_tool -change ${OPENSSL_CRYPTO_LIBRARY} @executable_path/libcrypto.dylib ${BUNDLE}/Contents/MacOS/libGameNetworkingSockets.dylib
        COMMAND install_name_tool -change ${OPENSSL_CRYPTO_LIBRARY} @executable_path/libcrypto.dylib ${BUNDLE}/Contents/MacOS/${BIN_NAME}
        COMMAND install_name_tool -change ${HOMEBREW_PREFIX}/opt/openssl@3/lib/libcrypto.3.dylib @executable_path/libcrypto.dylib ${BUNDLE}/Contents/MacOS/libGameNetworkingSockets.dylib
        COMMAND install_name_tool -change ${HOMEBREW_PREFIX}/opt/openssl@3/lib/libcrypto.3.dylib @executable_path/libcrypto.dylib ${BUNDLE}/Contents/MacOS/${BIN_NAME}
        COMMAND cp ${OPENSSL_CRYPTO_LIBRARY} ${BUNDLE}/Contents/MacOS/libcrypto.dylib

        COMMAND chmod 774 ${BUNDLE}/Contents/MacOS/*.dylib
        # The dSYM generated above stays beside the app for the debugger.
        COMMAND chmod 774 ${BUNDLE}/Contents/MacOS/${BIN_NAME}
        COMMAND ${CMAKE_COMMAND} -E copy ${PROJECT_SOURCE_DIR}/packaging/icon.png ${_icon_work}/icon.png
        COMMAND ${CMAKE_COMMAND} -E chdir ${_icon_work} generate-iconset icon.png
        COMMAND mkdir -p ${BUNDLE}/Contents/Resources/
        COMMAND cp ${_icon_work}/icon.icns ${BUNDLE}/Contents/Resources/OpenJKDF2.icns
        COMMAND cp -r ${PROJECT_SOURCE_DIR}/resource/ ${BUNDLE}/Contents/Resources/resource/
        ${_jkzone_rtc_bundle}
        )
endmacro()

macro(plat_link_and_package)
    if(TARGET_CAN_JKGM)
        target_link_libraries(sith_engine PRIVATE PNG::PNG ZLIB::ZLIB)
    endif()

    target_link_libraries(sith_engine PRIVATE ${SDL2_COMMON_LIBS} ${OPENGL_LIBRARY} ${OPENAL_LIBRARY} GLEW::GLEW)
    target_link_libraries(${BIN_NAME} PRIVATE GLEW::GLEW)
    target_link_libraries(sith_engine PRIVATE nlohmann_json::nlohmann_json)

    if(TARGET_USE_PHYSFS)
        target_link_libraries(sith_engine PRIVATE PhysFS::PhysFS_s)
        target_link_libraries(${BIN_NAME} PRIVATE PhysFS::PhysFS_s)
    endif()
    if(TARGET_USE_GAMENETWORKINGSOCKETS)
        target_link_libraries(sith_engine PRIVATE GameNetworkingSockets::GameNetworkingSockets)
    endif()

    #
    # macOS post-build packaging
    #
    postcompile_macos()
endmacro()

macro(plat_extra_deps)
    macos_target_add_standard_deps(${BIN_NAME})

    find_package(PkgConfig REQUIRED)

    if(TARGET_USE_GAMENETWORKINGSOCKETS)
        find_package(OpenSSL REQUIRED Crypto)
        target_link_libraries(sith_engine PUBLIC OpenSSL::Crypto)
        
    endif()
endmacro()
