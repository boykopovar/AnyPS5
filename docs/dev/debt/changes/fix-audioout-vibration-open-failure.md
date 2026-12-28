# libSceAudioOut

## add Functional

- [Vibration port without its sound card](../../../core/libs/prx/libSceAudioOut/src/AudioOut.cpp) (libSceAudioOut) - a vibration port whose controller sound card cannot be found or opened still opens: it prints the host error, drives the motors as without a sound card and retries every two seconds. This is a host policy; the console has no such failure.
