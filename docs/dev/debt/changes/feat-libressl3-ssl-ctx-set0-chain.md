# libSceLibreSsl3

## add Functional

- [SSL_CTX_set0_chain](../../../core/libs/prx/libSceLibreSsl3/src/SslCtxSet0Chain.cpp) (libSceLibreSsl3) - replaces the context's `extraCerts` stack through the existing clear-chain path, releasing the previous stack and its certificate references, then stores the caller's chain pointer and returns 1; a null context returns 0. Releasing a stored chain during `SSL_CTX_free` still reports the existing missing-object-teardown path for a non-empty chain, and console behaviour is unverified. Closes when: context-free handling and the console behaviour are checked.

## remove `UHkYqkyfwOs`
