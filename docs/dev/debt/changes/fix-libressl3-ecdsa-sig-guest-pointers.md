# libSceLibreSsl3

## add Functional

- [ECDSA_SIG_set0 and ECDSA_SIG_free guest pointer checks](../../../core/libs/prx/libSceLibreSsl3/src/EcdsaSig.cpp) (libSceLibreSsl3) - `ECDSA_SIG_set0_nid_postfix` opens `GuestArena::HostWrite` before `GuestWritable_nid_no_patch` and copies `LibreSsl3EcdsaSig` through `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch` before freeing replaced `BIGNUM`s, and `ECDSA_SIG_free_nid_postfix` copies `LibreSsl3EcdsaSig` via `GuestCopyIn_nid_no_patch`, preserving `errno` and rejecting faulted pointers; console behavior on faulted pointers is unverified.
