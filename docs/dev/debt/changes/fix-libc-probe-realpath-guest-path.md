# libc

## add Unknown function info

- [realpath guest path](../../../core/libs/prx/libc/src/RealPath.cpp) (libc) - host-side guest-memory read or write exceptions are translated to null with `errno` 14 (`EFAULT`); a best-effort trouble-path copy does not replace the filesystem error. Console behavior for unmapped user pointers is unmeasured.
