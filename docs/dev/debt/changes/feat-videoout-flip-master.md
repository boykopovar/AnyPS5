# libSceVideoOut

## change [sceVideoOutSetFlipMaster, sceVideoOutClearFlipMaster]

- [sceVideoOutSetFlipMaster, sceVideoOutClearFlipMaster](../../../core/libs/prx/libSceVideoOut/src/VideoOutDriver.cpp) (libSceVideoOut) - follow [KytyPS5](https://github.com/KytyPS5/KytyPS5/blob/d3e325159e5ce6cdb580c6f6b360430489fd0cda/src/graphics/presentation/videoOut.cpp#L748-L770): a slave flips only in mode 8, its master only in mode 9 (else 0x80290006); a slave flip completes with the next master flip submitted after it, replacing one no master flip took; chains give 0x8029001C, pending flips 0x80290009. Not from KytyPS5: a self-link gives 0x8029000B, as a PS5 (12.70) answered for a fresh port (#11853); slaves are not presented at the master's vblank (an overlay slave shows at the next master present, a main or sub one never); a slave whose master flip never shows ends unflipped; `ClearFlipMaster` unlinks, gives 0x8029001C without a master (measured), and throws with slave flips pending; closing a master with slaves throws. PPSA29866 imports both; its master mode is not shown.

## change [sceVideoOutSubmitFlip](../../../core/libs/prx/libSceVideoOut/src/Buffer.cpp) (libSceVideoOut) throws for a `flipMode`

- [sceVideoOutSubmitFlip](../../../core/libs/prx/libSceVideoOut/src/Buffer.cpp) (libSceVideoOut) throws for a `flipMode` below 1, of 7 or above 9 before it checks the buffer index; what the console returns for such a mode is not measured. Modes 8 and 9 are the slave and master modes of `sceVideoOutSetFlipMaster`: on a port whose link does not match the mode, `sceVideoOutSubmitFlip` and `sceVideoOutSubmitEopFlip` return 0x80290006 as KytyPS5 does, while a flip packet in a GPU command buffer throws, since no value can be returned there and the console's handling is not known. PPSA29866 passes the constant 8 at three call sites, each with buffer index -1

## add Functional

- [Rendering waits between a slave flip and its master flip](../../../core/libs/prx/libSceVideoOut/src/VideoOutDriver.cpp) (libSceVideoOut) - a rendering wait on a buffer waits for the flips of that buffer reserved before it, and a slave flip completes only with the next master flip. A command buffer that queues a slave flip of a buffer, then a rendering wait on that buffer, then the master flip, therefore never gets past the wait, because the master flip is queued behind it. Titles wait for a buffer before rendering into it, ahead of its flip, so this order should not occur; what a PS5 does with it is not measured.
