# libc

## add Functional

- [strto, wcsto, _Sto and _WSto end pointers](../../../core/libs/prx/libc/src/Strings.cpp) (libc) - the exported conversions that go through `SonyStoreEnd` (the `strto*` and `wcsto*` families, `_WStod`/`_WStof`/`_WStold`, and the integer `_Sto*`/`_WSto*` wrappers) store a non-null `endptr` through `GuestCopyOut_nid_no_patch`, preserving `errno`; an unmapped or read-only `endptr` throws `std::invalid_argument` as a host-safety fallback, and console fault handling is unmeasured. The Dinkumware `_Stod`/`_Stof`/`_Stold`, their `_Stodx`/`_Stofx`/`_Stoldx` forms, and the versioned `_Sto*` functions still write the end pointer directly in `ScaledFloat`, `DecimalFloat`, `VersionedUnsigned` and `VersionedSigned` and are out of scope. Intermediate end pointers stay in host locals and only the exported conversion copies out; a rejected copy may have written part of the pointer, so the destination must not be reused after the throw.
