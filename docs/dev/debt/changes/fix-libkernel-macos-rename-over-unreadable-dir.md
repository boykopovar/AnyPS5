# libc

## add Functional

- [rename over an unreadable empty directory](../../../core/libs/prx/libc/src/Rename.cpp) (libc, macOS): macOS 15 refuses with `EACCES` to rename a directory over an empty directory the caller has no permissions on, which FreeBSD allows with write access to the parent alone. When the native rename fails that way and the target has no owner write permission, the target is given it through its inode path (`/.vol/<device>/<inode>`) and the rename is retried; if the target still exists afterwards, restoring its old permissions the same way is best effort: they stay changed if that `chmod` fails, which is not reported, or if the emulator is killed before it. Another process can see the changed permissions in between, and a target owned by another user still fails with `EACCES`. `rename` and libkernel_sys `renameat` both take this path. macOS 26 was reported to allow the native rename, so the fallback may not run there.
