# libSceIcu

## add Functional

- [TextPathUtils](../../../core/libs/prx/libSceIcu/TextPathUtils.cpp) (libSceIcu) - `uprv_itou`, `uprv_pathIsAbsolute`, and `uprv_ebcdicFromAscii` follow ICU 78.1 [ustrfmt.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ustrfmt.cpp), [putil.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/putil.cpp), and [uinvchar.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/uinvchar.cpp) with checked guest reads/writes and POSIX-style `/` root checks. Invalid capacities, radices, buffers, or unreadable guest memory throw `std::invalid_argument` preserving `errno`. Unverified on a console. Closes when: compared with the console.
