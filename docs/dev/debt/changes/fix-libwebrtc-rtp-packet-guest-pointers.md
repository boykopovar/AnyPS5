# libwebrtc

## add Unknown function info

- [webrtc::RtpPacket::Parse guest pointer validation](../../../core/libs/prx/libwebrtc/src/RtpPacket.cpp) (libwebrtc) - console fault behavior for invalid guest pointers is unverified; `Parse` copies `packet`, `buffer[0..size)`, and backing `WebRtcRefCountedBuffer` metadata via `GuestCopyIn`, validates `extensionEntries` and backing data spans before mutating heap allocations, parses extensions into host memory, and commits updated packet and backing state via `GuestArena::HostWrite` / `GuestCopyOut` (freeing newly allocated buffers and rolling back on publish failure), throwing `std::invalid_argument` while preserving `errno`.
