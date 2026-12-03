# libSceFreeType

## add Unknown function info

- [FT_Outline_Render guest pointer validation](../../../core/libs/prx/libSceFreeType/src/OutlineRender.cpp) (libSceFreeType) - console fault behavior for invalid guest pointers or non-executable span callbacks is unverified; `FT_Outline_Render` reads `library->host` via overflow-checked offset `GuestCopyIn`, pre-validates outline spans and bitmap target span arithmetic before allocating or writing, validates non-null `graySpans` callbacks via platform executable-address checks (Windows `VirtualQuery`, macOS `mach_vm_region`, Linux `/proc/self/maps`, non-null function-table indices on Emscripten; unsupported hosts throw), and writes `params->source` / `params->clipBox` via `GuestArena::HostWrite` / `GuestCopyOut` while preserving `errno`.
