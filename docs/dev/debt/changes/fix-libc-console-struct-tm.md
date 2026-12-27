# libc

## add Unknown function info

- [struct tm](../../../core/libs/prx/libc/include/GuestTime.hpp) (libc) is nine `int`s, 36 bytes, with no `tm_gmtoff` or `tm_zone`: `mktime` on a PS4 Pro (firmware 10.71) leaves the bytes from 36 on untouched, and a PS5 title's bundled `libc.prx` writes nine `int`s in `gmtime_s` and `localtime_s`. `localtime_r`, `gmtime_r`, `timegm`, `timelocal` and `strptime` use the same layout, which is not measured for them.
- [strptime with `%z` or a `GMT` or `UTC` `%Z`](../../../core/libs/prx/libc/src/Strptime.cpp) (libc) returns local time, as [FreeBSD 11.4's `strptime.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/libc/stdtime/strptime.c) does. After `%s` the offset is ignored. Unlike FreeBSD it also accepts `Z`, `+hh:mm`, offsets up to 23:59 and any alphabetic `%Z` name, and a name other than `GMT` or `UTC` does not change the time. Not measured on a console.

## change [Guest time conversions]

- [Guest time conversions](../../../core/libs/prx/libc/src/Time.cpp) rewrite the host process `TZ` when a guest changes its own `TZ`, so other host consumers of that variable (including libSceRtc local time) shift too; code outside libc does not take the zone lock. Zone syntax follows the host C runtime, not FreeBSD: Windows only accepts the `std offset [dst]` form, treats an empty guest `TZ` as `UTC0` and reads `:Europe/Berlin` as an abbreviation (for example `rop`); only Linux honours zone file names. If the guest accepts a `TZ` value that the host rejects (on Windows, for example, one longer than the host environment limit), conversions throw `std::runtime_error`.

## change [tzname]

- [tzname](../../../core/libs/prx/libc/src/Time.cpp) (libc) points at the host's zone names, read at load and again by `tzset`: Windows CRT names are converted from the active ANSI code page to UTF-8 for guest `tzname`, while the abbreviations a `TZ` string gives (`EST5EDT` is `EST` and `EDT` on both hosts) stay unchanged. Without `TZ`, the CRT's full names such as `GMT Standard Time` are now valid UTF-8, though ICU's [uprv_tzname](https://github.com/unicode-org/icu/blob/457157a92aa053e632cc7fcfd0e12f8a943b2d11/icu4c/source/common/putil.cpp#L1244-L1264) (ES-DE in PPSA99169) still cannot map them to a zone ID. A payload process on a PS5 (firmware 13.60) read both names empty with `TZ` unset, and its `%Z` printed nothing whatever `tm_zone` held; the names a title process sees are not known

## change [strftime and asctime]

- [strftime and asctime](../../../core/libs/prx/libc/src/Time.cpp) (libc) follow a payload process on a PS5 (firmware 13.60) in the C locale. Out-of-range fields in `%G`, `%g`, `%V`, `%U` and `%W` follow the SDK 7.00 `libc.prx` that PPSA06416 ships, read from its disassembly and run, and are measured on a console only for the cases in the test; it counts a year divisible by 100 as leap only when `tm_year / 400` is 100 or -300. `%k`, `%l`, `%P`, `%s`, `%+`, `%v`, flags and widths are copied as written, `E` or `O` before an unknown conversion is dropped, and a format ending in either calls `GuestFault_nid_no_patch`, as the console crashed (`wcsftime`, unmeasured, still throws). Negative fields print 0 and fields wrap at 100 (`%j` at 1000, `%u` and `%w` at 10); `%Y` and `%G` are the year mod 10000, `%C` is `tm_year / 100 + 19`. A negative weekday or month gives `Sun` or `Jan`. `%z` and `%Z` use the guest zone and `tzname`. `asctime_r` shares the `asctime` formatting, unmeasured; a null buffer throws
