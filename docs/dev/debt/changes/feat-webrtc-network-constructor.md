# libwebrtc

## add Public source implementations

- [rtc::Network constructor](../../../core/libs/prx/libwebrtc/src/Network.cpp) (libwebrtc) - console layout and behaviour are unverified. Adapted from [network.cc](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/rtc_base/network.cc) and `network.h` on the assumed 344-byte `Network` layout of `NetworkManager.hpp`. Uses `libc`-rule `WebRtcGuestString` (capacity `size | 15` above 15 and `GuestStringStorage`) and `MakeNetworkKey` for `key_`; `prefix_` copies `family_` and `u_` with its vtable word left 0, and raw `type_` is kept intact. Scope is `rtc::Network` C1 only (`MergeNetworkList` remains unimplemented). Null or unwritable `network`, null or unreadable `prefix`, or unreadable nonempty views throw `std::invalid_argument`, rolling back any allocated strings. Closes when: compared with the console.
