# libSceAudiodec.native

## add Functional

- [sceAudiodecTerminate, sceAudiodecCreateDecoderEx, sceAudiodecClearContextEx and native decode variants](../../../core/libs/prx/libSceAudiodec.native/Export.cpp) (libSceAudiodec.native) - implements `sceAudiodecTerminate`, `sceAudiodecCreateDecoderEx`, `sceAudiodecClearContextEx`, and the seven decode variants (`Decode2`, `Decode2Ex`, `Decode2WithPriority`, `Decode2WithPriorityEx`, `DecodeEx`, `DecodeWithPriority`, `DecodeWithPriorityEx`) for ATRAC9 (`1`), MP3 (`2`), and M4AAC (`3`) using `libSceAjm.native` instances backed by the `libSceAudiodec` FFmpeg/LibAtrac9 codec layer while preserving firmware 13.42 argument checks. Unverified codec types (`4`, `6`, `10`, `11`, `12`) still throw in `sceAudiodecCreateDecoderEx`, and priority scheduling is validated (`20..100`) without altering execution order. Closes when: remaining codec types (`4`, `6`, `10`, `11`, `12`) and console priority/error precedence are measured on a PS5.
