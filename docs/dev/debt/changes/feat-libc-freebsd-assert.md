# libc

## add Functional

- [__assert](../../../core/libs/prx/libc/src/StdioExtras.cpp) (libc) - prints the two messages of [FreeBSD 11.4 `assert.c`](https://github.com/freebsd/freebsd-src/blob/releng/11.4/lib/libc/gen/assert.c) to the guest's standard error and ends through `abort`. The console's own text is not measured. Imported by the PUAE and ScummVM cores of RetroArch (PPSA99169, #5927).
