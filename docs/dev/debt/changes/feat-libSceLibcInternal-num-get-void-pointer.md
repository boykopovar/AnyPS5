# libSceLibcInternal

## remove [_ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERPv]

## add Functional

- [num_get<wchar_t>::do_get(..., void*&)](../../../core/libs/prx/libSceLibcInternal/NumGet.cpp) (libSceLibcInternal): NID `BNZq-mRvDS8`. Parses the field as forced hexadecimal through `ParseIntField`, stores the converted pointer, sets `failbit` with a null value when the conversion fails or the value is wider than `uintptr_t`, keeps the converted pointer with `failbit` when only grouping is invalid, appends `eofbit` at the end of input, and preserves the guest `errno`. Derived from [microsoft/STL xlocnum](https://github.com/microsoft/STL/blob/770da5aa457af11f0a796600e1aa6f7f6fce14a6/stl/inc/xlocnum#L628-L641); the console's module was not read and no title was seen calling it.
