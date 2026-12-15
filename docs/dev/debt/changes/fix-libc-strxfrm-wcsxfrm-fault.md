# libc

## add Functional

- [strxfrm and wcsxfrm](../../../core/libs/prx/libc/src/Strings.cpp) (libc) - whether the console faults on an unreadable `source` or `destination` is not measured. A C `strxfrm` reads its source to the terminator without checking it, so here an unreadable or unterminated source and an unwritable destination with a `count` above 0 fault the guest through `GuestFault_nid_no_patch`. The source is read in chunks up to each page end and the result is written with one copy of `min(length + 1, count)` elements. A fault while reading the source leaves the destination untouched; a fault while writing the destination can leave the bytes before the unwritable page written, and a console that writes while it reads may leave a partial result for an unreadable source as well; neither was measured. The return value, the bytes written and the untouched destination for a `count` of 0 are as before.
