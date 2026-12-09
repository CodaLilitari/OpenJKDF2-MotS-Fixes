// Mbed TLS options for JK Zone's WebRTC library (cmake_modules/
// build_libdatachannel.cmake), on top of Mbed TLS's defaults. Seen by Mbed TLS
// itself and by libdatachannel, through jkzone_mbedtls_user.cmake.
//
// libdatachannel's DTLS transport configures DTLS-SRTP with Mbed TLS even
// when it's built without media.
#define MBEDTLS_SSL_DTLS_SRTP
