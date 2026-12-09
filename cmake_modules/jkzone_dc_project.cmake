# Included in libdatachannel's project (CMAKE_PROJECT_INCLUDE,
# cmake_modules/build_libdatachannel.cmake): it builds with the Mbed TLS
# options in jkzone_mbedtls_user.h, and links Mbed TLS's X.509 and crypto
# archives once more after the others, which its find module lists crypto
# first (so X.509's calls into crypto were left unresolved).
include(${CMAKE_CURRENT_LIST_DIR}/jkzone_mbedtls_user.cmake)
if(JKZONE_MBEDTLS_CRYPTO_LIB AND JKZONE_MBEDTLS_X509_LIB)
    set(CMAKE_CXX_STANDARD_LIBRARIES "\"${JKZONE_MBEDTLS_X509_LIB}\" \"${JKZONE_MBEDTLS_CRYPTO_LIB}\" ${CMAKE_CXX_STANDARD_LIBRARIES}")
    set(CMAKE_C_STANDARD_LIBRARIES "\"${JKZONE_MBEDTLS_X509_LIB}\" \"${JKZONE_MBEDTLS_CRYPTO_LIB}\" ${CMAKE_C_STANDARD_LIBRARIES}")
endif()
