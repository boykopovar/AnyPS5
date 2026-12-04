# libSceJsc

## add Unknown function info

- [JSString release](../../../core/libs/prx/libSceJsc/Export.cpp) (libSceJsc) - `JSStringRelease_nid_postfix` probes the handle with `GuestCopyIn_nid_no_patch` before reading the reference count; an unreadable handle throws `std::invalid_argument`, as a null handle does, because console behavior on an unmapped `JSStringRef` is unmeasured.
