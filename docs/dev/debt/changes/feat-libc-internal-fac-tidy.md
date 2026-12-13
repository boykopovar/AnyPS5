# libSceLibcInternal

## add Unknown function info

- [_Fac_tidy](../../../core/libs/prx/libSceLibcInternal/LocaleObjects.cpp) (libSceLibcInternal) - the console module was not read. The `void()` prototype and LIFO drain behaviour follow Dinkumware `_Fac_tidy` in [locale0.cpp](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/src/locale0.cpp): each facet registered through `libc`'s `_ZNSt6locale5facet9_RegisterEv` is popped in reverse registration order, loses one reference through its `_Decref` slot, and is deleted through its deleting destructor when that returns non-null. Guest facet/vtable readability, reference-count writability and callback executability are validated and throw `std::invalid_argument` on invalid pointers because PS5 fault behaviour is unverified. Process-exit registration and `std::__sce_v2` facet cleanup are not wired. Closes when: compared with the console module.

## change `_Fac_tidy`, `_Fail_s`

- [Additional imported names](../../../core/libs/prx/libSceLibcInternal/Export.cpp) (libSceLibcInternal) - `_Fail_s`
