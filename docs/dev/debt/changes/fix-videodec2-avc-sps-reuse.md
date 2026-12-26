# libSceVideodec2

## change [Unsupported AVC metadata]

- [Unsupported AVC metadata](../../../core/libs/prx/libSceVideodec2/AvcMetadata.cpp) (libSceVideodec2): other output sizes, two-picture queries and field pictures (one record per field in SharpProspero) throw after clearing validity. Queries also throw for missing parameter sets, multiple primary pictures, mixed IDR and non-IDR slices, multiple delimiters or timing messages, metadata NALs after slices, unknown NAL types, missing or reserved picture timing, unknown inferred DPB size, a buffering size above 16, unequal NAL/VCL HRD delay lengths, and malformed syntax. Malformed parameter sets keep metadata unavailable until decoder recreation, as FFmpeg keeps parameter sets across Reset. Decoding is unaffected.

## add Functional

- [AVC SPS replacement](../../../core/libs/prx/libSceVideodec2/AvcMetadata.cpp) supports replacing a sequence parameter set at an IDR boundary, including reuse of the same ID. A non-IDR selecting another SPS ID or different contents still refuses picture-info queries. This follows [ITU-T H.264 (08/2024)](https://www.itu.int/rec/T-REC-H.264-202408-I/en), section 7.4.1.2.1. Daxter (PPSA09695) calls the AVC picture-info export and was observed replacing a PPS. Console picture-info values after SPS replacement are unmeasured.
