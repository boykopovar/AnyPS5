# libwebrtc

## add Public source implementations

- [rtc::ReceivedPacket::ReceivedPacket](../../../core/libs/prx/libwebrtc/src/ReceivedPacket.cpp) (libwebrtc) - follow [received_packet.cc](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/rtc_base/network/received_packet.cc), whose `webrtc::EcnMarking` matches the export (M127 still has `rtc::EcnMarking`). The fields are laid out as in that header under the Itanium C++ ABI: payload data and size, the `optional<Timestamp>` as microseconds and an engaged flag, the address as a pointer, then `ecn` and `decryption_info` as 32-bit values. The `ArrayView` and `optional<Timestamp>` arguments are taken in register pairs, which holds only if the console's libc++ makes both trivially copyable as upstream libc++ does; neither the layout nor that is checked on the console. Payload and address are stored, not read; an unwritable object faults. Closes when: compared with the console.
