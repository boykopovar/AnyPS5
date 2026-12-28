# libSceAudiodec

## add Functional

- [sceAudiodecDecode incomplete retries](../../../core/libs/prx/libSceAudiodec/Export.cpp) (libSceAudiodec) - the console's response to a partial retry after `ERROR_INVALID_PCM_SIZE` is unmeasured. An exact prefix of the pending MP3 or ADTS frame counts as a retry. It reports the usual input error without discarding the decoded audio. A shorter raw AAC unit still replaces the pending audio because its length comes from the caller.
