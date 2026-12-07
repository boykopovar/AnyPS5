# libSceNpCppWebApi

## add Unknown function info

- [Common::String substring guest pointer validation](../../../core/libs/prx/libSceNpCppWebApi/StringSubstrings.cpp) (libSceNpCppWebApi) - console fault behavior for invalid guest `CommonString`, `buffer`, or `libContext` pointers is unverified; `find` and `replace` copy guest objects, NUL-terminated string buffers (page-bounded), and `libContext` through `GuestCopyIn` / `GuestReadable` and check `GuestArena::HostWrite` / `GuestWritable` on mutable targets, throwing `std::invalid_argument` while preserving `errno`.
