# libSceVideoOut

## add Unknown function info

- [sceVideoOutClose](../../../core/libs/prx/libSceVideoOut/src/VideoOutDriver.cpp) (libSceVideoOut) - a second close of a handle that was already closed returns `0x8029000B`, as a PS5 (firmware 11.60, payload process, one run, main bus) answered. A handle that is out of range, such as -1, or that names a bus never opened still throws; the console's answer for those was not measured, nor were other buses and a title process.
