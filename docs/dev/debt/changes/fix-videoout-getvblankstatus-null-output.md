# libSceVideoOut

## add Unknown function info

- [sceVideoOutGetVblankStatus null output and handle](../../../core/libs/prx/libSceVideoOut/src/Output.cpp) (libSceVideoOut) - a null output returns `0x80290002` and a handle that is not open `0x8029000B`, the output untouched and the pointer checked first, as a PS5 (firmware 11.60, payload process, two runs; prototype and the 40-byte size assumed) answered for handle -1, `0x7ffffff0`, a closed handle and an open one; an open handle returned 0. The values after a registered buffer and a title process were not measured.
