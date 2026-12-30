# libSceAudio3d

## change [sceAudio3dInitialize]

- [sceAudio3dInitialize](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - a valid repeated call returns `NOT_READY`. Firmware 13.42 maps a repeated `sceAudioOut2Initialize` result of 0x80268004 to `NOT_READY` and success to success. A second AudioOut2 initialization returned 0x80268004 on PS5 firmware 13.60. Audio3d tracks initialization separately here. The interaction with an independent AudioOut2 initialization and a full Audio3d terminate and reinitialize cycle remains unmeasured. A PS4 process checks for a repeat before validating `reserved`, a PS5 process afterwards.
