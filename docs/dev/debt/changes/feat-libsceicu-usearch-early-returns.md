# libSceIcu

## change [ICU string search exports]

- [ICU string search exports](../../../core/libs/prx/libSceIcu/StringSearch.cpp) implement the early returns of ICU 68.2 [usearch.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/i18n/usearch.cpp). Failing status or null search skips object access; `usearch_setAttribute` still reports `U_ILLEGAL_ARGUMENT_ERROR` for `USEARCH_ATTRIBUTE_VALUE_COUNT` with an incoming failure. Unimplemented object-dependent paths, null status pointers and inaccessible guest memory throw. Console behavior is unverified. Closes when: remaining paths are implemented and compared with the console.
