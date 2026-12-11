# libSceLibreSsl3

## add Functional

- [X509V3_EXT_d2i autonomousSysNum](../../../core/libs/prx/libSceLibreSsl3/src/X509V3ExtD2i.cpp) (libSceLibreSsl3) - not checked on a console. Method 291, which the `X509V3_EXT_d2i` entry lists as throwing, decodes into the 16-byte RFC 3779 `ASIdentifiers` of LibreSSL 4.0.0 [`x509_asid.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_asid.c#L79-L190): optional EXPLICIT `[0]` asnum and `[1]` rdi, each a 16-byte `ASIdentifierChoice` of inherit (`NULL`, stored as 1) or a stack of 16-byte `ASIdOrRange` (id or `ASRange` of two integers). Malformed values give `tasn_dec.c` reason queues for the tested vectors; integer content errors are those of `d2i_ASN1_INTEGER` plus the nesting. Decoding does not canonicalize. Indefinite lengths throw. No `ASIdentifiers_free` exists yet. Closes when: the BER forms are decoded and the module is measured.
