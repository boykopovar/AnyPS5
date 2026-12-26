# libc

## add Functional

- [rename on Windows volumes without POSIX semantics](../../../core/libs/prx/libc/src/Rename.cpp) (libc, Windows): FAT32 and exFAT volumes and network shares refuse a rename with POSIX semantics, so a file there is replaced with a plain rename. Unlike on the console, that fails with `EACCES` while the destination is open. A read-only destination is made writable first, and read-only again if the rename fails. `renameat` in libkernel_sys replaces files the same way. Replacing an empty directory with a directory still fails there with `rename`.
