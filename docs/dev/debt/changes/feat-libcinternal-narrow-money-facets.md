# libSceLibcInternal

## remove `D2njLPpEt1E`

## remove `IRVqdGwSNXE`

## remove `CLT04GjI7UE`

## remove `OR-4zyIi2aE`

## remove `iXVrhA51z0M`

## remove `d57FDzON1h0`

## remove `MSSvHmcbs3g`

## remove `7NQGsY7VY3c`

## remove `YGPopdkhujM`

## remove `iWtXRduTjHA`

## remove `f+1EaDVL5C4`

## remove `66AuqgLnsQE`

## remove `1dY2KJfkgMM`

## remove `w9fCz0pbHdw`

## remove `mdYczJb+bb0`

## remove `Qi5fpNt5+T0`

## remove `b2na0Dzd5j8`

## remove `XqbpfYmAZB4`

## add Functional

- [`std::money_get<char>` and `std::money_put<char>` facets](../../../core/libs/prx/libSceLibcInternal/MoneyNarrowFacet.cpp) (libSceLibcInternal) - not measured on the console and no title was seen calling them. The `do_get`, `_Getmfld`, `do_put`, `_Putmfld`, `_Put` and `_Rep` members share the code of the `wchar_t` forms and follow Dinkumware's [xlocmon](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/xlocmon); as those do, they take the conventions from `localeconv`, not from `moneypunct<char, bool>`. `ctype<char>` widens through its virtual `do_widen` and classifies spaces through its table. A null or unwritable facet, a null `_Locinfo`, unreadable `_Put` source and the guest pointer faults of the `wchar_t` forms call `GuestFault_nid_no_patch`
