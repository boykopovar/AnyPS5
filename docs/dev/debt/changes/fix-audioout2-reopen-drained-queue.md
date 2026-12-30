# libSceAudioOut

## add Functional

- [AudioOut2 playback after a failed reopen](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Context.cpp) (libSceAudioOut) - during a host output outage the fallback playback clock estimates how many previously queued frames remain. A successful retry keeps at most that tail. The clock can differ from the actual device position at disconnect. An immediate successful replacement keeps the whole queue. This host policy has no console measurement.
