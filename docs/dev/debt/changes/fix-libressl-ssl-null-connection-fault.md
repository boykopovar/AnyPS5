# libSceLibreSsl

## change [SSL_set_ex_data]

- [SSL_set_ex_data](../../../core/libs/prx/libSceLibreSsl/src/Ssl.cpp) - not measured on a PS5. Its `CRYPTO_EX_DATA` offset (272) follows the LP64 layout in LibreSSL 2.5.4 [`ssl_locl.h`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl_locl.h#L611-L723); allocation, sparse null entries, growth, and the ignored result of setting a negative index follow [`ssl_lib.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl_lib.c#L2837-L2840), [`ex_data.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/ex_data.c#L602-L626) and [`stack.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/stack/stack.c#L116-L176). A null connection or internal state faults, as LibreSSL dereferences it; unknown stack layouts throw.

## change [SSL_get_SSL_CTX, SSL_get_rbio

- [SSL_get_SSL_CTX, SSL_get_rbio, SSL_get_wbio, SSL_version, SSL_get_verify_result, SSL_get_shutdown, SSL_want](../../../core/libs/prx/libSceLibreSsl/src/Ssl.cpp) (libSceLibreSsl) - nothing is checked on the console. Layouts and results follow [LibreSSL 2.5.4](https://github.com/libressl/openbsd/tree/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl) `ssl.h`, `ssl_locl.h` and `ssl_lib.c`, the version in the [firmware 13.40 measurements](https://github.com/boykopovar/AnyPS5/discussions/8981#discussioncomment-19111214). A null connection, and for the fields kept in `ssl_internal_st` a null internal state, which LibreSSL dereferences, fault
