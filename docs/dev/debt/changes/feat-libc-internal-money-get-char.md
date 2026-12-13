# libSceLibcInternal

## add Functional

- [`std::money_get<char>` `do_get` and `_Getmfld`](../../../core/libs/prx/libSceLibcInternal/MoneyGetPut.cpp) (libSceLibcInternal) - not measured on the console. Follows Dinkumware `<xlocmon>` ([xlocmon](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/xlocmon)): `_Getmfld` widens `"0123456789-"` (11 chars) via `ctype<char>` on `stream->locale` and parses the 4-part monetary pattern (`$`, `+`, `v`, ` `, `x`), `do_get(long double)` parses via `_Stoldx`, and `do_get(string)` maps digits through the widened atoms via `_ZNSs6assignEPKcm`. Because unversioned `moneypunct<char, bool>::id` data exports are not yet defined, monetary conventions are read from `localeconv` rather than a custom `moneypunct` facet on `stream->locale`. Null arguments throw `std::invalid_argument`. Closes when: compared with the console module and wired to unversioned `moneypunct<char, bool>::id`.
