# libdatachannel (lib/libdatachannel) for JK Zone's direct WebRTC links
# (src/Platform/Networking/JKZone/jkzone_rtc.cpp), the links the browser
# players of jediknight.zone make to each other.
#
# It's built as a shared library with its own dependencies (libjuice,
# usrsctp) and Mbed TLS 3.6 (lib/mbedtls, for DTLS) linked into it, then
# copied next to the game, which loads it when a JK Zone game starts
# (LoadLibrary/dlopen, as with GameNetworkingSockets). A copy of the game
# without it still plays JK Zone, with every packet through the lobby. Built
# without WebSocket or media support: only data channels.
#
# Its Mbed TLS is its own and stays inside it, so it doesn't meet the one
# src/external/mbedtls builds into the game for curl on Windows. It's built
# with DTLS-SRTP on (cmake_modules/jkzone_mbedtls_user.h), which libdatachannel's
# DTLS transport configures even without media.

set(JKZONE_MBEDTLS_ROOT ${CMAKE_BINARY_DIR}/jkzone_mbedtls)
set(JKZONE_DC_ROOT ${CMAKE_BINARY_DIR}/libdatachannel)

set(JKZONE_MBEDTLS_LIBS
    ${JKZONE_MBEDTLS_ROOT}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}mbedtls${CMAKE_STATIC_LIBRARY_SUFFIX}
    ${JKZONE_MBEDTLS_ROOT}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}mbedx509${CMAKE_STATIC_LIBRARY_SUFFIX}
    ${JKZONE_MBEDTLS_ROOT}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}mbedcrypto${CMAKE_STATIC_LIBRARY_SUFFIX}
)
list(GET JKZONE_MBEDTLS_LIBS 0 JKZONE_MBEDTLS_TLS_LIB)
list(GET JKZONE_MBEDTLS_LIBS 1 JKZONE_MBEDTLS_X509_LIB)
list(GET JKZONE_MBEDTLS_LIBS 2 JKZONE_MBEDTLS_CRYPTO_LIB)

ExternalProject_Add(
    JKZONE_MBEDTLS
    SOURCE_DIR             ${CMAKE_SOURCE_DIR}/lib/mbedtls
    BINARY_DIR             ${JKZONE_MBEDTLS_ROOT}/build
    INSTALL_DIR            ${JKZONE_MBEDTLS_ROOT}
    UPDATE_DISCONNECTED    TRUE
    CMAKE_ARGS             "--toolchain ${CMAKE_TOOLCHAIN_FILE}"
                           "--install-prefix ${JKZONE_MBEDTLS_ROOT}"
    CMAKE_CACHE_ARGS       -DCMAKE_BUILD_TYPE:STRING=Release
                           -DCMAKE_INSTALL_LIBDIR:STRING=lib
                           -DCMAKE_POSITION_INDEPENDENT_CODE:BOOL=ON
                           -DCMAKE_OSX_ARCHITECTURES:STRING=${CMAKE_OSX_ARCHITECTURES}
                           -DENABLE_TESTING:BOOL=OFF
                           -DENABLE_PROGRAMS:BOOL=OFF
                           -DMBEDTLS_FATAL_WARNINGS:BOOL=OFF
                           -DCMAKE_PROJECT_INCLUDE:FILEPATH=${CMAKE_SOURCE_DIR}/cmake_modules/jkzone_mbedtls_user.cmake
                           -DUSE_STATIC_MBEDTLS_LIBRARY:BOOL=ON
                           -DUSE_SHARED_MBEDTLS_LIBRARY:BOOL=OFF
                           -DCMAKE_POLICY_VERSION_MINIMUM:STRING=3.5
    BUILD_BYPRODUCTS       ${JKZONE_MBEDTLS_LIBS}
)

if(TARGET_WIN32)
    set(JKZONE_RTC_LIBRARY_FILE ${JKZONE_DC_ROOT}/bin/libdatachannel.dll)
    set(JKZONE_RTC_LIBRARY_NAME libdatachannel.dll)
