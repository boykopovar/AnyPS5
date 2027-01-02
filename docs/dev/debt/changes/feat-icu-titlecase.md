# libSceIcu

## add Functional

- [Titlecasing](../../../core/libs/prx/libSceIcu/Titlecase.cpp) is unverified on a console. `u_strToTitle` forwards to ICU 78.1 [ustr_titlecase_brkiter.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ustr_titlecase_brkiter.cpp): without an iterator it opens a word break iterator for the locale from the built-in break data, and a guest iterator must come from this library's `ubrk_open`, whose text ICU replaces with the source string for the call, so the guest must set the text again before using it elsewhere. The prototype follows ICU 78.1 `ustring.h`, and the NID comes from the recovered inventory. Results use Unicode 17.0 case and break data. A null locale uses the guest default locale, and a null `UErrorCode` throws `std::invalid_argument`. An unreadable status or locale pointer throws a guest fault; the string pointers are passed to ICU unchecked. Closes when: compared with the console.
