# libSceLibcInternal

## add Functional

- [wctype, iswctype, wctrans and towctrans](../../../core/libs/prx/libSceLibcInternal/WideCharacterTables.cpp) (libSceLibcInternal) - use the PS5 13.40 descriptors (#30772) and C-locale tables (#20838). Readable names outside the tables return 0. Unreadable names and nonzero descriptors outside the tables throw `std::invalid_argument` pending console measurements. Allocation failures propagate as `std::bad_alloc`. Descriptor zero follows [the C11 draft](https://www.open-std.org/jtc1/sc22/wg14/www/docs/n1548.pdf#page=467), returning 0 from `iswctype` and the input from `towctrans`. Other locales and firmware versions are unmeasured. Bundled `libc` continues to use its own masks.
