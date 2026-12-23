# libSceIcu

## add "Functional"

- [Currency metadata](../../../core/libs/prx/libSceIcu/CurrencyMeta.cpp) `ucurr_getDefaultFractionDigits`, `ucurr_getDefaultFractionDigitsForUsage`, `ucurr_getRoundingIncrement`, `ucurr_getRoundingIncrementForUsage` and `ucurr_getNumericCode` forward to bundled ICU 78.1 [ucurr.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ucurr.cpp) and read the data the title registered; without it ICU returns its built-in defaults and an error status. Guest operands are copied first and an unreadable one faults. The console's ICU version and CLDR data are unmeasured.
