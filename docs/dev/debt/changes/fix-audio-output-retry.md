# libSceAudioOut

## change [Host output reopen]

- [Host output reopen](../../../core/libs/prx/libSceAudioOut/src/AudioOut.cpp) (libSceAudioOut) - the console's behaviour when a port's output disappears or the system output changes is not measured. A port following the host's named default checks for changes at most once a second and drops its queue when opening the new default. When SDL reports a stopped device, the port starts a background reopen of the default output or controller sound card before its next output. Ports that run virtually after a failed reopen or an initially absent endpoint retry on output calls at two-second intervals. Physical controller hotplug is unverified.
