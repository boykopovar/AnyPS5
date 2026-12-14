# libSceVideoOut

## add Unknown function info

- [sceVideoOutGetOutputStatus](../../../core/libs/prx/libSceVideoOut/src/Output.cpp) (libSceVideoOut) - a null `status` returns `0x80290002` and an unknown, `-1` or closed handle `0x8029000B`, as a PS5 (firmware 11.60, payload process, two runs; prototype assumed) answered for `sceVideoOutOpen(0xff, 0, 0, NULL)`, `0x7ffffff0`, -1 and the closed handle, and with a null `status` for handle -1, `0x7ffffff0`, a closed handle and an open one, so a null `status` is checked before the handle, as here and in `sceVideoOutGetOutputStatusWithVrr`. A title process was not measured.
