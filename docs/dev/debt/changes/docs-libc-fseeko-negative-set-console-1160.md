# libc

## change [fseeko and fsetpos]

- [fseeko and fsetpos](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) leave a failed `SEEK_END` seek on a stream in write mode, on a nonregular file or on macOS to the host C library, which on Windows drops the read buffer when the seek fails, so the stream continues at the descriptor's read-ahead offset. Other targets are checked without flushing buffered output, which the console's `_Fspos` (SDK 2.00-9.00 `libc.prx`) flushes first: a `SEEK_SET` target of -1 returns -1 with `errno` untouched, as on firmware 11.60, and as FreeBSD 11.4's [`_fseeko`](https://github.com/freebsd/freebsd-src/blob/releng/11.4/lib/libc/stdio/fseek.c) does, any other negative `SEEK_SET`, `SEEK_CUR` or regular-file `SEEK_END` target is `EINVAL` and one past `OFF_MAX` is `EOVERFLOW`, leaving the buffer, pushback and EOF state alone. Buffered output is not flushed to find the end. A host seek that fails on a valid target is not checked.
