# libwebrtc

## add Public source implementations

- [webrtc::rtcp::CompoundPacket::Append](../../../core/libs/prx/libwebrtc/src/RtcpCompoundPacket.cpp) (libwebrtc) - follow [compound_packet.cc](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/modules/rtp_rtcp/source/rtcp_packet/compound_packet.cc), the same at M127. The `std::unique_ptr` argument is taken through the address of the caller's temporary, as the Itanium C++ ABI passes a type with a non-trivial destructor, and left null after the move. A full vector grows to the larger of one more element and one and a half times its capacity, in the module storage the destructor frees; neither is checked on the console. A null packet fails the `RTC_CHECK` with `std::runtime_error`; unreadable or unwritable pointers fault. Closes when: compared with the console.
