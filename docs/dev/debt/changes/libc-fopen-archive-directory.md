# libc

## add Functional

- [fopen of an app0.zar directory](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - an archive-only directory opens in a read mode, as a directory on disk does and as a payload process on a PS5 (firmware 13.60) opens one, and reads fail with `EISDIR` and set the error indicator, as the `fopen` and `freopen` entry says reading a directory stream does on every host. On Windows the stream holds a libkernel directory descriptor; on Linux and macOS it holds a `/dev/null` placeholder that libkernel does not know, so `fstat` on its number reports a character device. Closes when: archived directory reads and status match the console.
