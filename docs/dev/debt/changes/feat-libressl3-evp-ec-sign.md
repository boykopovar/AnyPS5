# libSceLibreSsl3

## add Functional

- [EVP_PKEY_sign, EVP_DigestSign and EVP_PKEY_size with an EC key](../../../core/libs/prx/libSceLibreSsl3/src/PkeyContext.cpp) (libSceLibreSsl3) - nothing is checked on the console. They follow `pkey_ec_sign` of LibreSSL 4.0.0 [`ec_pmeth.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/ec/ec_pmeth.c): SHA-1 without a set digest, `ECDSA_size` for the length query and for `EVP_PKEY_size` of an EC key without a method (`ec_size` of `ec_ameth.c`), `EC_R_BUFFER_TOO_SMALL` for a shorter buffer, and no digest length check. A context without a native EC key throws, and signing goes through the parent's `ECDSA_sign`, not the key's method. Closes when: compared with the console.
