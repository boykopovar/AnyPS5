# libSceLibreSsl3

## add Functional

- [RSA X9.31 and PSS padding](../../../core/libs/prx/libSceLibreSsl3/src/RsaCrypto.cpp) (libSceLibreSsl3) - not verified on the console. X9.31 in `RSA_private_encrypt`, `RSA_public_decrypt` and RSA `EVP_PKEY_sign` and `EVP_PKEY_verify` follows LibreSSL 4.0.0 [rsa_x931.c](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/rsa/rsa_x931.c), `rsa_eay.c` and `rsa_pmeth.c`; signed length arithmetic is taken to wrap. `RSA_padding_add_PKCS1_PSS_mgf1` throws when the salt length makes its size check wrap, since the console then tries `malloc(sLen)`. Inputs the module faults on: a negative X9.31 private-encryption length that does not wrap, a null input of positive length, a null output for a recovered X9.31 payload; for `RSA_padding_add_PKCS1_PSS_mgf1`, a null key, a negative automatic salt length, or a null block or hash after its size checks pass.
