# libSceLibreSsl3

## add Functional

- [SSL_CIPHER_get_name](../../../core/libs/prx/libSceLibreSsl3/src/Cipher.cpp) (libSceLibreSsl3) - nothing is checked on the console. It returns the `name` pointer of the [LibreSSL 4.0.0](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libssl/ssl_ciph.c) `SSL_CIPHER` in `ssl_local.h`, without a copy. A null cipher returns `"(NONE)"`, as LibreSSL does, and a stored null name stays null. An unreadable cipher throws. Closes when: compared with the console.
