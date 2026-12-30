# relinker

## change On Windows output, macOS output, and Linux output with `--lazy-binding`, a `PT_SCE_RELRO` range stays writable

- On Linux and Windows output with `--lazy-binding`, a `PT_SCE_RELRO` range stays writable after relocation: on Linux the [segment filter](../../../core/relinker/elfpatcher/src/general/SegmentFilter.cpp) drops `PT_GNU_RELRO` when lazy resolution would write a protected page, and on [Windows](../../../core/relinker/elfpatcher/src/windows/WindowsEntryStubBuilder.cpp) `VirtualProtect` is skipped under `--lazy-binding`. Default (eager-binding) Linux output gets `PT_GNU_RELRO`, eager-binding Windows output calls `VirtualProtect` (`PAGE_READONLY`) for both the main executable and [Windows guest modules](../../../core/relinker/elfpatcher/src/windows/WindowsGuestModuleWriter.cpp) after eager imports finish, and [macOS](../../../core/relinker/elfpatcher/src/macos/MacOsImage.cpp) output calls `mprotect` after dyld fixups and import tracing.
