# libSceIcu

## add Functional

- [uloc_getLanguage, uloc_getCountry and uloc_getScript](../../../core/libs/prx/libSceIcu/LocaleCore.cpp) (libSceIcu) read the status and the locale and write the result and the status with `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch`, as `uloc_getBaseName` does, so an inaccessible one throws `std::invalid_argument` with `errno` unchanged. This is a host-safety fallback; the console's behaviour for an inaccessible pointer is not measured. An unchanged status is not written back.
