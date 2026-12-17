# libSceLibreSsl3

## add Functional

- [SSL_CTX_get_timeout](../../../core/libs/prx/libSceLibreSsl3/src/Ssl.cpp) (libSceLibreSsl3) - not checked on a console. The getter reads the 64-bit `session_timeout` field and returns 0 for a null context, as [LibreSSL 4.0.0 `ssl_sess.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libssl/ssl_sess.c) does. An unreadable context throws. Closes when: compared with the console.
