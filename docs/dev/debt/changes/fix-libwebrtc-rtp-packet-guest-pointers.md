# libwebrtc

## add Unknown function info

- [webrtc::RtpPacket::Parse guest pointer validation](../../../core/libs/prx/libwebrtc/src/RtpPacket.cpp) (libwebrtc) - console fault behavior for invalid guest pointers is unverified; `Parse` validates and copies `packet`, `buffer[0..size)`, and backing `WebRtcRefCountedBuffer` metadata via `GuestCopyIn`, checks `extensionEntries` and backing data spans before heap allocations, parses extensions in host memory, and commits updated packet, extension-entry, and backing state via `GuestArena::HostWrite` / `GuestCopyOut`, throwing `std::invalid_argument` while preserving `errno`.
