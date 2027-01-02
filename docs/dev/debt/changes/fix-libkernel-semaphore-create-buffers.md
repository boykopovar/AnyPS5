# libkernel

## add Unknown function info
- [sceKernelCreateSema](../../../core/libs/prx/libkernel/Semaphore/src/Semaphore.cpp) (libkernel) - the console result for an unreadable name or a non-null unwritable handle pointer is unmeasured. AnyPS5 returns EFAULT through checked guest access where a raw read or write could crash the host. An empty name is accepted, unmeasured. A name of 32 bytes or more returns `ENAMETOOLONG` (`0x8002003f`) with `errno` 63 and leaves the handle unset, while a payload process on a PS5 (firmware 11.60) refused it for 32, 33, 34, 40, 64 and 100 bytes and accepted 30 and 31 (one run, 31 and 32 in a second one); a title process was not measured.
