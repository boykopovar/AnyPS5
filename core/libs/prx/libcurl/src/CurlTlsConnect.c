#include "curl_setup.h"

#include <mbedtls/ssl.h>

#include "urldata.h"
#include "sendf.h"
#include "vtls/vtls.h"

CURLcode CurlHostTlsConnect_nid_no_patch(struct Curl_easy* data, struct connectdata* conn, bool isproxy, int sockindex, bool* done);

static CURLcode RequireVerifiedPeer(CURL* easy, void* config, void* state) {
    const struct connectdata* conn = ((struct Curl_easy*)easy)->conn;
    (void)state;
    if (SSL_CONN_CONFIG(verifypeer) && SSL_CONN_CONFIG(verifyhost)) mbedtls_ssl_conf_authmode(config, MBEDTLS_SSL_VERIFY_REQUIRED);
    return CURLE_OK;
}

static void ForgetSession(struct Curl_easy* data, struct connectdata* conn, bool isproxy, int sockindex) {
    void* session = NULL;
    if (!SSL_SET_OPTION(primary.sessionid)) return;
    Curl_ssl_sessionid_lock(data);
    if (!Curl_ssl_getsessionid(data, conn, isproxy, &session, NULL, sockindex)) Curl_ssl_delsessionid(data, session);
    Curl_ssl_sessionid_unlock(data);
}

CURLcode CurlTlsConnect_nid_no_patch(struct Curl_easy* data, struct connectdata* conn, bool isproxy, int sockindex, bool* done) {
    const bool verifyHost = SSL_CONN_CONFIG(verifyhost);
    const curl_ssl_ctx_callback configure = data->set.ssl.fsslctx;
    data->set.ssl.fsslctx = RequireVerifiedPeer;
    const CURLcode result = CurlHostTlsConnect_nid_no_patch(data, conn, isproxy, sockindex, done);
    data->set.ssl.fsslctx = configure;
    if (result != CURLE_SSL_CONNECT_ERROR && (result != CURLE_OK || !*done || !verifyHost)) return result;
    const mbedtls_ssl_context* context = Curl_ssl->get_internals(&conn->ssl[sockindex], CURLINFO_TLS_SSL_PTR);
    const uint32_t flags = mbedtls_ssl_get_verify_result(context);
    if (result != CURLE_OK) {
        const bool rejected = flags != 0 && flags != UINT32_MAX && context->conf->authmode == MBEDTLS_SSL_VERIFY_REQUIRED;
        return rejected ? CURLE_PEER_FAILED_VERIFICATION : result;
    }
    if ((flags & MBEDTLS_X509_BADCERT_CN_MISMATCH) == 0) return CURLE_OK;
    failf(data, "Cert verify failed: BADCERT_CN_MISMATCH");
    ForgetSession(data, conn, isproxy, sockindex);
    conn->ssl[sockindex].use = FALSE;
    return CURLE_PEER_FAILED_VERIFICATION;
}
