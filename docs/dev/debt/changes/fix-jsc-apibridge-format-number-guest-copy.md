# libSceJsc

## add Functional

- [WTF::TextStream::operator<<(FormatNumberRespectingIntegers)](../../../core/libs/prx/libSceJsc/src/ApiBridge.cpp) (libSceJsc) - copies the `FormatNumberRespectingIntegers` argument through `GuestCopyIn_nid_no_patch` while preserving `errno`, calling `GuestFault_nid_no_patch` on an unreadable pointer because WebKit dereferences the reference directly. A null argument still throws `std::invalid_argument`. Console behaviour is unmeasured.
