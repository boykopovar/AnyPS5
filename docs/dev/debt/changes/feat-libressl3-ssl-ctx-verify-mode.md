# libSceLibreSsl3

## add Functional

- [SSL_CTX_get_verify_mode](../../../core/libs/prx/libSceLibreSsl3/src/Ssl.cpp) (libSceLibreSsl3) - nothing is checked on the console. It returns `verify_mode` from the [LibreSSL 4.0.0](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libssl/ssl_lib.c) `SSL_CTX` in `ssl_local.h`, which is the `LibreSsl3SslCtx` layout. A context from `SSL_CTX_new` comes from libSceLibreSsl and uses the `LibreSslCtx` layout, so the method pointer chooses the layout: the module's `TLS_method` selects `LibreSsl3SslCtx`, any other method selects `LibreSslCtx`. A context built with a foreign method and the `LibreSsl3SslCtx` layout is therefore read at the wrong offset. A null context, which LibreSSL dereferences, throws. Closes when: compared with the console for both layouts.
