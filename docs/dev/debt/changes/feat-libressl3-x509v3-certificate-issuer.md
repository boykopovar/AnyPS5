# libSceLibreSsl3

## add Functional

- [X509V3_EXT_d2i certificateIssuer](../../../core/libs/prx/libSceLibreSsl3/src/X509V3ExtD2i.cpp) (libSceLibreSsl3) - not checked on a console. Method 771, which the `X509V3_EXT_d2i` entry lists as throwing, decodes `GENERAL_NAMES` like 85 and 86, because LibreSSL 4.0.0 [`x509_alt.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_alt.c#L123-L138) gives `certificate_issuer` the same `GENERAL_NAMES_it` as `issuer_alt_name`. Closes when: compared with the console.
