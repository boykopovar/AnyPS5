# libSceLibcInternal

## add Functional

- [`std::money_get<wchar_t>` `do_get` and `_Getmfld`](../../../core/libs/prx/libSceLibcInternal/MoneyGetWide.cpp) (libSceLibcInternal) - not measured on the console. Follows Dinkumware `<xlocmon>` ([xlocmon](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/xlocmon)): `_Getmfld` widens `"0123456789-"` via `ctype<wchar_t>` and parses the 4-part pattern (`$`, `+`, `v`, ` `, `x`), `do_get(long double)` parses via `_Stoldx`, and `do_get(wstring)` assigns via `_ZNSbIwSt11char_traitsIwESaIwEE6assignEPKwm`. Conventions come from `localeconv` until `moneypunct<wchar_t, bool>::id` is exported. Null, unreadable, unwritable or non-executable `result`, `first`, `last`, `stream`, `state`, `value`, `units`, `streambuf` or `ctype` pointers/callbacks call `GuestFault_nid_no_patch`. Closes when: compared with the console module and wired to `moneypunct<wchar_t, bool>::id`.

## remove [_ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE]

## remove [_ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe]

## remove [_ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetmfldERS3_S5_bRSt8ios_basePw]
