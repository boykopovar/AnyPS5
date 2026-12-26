# libSceLibreSsl3

## add Functional

- [SSL_CTX_set_cipher_list](../../../core/libs/prx/libSceLibreSsl3/src/SslCtxCipherList.cpp) (libSceLibreSsl3) - not checked on a console. It parses the rule string with the LibreSSL 2.5.4 parser of libSceLibreSsl but leaves out the 22 suites the 4.0.0 [`s3_lib.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libssl/s3_lib.c#L172-L1121) no longer has: DSS, single DES, the pre-RFC ChaCha20-Poly1305 and GOST. Other 4.0.0 differences stay: the list does not get the TLSv1.3 suites 4.0.0 adds, and `ECDHE-RSA-DES-CBC3-SHA` still counts as `HIGH`. Closes when: compared with the console.
