# libSceAgcDriver

## add Opt-in draw paths

- [Heap late binding](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureService.cpp) (`APS5_BINDLESS_IMAGES=1`, off with `APS5_NO_HEAP_LATE_BINDING=1`) - a title write is reported by a fault only on Windows, over shared views and, with `APS5_ARM_BLOCKS` and the relinker option it needs, over private and resident blocks. Everywhere else, and over shared pages that are pinned, imported, compared when shared or backing a file view, write-watched entries are swept once per ordering point and the rest are checked per serve. Only entries holding a written page are re-proved, but such an entry is re-uploaded whole (uploads have no path for part of a surface). Closes when: Linux and macOS report title writes by a fault, private blocks can be armed without the relinker option, and written pages are uploaded alone.
