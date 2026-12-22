# libc

## add Unknown function info

- [__inet_aton and __inet_addr text](../../../core/libs/prx/libc/src/StringExtensions.cpp) (libc) - whether the console faults on a non-null text that cannot be read is not measured; a null text faults on the console for `inet_aton` in `libSceLibcInternal`, and FreeBSD 11.4's [`inet_addr.c`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/inet/inet_addr.c) reads the text in place. An unreadable byte that the parser reaches raises `GuestFault_nid_no_patch` and the text is read only as far as the parser goes, so a valid text that ends before an unreadable page still parses.
