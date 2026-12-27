# libcurl

## change [Transfer scope]

- [Transfer scope](../../../core/libs/prx/libcurl/Export.cpp) - HSTS callbacks, disabled protocol callbacks and asynchronous native writes into guest buffers remain unverified, and no HTTP or HTTPS result is compared with the console. File URLs use the host filesystem and Windows file URL normalization rather than a guest path namespace. Verbose bytes use guest fwrite; the built-in progress meter writes the native stream underlying STDERR, without guest FileStream state updates. The standalone harness substitutes guest stdio operations and does not verify arena protection or full libc integration.

## add Functional

- [HTTPS](../../../core/libs/prx/libcurl/src/CurlTls.cpp) (libcurl) - connections use TLS 1.2 only: the bundled mbedtls is built without TLS 1.3, and `CURL_SSLVERSION_TLSv1_3` or `CURL_SSLVERSION_MAX_TLSv1_3` ends the transfer with `CURLE_SSL_CONNECT_ERROR`. The console's TLS backend, versions, cipher suites and result codes are unknown. `CURLOPT_SSLCERT_BLOB` and `CURLOPT_SSLKEY_BLOB` with PEM data need the terminating zero inside `len`, which curl passes unchanged. A `CURLOPT_CRLFILE` set after a transfer is not checked when curl 7.81.0 reuses the connection or TLS session; connection reuse also ignores letter case in `CURLOPT_PINNEDPUBLICKEY`. A rejected server can still get the client certificate when `CURLOPT_SSL_VERIFYPEER` or `CURLOPT_SSL_VERIFYHOST` is off, or when it fails only `CURLOPT_PINNEDPUBLICKEY`: curl checks these after the handshake. HTTPS proxies are not supported. Tests use ECDSA certificates; RSA certificates, CRLs and HTTP/2 over TLS are not run.
