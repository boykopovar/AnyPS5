# libc

## add Functional

- [freopen of app0.zar entries](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - an archive-only file or directory reopens in a read mode with the temporary copy, descriptor tracking and directory reads that `fopen` uses. A writing mode fails with `EROFS`, an exclusive one with `EEXIST` and a new name below an archived file with `ENOTDIR`; as with every other failed reopen the stream is closed first. Host packaging behavior, not measured on a console.
