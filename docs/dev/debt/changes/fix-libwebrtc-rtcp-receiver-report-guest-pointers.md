# libwebrtc

## add Unknown function info

- [webrtc::rtcp::ReceiverReport guest pointer validation](../../../core/libs/prx/libwebrtc/src/RtcpReceiverReport.cpp) (libwebrtc) - console fault behavior for invalid guest pointers or non-executable vtable/callback entries is unverified; constructor, destructor, `BlockLength`, and `Create` validate `report`, `reportBlocks`, `packet`, `index`, large-allocation headers, and executable vtable/`PacketReady` callbacks (Windows `VirtualQuery`, macOS `mach_vm_region`, Linux `HostMapping::Find`; unsupported hosts throw `NotImplemented_nid_no_patch`) via `GuestCopyIn` / `GuestArena::HostWrite` / `GuestCopyOut`, clearing `report` before freeing blocks and throwing `std::invalid_argument` while preserving `errno`.
