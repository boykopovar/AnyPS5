# libSceVideoOut

## change opening a bus that is already open returns

- [sceVideoOutOpen](../../../core/libs/prx/libSceVideoOut/src/Output.cpp) (libSceVideoOut) - opening a bus that is already open returns `SCE_VIDEO_OUT_ERROR_RESOURCE_BUSY` (`0x80290009`). A PS5 (firmware 11.60, payload process, one run) returned it for a second and a third `sceVideoOutOpen(0xff, 0, 0, NULL)` while the first handle was open; after that handle was closed, the bus opened again with a different handle. Other buses, users and parameters, and a title process, were not measured. PPSA99764 opens the main bus twice and carries on, presenting through the first handle. [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/e0a466753a1aacbc8db8253be685bf7ab4d9daae/src/core/libraries/videoout/driver.cpp#L53-L60) (PS4, its main port) and [KytyPS5](https://github.com/KytyPS5/KytyPS5/blob/5e837a9beac82c031868eaad9348d6a48245fb99/src/graphics/presentation/videoOut.cpp#L651-L662) return the same error
