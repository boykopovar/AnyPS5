# libSceLibcInternal

## remove `_ZNKSt22_System_error_category23default_error_conditionEi`

## remove `_ZNKSt22_System_error_category7messageEi`

## remove `_ZNSt24_Iostream_error_categoryD1Ev`

## remove `_ZNKSt24_Iostream_error_category7messageEi`

## add Functional

- [system and iostream error category members](../../../core/libs/prx/libSceLibcInternal/ExceptionVirtuals.cpp) (libSceLibcInternal, NIDs `HpAlvhNKb2Y`, `ww3UUl317Ng` and `n9-NJEULZ-0`, with `_Iostream_error_category`'s `D1` `27Z-Cx1jbkU`) were not compared with the console's `libSceLibcInternal.sprx` and no title was seen calling them. The two `_System_error_category` members call the slots of the vtable of `libc`'s `system_category()` object. `_Iostream_error_category::message` follows the Microsoft STL [system_error](https://github.com/microsoft/STL/blob/7581ffdf333eb8d85f5daf254687a0cc332f9336/stl/inc/system_error): "iostream stream error" for `io_errc::stream` (1), otherwise the generic category's text. `_Iostream_error_category::message` now calls the guest vtable of the unversioned `libc` category.
