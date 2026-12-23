# libSceLibreSsl3

## add Functional

- [X509_set_issuer_name and X509_set_pubkey modified flag](../../../core/libs/prx/libSceLibreSsl3/src/X509SetIssuerName.cpp) (libSceLibreSsl3) - once the certificate and its certificate info are non-null, both setters set the cached certificate-info encoding's `modified` flag (offset 96) before they check the name or key, as LibreSSL 4.0.0 [x509_set.c](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_set.c#L130-L242) does. `i2d_X509` therefore no longer writes the stale decoded bytes after `X509_set_version` or `X509_set_issuer_name`; it rebuilds the TBSCertificate from the certificate info fields, using `cert_info->signature` for the inner signature algorithm. After `X509_set_pubkey` it still throws, because that setter stores only a key pointer. Not measured on the console.
