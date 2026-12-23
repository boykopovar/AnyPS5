# libwebrtc

## add Public source implementations

- [VideoFrameBuffer::storage_representation, cricket::MediaTypeToString, rtc::IPAddress::ToString, rtc::SocketAddress::ToSensitiveString, rtc::MakeNetworkKey, webrtc::field_trial::FindFullName and webrtc::H264ProfileLevelIdToString](../../../core/libs/prx/libwebrtc/src/StringResults.cpp) (libwebrtc) - the same logic at M127 and M134, in a release build (`RTC_DCHECK` off). Results grow like the guest `std::string` of `LogMessage.cpp`; `string_view` is taken as (data, size) and `optional` as a flag at 40, neither measured on the console. Addresses are formatted with the libkernel `inet_ntop`. An unreadable pointer the source reads faults. Adapted from the WebRTC files named at the top of the file at [8d78f5de6c](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100), not checked on the console. Closes when: compared with the console.
