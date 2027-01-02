# libwebrtc

## add Public source implementations

- [rtc::tokenize](../../../core/libs/prx/libwebrtc/src/StringEncode.cpp) (libwebrtc) - follow [string_encode.cc](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/rtc_base/string_encode.cc), the same at M127: `fields->clear()`, then one `emplace_back` per non-empty token. The vector keeps its capacity or grows to the larger of one more element and one and a half times, in the module storage [#18830](https://github.com/boykopovar/AnyPS5/issues/18830) read for libwebrtc vectors; strings take 15 bytes inline or `size | 15` from `operator new`. The growth factor and the string storage are not checked on the console. Unreadable or unwritable pointers fault and a malformed vector throws `std::invalid_argument`, before anything changes. Closes when: compared with the console.
