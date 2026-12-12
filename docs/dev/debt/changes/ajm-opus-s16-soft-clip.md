# libSceAjm.native

## add Unknown function info

- [AJM Opus integer output](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) (libSceAjm.native) - the console's clipping curve and its order relative to resampling have not been measured. Signed 16-bit output uses the [libopus integer decoder's soft clip](https://github.com/xiph/opus/blob/22244de5a79bd1d6d623c32e72bf1954b56235be/src/opus_decoder.c#L872-L876) on each decoded frame before gapless trimming and resampling.
