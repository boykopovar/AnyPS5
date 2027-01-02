# libSceAudioOut

## add Functional

- The console's timing for [AudioOut2 port volume](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Port.cpp) without an Advance is unmeasured. The host captures the volume at Push even when it reads the samples later.