elseif(TARGET_MACOS)
    set(JKZONE_RTC_LIBRARY_FILE ${JKZONE_DC_ROOT}/lib/libdatachannel.dylib)
    set(JKZONE_RTC_LIBRARY_NAME libdatachannel.dylib)
else()
    set(JKZONE_RTC_LIBRARY_FILE ${JKZONE_DC_ROOT}/lib/libdatachannel.so)
    set(JKZONE_RTC_LIBRARY_NAME libdatachannel.so)
endif()

# Every symbol resolved when it's linked, not when the game loads it.
if(TARGET_LINUX)
    set(JKZONE_DC_SHARED_LINKER_FLAGS "-Wl,--no-undefined")
else()
    set(JKZONE_DC_SHARED_LINKER_FLAGS "")
endif()

ExternalProject_Add(
    JKZONE_LIBDATACHANNEL
    SOURCE_DIR             ${CMAKE_SOURCE_DIR}/lib/libdatachannel
    BINARY_DIR             ${JKZONE_DC_ROOT}/build
    INSTALL_DIR            ${JKZONE_DC_ROOT}
    UPDATE_DISCONNECTED    TRUE
    CMAKE_ARGS             "--toolchain ${CMAKE_TOOLCHAIN_FILE}"
                           "--install-prefix ${JKZONE_DC_ROOT}"
    CMAKE_CACHE_ARGS       -DCMAKE_BUILD_TYPE:STRING=Release
                           -DCMAKE_INSTALL_LIBDIR:STRING=lib
                           -DCMAKE_POSITION_INDEPENDENT_CODE:BOOL=ON
                           -DCMAKE_OSX_ARCHITECTURES:STRING=${CMAKE_OSX_ARCHITECTURES}
                           -DBUILD_SHARED_LIBS:BOOL=ON
                           -DUSE_MBEDTLS:BOOL=ON
                           -DCMAKE_PROJECT_INCLUDE:FILEPATH=${CMAKE_SOURCE_DIR}/cmake_modules/jkzone_dc_project.cmake
                           -DJKZONE_MBEDTLS_X509_LIB:FILEPATH=${JKZONE_MBEDTLS_X509_LIB}
                           -DJKZONE_MBEDTLS_CRYPTO_LIB:FILEPATH=${JKZONE_MBEDTLS_CRYPTO_LIB}
                           -DMbedTLS_INCLUDE_DIR:PATH=${JKZONE_MBEDTLS_ROOT}/include
                           -DMbedTLS_LIBRARY:FILEPATH=${JKZONE_MBEDTLS_TLS_LIB}
                           -DMbedX509_LIBRARY:FILEPATH=${JKZONE_MBEDTLS_X509_LIB}
                           -DMbedCrypto_LIBRARY:FILEPATH=${JKZONE_MBEDTLS_CRYPTO_LIB}
                           -DNO_WEBSOCKET:BOOL=ON
                           -DNO_MEDIA:BOOL=ON
                           -DNO_EXAMPLES:BOOL=ON
                           -DNO_TESTS:BOOL=ON
                           -DCMAKE_SHARED_LINKER_FLAGS:STRING=${JKZONE_DC_SHARED_LINKER_FLAGS}
                           -DCMAKE_POLICY_VERSION_MINIMUM:STRING=3.5
    DEPENDS                JKZONE_MBEDTLS
    BUILD_BYPRODUCTS       ${JKZONE_RTC_LIBRARY_FILE}
)

# Next to the game (and the probe), each time it's built.
ExternalProject_Add_Step(
    JKZONE_LIBDATACHANNEL copy_to_game
    COMMAND ${CMAKE_COMMAND} -E copy ${JKZONE_RTC_LIBRARY_FILE} ${CMAKE_BINARY_DIR}/${JKZONE_RTC_LIBRARY_NAME}
    DEPENDEES install
    BYPRODUCTS ${CMAKE_BINARY_DIR}/${JKZONE_RTC_LIBRARY_NAME}
)

# Only the C API's header (rtc/rtc.h): the library is loaded at runtime.
include_directories(${CMAKE_SOURCE_DIR}/lib/libdatachannel/include)
