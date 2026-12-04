# libSceAjm.native

## add Unknown function info

- [MP3 run jobs](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) (libSceAjm.native) - a PS5 builder job's disposition of held resampler samples across a channel-count change is unverified. A change while the resampler holds earlier samples and the job has not written PCM throws. A change after it has written PCM leaves the next packet unconsumed.
