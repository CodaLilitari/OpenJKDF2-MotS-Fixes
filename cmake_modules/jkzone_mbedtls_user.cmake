# Included in Mbed TLS's and libdatachannel's projects (CMAKE_PROJECT_INCLUDE,
# cmake_modules/build_libdatachannel.cmake): both build with the options in
# jkzone_mbedtls_user.h.
add_compile_definitions("MBEDTLS_USER_CONFIG_FILE=\"${CMAKE_CURRENT_LIST_DIR}/jkzone_mbedtls_user.h\"")
