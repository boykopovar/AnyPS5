# libSceIcu

## add Functional

- [Break iterator clones, locales and status vectors](../../../core/libs/prx/libSceIcu/BreakIterator.cpp) (libSceIcu) - `ubrk_safeClone`, `ubrk_getLocaleByType` and `ubrk_getRuleStatusVec` have no console ABI or behavior verification. They call ICU 78.1 and keep what ICU 68.2's [ubrk.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/ubrk.cpp) and [locbased.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/locbased.cpp) answer where 78.1 differs: a clone always sets `U_SAFECLONE_ALLOCATED_WARNING`, and only the actual and valid locale types are accepted. The locales come from the bundled 78.1 data. `GuestFault_nid_no_patch` is called for a null iterator in `ubrk_getRuleStatusVec` and a null status in it and `ubrk_getLocaleByType`, which ICU dereferences; a buffer that cannot be read or written throws. Closes when: compared with the console.
