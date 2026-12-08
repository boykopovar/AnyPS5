# libfontconfig

## change [FcFontList, FcFontSetMatch, FcFontMatch, FcFontSort and FcConfigSubstitute]

- [FcFontList, FcFontMatch, FcFontSort and FcConfigSubstitute](../../../core/libs/prx/libfontconfig/Export.cpp) (libfontconfig) - not measured or disassembled on a console. They follow the public prototypes and Fontconfig 2.15.0's entry sequence run against this module's `FcInitBringUptoDate` and `FcConfigReference`: null font list, `FcResultNoMatch` with a null match or sort (the coverage output untouched), false substitution. Whether the console's copies call the same `FcConfigReference` is unverified. A non-null reference throws, as does a null argument that 2.15.0 asserts against (the pattern or result)

## add Functional

- [FcFontSetMatch](../../../core/libs/prx/libfontconfig/Match.cpp) (libfontconfig) - follows [Fontconfig 2.15.0 fcmatch.c](https://github.com/fontconfig/fontconfig/blob/72b9a48f57de6204d99ce1c217b5609ee92ece9b/src/fcmatch.c) and calls `FcFontRenderPrepare`. Unlike upstream, which returns `NULL` when `FcConfigReference(config)` returns null (`fcmatch.c` L1046-1048), this implementation proceeds to score `sets` on a null reference and throws on a non-null one (matching `FcFontRenderPrepare` in `Objects.cpp`). Console behavior, unreadable/null font patterns and allocation-failure paths are unverified. Adapter patterns carry no per-value bindings or ranges, and `FcDefaultSubstitute` and `FcConfigSubstitute` remain unimplemented.
