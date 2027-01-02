# libc

## add Functional

- [Own stores while Linux moves a page](../../../core/libs/prx/libc/src/GuestWriteWatch.cpp) (libc) - on kernels without Linux commit 0bd74db2c585, `PAGEMAP_SCAN` loses the write protection of a page that is moved while it scans. `GuestWriteWatchCollectOwnStore`, used after the driver's own store, does not look for such pages, because a page that looks written again can hold a guest store. The next collect can then report that page as written although the guest did not write to it, and the driver keeps the CPU's bytes for it. Closes when: the lost protection is told apart from a guest store there, or only kernels with the fix are supported.
