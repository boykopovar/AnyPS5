# libSceVideodec2

## change [AVC picture metadata]

- [AVC picture metadata](../../../core/libs/prx/libSceVideodec2/AvcMetadata.cpp) (libSceVideodec2): console field values are not measured. The 104-byte record, which CUSA02343 asks for, is assumed to be the start of the 120-byte one. The 120-byte layout follows [SharpProspero](https://github.com/SvenGDK/SharpProspero/blob/5dfdb4b0b166e83dc9ae275001afb695f12c7174/src/SharpProspero/Interop/Video/Videodec2.cs#L244-L400) and the values ITU-T H.264 (08/2021). Unverified choices: SAR 0:0 for `aspect_ratio_idc` 0 and 17 to 254, as in [BunnyFl's 13.42 emulator reading](https://github.com/boykopovar/AnyPS5/pull/9937#issuecomment-6396994223); E.2.1 values for absent VUI fields; crop offsets in SPS units (KytyPS5 reports pixels); `pic_struct_present_flag` from the VUI, which SharpProspero calls picture-timing SEI presence; presence flags only from the unit with the slices; and +0x20 as the unit's `attachedData` (prosper reads a decoder record).

## add Functional

- [PS4 picture rows](../../../core/libs/prx/libSceVideodec2/Export.cpp) (libSceVideodec2, PS4) - the row alignment of a PS4 process is not measured: `framePitch` is the width rounded up to 64 samples, as [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/f48aa836763b72cea6f7cd86a4557204e43343ea/src/core/libraries/videodec/videodec2_impl.cpp#L138) does, where a PS5 process gets 256 bytes. CUSA02343 shows its 1920 pixel wide pictures correctly with it; no other width was seen on a title.
