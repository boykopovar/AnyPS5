# libc

## add Functional

- [fscanf and vfscanf](../../../core/libs/prx/libc/src/Formatting.cpp) (libc): on Linux, formats that glibc scans set `errno` to `EILSEQ` (86) when the scan reaches a format byte from 0x80 up, as measured with 0xC3 before, after and between `%d` conversions; `scanf` and `vscanf` take the same path. The console's `errno` there was not measured. FreeBSD's narrow scanner leaves `errno` alone at such a byte, but it is not a safe reference here: the titles' `libc.prx` already fails the match at that byte where FreeBSD's matches it (see "Narrow scansets, string lengths and unknown conversions"). A format with a narrow `%c` and the `_s` forms leave `errno` alone here. macOS and Windows were not measured
