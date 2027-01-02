# libSceJsc

## add Functional

- [WTF::base64URLDecode guest pointers](../../../core/libs/prx/libSceJsc/src/WtfBase64.cpp) (libSceJsc) - non-null `WTF::String`, `StringImpl`, character payload and output `Vector` pointers are read and written through `GuestCopyIn_nid_no_patch`, `GuestWritable_nid_no_patch` and `GuestCopyOut_nid_no_patch` while preserving `errno`, calling `GuestFault_nid_no_patch` on unreadable or unwritable pointers before modifying or releasing the existing `Vector` buffer because WebKit dereferences them directly. Null arguments and a nonempty string with a null character pointer keep throwing `std::invalid_argument`. Console behaviour is unmeasured.
