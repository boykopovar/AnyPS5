# libSceIcu

## add Functional

- [Collator keyword values](../../../core/libs/prx/libSceIcu/CollatorAvailability.cpp) (libSceIcu) - what the console's ICU 68.2 answers is not measured. `ucol_getKeywordValues` and `ucol_getKeywordValuesForLocale` follow ICU 78.1 ([ucol_res.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/i18n/ucol_res.cpp#L602-L698)) over the `coll` tree that `ucol_countAvailable` reads: the `collations` tables of every installed locale, and of one locale with its parents, default first. Without that data they return null with `U_MISSING_RESOURCE_ERROR`. A null locale is the guest's default locale.
