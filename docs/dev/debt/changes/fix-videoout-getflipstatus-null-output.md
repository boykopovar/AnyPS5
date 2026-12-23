# libSceVideoOut

## change [sceVideoOutGetFlipStatus, sceVideoOutIsFlipPending]

- [sceVideoOutGetFlipStatus, sceVideoOutIsFlipPending](../../../core/libs/prx/libSceVideoOut/src/Output.cpp) (libSceVideoOut) - the status after a registered buffer or a submitted flip and a title process are not measured. Measured in a payload process on a handle from `sceVideoOutOpen(0xff, 0, 0, NULL)` with no buffer registered, on firmware 12.70 and, in two runs with an assumed prototype and an assumed 128-byte status, on firmware 11.60: `sceVideoOutGetFlipStatus` returns 0 and writes 128 bytes, all zero except `flipArg` and `currentBuffer`, which are -1, and `sceVideoOutIsFlipPending` returns 0. A null output returns 0x80290002 on 12.70 with an open handle and on 11.60 with handle -1, 0x7ffffff0, a closed handle and an open one; handle -1 returns 0x8029000b from both calls on both, and on 11.60 so does a closed handle, the output untouched.
