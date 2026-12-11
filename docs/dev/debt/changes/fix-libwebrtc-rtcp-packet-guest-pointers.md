# libwebrtc

## add Unknown function info

- [RtcpPacket.cpp](../../../core/libs/prx/libwebrtc/src/RtcpPacket.cpp): `webrtc::rtcp::RtcpPacket::Build` validates `result` writability, `packet`/vtable readability, and `BlockLength`/`Create` callback executability (freeing allocated buffer storage if `Create` or result publication fails) and throws `std::invalid_argument` on invalid guest pointers because PS5 hardware fault behavior is unverified.
