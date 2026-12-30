# libSceLibreSsl3

## add Functional

- [ASN1_TYPE_free guest object](../../../core/libs/prx/libSceLibreSsl3/src/EcdsaSig.cpp) (libSceLibreSsl3) raises `GuestFault_nid_no_patch` for an unreadable object pointer, derived from LibreSSL `a_type.c` and not measured on the console; only the first object is read through `GuestCopyIn_nid_no_patch`, the nested elements are still accessed directly.
