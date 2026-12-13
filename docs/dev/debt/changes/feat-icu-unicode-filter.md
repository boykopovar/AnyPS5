# libSceIcu

## add Functional

- [UnicodeFunctor, UnicodeMatcher, and UnicodeFilter](../../../core/libs/prx/libSceIcu/UnicodeFilterObjects.cpp) (libSceIcu) - the fourteen `icu_68::UnicodeFunctor`, `icu_68::UnicodeMatcher`, and `icu_68::UnicodeFilter` exports (`D0`/`D1`/`D2` destructors, `toMatcher`, `toReplacer`, `setData`, and `matches`) follow ICU 78.1 [unifunct.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/unifunct.cpp) and [unifilt.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/unifilt.cpp), dispatching `contains` and `Replaceable::char32At` through checked guest vtable slots and adjusting the `UnicodeMatcher` subobject pointer by 8 bytes. Null or unreadable pointers throw `std::invalid_argument` preserving `errno`. Unverified on a console. Closes when: compared with the console.
