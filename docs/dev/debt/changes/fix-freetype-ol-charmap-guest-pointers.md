# libSceFreeTypeOl

## add Functional

- [sceFreeTypeOlCMapNew output pointer checks](../../../core/libs/prx/libSceFreeTypeOl/Charmap.cpp) (libSceFreeTypeOl) - open `GuestArena::HostWrite` before `GuestWritable_nid_no_patch` and write `output` through `GuestCopyOut_nid_no_patch` while preserving `errno`, rejecting faulted pointers via `NotImplemented_nid_no_patch(__func__)`; console behavior on faulted pointers is unverified.
