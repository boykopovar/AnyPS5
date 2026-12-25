# libSceAgcDriver

## add Opt-in draw paths

- [Heap late binding](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureService.cpp) (`APS5_BINDLESS_IMAGES=1`, off with `APS5_NO_HEAP_LATE_BINDING=1`) - the Linux write traps (on the read-trap path, kernel 6.7 or newer) are not verified on Linux; older kernels and macOS have none, so their write-watched entries are swept once per ordering point and the rest are checked per serve. Shared pages with a read-write host alias, pinned, compared when shared or backing a file view are not trapped: swept when write-watched, else checked per serve, as is a table snapshot over them. Only entries holding a written 4 KiB page are re-proved, but such an entry is re-uploaded whole (uploads have no path for part of a surface). Closes when: the Linux traps are verified, macOS has traps, written pages are uploaded alone, and those shared pages can be trapped.
