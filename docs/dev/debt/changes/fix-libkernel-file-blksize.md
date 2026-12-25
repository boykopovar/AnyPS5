# libkernel

## change [Directory st_blksize]

- [Directory st_blksize](../../../core/libs/prx/libkernel/File/src/NativeStat.cpp) (libkernel) - `stat`, `fstat` and `lstat` report `st_blksize` 0x10000 for every directory and regular file, app0.zar entries included, as a PS4 Pro (firmware 10.71) reports for `/app0`, `/app0/sce_sys`, `/app0/eboot.bin` and the system library directory. Titles size buffers from it: CUSA18659 reads `st_blksize` + 264 bytes of directory entries once. The console reports 0x8000 for `/data` directories, which are not told apart here; a file outside `/app0` and a PS5 were not measured. FreeBSD 11.4's [`vn_stat`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/vfs_vnops.c#L1472) never reports less than a page. `st_blocks` is the host's count on Linux and macOS and the size in 512-byte units on Windows and for archive entries, where the console counted 256 for the 104896-byte eboot.bin
