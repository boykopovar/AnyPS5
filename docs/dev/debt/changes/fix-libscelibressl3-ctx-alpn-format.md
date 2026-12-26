# libSceLibreSsl3

## add Functional

- [SSL_CTX_set_alpn_protos](../../../core/libs/prx/libSceLibreSsl3/src/Ssl.cpp) (libSceLibreSsl3) - nothing is checked on the console. It follows LibreSSL 4.0.0 [ssl_lib.c](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libssl/ssl_lib.c#L1887-L1913), which rejects a malformed list; libSceLibreSsl's export of the same name follows 2.5.4, which does not check it. A context of the module's own `TLS_method` uses the 4.0.0 layout, which is not measured. No handshake sends the list. Closes when: the export and the context layout are verified on a console.
