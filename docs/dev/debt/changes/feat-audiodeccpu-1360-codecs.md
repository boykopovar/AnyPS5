# libSceAudiodecCpu

## change [libSceAudiodecCpu codecs]

- [libSceAudiodecCpu codecs](../../../core/libs/prx/libSceAudiodecCpu/Export.cpp) - Argument checks and LPCM decode follow firmware 13.60 disassembly, unverified on console. Stereo Blu-ray LPCM (16/24-bit), stereo DVD LPCM (`0x1004`, 16/20/24-bit, 150-tick PTS), and HE-VAG (`0x1008`) `QueryMemSize` (`0x1b0`), `InitDecoder`, `ClearContext`, and `Decode` pre-gates are implemented. These still throw through `NotImplemented_nid_no_patch`: other codecs (separate modules), HE-VAG ADPCM sample decode, non-stereo layouts, frames exceeding the 0x43800-byte input/PCM buffers, an AU shorter than its frame or a PCM buffer smaller than the output, and `InitDecoder` without AU or PCM. Header byte 7 (frame count) and 33-bit timestamp continuation in the param are inferred. The type mask when `sceKernelIsCronos` returns non-zero is not modelled.
