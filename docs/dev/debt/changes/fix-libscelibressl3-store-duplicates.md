# libSceLibreSsl3

## add Functional

- [X509_STORE_add_cert, X509_STORE_add_crl](../../../core/libs/prx/libSceLibreSsl3/src/X509StoreAdd.cpp) (libSceLibreSsl3) - not checked on a console. They follow LibreSSL 4.0.0 [`x509_lu.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_lu.c#L333-L404), which 3.7.3 matches: an object the store already holds is not added again, and the call returns 1 without queueing `X509_R_CERT_ALREADY_IN_HASH_TABLE`. The store and the match are libSceLibreSsl's, and the module's file and directory loaders keep libSceLibreSsl's rule, which rejects and frees a duplicate, through a helper of their own. Closes when: compared with the console.
