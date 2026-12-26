# libkernel

## change [scePthreadGetname, pthread_getname_np buffer]

- [scePthreadGetname, pthread_getname_np buffer](../../../core/libs/prx/libkernel/Pthread/src/Thread.cpp) (libkernel) write the name and its terminator to the guest buffer with `GuestCopyOut_nid_no_patch`, so an unwritable buffer fails with `SCE_KERNEL_ERROR_EFAULT` (14 from `pthread_getname_np`), as a PS5 (firmware 11.60, payload process, two runs; a title process may differ) does without a signal for a buffer at 0x10, on a `PROT_NONE` page, on a read-only page and 8 bytes before a `PROT_NONE` page. There a null thread gave `ESRCH` and a null buffer `EFAULT` from `scePthreadGetname`, and 3 and 14 from `pthread_getname_np`; a valid target received `aps5getname` and its terminator (12 bytes). In one earlier run (firmware 11.60, payload process) names up to 31 characters were read back. Not measured: the order of the checks with several invalid arguments and a partial write before a failure.
