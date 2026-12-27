# libc

## change is not measured for this

- [memset_s](../../../core/libs/prx/libc/src/Strings.cpp) (libc) fills only when `dest` is not null, `destsz` is at most `SIZE_MAX >> 3` and `count` is at most `destsz`, as the `libc.prx` PPSA07923 and PPSA05916 ship does. Any other call writes nothing, returns `ERANGE` and calls the constraint handler with "memset_s: bad destination argument", `ERANGE` and a null pointer, where C11 K.3.7.4.1 fills `min(count, destsz)` bytes of a valid destination; the system `libSceLibcInternal` in a payload process (firmware 11.60) did the same for a count above `destsz`, a `destsz` of 0x2000000000000000 and a null `dest`: it returned 34, wrote nothing and called the handler once; the handler's arguments were not recorded
