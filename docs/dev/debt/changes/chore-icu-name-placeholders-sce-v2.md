# libSceIcu

## add Functional

- [Named dllexport-emitted exports](../../../core/libs/prx/libSceIcu/LegacyExports.cpp) - 59 more placeholders carry the ICU 68 names their NIDs hash to, found by compiling every [ICU 68.2](https://github.com/unicode-org/icu/tree/release-68-2) `common`, `i18n` and `io` source with clang 18 for `x86_64-sie-ps5`, `U_EXPORT` as `__declspec(dllexport)` (which emits the implicit and inline members of exported classes), RTTI, and libc++ in the `std::__sce_v2` namespace, then hashing every symbol. These are copy constructors and assignments, other constructors and destructors, and inline members such as `UnicodeString::pinIndices` and `UStringSet::getStringAt`; none takes a `std` type. A hash match names the function only; prototypes and behavior are unverified, and all 59 still throw as parameterless `int` declarations. Of the 441 left, 99 are left to open pull requests, 338 match but adjoin edits of open pull requests, and 4 match nothing.
