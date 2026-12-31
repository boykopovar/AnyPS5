# libSceLibcInternal

## remove [_ZNSt10moneypunctIwLb0EE7_GetcatEPPKNSt6locale5facetEPKS1_]

## add Functional

- [moneypunct<wchar_t, false>::_Getcat](../../../core/libs/prx/libSceLibcInternal/Moneypunct.cpp) (libSceLibcInternal) - no module was read and no console measured. The export follows Dinkumware V6.00 in [crt.vc12 `xlocmon`](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/xlocmon#L292-L299), as `moneypunct<wchar_t, true>::_Getcat` already does: it returns the monetary category, leaves a missing or filled slot alone and otherwise stores a new facet built from `_Locinfo` of the locale's name with no references, `_Intl` false and `_Isdef` set, using an empty name for a locale without an implementation. A null locale throws where the source dereferences it. `_Locinfo` opens only "C", so any other locale throws.
