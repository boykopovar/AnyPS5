# libSceLibreSsl3

## add Functional

- [X509V3_EXT_d2i OCSP CrlID](../../../core/libs/prx/libSceLibreSsl3/src/X509V3ExtD2i.cpp) (libSceLibreSsl3) - not checked on a console. Method 367, which the `X509V3_EXT_d2i` entry lists as throwing, decodes into the 24-byte `OCSP_CRLID` of LibreSSL 4.0.0 [`ocsp_asn.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/ocsp/ocsp_asn.c#L945-L975): optional `[0]` IA5String, `[1]` INTEGER and `[2]` GeneralizedTime, each EXPLICIT. Malformed values give `tasn_dec.c` reason queues for the tested vectors; a field content error gives the queue of the same value at top level plus two nested errors. An indefinite length throws. No `OCSP_CRLID_free` exists yet. Closes when: the BER forms are decoded and the module is measured.
