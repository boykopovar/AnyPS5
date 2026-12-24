# libSceLibreSsl3

## add Functional

- [X509_add1_ext_i2d](../../../core/libs/prx/libSceLibreSsl3/src/X509Add1ExtI2d.cpp) (libSceLibreSsl3) - encodes the extension value for the registered NIDs (bit string, octet string, integer, enumerated, IA5 string, generalized time, object and OCSP nonce) and adds, replaces or deletes the extension in the certificate's extension stack. DEFAULT, APPEND, REPLACE, REPLACE_EXISTING, KEEP_EXISTING and DELETE are handled; the SILENT flag suppresses the queued error. A successful add, replace or delete sets the certificate info's `encModified` flag, so `i2d_X509` rebuilds the TBSCertificate from the certificate info fields. NIDs with an unimplemented encoder still throw through `NotImplemented_nid_no_patch`; an unknown NID queues the extension error and returns 0. The console behaviour and the X509 layout are unverified. Closes when: compared with the console.

## remove `s8WMaKNjwvE`
