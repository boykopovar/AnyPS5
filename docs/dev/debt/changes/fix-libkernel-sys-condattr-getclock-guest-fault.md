# libkernel_sys

## change [scePthreadCondattrGetclock]

- [scePthreadCondattrGetclock](../../../core/libs/prx/libkernel_sys/Export.cpp) (libkernel_sys) - a null clock pointer with a valid attribute calls `GuestFault_nid_no_patch`, as a payload process measured on a device faults on it. A null or destroyed attribute with a null output returns `SCE_KERNEL_ERROR_EINVAL` (`0x80020016`) because [FreeBSD 11.4 libthr](https://github.com/freebsd/freebsd-src/blob/d106002967/lib/libthr/thread/thr_condattr.c#L82-L90) checks the attribute first; that pair returns `SCE_KERNEL_ERROR_EINVAL` without faulting in a payload process on a PS5 Pro (firmware 13.60). An unwritable clock pointer calls `GuestFault_nid_no_patch` too: firmware 13.42 disassembly stores the clock directly, so the console faults on it as on null. Stale handles are not validated
