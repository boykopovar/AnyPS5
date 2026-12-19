# libkernel

## add Functional

- [sceKernelGetEventData, sceKernelGetEventError, sceKernelGetEventFflags, sceKernelGetEventFilter, sceKernelGetEventId and sceKernelGetEventUserData](../../../core/libs/prx/libkernel/Equeue/src/EventAccessors.cpp) (libkernel) - an unreadable event pointer calls `GuestFault_nid_no_patch` after `GuestCopyIn_nid_no_patch` fails, as a host-safety fallback; the console's result for such a pointer is not measured. A null pointer still throws.
