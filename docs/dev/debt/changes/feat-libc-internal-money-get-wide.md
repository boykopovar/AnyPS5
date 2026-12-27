# libSceLibcInternal

## add Functional

- [`std::money_get<wchar_t>` `do_get` and `_Getmfld`](../../../core/libs/prx/libSceLibcInternal/MoneyGetWide.cpp) (libSceLibcInternal) - not measured on the console. Follows Dinkumware `<xlocmon>` ([xlocmon](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/xlocmon)): `_Getmfld` widens `"0123456789-"` via `ctype<wchar_t>` and parses the 4-part pattern (`$`, `+`, `v`, ` `, `x`), `do_get(long double)` parses via `_Stoldx`, and `do_get(wstring)` assigns via `_ZNSbIwSt11char_traitsIwESaIwEE6assignEPKwm`. Conventions come from `localeconv` until `moneypunct<wchar_t, bool>::id` is exported. Null, unreadable, unwritable or non-executable `result`, `first`, `last`, `stream`, `state`, `value`, `units`, `streambuf` or `ctype` pointers/callbacks call `GuestFault_nid_no_patch`. Closes when: compared with the console module and wired to `moneypunct<wchar_t, bool>::id`.

## remove [_ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE]

## remove [_ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe]

## remove [_ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetmfldERS3_S5_bRSt8ios_basePw]

## change [money_get<char> and money_get<wchar_t> get, money_put<char> and money_put<wchar_t> put]

- [money_get<char> and money_get<wchar_t> get, money_put<char> and money_put<wchar_t> put](../../../core/libs/prx/libSceLibcInternal/MoneyGetPut.cpp) (libSceLibcInternal): the console's `libSceLibcInternal.sprx` was not read and no title was seen calling these 8 exports. Each returns the `do_get` or `do_put` of its value type through the facet's vtable, `long double` at 0x20 and string at 0x28 as in [microsoft/STL xlocmon](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/xlocmon#L363-L697) and the standard, and passes the `istreambuf_iterator` arguments as an opaque 16-byte value. Only `money_get<wchar_t>` and `money_put<wchar_t>` implement their `do_` members; narrow `money_get<char>` and `money_put<char>` remain unimplemented, so those reach only a facet the title provides.
