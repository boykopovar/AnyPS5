# libSceVideodec2

## add Functional

- [HEVC sequence parameter set replacement](../../../core/libs/prx/libSceVideodec2/HevcMetadata.cpp) remains unmeasured on console. Picture queries use the SPS selected at the start of a coded video sequence, including a reused ID, and reject a different SPS within that sequence. This follows [ITU-T H.265 (04/2013)](https://www.itu.int/rec/T-REC-H.265-201304-S/en), section 7.4.2.4.2. Malformed parameter history still prevents queries until the decoder is recreated.
