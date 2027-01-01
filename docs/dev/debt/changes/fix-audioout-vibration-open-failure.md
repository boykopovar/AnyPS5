# libSceAudioOut

## add Functional

- [Vibration port without its sound card](../../../core/libs/prx/libSceAudioOut/src/AudioOut.cpp) (libSceAudioOut) - a vibration port opens even if SDL audio cannot start, or the controller's sound cards cannot be listed or opened: it prints the host error, drives the motors as without a sound card (which prints nothing) and retries on output every two seconds. This is a host policy; the console has no such failure.
