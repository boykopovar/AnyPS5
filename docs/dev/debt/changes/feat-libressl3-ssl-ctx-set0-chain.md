# libSceLibreSsl3

## add Functional

- [SSL_CTX_set0_chain](../../../core/libs/prx/libSceLibreSsl3/src/SslCtxSet0Chain.cpp) (libSceLibreSsl3) - stores the chain pointer in the context's `extraCerts` field and returns 1; a null context returns 0. Stack ownership is not implemented: the previous chain is not freed, and nothing frees the stored chain when the context is freed, so a caller-supplied chain stays with the caller. Console behaviour is unverified. Closes when: ownership and the console behaviour are checked.

## remove `UHkYqkyfwOs`
