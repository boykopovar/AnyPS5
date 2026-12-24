# libSceAudiodec

## add Unknown function info

- [sceAudiodecDecode program config elements](../../../core/libs/prx/libSceAudiodec/src/Codecs.cpp) (libSceAudiodec) - an ADTS stream with channel configuration 0 takes its layout from the program config element that starts the first raw data block of the ADTS frame, or follows only data stream and fill elements there, and SBR and Parametric Stereo then follow the non-zero configurations. Not measured on the console: a frame without the element keeps the last layout, also after `sceAudiodecClearContext`; before any element, after a header with a non-zero configuration, or when the element is truncated or names no channel, the frame is answered with `M4AAC_RESULT_DECODE_ERROR` (-4) and `ERROR_API_FAIL`; of several leading elements the first is used; an element in a later raw data block, or after a channel element, is evaluated by FFmpeg, which can refuse the latter; after a frame of several raw data blocks `sceAudiodecClearContext` keeps the SBR detection result and filter history with the layout, where it otherwise starts SBR again; the output channel order is FFmpeg's

## remove an ADTS stream with channel configuration 0 (layout in a program config element) is still parsed by FFmpeg
