# libSceLibreSsl

## add Functional

- [SSL_get_fd descriptor lookup](../../../core/libs/prx/libSceLibreSsl/src/SslBio.cpp) (libSceLibreSsl) - a descriptor `BIO` other than the socket `BIO`s of `SSL_set_fd` and `BIO_new_socket` throws in `SSL_get_fd`, `SSL_connect`, `SSL_accept` and later I/O instead of answering through its `BIO_C_GET_FD` control; nothing is checked on the console. The lookup takes the first `BIO` of the read chain whose type has `BIO_TYPE_DESCRIPTOR`, as LibreSSL 2.5.4's [SSL_get_rfd](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl_lib.c#L599-L610) does. `BIO_new_socket` has the `BIO_TYPE_SOCKET` type (0x505) of [bss_sock.c](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/bio/bss_sock.c#L76-L77).

## change [SSL_connect and SSL_accept unmodelled configurations]

- [SSL_connect and SSL_accept unmodelled configurations](../../../core/libs/prx/libSceLibreSsl/src/SslIo.cpp) (libSceLibreSsl) - they throw for an SSL with no BIO, separate read and write BIOs, a BIO callback or a filter `BIO` such as `BIO_f_ssl` in front of the socket (also in later I/O, since the engine uses the descriptor directly and never runs them), a descriptor that is not a guest socket, a message, info, verify or certificate-verify callback, an ALPN list, a status request, an `SSL_SESSION`, a verification depth, trusted certificates in the store, TLS 1.2 disabled by options or version limits, a server with `SSL_VERIFY_PEER`, a call after a failed handshake, and an engine failure other than the verification and no-shared-cipher cases. Nothing is checked on the console.
