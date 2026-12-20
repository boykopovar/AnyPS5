# libSceJson2

## add Unknown function info

- [String guest pointer validation](../../../core/libs/prx/libSceJson2/Export.cpp) (libSceJson2) - `String` constructors, destructor, assignment, accessors, mutation, search and compare copy the guest `String` and `Text` through `GuestCopyIn_nid_no_patch`/`GuestCopyOut_nid_no_patch` and call `GuestFault_nid_no_patch` on null, inaccessible, page-straddling or unwritable `String`/`Text` storage. Console behaviour on those invalid `String` pointers is unmeasured. C-string text arguments keep the existing unreadable-text fallbacks. Closes when: console behaviour on invalid `String` pointers is measured.
