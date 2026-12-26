# libc

## add Functional

- [frexpl](../../../core/libs/prx/libc/src/Math.cpp) (libc) writes the exponent of a finite argument with `GuestCopyOut_nid_no_patch`, as `frexp` and `frexpf` do, so an exponent output that can't be written throws `std::invalid_argument`. This is a host-safety fallback; the console's behaviour for an inaccessible output is not measured. An infinite or NaN argument still leaves the exponent unwritten.
