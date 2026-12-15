# libSceLibreSsl

## add Functional

- [EC_KEY_set_private_key](../../../core/libs/prx/libSceLibreSsl/src/Ec.cpp) (libSceLibreSsl) - nothing is checked on the console. The setter reads the input `Bignum` fields `top`, `d`, and `neg`, and reads the `group` pointer at offset 16 of the 64-byte `EcKey` to bind the new `EcPrivateKey::curve`. It writes `EcKey::privateKey` at offset 32 and the new `EcPrivateKey` fields `value` and `guestValue` (null). It clears the cached guest `Bignum` by deleting the old `EcPrivateKey`, whose destructor calls `BN_free_nid_postfix`; the old guest pointer becomes invalid and the next getter returns a new pointer. A null input frees the private key and returns 0. A null key throws where LibreSSL 2.5.4 [`ec_key.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/ec/ec_key.c#L427-L433) dereferences it. Closes when: measured on a PS5.
