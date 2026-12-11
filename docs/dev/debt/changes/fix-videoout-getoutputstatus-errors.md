# libSceVideoOut

## add Unknown function info

- [sceVideoOutGetOutputStatus](../../../core/libs/prx/libSceVideoOut/src/Output.cpp) (libSceVideoOut) - a null `status` returns `0x80290002` and an unknown, `-1` or closed handle `0x8029000B`, as a PS5 (firmware 11.60, payload process, two runs; prototype assumed) answered for `sceVideoOutOpen(0xff, 0, 0, NULL)`, `0x7ffffff0`, -1 and the closed handle, with a null `status` only on an open handle. Which error wins for a null `status` and an unknown handle was not measured; the null `status` is checked first here, as in `sceVideoOutGetOutputStatusWithVrr`.
