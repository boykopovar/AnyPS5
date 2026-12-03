# libwebrtc

## add Unknown function info

- [webrtc::VideoFrameBuffer::CropAndScale guest pointer validation](../../../core/libs/prx/libwebrtc/src/VideoFrameBufferCropAndScale.cpp) (libwebrtc) - console fault behavior for invalid guest pointers or non-executable vtable entries is unverified; `CropAndScale` pre-validates guest `result` writability through `GuestArena::HostWrite` / `GuestWritable`, reads buffer vtables and slots via overflow-checked `GuestCopyIn` and executable-address checks (Windows `VirtualQuery`, macOS `mach_vm_region`, Linux `/proc/self/maps`, non-null function-table indices on Emscripten; unsupported hosts throw), verifies source Y/U/V plane spans are readable before scaling, and publishes `result` via `GuestCopyOut` before releasing ownership of the created buffer, throwing `std::invalid_argument` while preserving `errno`.
