# libwebrtc

## add Unknown function info

- [rtc::NullSocketServer guest pointer validation](../../../core/libs/prx/libwebrtc/src/NullSocketServer.cpp) (libwebrtc) - console fault behavior for invalid guest `NullSocketServer` pointers is unverified; the constructor, destructor, `Wait`, and `WakeUp` validate writability through `GuestArena::HostWrite` / `GuestWritable` and read/write object fields via `GuestCopyIn` / `GuestCopyOut` (preserving trailing padding bytes and unlocking `eventMutex` via an RAII guard on throw, plus destroying `eventMutex` if condition-variable initialization fails), while `CreateSocket` and `SetMessageQueue` validate readability via `GuestReadable`, throwing `std::invalid_argument` while preserving `errno`.
