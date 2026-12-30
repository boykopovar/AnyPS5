# libSceLibcInternal

## remove `0UPU3kvxWb0`

## remove `18rLbEV-NQs`

## remove `e3shgCIZxRc`

## remove `-+RKa3As0gE`

## remove [_ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE7_GetcatEPPKNSt6locale5facetEPKS5_]

## add Functional

- [num_get<wchar_t> constructors and _Getcat](../../../core/libs/prx/libSceLibcInternal/NumGet.cpp) (libSceLibcInternal) - the four constructors install the wide parsing table and store a 64-bit reference count. A null or unwritable object or a null `_Locinfo` produces a guest fault. The constructor does not otherwise read `_Locinfo`. As for the [narrow constructors](https://github.com/boykopovar/AnyPS5/pull/32745), this follows the existing facet model. `_Getcat` returns category 4 and fills an empty slot with a zero-reference facet. The guest ABI, invalid argument behavior and allocation policy have not been checked on a console.
