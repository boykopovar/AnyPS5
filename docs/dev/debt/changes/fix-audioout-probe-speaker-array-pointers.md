# libSceAudioOut

## add Unknown function info

- [sceAudioOut2 speaker-array guest pointers and handles](../../../core/libs/prx/libSceAudioOut/src/AudioOut2SpeakerArray.cpp) (libSceAudioOut) - whether the console faults or returns an error on unmapped, read-only, truncated, page-straddling or corrupted-count speaker-array pointers and handles is unmeasured. Creation copies VBAP parameters and positions in, builds the array on the host and copies the array and handle out; `sceAudioOut2SpeakerArrayDestroy` copies the magic word in, pre-checks `GuestWritable_nid_no_patch` and clears it via `GuestCopyOut_nid_no_patch` (leaving a concurrent protection-change window); `sceAudioOut2GetSpeakerArrayAmbisonicsCoefficients` and `sceAudioOut2GetSpeakerArrayCoefficients` snapshot the full array via `GuestCopyIn_nid_no_patch` and reject speaker counts outside `1..32`, throwing `std::invalid_argument` on failure with `errno` preserved.
