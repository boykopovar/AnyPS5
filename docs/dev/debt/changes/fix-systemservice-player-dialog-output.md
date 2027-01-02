# libSceSystemService

## add Functional

- [sceSystemServiceInitializePlayerDialogParam](../../../core/libs/prx/libSceSystemService/Export.cpp) - the native console behavior for an unmapped non-null pointer is not measured: the 0x40-byte initialized descriptor is written through `GuestCopyOut_nid_no_patch` rather than direct guest dereferences, and on such a pointer the host throws `std::invalid_argument` while preserving host `errno`; a null parameter calls `GuestFault_nid_no_patch`, as measured on firmware 11.60.
