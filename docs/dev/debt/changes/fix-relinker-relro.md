# relinker

## change On Windows output, macOS output, and Linux output with `--lazy-binding`, a `PT_SCE_RELRO` range stays writable

- On Windows output, macOS output, and Linux output with `--lazy-binding` when an `R_X86_64_JUMP_SLOT` target overlaps the protected pages, a `PT_SCE_RELRO` range stays writable after relocation: the [segment filter](../../../core/relinker/elfpatcher/src/general/SegmentFilter.cpp) drops `PT_GNU_RELRO` when lazy resolution would write a protected page, and the [Windows](../../../core/relinker/elfpatcher/src/windows/WindowsEntryStubBuilder.cpp) and [macOS](../../../core/relinker/elfpatcher/src/macos/MacOsImage.cpp) entry stubs have no equivalent of it at all. Matching that on the other targets needs a `VirtualProtect`/`mprotect` call added to the entry stub after relocations finish (follow-up).
