# libSceLibreSsl3

## remove `4Q3bvOy4LY8`

## add Functional

- [tls_accept_socket](../../../core/libs/prx/libSceLibreSsl3/src/LibTlsTransport.cpp) (libSceLibreSsl3) - not checked on a console. It follows `tls_accept_fds` and `tls_server_conn` in LibreSSL 4.0.0 [tls_server.c](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libtls/tls_server.c): a non-server context fails with "not a server context", a failed accept nulls the output, a server whose last `tls_configure` did not succeed fails with "ssl failure", and the accepted context shares the retained config but owns its session. Unlike 4.0.0, which builds it at `tls_configure`, an accept reads the config as it is then, so later `tls_config_set_*` calls change it. Errors are set on the listening context. The host mbedTLS engine differs on wire bytes and lacks or changes TLS 1.3, SNI, ALPN, OCSP, tickets and client-certificate requests. A null output pointer and a bad descriptor fail instead of faulting. Closes when: measured on a console.
