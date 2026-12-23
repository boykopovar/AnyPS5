# libSceIcu

## add Functional

- [Time zone refresh](../../../core/libs/prx/libSceIcu/TimeZone.cpp) is unverified on a console. `uprv_tzset` follows ICU 68.2 [putil.cpp](https://github.com/unicode-org/icu/blob/release-68-2/icu4c/source/common/putil.cpp) through libc's guest-aware `tzset`, which applies the guest `TZ` environment to the host runtime and updates guest timezone globals. This does more than ICU's host CRT call when the environments differ. Closes when: compared with the console.
