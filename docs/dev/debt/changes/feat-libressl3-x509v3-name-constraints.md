# libSceLibreSsl3

## add Functional

- [X509V3_EXT_d2i nameConstraints](../../../core/libs/prx/libSceLibreSsl3/src/X509V3ExtD2i.cpp) (libSceLibreSsl3) - not checked on a console. Method 666, which the `X509V3_EXT_d2i` entry lists as throwing, decodes into the 16-byte `NAME_CONSTRAINTS` of LibreSSL 4.0.0 [`x509_ncons.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_ncons.c#L107-L170): optional `[0]` and `[1]` IMPLICIT stacks of 24-byte `GENERAL_SUBTREE` (base name, optional `[0]` minimum and `[1]` maximum integers). Malformed values give `tasn_dec.c` reason queues for the tested vectors; bound content errors are those of `d2i_ASN1_INTEGER` plus two nested errors. Indefinite lengths throw. No `NAME_CONSTRAINTS_free` exists yet. Closes when: the BER forms are decoded and the module is measured.
