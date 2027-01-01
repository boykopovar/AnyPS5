# libSceIcu

## add Functional locale parsing and metadata

- [Known canonicalized locales](../../../core/libs/prx/libSceIcu/KnownCanonicalized.cpp) (libSceIcu) - `ulocimp_getKnownCanonicalizedLocaleForTest` returns the 177-entry `KNOWN_CANONICALIZED` table of [ICU 68.2 locid.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/locid.cpp#L513-L535) and stores its length; the bundled ICU 78.1 adds `no`, which the 68.2 table does not have. A null or unwritable length faults, as ICU stores through it. The prototype follows ICU 68.2 (`int32_t*`), not ICU 78.1 (`int32_t&`, same ABI). Not compared with a console.
