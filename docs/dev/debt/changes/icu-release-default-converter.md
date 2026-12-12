# libSceIcu

## add Functional

- [`u_getDefaultConverter` and `u_releaseDefaultConverter`](../../../core/libs/prx/libSceIcu/ConverterHelpers.cpp) use the cache and default encoding of the bundled ICU, following [ICU 78.1](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ustr_cnv.cpp) and [ICU 68.2](https://github.com/unicode-org/icu/blob/release-68-2/icu4c/source/common/ustr_cnv.cpp). An incoming failure still takes the cached converter, and opens none when the cache is empty. A null or unreadable status still takes the cached converter, and calls `GuestFault_nid_no_patch` when the cache is empty, because ICU reads it only then, in `ucnv_open` and the `U_FAILURE(*status)` check after it. Release accepts null and raises `invalid_argument` for non-null pointers absent from the set of outstanding guest acquisitions. The export signatures, default encoding and behavior still need PS5 verification.
