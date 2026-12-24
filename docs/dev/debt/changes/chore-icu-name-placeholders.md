# libSceIcu

## add Functional

- [Named inline exports](../../../core/libs/prx/libSceIcu/LegacyExports.cpp) - 154 exports that had placeholder names carry the names of the [ICU 68.2](https://github.com/unicode-org/icu/tree/release-68-2) inline functions their NIDs hash to; that the console exports out-of-line copies of these functions is inferred from the hashes alone. Prototypes and behavior are unverified, and all but `Normalizer::isNormalized` still throw as parameterless `int` declarations.
