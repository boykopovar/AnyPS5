# libc

## add Functional

- [rename over an unreadable empty directory](../../../core/libs/prx/libc/src/Rename.cpp) (libc, macOS): macOS 15 refuses with `EACCES` to rename a directory over an empty directory the caller has no permissions on, which FreeBSD allows with write access to the parent alone. When the native rename fails that way, the empty target is removed and the rename is retried, as the Windows path already does, so the replacement is not atomic: another process can create the target between the two steps. `rename` and libkernel_sys `renameat` both take this path. macOS 26 was reported to allow the native rename, so the fallback may not run there.
