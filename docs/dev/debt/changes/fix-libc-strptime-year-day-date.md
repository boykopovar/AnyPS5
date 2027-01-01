# libc

## add Functional

- [strptime with a year and `%j`](../../../core/libs/prx/libc/src/Strptime.cpp) (libc) fills in the month, day of the month and weekday it was not given, as the end of `_strptime` in [FreeBSD 11.4's `strptime.c`](https://github.com/freebsd/freebsd-src/blob/releng/11.4/lib/libc/stdtime/strptime.c) does: a year-day past the end of the year moves to January of the next year when no month was parsed, and a parsed month or day is kept. The weekday is the calendar weekday of that date. FreeBSD 11.4 passes `tm_year` to `first_wday_of` without adding 1900, so its weekday for this path is right for 1970 to 2000 and wrong for every year from 2001 to 2100; glibc gives the calendar weekday. Which one the console returns is not measured.
