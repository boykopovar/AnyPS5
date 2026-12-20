# libSceLibreSsl3

## add Functional

- [X509_CRL_get_ext_d2i guest pointer](../../../core/libs/prx/libSceLibreSsl3/src/X509Crl.cpp) (libSceLibreSsl3) raises `GuestFault_nid_no_patch` when the `crl` pointer field of the CRL or the `extensions` pointer field of its info is unreadable; derived from LibreSSL `x509_ext.c` (`X509_CRL_get_ext_d2i`, tag OPENBSD_7_0_BASE, lines 105-108) and not measured on the console. Only those two pointer fields are read through `GuestCopyIn_nid_no_patch`; the extension stack and its entries are still accessed directly. The null `crl` and null info `std::invalid_argument` throws are unchanged.
