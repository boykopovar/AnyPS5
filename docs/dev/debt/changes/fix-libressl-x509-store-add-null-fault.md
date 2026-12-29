# libSceLibreSsl

## change [X509_LOOKUP_file and X509_STORE_add_lookup]

- [X509_LOOKUP_file and X509_STORE_add_lookup](../../../core/libs/prx/libSceLibreSsl/src/X509Store.cpp) are unverified on PS5. The 80-byte method, the 32-byte lookup, the stack growth and the results follow LibreSSL 2.5.4 [`by_file.c`, `x509_lu.c`](https://github.com/libressl/openbsd/tree/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/x509) and `stack.c`, unchanged in 2.7. The file method's `ctrl`, which loads PEM certificates and CRLs, throws: there is no certificate model. A guest-supplied method's `new_item`, `shutdown` and `free` are called as `x509_lu.c` does. A null store, method or listed lookup faults, as in LibreSSL. A lookup stack with `num_alloc <= 0` or a negative count throws where LibreSSL would call `realloc` with a bad size
