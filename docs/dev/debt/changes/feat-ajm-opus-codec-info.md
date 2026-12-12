# libSceAjm.native

## add Unknown function info

- [Opus codec info](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) (libSceAjm.native, codec 24) - `RUN_GET_CODEC_INFO` on an Opus instance writes one `u32`, the frame count of the last packet decoded, read from the packet's TOC byte (1 for code 0, 2 for codes 1 and 2, the count byte for code 3), and 0 after initialize or reset, as [KytyPS5](https://github.com/KytyPS5/KytyPS5/blob/d3e325159e5ce6cdb580c6f6b360430489fd0cda/src/libs/ajm/opus_decoder.h#L17-L22) does. The layout and its meaning are not confirmed on a PS5 title, and no title is known to ask for it. KytyPS5 counts only packets of 1 to 6 frames of at most 960 samples; every packet decoded here counts
