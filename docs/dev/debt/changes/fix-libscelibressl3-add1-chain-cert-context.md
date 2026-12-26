# libSceLibreSsl3

## add Functional

- [SSL_CTX_add1_chain_cert](../../../core/libs/prx/libSceLibreSsl3/src/SslCtxAdd1ChainCert.cpp) (libSceLibreSsl3) - nothing is checked on the console. The certificate goes to the context's `extraCerts`, as with `SSL_CTX_add0_chain_cert`, not to the chain of the context's own certificate as in LibreSSL 4.0.0 [ssl_cert.c](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libssl/ssl_cert.c#L353-L390). `SSL_CTX_free` throws for a context whose chain still holds a certificate. Closes when: context-free handling and the console behaviour are checked.
