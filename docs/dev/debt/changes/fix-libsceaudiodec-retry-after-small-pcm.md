# libSceAudiodec

## add Functional

- [sceAudiodecDecode PCM retries](../../../core/libs/prx/libSceAudiodec/Export.cpp) (libSceAudiodec) - an MP3 or M4AAC access unit whose PCM exceeds `ui_pcm_size` is decoded once and kept with its PCM, and the call answers `ERROR_INVALID_PCM_SIZE`; a retry of the same access unit with enough room returns the kept PCM, as libSceAudiodec.native does. Any other input drops the kept PCM and is decoded after that unit, so the decoder history includes it; the console's answer to that case is not measured, and libSceAudiodec.native refuses it instead. ATRAC9 checks the room before decoding and keeps nothing.
