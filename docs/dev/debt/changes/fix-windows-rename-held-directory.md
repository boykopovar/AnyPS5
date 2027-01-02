# libc

## add Functional

- [rename of a directory with an open file in it](../../../core/libs/prx/libc/src/Rename.cpp) (libc) - on Windows, for `sceKernelRename` and `renameat` too, it fails with `EACCES` when any program, the title included, keeps a file in the directory open for more than 100 ms, where FreeBSD renames it. NTFS refuses the rename whatever the sharing mode of the open file.
