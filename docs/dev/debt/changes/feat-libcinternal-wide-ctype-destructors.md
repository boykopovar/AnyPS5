# libSceLibcInternal

## remove | `_ZNSt5ctypeIwED0Ev` | `zOPA5qnbW2U` |

## remove [_ZNSt5ctypeIwED1Ev]

## add Functional

- [ctype<wchar_t> D1 and D0](../../../core/libs/prx/libSceLibcInternal/InventoryExports.cpp) (libSceLibcInternal, NIDs `P0383AW3Y9A`, `zOPA5qnbW2U`) use the guest classification pointer at +0x10 and ownership flag at +0x28. A [retail libc.prx review](https://github.com/boykopovar/AnyPS5/pull/25573#pullrequestreview-6013252316) identified D1 at 0x8a990. Following [Dinkumware xlocale](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/xlocale#L2676-L2677), any nonzero flag frees the classification table. Only D0 also calls guest scalar delete on the facet, following the [Itanium C++ ABI](https://itanium-cxx-abi.github.io/cxx-abi/abi.html#definitions). D0, negative flags and invalid inputs lack console measurements. A null or wrapping facet address or an unreadable required field calls `GuestFault_nid_no_patch`.
