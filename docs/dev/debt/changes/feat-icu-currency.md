# libSceIcu

## add Functional

- [Currency exports](../../../core/libs/prx/libSceIcu/Currency.cpp) (libSceIcu) - the 15 `ucurr_*` exports are not compared on a console. They run the bundled ICU 78.1 with CLDR 48 currency data, while the 3.20 names are ICU 68.2's, so names, symbols and a country's currencies can differ: Croatia gives `EUR`, not `HRK`, and `ucurr_forLocale` prefers legal tender. A null locale means the guest's default locale, as in 68.2, where 78.1 reports `U_ILLEGAL_ARGUMENT_ERROR`. A title's own ICU 68 data is not used. Like the calendar exports, they set the bundled ICU's default locale to the guest's. Closes when: compared with the console.
- [Currency faults](../../../core/libs/prx/libSceIcu/Currency.cpp) (libSceIcu) - read from ICU's source, not run on a console. These fault because ICU 68.2 and 78.1 use the memory unchecked: an inaccessible pointer ICU would use; a null `UErrorCode`, except in `ucurr_register`, `ucurr_unregister`, `ucurr_countCurrencies` and `ucurr_forLocaleAndDate`, which return 0, and `ucurr_openISOCurrencies`, which only writes it when out of memory; a null length when a name lookup returns the code itself; and `ucurr_countCurrencies`, or `ucurr_forLocaleAndDate` before its match, on a country with a currency without a start date (AQ, BO, CH, CL, CO, CP, MX, US, UY, ZZ) or with three fields and no end date (CN). VE also faults, as with 78.1's data; 68.2's has no undated currency there. Closes when: one of these countries is counted on a console.
- [Lists from the bundled ICU](../../../core/libs/prx/libSceIcu/HostEnumeration.hpp) (libSceIcu) - at the end of a list `uenum_next` sets the length to 0, where ICU leaves it unchanged for some lists, such as the one `ucurr_getKeywordValuesForLocale` returns. The call returns null either way. Closes when: the length is written only when ICU writes it.

## remove `T7jc4xaLMKo`

## remove `BFt6nFM3lbc`
