# libwebrtc

## add Public source implementations

- [rtc::LogSink::OnLogMessage(string, severity, tag), (string_view, severity, tag) and (string_view)](../../../core/libs/prx/libwebrtc/src/LogMessage.cpp) (libwebrtc) - follow the default overloads of [logging.cc](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/rtc_base/logging.cc), the same at M127 and M134: the tagged forms build `tag + ": " + message` and call the `(string, severity)` slot 3, the `string_view` form copies the view into a guest `std::string` and calls the `(string)` slot 4. Slot 4 is taken from the `LogSink` declaration order in `logging.h` next to the slots 3, 7 and 8 already used here; unverified on the console. A null or unreadable tag, message or sink throws, where upstream would read through it. Closes when: the slots are compared with the console.
