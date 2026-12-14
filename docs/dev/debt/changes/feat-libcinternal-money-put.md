# libSceLibcInternal

## change [money_get<char> and money_get<wchar_t> get, money_put<char> and money_put<wchar_t> put]

- [money_get<char> and money_get<wchar_t> get, money_put<char> and money_put<wchar_t> put](../../../core/libs/prx/libSceLibcInternal/MoneyGetPut.cpp) (libSceLibcInternal): the console's `libSceLibcInternal.sprx` was not read and no title was seen calling these 8 exports. Each returns the `do_get` or `do_put` of its value type through the facet's vtable, `long double` at 0x20 and string at 0x28 as in [microsoft/STL xlocmon](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/xlocmon#L363-L697) and the standard, and passes the `istreambuf_iterator` arguments as an opaque 16-byte value. Only `money_get<wchar_t>` implements the `do_get` members and only the `money_put<wchar_t>` facet this library constructs implements its `do_put` members; the other `do_` members reach only a facet the title provides.

## add Functional

- [money_put<char> and money_put<wchar_t> do_put and _Putmfld](../../../core/libs/prx/libSceLibcInternal/MoneyPut.cpp) (libSceLibcInternal): no module was read and no console measured. They follow [microsoft/STL xlocmon](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/xlocmon#L725-L864). The Dinkumware `moneypunct` id is not exported, so the `moneypunct` is built from the stream locale's name as `use_facet` would through `_Getcat`, and `_Locinfo` accepts only `"C"`; other names throw
