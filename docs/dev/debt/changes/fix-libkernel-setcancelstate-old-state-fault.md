# libkernel

## change [scePthreadSetcancelstate, scePthreadSetcanceltype]

- [scePthreadSetcancelstate, scePthreadSetcanceltype](../../../core/libs/prx/libkernel/Pthread/src/Thread.cpp) (libkernel) - `scePthreadSetcancelstate` stores the new state and then calls `GuestFault_nid_no_patch` when it cannot write `old_state`, as the console does. A PS5 (firmware 11.60, payload process; a title process may differ) faults on an unreadable `old_state` pointer and has already stored the new state by then; its other answers match: 0 for a null `old_state` or `old_type`, `0x80020016` for a state of 2 or -1 and a type of 1. A fault on an unreadable `old_type` pointer was not told apart from a type that did not change, so `scePthreadSetcanceltype` still validates `old_type` via `GuestCopyOut_nid_no_patch` and returns `SCE_KERNEL_ERROR_EFAULT` on bad memory, keeping the type unmodified, as a host-safety fallback.
