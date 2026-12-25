# libSceAudioOut

## add Functional

- [AudioOut2 short playback](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Context.cpp) - when submissions stop for the host's 40 ms priming interval, the SDL callback mixes the last queued grain and plays a short residual buffer. The interval and the treatment of short queues are host playback policy. Console timing was not measured.
