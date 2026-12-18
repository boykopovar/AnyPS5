# libSceIcu

## add Functional

- [Time zone offset](../../../core/libs/prx/libSceIcu/TimeZoneOffset.cpp) follows ICU 68.2 [putil.cpp](https://github.com/unicode-org/icu/blob/release-68-2/icu4c/source/common/putil.cpp#L646-L681) using guest-aware libc time conversions. The console signature and behavior are unverified. Guest and host time-zone rules can differ, and a conversion failure throws instead of reproducing ICU's null dereference. Closes when: compared with the console.
