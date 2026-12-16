# libSceIcu

## add Functional

- [LocaleBuilder](../../../core/libs/prx/libSceIcu/LocaleBuilder.cpp) - the `icu_68::LocaleBuilder` exports follow ICU 68.2 [localebuilder.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/localebuilder.cpp) and the subtag checks of `uloc_tag.cpp` on 68.2's x86-64 layout (48 bytes, variant `CharString` 64 bytes), unverified on a console. The constructors store a vtable of D1, D0 and `UObject::getDynamicClassID` with a null typeinfo; this module exports no `_ZTVN6icu_6813LocaleBuilderE`. Only the variant `CharString` and the extensions `Locale` go through `uprv_malloc`; the temporary strings, keyword lists and attribute lists that 68.2 builds with `CharString` and `StringEnumeration` live in host memory, and keyword lists come from bundled ICU 78.1 `ulocimp_getKeywords`. Closes when: compared with the console's libSceIcu.
