# libSceIcu

## add Functional

- [Language tag and keyword byte sinks](../../../core/libs/prx/libSceIcu/LocaleTagSink.cpp) (`ulocimp_toLanguageTag`, `ulocimp_forLanguageTag`, `ulocimp_getKeywordValue`) write the bytes that this module's `uloc_toLanguageTag`, `uloc_forLanguageTag` and `uloc_getKeywordValue` return, including the partial output of a failed conversion. In [ICU 68.2](https://github.com/unicode-org/icu/blob/release-68-2/icu4c/source/common/uloc_tag.cpp) those `uloc_` functions are `CheckedArrayByteSink` wrappers around the `ulocimp_` ones. Following ICU 68.2:
  - `ulocimp_forLanguageTag` zeroes `parsedLength` before it reads the status, and reads exactly `tagLen` bytes when `tagLen` is not negative.
  - `ulocimp_getKeywordValue` does nothing for a null status, a failing status or a null locale ID.
  - A null locale ID for `ulocimp_toLanguageTag`, or a null tag with a nonzero `tagLen`, faults.
  - One gap: ICU 68.2's `ulocimp_toLanguageTag` does not check the incoming status, so it still appends a private-use-only tag such as `x-abc` when that status is a failure. Here a failing status returns without appending.
- [Likely subtag byte sinks](../../../core/libs/prx/libSceIcu/LocaleByteSink.cpp) (`ulocimp_addLikelySubtags`, `ulocimp_minimizeSubtags`) use the bundled ICU like `uloc_addLikelySubtags` and `uloc_minimizeSubtags`, with `favorScript` off for minimizing as in ICU 68.2. The bundled ICU reads its likely subtags from the `likely` table of `langInfo.res`. Whether it reads the console's ICU 68 data the same way has not been checked.
