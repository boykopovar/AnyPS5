# libSceLibreSsl3

## add Functional

- [ECDSA_size](../../../core/libs/prx/libSceLibreSsl3/src/EcdsaSize.cpp) (libSceLibreSsl3) - not checked on a console. It gives the DER size of a signature whose r and s both equal the group order, as LibreSSL 4.0.0 [`ecdsa.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/ecdsa/ecdsa.c#L164-L189) does, so r and s get no leading zero byte when the top bit of the order is clear, 139 bytes for P-521 instead of 141. Closes when: compared with the console.
