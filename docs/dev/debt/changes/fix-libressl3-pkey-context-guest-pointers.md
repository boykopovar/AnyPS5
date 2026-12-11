# libSceLibreSsl3

## add Unknown function info

- [EVP_PKEY_CTX digest/derive/verify guest pointer validation](../../../core/libs/prx/libSceLibreSsl3/src/PkeyContext.cpp) (libSceLibreSsl3) - Console fault behaviour on unmapped or unwritable guest memory is unverified; `EVP_DigestSignInit`, `EVP_DigestSignFinal`, `EVP_DigestVerifyInit`, `EVP_DigestVerifyFinal`, `RSA_pkey_ctx_ctrl`, `EVP_PKEY_CTX_new`, `EVP_PKEY_derive_set_peer`, `EVP_PKEY_derive`, `EVP_PKEY_verify`, and EC `EVP_PKEY_CTX_ctrl` throw instead of faulting when guest contexts, `pctx`, digest methods/data, ASN.1 methods, EC keys/groups, output buffers/lengths, or signature spans are unreadable or unwritable, preserving `errno` and avoiding leaks.
