# libwebrtc

## add Unknown function info

- [webrtc::AudioState::Config constructor and destructor guest pointer validation](../../../core/libs/prx/libwebrtc/src/AudioStateConfig.cpp) (libwebrtc) - console fault behavior for invalid guest pointers is unverified; the constructor initializes `WebRtcAudioStateConfig` through `GuestArena::HostWrite` / `GuestCopyOut` and the destructor copies the config via `GuestCopyIn` and pre-validates every non-null reference object's vtable and executable `Release` entry (Windows `VirtualQuery`, macOS `mach_vm_region`, Linux `HostMapping::Find`; other hosts, including Emscripten, treat the address as not executable) before invoking any `Release` callback, throwing `std::invalid_argument` while preserving `errno`. On other hosts, including Emscripten, `GuestReadable` throws `std::runtime_error` for a non-null config before the vtable check.
