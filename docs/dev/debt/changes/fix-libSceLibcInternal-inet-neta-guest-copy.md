# libSceLibcInternal

## add Functional

- [inet_neta](../../../core/libs/prx/libSceLibcInternal/InetNeta.cpp) (libSceLibcInternal) - formats into a local buffer and writes via `GuestCopyOut_nid_no_patch` after FreeBSD `EMSGSIZE` bounds checks, flushing any leading dotted-quad prefix on `EMSGSIZE` and raising `GuestFault_nid_no_patch` if the destination write fails.
