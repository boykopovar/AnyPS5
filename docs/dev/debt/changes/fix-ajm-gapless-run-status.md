# libSceAjm.native

## change [ATRAC9 run results]

- [ATRAC9 run results](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) (libSceAjm.native) - PS5 results for exact fits, nonzero skips, other formats and smaller spare buffers are unmeasured. [PS5 firmware 13.590.001](https://github.com/boykopovar/AnyPS5/issues/11700#issuecomment-6805893234) reported 0 for native `RUN_MULTIPLE_FRAMES` jobs consuming complete stereo 48 kHz superframes with a gapless total, zero skip and ample output, even past the total. This applies that result to non-resampled native gapless runs with room for another full frame. Other non-resampled runs keep the PS4 probe rules, including vibration streams that were not traced. Exhausting input gives `PARTIAL_INPUT` (0x8), exhausting room gives `NOT_ENOUGH_ROOM` (0x10), and exhausting both gives 0x18 as in Wwise. Resampled runs and other codecs are unchanged.
