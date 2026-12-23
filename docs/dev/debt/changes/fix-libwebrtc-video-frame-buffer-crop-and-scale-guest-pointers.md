# libwebrtc

## add Unknown function info

- [webrtc::VideoFrameBuffer::CropAndScale guest pointer validation](../../../core/libs/prx/libwebrtc/src/VideoFrameBufferCropAndScale.cpp) (libwebrtc) - console fault behavior for invalid guest pointers or non-executable vtable entries is unverified; `CropAndScale` pre-validates guest `result` writability through `GuestArena::HostWrite` / `GuestWritable`, reads buffer vtables and slots via overflow-checked `GuestCopyIn` and executable-address checks (Windows `VirtualQuery`, macOS `mach_vm_region`, Linux `HostMapping::Find`; other hosts, including Emscripten, treat the address as not executable), verifies source Y/U/V plane spans are readable before scaling, and publishes `result` via `GuestCopyOut` before releasing ownership of the created buffer, throwing `std::invalid_argument` while preserving `errno`. On other hosts, including Emscripten, `GuestWritable` throws `std::runtime_error` for a non-null `result` before any vtable check.
