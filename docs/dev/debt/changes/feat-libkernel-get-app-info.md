# libkernel

## change [sceKernelGetAppInfo]

- [sceKernelGetAppInfo](../../../core/libs/prx/libkernel/System/src/Process.cpp) (libkernel) - resolves pids as `sceKernelGetProcessAbiType` does, except -1: the caller gets its record: with param.json or param.sfo, `app_id` 1 at 0, the title ID at 0x10 and `attribute3` at 0x4c from them; without either, zeros (a payload read); pid 0 returns the zeroed record; pids 1, 50, 2-5, 10 and the parent get a record without metadata, all zeros except 0xffffffff at 0x50; any other pid returns `0x80020003` (`ESRCH`) with errno 3 without writing, as own pid + 1 did while pid 1 returned 0 with a record; negative pids do too, as `sceKernelGetAppCategoryType`, which sends the same request, answered -1 and `INT_MIN` on a PS5 Pro. Other processes' records, a game's pid 0 record and title-read values (0x2018 or 0x4018 at 0, 1 at 4, 0x1d, 0x120 at 0x2c, 0x92 at 0x30, 0x20 at 0x3a, 2 at 0x49, 0 at 0x50) are unmeasured or unmodelled; the 0x58-byte extent is unmeasured in a title. An unwritable destination returns `SCE_KERNEL_ERROR_EFAULT` (host-safety fallback, errno unchanged); null info returns 0 for a resolved pid.

# libSceVcodec

## change [Argument meanings]

- [Argument meanings](../../../core/libs/prx/libSceVcodec/include/InventoryExports.hpp) - argument registers and widths come from the 13.42 disassembly; what the budget, size and type values mean is not established. `sceVcodecOpenHwBudget` and `X0qscgxx1MI` pass their pid to `sceKernelGetAppInfo`: a known existing pid returns a record (the app id at 0 is 1 for the caller with app metadata, 0 otherwise) and an unknown pid returns `ESRCH`, which the library maps to 0xffffffff; the device request still fails with EBADF.
