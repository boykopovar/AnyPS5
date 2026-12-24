#include "curl_setup.h"

#include <mbedtls/ssl.h>

#include "urldata.h"
#include "sendf.h"
#include "vtls/vtls.h"

CURLcode CurlHostTlsConnect_nid_no_patch(struct Curl_easy* data, struct connectdata* conn, bool isproxy, int sockindex, bool* done);

static int IgnoreHostName(void* state, mbedtls_x509_crt* certificate, int depth, uint32_t* flags) {
    (void)state;
    (void)certificate;
    (void)depth;
    *flags &= ~(uint32_t)MBEDTLS_X509_BADCERT_CN_MISMATCH;
    return 0;
}

static CURLcode RequireVerifiedPeer(CURL* easy, void* config, void* state) {
    const struct connectdata* conn = ((struct Curl_easy*)easy)->conn;
    (void)state;
    if (!SSL_CONN_CONFIG(verifypeer)) return CURLE_OK;
    if (!SSL_CONN_CONFIG(verifyhost)) mbedtls_ssl_conf_verify(config, IgnoreHostName, NULL);
    mbedtls_ssl_conf_authmode(config, MBEDTLS_SSL_VERIFY_REQUIRED);
    return CURLE_OK;
}

CURLcode CurlTlsConnect_nid_no_patch(struct Curl_easy* data, struct connectdata* conn, bool isproxy, int sockindex, bool* done) {
    const bool verifyPeer = SSL_CONN_CONFIG(verifypeer);
    const bool verifyHost = SSL_CONN_CONFIG(verifyhost);
    const curl_ssl_ctx_callback configure = data->set.ssl.fsslctx;
    data->set.ssl.fsslctx = RequireVerifiedPeer;
    const CURLcode result = CurlHostTlsConnect_nid_no_patch(data, conn, isproxy, sockindex, done);
    data->set.ssl.fsslctx = configure;
    if (result != CURLE_SSL_CONNECT_ERROR && (result != CURLE_OK || !*done || !verifyHost)) return result;
    const mbedtls_ssl_context* context = Curl_ssl->get_internals(&conn->ssl[sockindex], CURLINFO_TLS_SSL_PTR);
    const uint32_t flags = mbedtls_ssl_get_verify_result(context);
    if (result != CURLE_OK) return verifyPeer && flags != 0 && flags != UINT32_MAX ? CURLE_PEER_FAILED_VERIFICATION : result;
    if ((flags & MBEDTLS_X509_BADCERT_CN_MISMATCH) == 0) return CURLE_OK;
    failf(data, "Cert verify failed: BADCERT_CN_MISMATCH");
    conn->ssl[sockindex].use = FALSE;
    return CURLE_PEER_FAILED_VERIFICATION;
}
