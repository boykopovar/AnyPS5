# libSceIcu

## add Functional

- [Named dllexport-emitted exports](../../../core/libs/prx/libSceIcu/LegacyExports.cpp) - 59 exports that had placeholder names still throw as parameterless `int` declarations, and their prototypes and behavior are unverified: only their NIDs' hashes tie them to the ICU 68 names they now carry, which [ICU 68.2](https://github.com/unicode-org/icu/tree/release-68-2) emits for exported classes when `U_EXPORT` is `__declspec(dllexport)`. They are copy constructors and assignments, other constructors and destructors, and inline members such as `UnicodeString::pinIndices` and `UStringSet::getStringAt`; none takes a `std` type.
