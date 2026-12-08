# libkernel

## add Functional

- [sceKernelWaitSema timeout pointers](../../../core/libs/prx/libkernel/Semaphore/src/Semaphore.cpp) (libkernel) - a non-null `time` pointer is read once before acquiring `sem->mutex` (`GuestCopyIn_nid_no_patch`) and written back on queued timed waits after releasing `sem->mutex` (`GuestCopyOut_nid_no_patch`); copies that fail or throw preserve `errno` and return `SCE_KERNEL_ERROR_EFAULT` except after acquiring tokens, where `KERNEL_SEMA_OK` is kept. Console behaviour on bad timeout pointers is unmeasured. Handle lifetime across copy-in, copy-out, and competing `sceKernelDeleteSema` calls is backed by the `liveSemas` `shared_ptr` registry, so competing deletes return `SCE_KERNEL_ERROR_ESRCH`.
