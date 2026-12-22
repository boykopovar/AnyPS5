# libSceLibreSsl3

## add Functional

- [SSL_get_ex_new_index, SSL_CTX_get_ex_new_index](../../../core/libs/prx/libSceLibreSsl3/src/ExDataIndex.cpp) (libSceLibreSsl3) - not checked on a console. As in LibreSSL 4.0.0 [`crypto_ex_data.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/crypto_ex_data.c#L87-L145), the first index of a class is 1, so index 0 stays free for `SSL_set_app_data` and `SSL_CTX_set_app_data`. The indexes share libSceLibreSsl's list, which has no limit; 4.0.0 gives -1 after index 31. `SSL_get_ex_data_X509_STORE_CTX_idx` still gives libSceLibreSsl's index. Closes when: compared with the console.
