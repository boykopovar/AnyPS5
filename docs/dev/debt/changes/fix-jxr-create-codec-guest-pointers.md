# libSceJxr

## add Functional

- [PKCodecFactory_CreateCodec iid guest pointer check](../../../core/libs/prx/libSceJxr/Export.cpp) (libSceJxr) - copy `iid` through `GuestCopyIn_nid_no_patch` while preserving `errno`, throwing `std::invalid_argument` on unreadable `iid` pointers; console behavior on faulted pointers is unverified.
