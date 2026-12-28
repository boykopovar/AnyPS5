# libSceFreeTypeOl

## add Functional

- [sceFreeTypeOlFtaRemoveModule*](../../../core/libs/prx/libSceFreeTypeOl/ModuleWrappers.cpp) (libSceFreeTypeOl) - `library` is read through `GuestCopyIn_nid_no_patch` (`ReadGuestHost` for `host`, then a full `GuestLibrary` copy before walking `faces`, and `face->host` for each tracked face), returning `0x21` on a null, misaligned or unreadable pointer while preserving caller `errno`. Console behaviour on unmapped memory is unmeasured. Closes when: measured on hardware. Labels: console, tested.
