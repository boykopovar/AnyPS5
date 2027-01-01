# libSceLibreSsl3

## change [EVP_MD_CTX_free and EVP_DigestInit]

- [EVP_MD_CTX_free and EVP_DigestInit](../../../core/libs/prx/libSceLibreSsl3/src/EvpDigest.cpp) - non-null engine ownership is unknown and throws, including an engine installed by cleanup. Owned non-null `EVP_PKEY_CTX` destruction is unknown and throws after digest cleanup; `KEEP_PKEY_CTX` preserves caller ownership. `EVP_DigestInit` follows LibreSSL 4.0.0 `evp_digest.c`: digest-state allocation failure and negative sizes leave the type and update set, queue `ERR_R_MALLOC_FAILURE` (6, 0xfff, 65) and return 0; a null context, a null type (after clearing the context) and a missing `init` callback raise `GuestFault_nid_no_patch`. Free accepts a negative-size descriptor when it has no owned data to release; releasing non-null data with a negative size throws after cleanup. `EVP_DigestInit` clears the context without freeing previous state, as upstream does; callers must release previous state first to avoid a leak.
