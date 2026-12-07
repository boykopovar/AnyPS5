# libSceLibreSsl3

## add Functional

- [RSA X9.31 padding](../../../core/libs/prx/libSceLibreSsl3/src/RsaCrypto.cpp) (libSceLibreSsl3) - not verified on the console. `RSA_private_encrypt`, `RSA_public_decrypt` and RSA `EVP_PKEY_sign` and `EVP_PKEY_verify` with `RSA_X931_PADDING` follow LibreSSL 4.0.0 [rsa_x931.c](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/rsa/rsa_x931.c), `rsa_eay.c` and `rsa_pmeth.c`. A zero signature value takes the `n - s` branch, read from `BN_mod_exp_mont_ct`, not measured. A length whose padding count wraps negative fails with `RSA_R_DATA_TOO_LARGE_FOR_KEY_SIZE`, assuming the console build wraps the signed subtraction. Inputs the module faults on: an X9.31 private encryption with another negative length or a null input of positive length, and `RSA_padding_add_PKCS1_PSS_mgf1` with a null key, or a null block or hash after its size checks pass.
