# libkernel

## add Functional

- [sceKernelGetEventData, sceKernelGetEventError, sceKernelGetEventFflags, sceKernelGetEventFilter, sceKernelGetEventId and sceKernelGetEventUserData](../../../core/libs/prx/libkernel/Equeue/src/EventAccessors.cpp) (libkernel) - read `KernelEvent` via `GuestCopyIn_nid_no_patch` while saving and restoring `errno`, throwing `std::runtime_error` (`<caller>: unreadable event`) for unreadable non-null pointers as a host-safety fallback instead of faulting; console fault behavior is unmeasured. Labels: console, tested.
