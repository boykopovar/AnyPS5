# libSceLibreSsl3

## add Functional

- [HMAC EVP_PKEY method](../../../core/libs/prx/libSceLibreSsl3/src/PkeyContext.cpp) (libSceLibreSsl3) - not verified on the console. `EVP_DigestSignInit` and `EVP_DigestSignFinal` with an HMAC key follow LibreSSL 4.0.0 [hm_pmeth.c](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/hmac/hm_pmeth.c), `hm_ameth.c` (default digest SHA-1) and `m_sigver.c`; the `ENGINE` argument of both init functions is ignored, as there. `keygen` and `ctrl_str` are not modelled (the module exports neither `EVP_PKEY_keygen` nor `EVP_PKEY_CTX_ctrl_str`). `EVP_DigestVerifyInit` throws when it would create the context for a key type that cannot verify (HMAC, HKDF): LibreSSL returns 0 with `EVP_R_OPERATION_NOT_SUPPORTED_FOR_THIS_KEYTYPE` and keeps the new context in the `EVP_MD_CTX`. Faults: `EVP_DigestSignFinal` without an `EVP_PKEY_CTX` or with a null length, and an HMAC digest initialisation without a key.
