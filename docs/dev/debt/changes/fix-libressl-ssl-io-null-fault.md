# libSceLibreSsl

## change [SSL_get_error]

- [SSL_get_error](../../../core/libs/prx/libSceLibreSsl/src/SslIo.cpp) (libSceLibreSsl) - nothing is checked on the console. It follows [LibreSSL 2.5.4](https://github.com/libressl/openbsd/tree/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl) `ssl_lib.c`: a result above zero, the error queue, `rwstate` with the BIO retry flags and reason, then a received `close_notify` in `SSL3` state decide the code. A null or unreadable connection, internal state or BIO behind `rwstate`, which LibreSSL dereferences, faults; a null `SSL3` state throws.
