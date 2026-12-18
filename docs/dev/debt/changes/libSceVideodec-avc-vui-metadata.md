# libSceVideodec

## change [sceVideodecDecode and sceVideodecFlush]

- [sceVideodecDecode and sceVideodecFlush](../../../core/libs/prx/libSceVideodec/Export.cpp) (libSceVideodec) - when libSceVideodec2 has parsed AVC VUI metadata for the picture, its timing info, sample aspect ratio, colour description and full-range flag are copied into `PictureInfo::codec.avc` when the corresponding VUI presence flags are set (falling back to zero otherwise); the crop offsets are the decoded picture's crop halved, the unit the H.264 offsets use. The frame buffer holds the coded picture the decoder reports, so the rows the crop covers are in it and the caller crops them. A picture deeper than 8 bits, such as one of a High 10 stream, throws, as what the console writes for it is not known; when its rows do not fit the staging buffer sized for 8-bit pictures of the configured size, the decode fails with the decode error before that
