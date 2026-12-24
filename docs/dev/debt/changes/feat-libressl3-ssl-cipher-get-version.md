# libSceLibreSsl3

## add Functional

- [SSL_CIPHER_get_version](../../../core/libs/prx/libSceLibreSsl3/src/Cipher.cpp) (libSceLibreSsl3) - nothing is checked on the console. It follows LibreSSL 4.0.0 [ssl_ciph.c](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libssl/ssl_ciph.c#L1463-L1469): a null cipher returns `(NONE)` and every non-null cipher returns `TLSv1/SSLv3` without reading the cipher. The `_nid_disambig1` name keeps the NID `ObitwxybGKk` while `libSceLibreSsl` declares the plain name. The layout is what `SSL_get_current_cipher` forwards and is not console-verified. Closes when: compared with the console.
