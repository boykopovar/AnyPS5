# libSceLibreSsl

## change [SSL_get_session, SSL_get_current_cipher

- [SSL_get_session, SSL_get_current_cipher, SSL_get_certificate, SSL_get_privatekey](../../../core/libs/prx/libSceLibreSsl/src/SslSession.cpp) (libSceLibreSsl) - nothing is checked on the console. Layouts and results follow [LibreSSL 2.5.4](https://github.com/libressl/openbsd/tree/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl) `ssl.h`, `ssl_locl.h`, `ssl_lib.c` and `ssl_sess.c`, the version in the [firmware 13.40 measurements](https://github.com/boykopovar/AnyPS5/discussions/8981#discussioncomment-19111214). No export of this module creates a connection yet, so only connections the caller builds reach them. A null connection, and a certificate set without a current key, which LibreSSL dereferences, fault
