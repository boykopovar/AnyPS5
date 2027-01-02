# libkernel

## add Functional

- [AIO errno](../../../core/libs/prx/libkernel/Aio/src/Aio.cpp) (libkernel) - the poll, cancel and delete calls set `errno` to 14 with `SCE_KERNEL_ERROR_EFAULT` for a null or unmapped output or id array and to 22 with `SCE_KERNEL_ERROR_EINVAL` for a count of 0 or -1, and `sceKernelAioSubmitReadCommands` sets 22 for a count of 0 or 1000 and a priority of -1 or 0, as payload processes on a PS5 (firmware 11.60) did; a title process was not measured. Set too, unmeasured: the same count and priority check in the other three submit calls, a count above 128 in the calls for several ids, and a mapped output that cannot be written. The other submit failures and the wait calls leave `errno` alone; their `errno` on the console was not measured.
