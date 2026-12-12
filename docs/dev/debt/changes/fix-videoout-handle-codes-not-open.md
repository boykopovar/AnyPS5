# libSceVideoOut

## add Unknown function info

- [sceVideoOutAllowOutputResolutionWqhdDetection, sceVideoOutSetFlipRate, sceVideoOutWaitVblank, sceVideoOutSetGlobalBlendSpace](../../../core/libs/prx/libSceVideoOut/src/Output.cpp) (libSceVideoOut) - a handle that is not open returns `0x8029000B` from all four, as a PS5 (firmware 11.60, payload process, two runs; one prototype assumed for all four, the other arguments 0) answered for -1, `0x7ffffff0` and a closed handle; `sceVideoOutWaitVblank` did not wait. The results for an open handle (a changed flip rate, a waiting call, the blend space), arguments other than 0 and a title process were not measured.
