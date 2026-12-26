# libSceFreeType

## add Unknown function info

- [FT_Outline_Render guest pointer validation](../../../core/libs/prx/libSceFreeType/src/OutlineRender.cpp) (libSceFreeType) - console fault behavior for invalid guest pointers or non-executable span callbacks is unverified; `FT_Outline_Render` reads `library->host` via overflow-checked offset `GuestCopyIn`, pre-validates outline spans and bitmap target span arithmetic before allocating or writing, validates used `graySpans` callbacks via platform executable-address checks (Windows `VirtualQuery`, macOS `mach_vm_region`, Linux `HostMapping::Find`; other hosts, including Emscripten, treat the address as not executable), and writes `params->source` / `params->clipBox` via `GuestArena::HostWrite` / `GuestCopyOut` while preserving `errno`. On other hosts, including Emscripten, `GuestReadable` throws `std::runtime_error` for a non-null `library` before the callback check.
