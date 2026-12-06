# libwebrtc

## add Unknown function info

- [webrtc::rtcp::ReceiverReport guest pointer validation](../../../core/libs/prx/libwebrtc/src/RtcpReceiverReport.cpp) (libwebrtc) - console fault behavior for invalid guest pointers or non-executable vtable/callback entries is unverified; constructor, destructor, `BlockLength`, and `Create` validate `report`, `reportBlocks`, `packet`, `index`, application-heap ownership (`ApplicationHeapOwns_nid_no_patch`), small/large storage writability and the 32-byte-aligned large-allocation back-pointer invariant (`((raw + 0x27) & ~0x1f) == begin`), and executable vtable/`PacketReady` callbacks (Windows `VirtualQuery`, macOS `mach_vm_region`, Linux `HostMapping::Find`; unsupported hosts throw `std::runtime_error`) via `GuestCopyIn` / `GuestArena::HostWrite` / `GuestCopyOut`, clearing `report` before freeing and throwing `std::invalid_argument` while preserving `errno`.
