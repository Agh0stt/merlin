/* MerlinOS Mbed TLS profile: TLS 1.2 client, authenticated X.509, ECDHE. */
#define MBEDTLS_CONFIG_VERSION 0x04020000

#include "../../../third_party/mbedtls/configs/config-suite-b.h"

/* Merlin supplies transport, time, and cryptographic entropy through its own
   kernel/CPU interfaces; never enable Mbed TLS's hosted socket/entropy code. */
#undef MBEDTLS_NET_C
#undef MBEDTLS_SSL_SRV_C
#undef MBEDTLS_SSL_IN_CONTENT_LEN
#undef MBEDTLS_SSL_OUT_CONTENT_LEN
#define MBEDTLS_SSL_IN_CONTENT_LEN 16384
#define MBEDTLS_SSL_OUT_CONTENT_LEN 16384

#define MBEDTLS_KEY_EXCHANGE_ECDHE_RSA_ENABLED
#define MBEDTLS_X509_RSASSA_PSS_SUPPORT
/* Cloudflare and other virtual hosts require the TLS Server Name Indication
   extension to select the certificate and TLS policy for the requested host. */
#define MBEDTLS_SSL_SERVER_NAME_INDICATION

#undef MBEDTLS_SSL_CIPHERSUITES
#define MBEDTLS_SSL_CIPHERSUITES \
    MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, \
    MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256, \
    MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384, \
    MBEDTLS_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384
