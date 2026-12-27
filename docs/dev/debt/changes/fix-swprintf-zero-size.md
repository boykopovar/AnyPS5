# libc

## add Functional

- [swprintf and vswprintf with a size of 0](../../../core/libs/prx/libc/src/FormattingWide.cpp) (libc) write nothing, even through a null buffer, and return what a size of 1 returns, 0 for an empty result and -1 otherwise, with `errno` set only as a size of 1 sets it, as the `libc.prx` bundled with PPSA10122 01.101.000 (SDK 5.00) does when run natively. A null buffer does the same at a size of 1, and with an empty result at any size, as a payload process on a PS5 (firmware 11.60) did at sizes 1 and 8. A null buffer with a nonzero size and text that cannot be encoded keeps `EINVAL`, which was not measured. Any other inaccessible buffer, or a null format, returns -1 with `EINVAL`, where that process faulted for a null buffer of size 8, a buffer at `0x10` and a null format. The fault is not reproduced: 31 of 53 titles checked import `vswprintf`, and no log records the pointers they pass. The whole output is built in memory first: `%1000000000s` took 5.7 GB.
