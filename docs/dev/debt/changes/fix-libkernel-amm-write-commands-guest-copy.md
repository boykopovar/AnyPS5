# libkernel

## add Functional

- [sceKernelWrite*Command AMM writers](../../../core/libs/prx/libkernel/Apr/include/AmmExportCommands.hpp) (libkernel and libkernel_sys) - an unwritable non-null `dst` or `outSize` calls `GuestFault_nid_no_patch` after `GuestCopyOut_nid_no_patch` fails, as a host-safety fallback; the console's result for such a pointer is not measured. The argument checks that return `SCE_KERNEL_ERROR_EINVAL` come first. The record is written before the size, so an unwritable `outSize` leaves the record already written. `sceKernelWriteModifyMtypeProtectCommand` and `sceKernelWriteRemapIntoPrtCommand` still return `SCE_KERNEL_ERROR_EFAULT` (`0x8002000E`) for these pointers as a host-safety fallback.
