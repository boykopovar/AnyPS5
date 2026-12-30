# libSceNKWebKit

## add Functional

- [WebCore::AdClickAttribution guest pointers](../../../core/libs/prx/libSceNKWebKit/src/AdClickAttribution.cpp) (libSceNKWebKit) - all eleven exports read and write non-null `AdClickAttribution`, `URL`, `Conversion`, `StringImpl`, character payload and output-slot pointers through `GuestCopyIn_nid_no_patch`, `GuestWritable_nid_no_patch` and `GuestCopyOut_nid_no_patch` while preserving `errno`, calling `GuestFault_nid_no_patch` on unreadable or unwritable memory because WebKit dereferences them directly. Null arguments and a nonempty string with a null character pointer keep throwing `std::invalid_argument`. Console behaviour is unmeasured.
