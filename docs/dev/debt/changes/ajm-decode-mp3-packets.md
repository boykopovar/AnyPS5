# libSceAjm.native

## add Unknown function info

- [MP3 run jobs](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) (libSceAjm.native) - a PS5 builder job's disposition of held resampler samples across a channel-count change is unverified. Once the held samples can produce no more output, a change discards them and starts the new channel count. A change while held samples can still produce output, or after the job has written PCM, leaves the next packet unconsumed.
