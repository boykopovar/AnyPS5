# libSceLibreSsl3

## remove `X509_check_akid`

## add Functional

- [X509_check_akid](../../../core/libs/prx/libSceLibreSsl3/src/X509CheckAkid.cpp) - not measured on a PS5. An issuer name whose `modified` flag is set is re-encoded before comparing, as LibreSSL 4.0.0 `X509_NAME_cmp` does, through the same re-encoding as `X509_CRL_get0_by_cert`; absent canonical bytes fall back to comparing the encoded DER. The key identifier is compared only with the `skid` cached at offset 96 of the certificate, which no export fills yet, so it is skipped for decoded certificates, as LibreSSL skips it before caching extensions. The key identifier, the serial number (sign first) and the first directory name of the issuer names are compared as in LibreSSL 4.0.0 [`X509_check_akid`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_purp.c#L853-L890), returning `X509_V_ERR_AKID_SKID_MISMATCH` (30) or `X509_V_ERR_AKID_ISSUER_SERIAL_MISMATCH` (31); a null or unreadable field that LibreSSL would dereference throws.
