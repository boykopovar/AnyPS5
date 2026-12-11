# libSceLibreSsl3

## add Functional

- [X509_CRL_free guest pointer](../../../core/libs/prx/libSceLibreSsl3/src/X509Crl.cpp) (libSceLibreSsl3) raises `GuestFault_nid_no_patch` when the `references` field of the CRL is unreadable or, for a shared CRL, not writable; derived from LibreSSL `x509_crl.c` and not measured on the console. Only `references` is read through `GuestCopyIn_nid_no_patch`; when the last reference is dropped, the CRL contents are still accessed directly while they are freed.
