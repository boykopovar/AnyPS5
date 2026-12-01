# libSceIcu

## add Functional

- [Named inline exports](../../../core/libs/prx/libSceIcu/LegacyExports.cpp) - 154 exports that had placeholder names carry the ICU 68 names their NIDs hash to, found by compiling the [ICU 68.2](https://github.com/unicode-org/icu/tree/release-68-2) public, `common`, `i18n` and `io` headers with `g++ -fkeep-inline-functions -O0` and hashing the emitted symbols: the console build appears to export out-of-line copies of inline functions. A hash match names the function only; prototypes and behavior are unverified, and all 154 still throw as parameterless `int` declarations. Of the 654 placeholders before this change, 540 match a name this way or among the exported ICU 68.2 symbols (`uprv_free`, `utrie_swap`); 125 of those are left to open pull requests, 261 are not renamed yet because their lines adjoin edits of open pull requests that otherwise merge cleanly with `main`, and 114 match nothing.
