# libSceJsc

## add Functional

- [WTF string creation guest pointers](../../../core/libs/prx/libSceJsc/src/WtfStringCreate.cpp) (libSceJsc) - non-null `WTF::String`, `StringImpl`, character input buffers and `toUIntStrict`'s `ok` output pointer are read and written through `GuestCopyIn_nid_no_patch`, `GuestWritable_nid_no_patch` and `GuestCopyOut_nid_no_patch` while preserving `errno`, calling `GuestFault_nid_no_patch` on unreadable or unwritable pointers because WebKit dereferences them directly. Null arguments and overflow limits keep their existing exceptions. Console behaviour is unmeasured.
