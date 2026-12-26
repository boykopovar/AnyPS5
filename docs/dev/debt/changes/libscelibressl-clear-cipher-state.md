# libSceLibreSsl

## change [SSL_CTX_free and SSL_free]

- [SSL_CTX_free and SSL_free](../../../core/libs/prx/libSceLibreSsl/src/SslLifecycle.cpp) (libSceLibreSsl) - nothing is checked on the console. They follow [LibreSSL 2.5.4](https://github.com/libressl/openbsd/tree/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl) `ssl_lib.c` and `ssl_err.c`. Both throw for objects they cannot release: their own certificate, keys, sessions, an engine and a buffering `BIO`. The extra certificates of a context are released through the function libSceLibreSsl3 registers, the only module that stores them. `SSL_free`, `SSL_clear`, `SSL_set_connect_state` and `SSL_set_accept_state` free cipher and hash contexts through `EVP_CIPHER_CTX_free` and `EVP_MD_CTX_destroy`, and AEAD contexts through their `EVP_AEAD` cleanup callback; a null cleanup pointer, which LibreSSL calls, raises `GuestFault_nid_no_patch`. `SSLerror` function codes cover the BEFORE and OK states; any other nonzero state throws.
