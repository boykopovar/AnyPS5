# libSceLibreSsl3

## change [SSL_CTX_set_timeout]

- [SSL_CTX_set_timeout](../../../core/libs/prx/libSceLibreSsl3/src/Ssl.cpp) - not checked on a console. The swap and the null result of 0 follow [LibreSSL 4.0.0 `ssl_sess.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libssl/ssl_sess.c), and the field offset is the existing `LibreSsl3SslCtx` layout. The setter uses that layout when the context method is `TLS_method`, and the `LibreSslCtx` layout of libSceLibreSsl for other methods. A timeout is not range checked, as in LibreSSL.
