# libSceLibreSsl3

## add Functional

- [SSL_CTX_get_verify_mode](../../../core/libs/prx/libSceLibreSsl3/src/Ssl.cpp) (libSceLibreSsl3) - nothing is checked on the console. It returns `verify_mode` from the 568-byte `SSL_CTX` of [LibreSSL 4.0.0](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libssl/ssl_lib.c) `ssl_lib.c` and `ssl_local.h`. This module creates no context yet, so only caller-built contexts reach it, and the console layout is not measured. A null context, which LibreSSL dereferences, throws. Closes when: compared with the console.
