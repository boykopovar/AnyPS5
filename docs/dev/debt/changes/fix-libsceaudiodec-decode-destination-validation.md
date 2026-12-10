# libSceAudiodec

## add Functional

- [sceAudiodecDecode destinations](../../../core/libs/prx/libSceAudiodec/Export.cpp) (libSceAudiodec) - the PCM buffer, PCM item, AU info and BSI info destinations are checked before the access unit is decoded, so an unwritable destination answers its bad-pointer error without consuming the unit and a retry of that unit returns the audio it produces. A read-only destination is answered with the existing bad-pointer errors as a host-safety fallback; the console's answer is unmeasured. The PCM check covers the bytes one call can produce, not the declared `ui_pcm_size` as the oversized-capacity tests pin, and is skipped when the capacity cannot hold the smallest frame, so a too-small buffer keeps answering `ERROR_INVALID_PCM_SIZE` as the lifecycle test pins; a capacity inside the frame range is probed up to that capacity, so a stream producing more than it gets the destination error first, unmeasured on the console.
