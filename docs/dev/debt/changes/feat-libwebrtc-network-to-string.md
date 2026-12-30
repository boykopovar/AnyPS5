# libwebrtc

## add Public source implementations

- [rtc::Network::ToString](../../../core/libs/prx/libwebrtc/src/StringResults.cpp) (libwebrtc) - the 344-byte `Network` layout of `NetworkManager.hpp` is not measured on the console. An `AdapterType` outside the enum prints as empty, as `AdapterTypeToString` does in a release build (`RTC_DCHECK` off); whether the module is one is unknown. The result grows like the guest `std::string` of the other functions in the file, one append per `StringBuilder` insertion. An unreadable network, description or result faults. Adapted from `Network::ToString` in [network.cc](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/rtc_base/network.cc) and [network_constants.cc](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/rtc_base/network_constants.cc), with their WebRTC notices at the top of the file. Closes when: compared with the console.
