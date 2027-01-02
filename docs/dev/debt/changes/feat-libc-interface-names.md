# libc

## add Functional

- [if_nametoindex, if_indextoname](../../../core/libs/prx/libc/src/Interfaces.cpp) (libc) - follow [FreeBSD 11.4 `if_nametoindex.c` and `if_indextoname.c`](https://github.com/freebsd/freebsd-src/tree/releng/11.4/lib/libc/net), not a console module: an unknown name or index sets `ENXIO`, a name is cut to 15 bytes before the lookup, and `if_indextoname` writes 16 bytes padded with zeros and sets `errno` to 0 on success. Names and indices are the host's, as in `getifaddrs`, so a title that asks for a console interface name finds nothing. An unreadable name or unwritable buffer raises a guest fault. Imported by RetroArch cores (PPSA99169, #5927).
