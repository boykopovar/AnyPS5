# libwebrtc

## add Public source implementations

- [cricket::Codec::GetParam(const std::string&, std::string*)](../../../core/libs/prx/libwebrtc/src/Codec.cpp) (libwebrtc) - follow [codec.cc](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/media/base/codec.cc), the same at M127: `params.find(name)` with byte-wise `std::less<std::string>` order, then `*out = value`. The assignment keeps an output that already has room and otherwise grows it as `LogMessage.cpp` grows guest strings; neither is checked on the console. Malformed or unreadable objects throw `std::invalid_argument` as in the rest of `Codec.cpp`. Closes when: compared with the console.
