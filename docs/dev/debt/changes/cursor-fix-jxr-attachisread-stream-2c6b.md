# libSceJxr

## add Functional

- [attachISRead stream](../../../core/libs/prx/libSceJxr/src/BitIo.cpp) (libSceJxr) - the guest stream is copied with `GuestCopyIn_nid_no_patch` before each of the get-position, set-position and read callbacks, and caller `errno` is preserved across those copies. An unreadable stream throws `std::invalid_argument` as a host-safety fallback instead of crashing the host. Console behaviour on unmapped stream memory is unmeasured.
