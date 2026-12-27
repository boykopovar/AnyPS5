# libSceLibcInternal

## remove `LxKs-IGDsFU`

## remove `fjHAU8OSaW8`

## remove `wggIIjWSt-E`

## remove `PSAw7g1DD24`

## remove `2PoQu-K2qXk`

## remove `HQbgeUdQyyw`

## remove `CKlZ-H-D1CE`

## remove `d-MOtyu8GAk`

## add Functional

- [collate<wchar_t> constructors and collate _Init](../../../core/libs/prx/libSceLibcInternal/Collate.cpp) (libSceLibcInternal, NIDs `LxKs-IGDsFU`, `fjHAU8OSaW8`, `wggIIjWSt-E`, `PSAw7g1DD24`, `2PoQu-K2qXk`, `HQbgeUdQyyw`, `d-MOtyu8GAk` and `CKlZ-H-D1CE`): the console module was not read and no title was seen calling these. They follow the implemented `collate<char>` constructors and [locale](https://github.com/microsoft/STL/blob/165a67afdde92bf3e5248be35b6f9240b3d1efb5/stl/inc/locale#L93-L124): the constructors install `_ZTVSt7collateIwE`, write the 64-bit reference count and leave both collation pointers null, which is the `"C"` collation; `_Init` clears both pointers and keeps the facet header. Named constructors accept only `"C"` through libc's `_Locinfo`; null and inaccessible arguments throw `std::invalid_argument`.
