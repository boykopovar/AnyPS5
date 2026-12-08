# libSceVideoOut

## add Functional

- [Window title pipeline progress](../../../core/libs/prx/libSceVideoOut/src/VideoOutDriver.cpp) (libSceVideoOut) - the presentation thread refreshes the title between flips. While a flip waits for the GPU mutex, which a pipeline build holds only with `APS5_LOCKED_BUILD` or `APS5_LOCKED_DRAW_PREPARE`, the title is not refreshed, so a build that starts and finishes during that wait does not appear in it.
