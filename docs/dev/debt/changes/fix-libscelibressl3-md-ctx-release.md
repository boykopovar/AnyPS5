# libSceLibreSsl3

## add digest context release
- [EVP_MD_CTX_cleanup and EVP_MD_CTX_destroy](../../../core/libs/prx/libSceLibreSsl3/src/EvpMdRelease.cpp) (libSceLibreSsl3) - nothing is checked on the console. A key context of libSceLibreSsl3 is freed by libSceLibreSsl3 after the digest cleanup, any key context is kept when the digest context is flagged `EVP_MD_CTX_FLAG_KEEP_PKEY_CTX`, and the rest of the context is released by the body of libSceLibreSsl's `EVP_MD_CTX_cleanup` as before, so a context holding an engine still throws. Closes when: compared with the console.
