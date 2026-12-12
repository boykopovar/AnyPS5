# libSceLibreSsl3

## add Functional

- [X509_sign](../../../core/libs/prx/libSceLibreSsl3/src/X509Sign.cpp) (libSceLibreSsl3) - nothing is checked on the console. A digest and key type with no signature algorithm in the module's `OBJ_find_sigid_algs` table, such as HMAC with SHA-256 or RSA with SHA-512/256, first runs `EVP_DigestSignInit` as LibreSSL 4.0.0 [`ASN1_item_sign`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/asn1/asn1_item.c#L222-L241) does, returning 0 if it fails, and then returns 0 with `ASN1_R_DIGEST_AND_KEY_TYPE_NOT_SUPPORTED` queued, as `asn1_item_set_algorithm_identifiers` does. The certificate is left as it was, where [`X509_sign`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x_all.c#L425-L432) first marks the certificate info's cached encoding modified. Closes when: compared with the console.
