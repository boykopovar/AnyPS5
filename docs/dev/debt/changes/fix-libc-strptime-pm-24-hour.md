# libc

## add Functional

- [strptime with `%p` after `%H` or `%k`](../../../core/libs/prx/libc/src/Strptime.cpp) (libc) - not measured on a console. It follows [FreeBSD 11.4's `strptime.c`](https://github.com/freebsd/freebsd-src/blob/releng/11.4/lib/libc/stdtime/strptime.c), where every hour conversion stores into `tm_hour` and `%p` then adjusts it: `%p` returns null for an hour above 12, 12 AM becomes 0 and a PM hour below 12 gains 12. glibc ignores `%p` after `%H`. A `%p` before the hour keeps working with `%I` and `%l` here, where FreeBSD's result depends on the caller's `tm_hour`.
