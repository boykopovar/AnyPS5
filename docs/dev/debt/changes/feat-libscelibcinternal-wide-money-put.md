# libSceLibcInternal

## add Functional

- [`std::money_put<wchar_t>` `do_put` and `_Putmfld`](../../../core/libs/prx/libSceLibcInternal/MoneyGetWide.cpp) (libSceLibcInternal) - not compared with the console module. Follows [xlocmon](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/xlocmon#L666-L864): `do_put(long double)` divides values from 1e35 on by 1e10 and formats with `%.0Lf` through `sprintf_s`, and each element is written as `sputc` does. Conventions come from `localeconv`, which reports only the `"C"` conventions, until `moneypunct<wchar_t, bool>::id` is exported. Null or unreadable `stream` and string pointers, unreadable `streambuf` pointers, an unwritable `width`, put area or put pointer, a null or non-executable `overflow` and a non-executable `ctype` `widen` call `GuestFault_nid_no_patch`; a null `streambuf` fails the iterator and null put pointers go to `overflow`. Closes when: compared with the console module and wired to `moneypunct<wchar_t, bool>::id`.

## remove [_ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewRKSbIwS2_SaIwEE]

## remove [_ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewe]

## remove [_ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE8_PutmfldES3_bRSt8ios_basewbSbIwS2_SaIwEEw]
