#include <mbedtls/ctr_drbg.h>
#include <mbedtls/ssl.h>

#include <cstddef>

namespace {

int RejectRandom(void*, unsigned char*, std::size_t) {
    return MBEDTLS_ERR_CTR_DRBG_ENTROPY_SOURCE_FAILED;
}

}

extern "C" {

int CurlTlsSeed_nid_no_patch(mbedtls_ctr_drbg_context* random, int (*entropy)(void*, unsigned char*, std::size_t), void* state,
                             const unsigned char* custom, std::size_t length) {
    const int error = mbedtls_ctr_drbg_seed(random, entropy, state, custom, length);
    if (error != 0) mbedtls_ctr_drbg_set_prediction_resistance(random, MBEDTLS_CTR_DRBG_PR_ON);
    return error;
}

int CurlTlsSetup_nid_no_patch(mbedtls_ssl_context* context, mbedtls_ssl_config* config) {
    const int error = mbedtls_ssl_config_defaults(config, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (error != 0) return error;
    mbedtls_ssl_conf_min_tls_version(config, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_max_tls_version(config, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_rng(config, RejectRandom, nullptr);
    return mbedtls_ssl_setup(context, config);
}

}
