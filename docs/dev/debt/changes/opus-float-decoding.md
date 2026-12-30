# libSceOpusDec

## add Functional

- [Opus and CELT float decoding](../../../core/libs/prx/libSceOpusDec/include/OpusDecoder.hpp) - the float exports use the bundled [libopus float decoder](https://github.com/xiph/opus/blob/22244de5a79bd1d6d623c32e72bf1954b56235be/include/opus.h), including packet-loss concealment. Float values and clipping behavior have not been compared with the console's AJM-backed decoder.
