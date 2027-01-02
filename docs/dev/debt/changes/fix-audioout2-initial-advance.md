# libSceAudioOut

## add Functional

- [AudioOut2 before the first successful output open](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Context.cpp) (libSceAudioOut) retains completed grains up to the same limit used after losing a device. Push uses the oldest completed grain first. Until an Advance with an open device, pushing without a completed grain still uses the existing push-only path. The initial device failure and retry are host conditions. Console behavior for an unavailable output has not been measured.
