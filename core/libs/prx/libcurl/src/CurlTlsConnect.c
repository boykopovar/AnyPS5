#include "curl_setup.h"

#include <mbedtls/ssl.h>

#include "urldata.h"
#include "sendf.h"
#include "vtls/vtls.h"

CURLcode CurlHostTlsConnect_nid_no_patch(struct Curl_easy* data, struct connectdata* conn, bool isproxy, int sockindex, bool* done);

CURLcode CurlTlsConnect_nid_no_patch(struct Curl_easy* data, struct connectdata* conn, bool isproxy, int sockindex, bool* done) {
    const bool verifyHost = SSL_CONN_CONFIG(verifyhost);
    const CURLcode result = CurlHostTlsConnect_nid_no_patch(data, conn, isproxy, sockindex, done);
    if (result != CURLE_OK || !*done || !verifyHost) return result;
    const mbedtls_ssl_context* context = Curl_ssl->get_internals(&conn->ssl[sockindex], CURLINFO_TLS_SSL_PTR);
    if ((mbedtls_ssl_get_verify_result(context) & MBEDTLS_X509_BADCERT_CN_MISMATCH) == 0) return CURLE_OK;
    failf(data, "Cert verify failed: BADCERT_CN_MISMATCH");
    conn->ssl[sockindex].use = FALSE;
    return CURLE_PEER_FAILED_VERIFICATION;
}
