# libwebrtc

## add Unknown function info

- [webrtc::I420Buffer guest pointer validation](../../../core/libs/prx/libwebrtc/src/I420Buffer.cpp) (libwebrtc) - console fault behavior for invalid guest pointers or non-executable plane getters is unverified; `Create` validates `result` writability through `GuestArena::HostWrite` / `GuestWritable` and publishes the created pointer via `GuestCopyOut` (deleting the buffer on failure or throw), `StorageRepresentation` writes its result via `GuestCopyOut`, and `MutableDataY/U/V` read the buffer vtable and getter slot via overflow-checked `GuestCopyIn` and executable-address checks (Windows `VirtualQuery`, macOS `mach_vm_region`, Linux `HostMapping::Find`; unsupported hosts throw `NotImplemented_nid_no_patch`), throwing `std::invalid_argument` while preserving `errno`.
