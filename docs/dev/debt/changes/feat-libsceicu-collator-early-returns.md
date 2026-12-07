# libSceIcu

## add Functional

- [ICU collator query exports](../../../core/libs/prx/libSceIcu/Collator.cpp) implement only the early returns of ICU 68.2 [`i18n`](https://github.com/unicode-org/icu/tree/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/i18n). A failing `UErrorCode` (above zero) returns with the status untouched; then `ucol_getKeywordValues` (ucol_res.cpp 592-605) sets `U_ILLEGAL_ARGUMENT_ERROR` for a keyword that is null or not `collation`, `ucol_getContractionsAndExpansions` (ucol_sit.cpp 635-658) for a null collator, and `ucol_strcollIter` (ucol.cpp 411-434) for a null collator or iterator; it also returns `UCOL_EQUAL` for a null `UErrorCode`. `ucol_getKeywordValuesForLocale` (ucol_res.cpp 665-688) has only the failing-status return. The remaining query paths that need `UCollator` objects and collation data throw `NotImplemented_nid_no_patch`. Unverified on a console. Closes when: those are implemented and compared with the console.
