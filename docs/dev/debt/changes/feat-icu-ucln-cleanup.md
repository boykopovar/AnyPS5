# libSceIcu

## add Functional

- [CleanupRegistry](../../../core/libs/prx/libSceIcu/CleanupRegistry.cpp) (libSceIcu) - `ucln_registerCleanup` and `ucln_cleanupOne` follow ICU 78.1 [ucln_cmn.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ucln_cmn.cpp) with mutex-guarded guest callback slots indexed by `ECleanupLibraryType` (`0..7`). Out-of-range library types throw `std::invalid_argument` preserving `errno`; `u_cleanup` does not automatically drain registered guest slots beyond ICU host cleanup. Unverified on a console. Closes when: compared with the console.
