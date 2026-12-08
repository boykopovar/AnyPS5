# libc

## add Unknown function info

- [realpath guest path](../../../core/libs/prx/libc/src/RealPath.cpp) (libc) - checked guest-path reads stop at the terminator within the existing input limit. Checked guest-memory exceptions, including a write-hook failure during the current-directory lookup for relative paths, return null with `errno` 14 (`EFAULT`). A failed best-effort trouble-path copy preserves the primary error. Console behavior for unmapped user pointers is unmeasured.
