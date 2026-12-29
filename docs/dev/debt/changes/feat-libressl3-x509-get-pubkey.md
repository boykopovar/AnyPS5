# libSceLibreSsl3

## add Functional

- [X509_get_pubkey](../../../core/libs/prx/libSceLibreSsl3/src/X509PublicKeyAccessors.cpp) (libSceLibreSsl3) - nothing is checked on the console. It returns the key that `X509_get0_pubkey` reads from the certificate-info key or decodes from its subject public key info, then takes one reference with `EVP_PKEY_up_ref`, as [LibreSSL 4.0.0 x509_cmp.c and x_pubkey.c](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_cmp.c#L328-L333) do. A null certificate, certificate info or key structure returns null, and an unreadable certificate or key structure throws without a change. The 216-byte `X509`, 104-byte `X509_CINF` and 24-byte `X509_PUBKEY` layouts follow LibreSSL 4.0.0 and are not measured on the console. The `Native PKEY forwarding gaps` entry still lists this export because another pending fragment rewrites that entry. Closes when: compared with the console.
