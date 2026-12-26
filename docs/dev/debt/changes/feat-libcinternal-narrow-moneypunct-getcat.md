# libSceLibcInternal

## remove [_ZNSt10moneypunctIcLb0EE7_GetcatEPPKNSt6locale5facetEPKS1_]

## remove [_ZNSt10moneypunctIcLb1EE7_GetcatEPPKNSt6locale5facetEPKS1_]

## add Functional

- [moneypunct<char, false/true>::_Getcat](../../../core/libs/prx/libSceLibcInternal/Moneypunct.cpp) (libSceLibcInternal, NIDs `mU88GYCirhI` and `BuxsERsopss`) - no module was read and console behavior is not measured. Modeled after [Microsoft STL `xlocmon`](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/xlocmon#L262-L269): returns monetary category `3` without reading `locale` or allocating when the slot pointer is null or filled. For an empty slot, throws `std::invalid_argument` on null `locale`, otherwise allocates via `_Znwm_nid_postfix`, constructs with `_Locinfo` of `(*locale)->name` (or `""` if `*locale` is null), `0` references and `_Isdef` set, frees the facet and partial strings on failure leaving the slot untouched, and stores the facet on success. `_Locinfo` currently opens only `"C"`, so other names and null/empty names throw `std::invalid_argument`.
