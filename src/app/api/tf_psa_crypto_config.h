/* Appended to the default TF-PSA-Crypto configuration of the pinned Mbed TLS by
 * http_dependencies.cmake. Downloads run on several threads, and the PSA core is thread-safe only
 * with the threading layer; the pthread wrapper serves every host, through the bundled winpthreads
 * on Windows. */
#define MBEDTLS_THREADING_C
#define MBEDTLS_THREADING_PTHREAD
