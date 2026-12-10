# libSceVideoOut

## add Functional

- [Window title pipeline progress](../../../core/libs/prx/libSceVideoOut/src/VideoOutDriver.cpp) (libSceVideoOut) - the title is pushed on the first flip and when an FPS window closes (every 2 s of flips), and the presentation thread refreshes it between flips only once 1 s has passed since the last flip and the last push. While flips keep coming less than 1 s apart, the pipeline counts are therefore sampled once per FPS window, so a build that starts and finishes between two window closures does not appear. While a flip waits for the GPU mutex, which a pipeline build holds whenever it runs under that mutex (for example with `APS5_LOCKED_BUILD` or `APS5_LOCKED_DRAW_PREPARE`, or a draw that builds its pipeline when it is recorded), the title is not refreshed, so a build that starts and finishes during that wait does not appear in it.
