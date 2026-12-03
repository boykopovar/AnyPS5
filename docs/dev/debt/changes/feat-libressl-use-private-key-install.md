# libSceLibreSsl

## change [SSL_CTX_use_PrivateKey](

- [SSL_CTX_use_PrivateKey](../../../core/libs/prx/libSceLibreSsl/Export.cpp) - not measured on PS5. Follows [LibreSSL 2.5.4 `ssl_rsa.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl_rsa.c#L175-L214) and `ssl_cert.c`: allocates `CERT` if null, maps RSA/DSA/EC/GOST key types into the 7 `CERT` slots, increments `EVP_PKEY` references, frees any prior key in that slot, and queues `ERR_R_PASSED_NULL_PARAMETER`, `ERR_R_MALLOC_FAILURE` or `SSL_R_UNKNOWN_CERTIFICATE_TYPE`. Checking against an installed `X509` certificate (`pkeys[i].x509 != NULL`) still throws because `X509_get_pubkey` and `X509_check_private_key` are unimplemented.

## change [SSL_CTX_use_PrivateKey_ASN1](

- [SSL_CTX_use_PrivateKey_ASN1](../../../core/libs/prx/libSceLibreSsl/src/SslCtx.cpp) - not measured on PS5. Follows 2.5.4 `ssl_rsa.c` and [`d2i_pr.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/asn1/d2i_pr.c#L77-L124): decodes RSA (6, 19) PKCS#1/PKCS#8 DER via `PemPrivateKey` helpers and installs into `CERT`; `tasn_dec.c` errors on malformed RSA DER are unqueued. Other `standard_methods` types (28, 66, 67, 70, 113, 116, 408, 811, 815, 855, 894, 946, 947) and PKCS#8 `OtherKeyMethods` algorithms keep throwing; unknown NIDs or unknown PKCS#8 OIDs fail and queue `EVP_R_UNSUPPORTED_ALGORITHM`, `ASN1_R_UNKNOWN_PUBLIC_KEY_TYPE` or `EVP_R_UNSUPPORTED_PRIVATE_KEY_ALGORITHM`, and `ERR_R_ASN1_LIB`.

## change [SSL_CTX_use_PrivateKey_file](

- [SSL_CTX_use_PrivateKey_file](../../../core/libs/prx/libSceLibreSsl/Export.cpp) - not measured on PS5. Follows 2.5.4 `ssl_rsa.c`, `d2i_pr.c` (`d2i_AutoPrivateKey`) and `a_d2i_fp.c` (`asn1_d2i_read_bio`): PEM calls `PEM_read_bio_PrivateKey` with `ctx` password callbacks and ASN1 reads one DER object from the file BIO (clearing prior errors as `asn1_d2i_read_bio` does) and decodes RSA PKCS#1/PKCS#8 (`tasn_dec.c` errors are unqueued). Indefinite-length BER, non-RSA key types, checking an installed `X509`, and encrypted PEM private keys (`ENCRYPTED PRIVATE KEY` PKCS#8 and traditional `DEK-Info` records) remain unimplemented and keep throwing until a title needs them; `fopen` diagnostic strings are omitted.

## change [SSL_CTX_new and SSL_new]

- [SSL_CTX_new and SSL_new](../../../core/libs/prx/libSceLibreSsl/src/SslLifecycle.cpp) (libSceLibreSsl) - nothing is checked on the console. Defaults, reference counts and error codes follow [LibreSSL 2.5.4](https://github.com/libressl/openbsd/tree/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl) `ssl_lib.c`, `ssl_cert.c` and `ssl_err.c`; `SSL` internal, `ssl3_state` and `CERT` layouts match a 2.5.4 x86-64 build. `SSL_CTX_new` leaves `cipher_list` and `cipher_list_by_id` null, session table null, `CERT` digests unset, and fills ticket keys from host entropy. `SSL_new` duplicates installed `EVP_PKEY` pointers across `CERT` slots, and throws for DTLS, DH/ECDH params, `X509` certificates, verification policies, or host/email/IP checks.

## change [SSL_CTX_free and SSL_free]

- [SSL_CTX_free and SSL_free](../../../core/libs/prx/libSceLibreSsl/src/SslLifecycle.cpp) (libSceLibreSsl) - nothing is checked on the console. Follow [LibreSSL 2.5.4](https://github.com/libressl/openbsd/tree/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl) `ssl_lib.c` and `ssl_err.c`. Both free installed `EVP_PKEY` slots via `EVP_PKEY_free` and throw for `X509` certificates, DH/ECDH params, sessions, an engine, a buffering `BIO` and live cipher or hash contexts. `SSLerror` function codes cover BEFORE and OK states; other nonzero states throw.

## add Functional

- [SSL_use_PrivateKey_ASN1](../../../core/libs/prx/libSceLibreSsl/Export.cpp) - not measured on PS5. Follows [LibreSSL 2.5.4 `ssl_rsa.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl_rsa.c#L332-L347) and `d2i_pr.c`: decodes RSA (6, 19) PKCS#1/PKCS#8 DER, creates `ssl->cert` if null, and installs into `CERT`, queuing `ERR_R_ASN1_LIB` via `SSLerror(ssl, ...)` on decode failure; `tasn_dec.c` errors on malformed RSA DER are unqueued. Non-RSA `standard_methods` types, unknown handshake states, and checking against an installed `X509` certificate (`pkeys[i].x509 != NULL`) keep throwing.
