# libSceAudioOut

## add Functional

- [sceAudioOut2UserDestroy](../../../core/libs/prx/libSceAudioOut/src/AudioOut2User.cpp) (libSceAudioOut) - returns 0 for a non-zero handle that is not a live user, although on a PS5 (firmware 12.40, payload process) a pointer that no create call returned gave `0x80268010`, as handle 0 does ([census](https://github.com/project-oops/obSCEne/blob/de5efc406319ade18df00654025494804405a7fb/reports/hardware/report-20261013-172400.log#L25861-L25868)). Handle -1 and a second destroy of the same user are unmeasured.
