# libc

## change [wcsftime]

- [wcsftime](../../../core/libs/prx/libc/src/Time.cpp) (libc) has the `strftime` gaps above. A null buffer with a nonzero size calls `GuestFault_nid_no_patch`, as the console writes through it, and a size above `SIZE_MAX / _Getmbcurmax()` formats as the console does: a PS5 (firmware 11.60) formatted `abc` with the sizes 0x100000, 0x10000000, 0x1fffffffffffffff, 0x2000000000000000 and `SIZE_MAX` (3, run `2026-11-14T041621Z_N1_libc_wcsftime_basic_dl`, through `libSceLibcInternal.sprx`). A null format or `tm` throws. Conversion-overflow continuation follows [reported native-PC measurements of firmware 13.42](https://github.com/boykopovar/AnyPS5/pull/10895#issuecomment-6494817352), not a physical-console run. `%Z`/`%z`, failures within a conversion and differences in title-bundled `libc.prx` remain unverified by that measurement

## add Unknown function info

- [wcsftime time and buffer](../../../core/libs/prx/libc/src/Time.cpp) (libc) - the time is copied in with `GuestCopyIn_nid_no_patch`, and the text is formatted into a host buffer (at most 1 Mi UTF-16 units) and written with one `GuestCopyOut_nid_no_patch` covering exactly the units the direct writes covered; an unwritable buffer returns 0, the failure result, a null buffer with a nonzero count calls `GuestFault` as measured, and an unreadable time throws the invalid-argument exception a null time throws, because the console's behaviour on unmapped memory is unmeasured. A size above 1 Mi units whose text needs 1 Mi units or more returns 0. The format is copied in as `strftime` copies its format.
