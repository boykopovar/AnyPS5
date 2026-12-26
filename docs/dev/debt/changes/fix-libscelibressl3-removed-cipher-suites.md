# libSceLibreSsl3

## add Functional

- [SSL_CTX_set_cipher_list](../../../core/libs/prx/libSceLibreSsl3/src/SslCtxCipherList.cpp) (libSceLibreSsl3) - not checked on a console. The rule parser of libSceLibreSsl follows LibreSSL 4.0.0 [`ssl_ciph.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libssl/ssl_ciph.c) here, except that `@SECLEVEL` other than 1 throws and a DTLS context does not drop the RC4 suites. Closes when: compared with the console.
