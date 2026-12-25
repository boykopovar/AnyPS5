# libkernel

## add Functional

- [pthread_once](../../../core/libs/prx/libkernel/Pthread/Posix/Once.cpp) (libkernel) - a non-null control whose state cannot be read, or cannot be written before the initializer runs, calls `GuestFault_nid_no_patch`: a PS5 (firmware 11.60, payload process; a title process may differ) faulted with SIGSEGV without running the initializer for the control pointer `0x10`, for a control in a `PROT_NONE` page and for a control in a read-only page (one run per case, prototype assumed). A control that becomes unwritable while the initializer runs returns `EFAULT` (`14`) as a host-safety fallback, not measured; FreeBSD 11.4 dereferences the control there too.
