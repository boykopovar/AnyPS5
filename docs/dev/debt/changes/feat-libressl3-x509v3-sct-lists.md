# libSceLibreSsl3

## add Functional

- [X509V3_EXT_d2i SCT lists](../../../core/libs/prx/libSceLibreSsl3/src/X509V3ExtD2i.cpp) (libSceLibreSsl3) - not checked on a console. Methods 1018 and 1021 decode as LibreSSL 4.0.0 [`d2i_SCT_LIST`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/ct/ct_oct.c#L321-L446) into a stack of the 104-byte `sct_st` of `ct_local.h`, with the source and log entry type that [`ct_x509v3.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/ct/ct_x509v3.c#L89-L130) sets (1021 as an OCSP stapled response, as upstream does). The layout is private, and this library exports no `SCT_*` accessor or `SCT_LIST_free` yet. Closes when: compared with the console.
