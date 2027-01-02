# libSceAudiodec.native

## add Compatibility

- [Native MP3 and AAC decode retries](../../../core/libs/prx/libSceAudiodec.native/Export.cpp) (libSceAudiodec.native) - when the next decoded access unit exceeds available PCM space, the host retains that unit and its PCM until the caller retries the same input or clears the decoder context. A different access unit drops the retained PCM and is decoded, as in libSceAudiodec; this behavior is unverified on firmware 13.42. Closes when: measured on a PS5.

- [Decode2 input and context lifetime](../../../core/libs/prx/libSceAudiodec.native/Export.cpp) (libSceAudiodec.native) - firmware limits on Decode2 input and the result of creating a decoder on a stale context are unverified. All decode variants accept any input size their argument checks pass and copy one access unit at a time; a raw AAC access unit has no length of its own, so the whole input is one unit, and one above `INT_MAX` bytes is invalid data because FFmpeg takes an `int` size. Native decoder creation requires an active AudioDec context and returns the AJM invalid-context error once termination starts. Closes when: limits and context error behavior are measured on a PS5.

## add Functional

- [sceAudiodecTerminate, sceAudiodecCreateDecoderEx, sceAudiodecClearContextEx and native decode variants](../../../core/libs/prx/libSceAudiodec.native/Export.cpp) (libSceAudiodec.native) - implements `sceAudiodecTerminate`, `sceAudiodecCreateDecoderEx`, `sceAudiodecClearContextEx`, and the seven decode variants (`Decode2`, `Decode2Ex`, `Decode2WithPriority`, `Decode2WithPriorityEx`, `DecodeEx`, `DecodeWithPriority`, `DecodeWithPriorityEx`) for ATRAC9 (`1`), MP3 (`2`), and M4AAC (`3`) using `libSceAjm.native` instances backed by the `libSceAudiodec` FFmpeg/LibAtrac9 codec layer while preserving firmware 13.42 argument checks. Unverified codec types (`4`, `6`, `10`, `11`, `12`) still throw in `sceAudiodecCreateDecoderEx`, and priority scheduling is validated (`20..100`) without altering execution order. Closes when: remaining codec types (`4`, `6`, `10`, `11`, `12`) and console priority/error precedence are measured on a PS5.
