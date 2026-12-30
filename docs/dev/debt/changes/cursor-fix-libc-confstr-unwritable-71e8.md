# libc

## add Unknown function info

- [confstr](../../../core/libs/prx/libc/src/Confstr.cpp) (libc) - a non-null buffer that cannot hold the bytes `confstr` would store raises `GuestFault_nid_no_patch`, as FreeBSD 11.4 `strlcpy` faults at its first unwritable access. The console result for that unmapped or read-only buffer is unmeasured.
