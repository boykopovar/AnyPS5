# libc

## add Functional

- [Line buffered streams](../../../core/libs/prx/libc/include/FileStream.hpp) (libc) - on Windows the complete lines are written after the call that added them, so when that write fails the call still reports success and only the stream's error flag is set, where FreeBSD 11.4's [`__sfvwrite`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/libc/stdio/fvwrite.c) fails the call.
