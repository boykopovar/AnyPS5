# libc

## add Unknown function info

- [realpath guest path](../../../core/libs/prx/libc/src/RealPath.cpp) (libc) - checked copies use the shared page-bounded reader. Host-side guest-memory exceptions return null with `errno` 14 (`EFAULT`), including a write-hook failure during the current-directory lookup for relative paths. Allocation failures during input and final output copies retain `ENOMEM`. A failed best-effort trouble-path copy preserves the primary error. Console behavior for unmapped user pointers is unmeasured.
