# libSceLibreSsl

## change [X509_NAME_get_entry, X509_NAME_ENTRY_get_data]

- [X509_NAME_get_entry, X509_NAME_ENTRY_get_data](../../../core/libs/prx/libSceLibreSsl/src/X509Name.cpp) (libSceLibreSsl) - nothing is checked on the console. Layouts and results follow [LibreSSL 2.5.4](https://github.com/libressl/openbsd/tree/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto) `x509.h`, `x509name.c` and `stack.c`, the version in the [firmware 13.40 measurements](https://github.com/boykopovar/AnyPS5/discussions/8981#discussioncomment-19111214). `OCSP_response_get1_basic` creates names for a responder ID by name; other names come from the caller. A positive entry count with a null entry array, which LibreSSL dereferences, throws
