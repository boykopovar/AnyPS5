# libwebrtc

## add Unknown function info

- [webrtc::RtpTransceiverInit](../../../core/libs/prx/libwebrtc/src/RtpTransceiverInit.cpp) (libwebrtc) - console behavior for unwritable `RtpTransceiverInit` constructor targets, unreadable vector ranges, overflowing string capacity, or underflowing large-allocation header pointers is unverified; invalid pointers and spans throw `std::invalid_argument` while preserving `errno`, and constructor writes run inside `GuestArena::HostWrite` via `GuestCopyOut_nid_no_patch`.
