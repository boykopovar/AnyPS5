# libSceLibreSsl3

## add Functional

- [X509V3_EXT_d2i certificateIssuer and acceptableResponses](../../../core/libs/prx/libSceLibreSsl3/src/X509V3ExtD2i.cpp) (libSceLibreSsl3) - not checked on a console. Methods 771 and 368, which the `X509V3_EXT_d2i` entry lists as throwing, reuse existing decoders as LibreSSL 4.0.0 does: 771 decodes `GENERAL_NAMES` like 85 and 86, because [`x509_alt.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_alt.c#L123-L138) gives `certificate_issuer` the same `GENERAL_NAMES_it` as `issuer_alt_name`; 368 decodes a `STACK_OF(ASN1_OBJECT)` like 126, because [`x509_extku.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_extku.c#L97-L110) gives OCSP `acceptableResponses` the `EXTENDED_KEY_USAGE_it` of extendedKeyUsage. Closes when: compared with the console.
