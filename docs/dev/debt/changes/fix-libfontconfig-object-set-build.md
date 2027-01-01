# libfontconfig

## add Functional

- [FcObjectSetBuild](../../../core/libs/prx/libfontconfig/Sets.cpp) (libfontconfig) - copies each guest object name through `GuestCopyIn_nid_no_patch` while preserving `errno`; an unreadable or unterminated name calls `GuestFault_nid_no_patch`, because Fontconfig 2.15.0 `strdup`s the names unchecked. Console behaviour on faulted name pointers is unverified.
