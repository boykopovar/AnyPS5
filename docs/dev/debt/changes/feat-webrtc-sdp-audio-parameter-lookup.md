# libwebrtc

## add Public source implementations

- [webrtc::GetFormatParameter(const SdpAudioFormat&, std::string_view)](../../../core/libs/prx/libwebrtc/src/Codec.cpp) (libwebrtc) - console ABI and optional/string layout remain unverified. Adapted from [audio_coder_opus_common.cc](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/modules/audio_coding/codecs/opus/audio_coder_opus_common.cc) (same lookup at [M127](https://webrtc.googlesource.com/src/+/e0b28a6a81a989c1f5c89e30fcd247870047390d/modules/audio_coding/codecs/opus/audio_coder_opus_common.cc)): M134 returns `std::optional<std::string>` and M127 `absl::optional<std::string>`. Uses the existing 48-byte `WebRtcOptionalString` model (value at 0, engaged flag at 40), via hidden return pointer first and `std::string_view` as `(data, size)`, copying values with `GuestStringStorage`. Null/unwritable result, unreadable inputs and malformed maps throw. Closes when: compared with the console.
