# libc

## add Functional

- [strptime with a signed local zone name](../../../core/libs/prx/libc/src/Strptime.cpp) (libc) - not measured on a console. `%Z` accepts a sign and consecutive digits only when they match the active standard or daylight name emitted by `strftime`. A following numeric field needs a separator. [FreeBSD 11.4](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/stdtime/strptime.c#L542-L559) scans letters.
