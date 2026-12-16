# libwebrtc

## add Public source implementations

- [webrtc::SdpVideoFormat(const std::string&, const CodecParameterMap&, const absl::InlinedVector<ScalabilityMode, 34>&)](../../../core/libs/prx/libwebrtc/src/SdpVideoFormat.cpp) (libwebrtc) - unchecked on the console. [sdp_video_format.cc](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/api/video_codecs/sdp_video_format.cc), the same at M127, copies each argument into its member, so the constructor shares the copy constructor's member rules, its assumed 112-byte layout and its Abseil 20250127 `InlinedVector` model. The three references are taken as pointers. Malformed or unreadable arguments throw `std::invalid_argument` before the object is written. Closes when: compared with the console.
