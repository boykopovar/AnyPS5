# libSceLibreSsl3

## change [EC_KEY_set_asn1_flag]

- [EC_KEY_set_asn1_flag](../../../core/libs/prx/libSceLibreSsl3/src/EcKey.cpp) (libSceLibreSsl3) - nothing is checked on the console, and no EC encoder reads the stored flag yet. As in [LibreSSL 4.0.0](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/ec/ec_key.c) `ec_key.c`, it stores the flag on the key's group without validating it, and a key without a group is unchanged; a null or unreadable key and a group it cannot write fault, as LibreSSL dereferences them. It works only on keys and groups made by libSceLibreSsl. A new group's flag is 0, as in [LibreSSL 2.5.4](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/ec/ec_lib.c), the version libSceLibreSsl follows, where 4.0.0 starts at `OPENSSL_EC_NAMED_CURVE`; the console's default is unknown.
