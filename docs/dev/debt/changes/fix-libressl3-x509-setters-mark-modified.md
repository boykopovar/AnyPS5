# libSceLibreSsl3

## add Functional

- [X509_set_issuer_name and X509_set_pubkey modified flag](../../../core/libs/prx/libSceLibreSsl3/src/X509SetIssuerName.cpp) (libSceLibreSsl3) - once the certificate and its certificate info are non-null, both setters set the cached certificate-info encoding's `modified` flag (offset 96) before they check the name or key, as LibreSSL 4.0.0 [x509_set.c](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_set.c#L130-L242) does. `i2d_X509` therefore no longer writes the stale decoded bytes after either setter; it rebuilds the TBSCertificate from the certificate info fields. Not measured on the console.
