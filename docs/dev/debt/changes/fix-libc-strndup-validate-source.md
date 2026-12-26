# libc

## change strndup and strdup

- [strndup and strdup](../../../core/libs/prx/libc/src/AllocatingStrings.cpp) (libc) call `GuestFault_nid_no_patch` when `source` is null (and `limit` is non-zero for `strndup`), and return null with `errno` set to `EFAULT` (14) when a non-null source buffer cannot be read, a host-safety fallback where the console faults. POSIX.1-2008 and FreeBSD 11.4 libc leave `strndup(NULL)` and `strdup(NULL)` undefined (faulting). The `libc.prx` that titles ship has no null check either (read from disassembly of PPSA13934's copy, not measured on a console): `strdup` (0x6b440) calls `strlen` and `strndup` (0x6b650) calls `strnlen` on the source before allocating, so both fault on a null or unreadable source there.
