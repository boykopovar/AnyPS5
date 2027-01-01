# libSceLibcInternal

## add Functional

- [time_put `_Init` and null time facet arguments](../../../core/libs/prx/libSceLibcInternal/TimeGetFields.cpp) (libSceLibcInternal) - the `time_put<char>` `_Locinfo` constructors and both `time_put` `_Init` accept a null `_Locinfo`, because Dinkumware V6.00's [`_Init`](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/xloctime#L766-L769) only calls [`_Gettnames`](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/xlocinfo#L129-L132), which does not read it. A null facet there and in the `time_put<char>` deleting destructor, and a null `locale` in `time_get<wchar_t>::_Getcat`, fault as the code dereferences them. `_Getcat` names a locale without implementation "", as [`locale::c_str`](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/xlocale#L460-L463) does, and the host `_Locinfo` rejects that name. Not measured on a console.
