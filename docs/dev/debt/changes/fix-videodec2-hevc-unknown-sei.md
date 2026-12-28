# libSceVideodec2

## add Functional

- [HEVC SEI messages](../../../core/libs/prx/libSceVideodec2/HevcMetadata.cpp) (libSceVideodec2) - scalable nesting (payload type 133), which can carry the messages the picture record reports, segmented rectangular frame packing (138), for which it is not measured whether `framePackingPresent` covers it, and frame-field information (168, ITU-T H.265 F.14), which carries `picStruct`, `sourceScanType` and `duplicate`, keep the picture query throwing. Types with no handling in the parser are ignored without checking their payload syntax or placement by type.
