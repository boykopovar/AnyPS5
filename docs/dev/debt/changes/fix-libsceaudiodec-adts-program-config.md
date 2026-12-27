# libSceAudiodec

## add Unknown function info

- [sceAudiodecDecode program config elements](../../../core/libs/prx/libSceAudiodec/src/Codecs.cpp) (libSceAudiodec) - not measured on the console, for ADTS channel configuration 0: a frame without the element keeps the last layout, also after `sceAudiodecClearContext`; without a known layout, or with an element that is truncated or names no channel, it answers -4 and `ERROR_API_FAIL`; the first of several leading elements is used; the output channel order is FFmpeg's. Only elements before the first channel element of the frame are parsed here. FFmpeg evaluates later ones: it can drop a later raw data block with two of them, one after a channel element can leave the wrong channel order, and a mono block followed by a stereo one can be taken for Parametric Stereo. After a frame of several raw data blocks `sceAudiodecClearContext` only flushes FFmpeg, which keeps the layout but also other decoder state, so later PCM can differ from a new decoder's

## remove an ADTS stream with channel configuration 0 (layout in a program config element) is still parsed by FFmpeg
