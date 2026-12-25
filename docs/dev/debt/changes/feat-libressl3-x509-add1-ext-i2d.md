# libSceLibreSsl3

## add Functional

- [X509_add1_ext_i2d](../../../core/libs/prx/libSceLibreSsl3/src/X509Add1ExtI2d.cpp) (libSceLibreSsl3) - `otherName`, `directoryName`, `ediPartyName` and NIDs without an encoder throw through `NotImplemented_nid_no_patch`; the console behaviour and the X509 layout are unverified. Bit and octet string, integer, enumerated, IA5 string, generalized time, object, OCSP nonce, general names, authority key identifier and access description values are encoded; all operation flags are handled and SILENT suppresses the queued error. Success sets `encModified`, so `i2d_X509` rebuilds the TBSCertificate. An unknown NID queues the extension error and returns 0. Closes when: compared with the console.

## remove `s8WMaKNjwvE`
