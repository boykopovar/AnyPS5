# libSceLibreSsl

## add Functional

- [SSL_CTX_set_timeout](../../../core/libs/prx/libSceLibreSsl/src/SslCtx.cpp) (libSceLibreSsl) - nothing is checked on the console. The setter reads and writes the 64-bit `session_timeout` at offset 24 of the 120-byte `SSL_CTX` layout, returning the previous value, as LibreSSL 2.5.4 [ssl_sess.c](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl_sess.c#L816-L827) does. A null context returns 0 without touching memory. An unreadable or unwritable context throws. Closes when: compared with the console.
