# libkernel

## add Functional

- [sceKernelGetEventData, sceKernelGetEventError, sceKernelGetEventFflags, sceKernelGetEventFilter, sceKernelGetEventId and sceKernelGetEventUserData](../../../core/libs/prx/libkernel/Equeue/src/EventAccessors.cpp) (libkernel) - each accessor copies only the member it returns through `GuestCopyIn_nid_no_patch`. An unreadable member calls `GuestFault_nid_no_patch` as a host-safety fallback; the console's result for such a pointer is not measured. A readable member still succeeds when a later member of the same event is unmapped. A null pointer still throws.
