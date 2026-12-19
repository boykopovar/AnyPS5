# libSceLibreSsl

## add Functional

- [PEM_write_bio_X509](../../../core/libs/prx/libSceLibreSsl/src/PemWriteX509.cpp) - writes the certificate as the DER `SEQUENCE` of the cached TBSCertificate (`X509_CINF.enc`), its signature algorithm and the signature, so a certificate whose encoding was never filled by decoding, or whose `modified` flag is set, throws instead of encoding the certificate fields itself. The signature algorithm parameter is encoded only when it is absent or a `NULL` or object identifier, so the `SEQUENCE` parameters of RSA-PSS or DSA throw. A certificate, certificate info, cached encoding, algorithm or signature that cannot be read raises `GuestFault_nid_no_patch`, since upstream dereferences them. Console behaviour and the Windows output are unverified. Closes when: compared with the console.
