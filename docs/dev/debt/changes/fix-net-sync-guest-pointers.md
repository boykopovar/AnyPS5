# libSceNet

## add Functional

- [sceNetSyncSignal and sceNetSyncWait guest pointer checks](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - open `GuestArena::HostWrite` before `GuestWritable_nid_no_patch` and restore `errno` with an RAII guard on `NET_EFAULT` failure paths in `sceNetSyncSignal` and `sceNetSyncWait`; console behavior on faulted pointers is unverified.
