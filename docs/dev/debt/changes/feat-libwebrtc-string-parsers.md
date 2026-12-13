# libwebrtc

## add Public source implementations

- [rtc::string_to_number_internal::ParseSigned and ParseFloatingPoint<float>](../../../core/libs/prx/libwebrtc/src/StringToNumber.cpp) (libwebrtc) - follow [string_to_number.cc](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/rtc_base/string_to_number.cc), with its notice at the top of the file. `ParseSigned` accepts only text starting with a digit or `-` that the guest `strtoll` consumes whole without setting `errno`; `ParseFloatingPoint<float>` rejects empty text and a leading NUL, then needs the same from `strtof`. Both clear the guest `errno` like upstream. The `string_view` arrives as data and size in two registers and `std::optional` returns in `rax:rdx` (`int64_t`) or packed in `rax` (`float`), as SysV classifies them; an unreadable view faults. Closes when: the return layouts are compared with the console.
