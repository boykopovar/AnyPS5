# libSceLibreSsl

## change [SSL_set_fd and SSL_get_fd]

- [SSL_set_fd and SSL_get_fd](../../../core/libs/prx/libSceLibreSsl/src/SslBio.cpp) (libSceLibreSsl) - nothing is checked on the console. `SSL_set_fd` creates the socket `BIO` of [BIO_new_socket](../../../core/libs/prx/libSceLibreSsl/src/BioFileSocket.cpp) with `BIO_NOCLOSE` and accepts any integer, as LibreSSL 2.5.4's [ssl_lib.c](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl_lib.c#L626-L642) does; its 104-byte `BIO` and 80-byte `BIO_METHOD` match 2.5.4 x86-64, except that the method has no create callback. TLS I/O on -1, closed fds and non-sockets fail with `SSL_ERROR_SYSCALL` and `EBADF` (console reports `ENOTSOCK`). A null connection, which LibreSSL dereferences, faults.
