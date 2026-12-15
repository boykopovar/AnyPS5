# libSceLibreSsl

## add Functional

- [EC_KEY_get0_private_key](../../../core/libs/prx/libSceLibreSsl/src/Ec.cpp) (libSceLibreSsl) - nothing is checked on the console. The getter takes `const EcKey*`, reads the `privateKey` pointer at offset 32 of the 64-byte `EcKey`, and returns a borrowed 24-byte `Bignum` holding the private scalar, or null when the key has no private key. The returned `Bignum` is owned by the key and changes on the next key generation. A null key throws where LibreSSL 2.5.4 [`ec_key.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/ec/ec_key.c) dereferences it. Closes when: measured on a PS5.
