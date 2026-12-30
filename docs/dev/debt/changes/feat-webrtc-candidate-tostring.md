# libwebrtc

## add Public source implementations

- [cricket::Candidate::ToStringInternal](../../../core/libs/prx/libwebrtc/src/StringResults.cpp) (libwebrtc) - console layout and behaviour are unverified. Adapted from [candidate.cc](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/api/candidate.cc) and `SocketAddress::ToString` in `socket_address.cc`, on a 624-byte `Candidate` layout taken from the member order of `candidate.h` with the library's 40-byte `WebRtcGuestString` and 88-byte `WebRtcSocketAddress`. A type outside `IceCandidateType` throws `std::invalid_argument` through `IceCandidateTypeToString` (upstream falls off the switch). Malformed strings throw `std::invalid_argument`; unreadable fields or result storage raise a guest fault. Closes when: compared with the console.
