# libSceLibreSsl3

## change [EVP_PKEY_base_id]

- [EVP_PKEY_base_id and EVP_PKEY_type](../../../core/libs/prx/libSceLibreSsl3/src/PkeyBaseId.cpp) (libSceLibreSsl3) - nothing is checked on the console. `EVP_PKEY_type` returns the base `pkey_id` it finds for a type in the `asn1_methods` table of [LibreSSL 4.0.0](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/evp/p_lib.c#L149-L164) `p_lib.c`, and `EVP_PKEY_base_id` returns it for the key's `type`: RSA2 maps to RSA, DSA1 to DSA4 map to DSA, the other listed types return themselves and any other type, the GOST types that 3.7.3 still lists included, returns `NID_undef`. `type` is the first field in 4.0.0 and in the [2.5.4 layout](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/evp/evp.h) of the keys the forwarded `EVP_PKEY_new` returns. A null key, which LibreSSL dereferences, throws. Closes when: compared with the console.
