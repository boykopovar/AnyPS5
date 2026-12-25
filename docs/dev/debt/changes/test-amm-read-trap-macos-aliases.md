# libc

## add Functional

- On macOS the [write watch](../../../core/libs/prx/libc/src/GuestWriteWatch.cpp) does not link two views of the same direct memory: `GuestWriteWatchAlias` returns false there, so when a page of direct memory is mapped at a second address, `WatchMapping` in [DirectMemory.cpp](../../../core/libs/prx/libkernel/DirectMemory/DirectMemory.cpp) unregisters it at both addresses. Neither view is watched, and a read trap cannot be set on either. The Linux watch links the views. `guest_amm_placement` skips its read trap on a `sceKernelMemoryPoolReserve` output mapped twice, as on Windows. Closes when: that read trap is armed on macOS.
