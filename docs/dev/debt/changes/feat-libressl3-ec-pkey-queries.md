# libSceLibreSsl3

## change [EVP_PKEY_bits]

- [EVP_PKEY_bits](../../../core/libs/prx/libSceLibreSsl3/src/Key.cpp) has no console ABI or behavior verification; the console module's LibreSSL revision is unknown. Its `int (const EVP_PKEY*)` signature and dispatch assume [LibreSSL 4.0.0](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/evp/p_lib.c): a null key, method or callback returns 0, except that a method-less EC key (type 408) reports its group order bit length after checking that the nested group and order limbs are readable; otherwise it calls `pkey_bits` with the original key and returns its result. The method pointer at offset 8 uses the existing 32-byte key model. The callback offset 104 assumes that revision's LP64 `EVP_PKEY_ASN1_METHOD` layout in `evp_local.h`; another revision or layout may require a different offset. Closes when: measured on a PS5.
