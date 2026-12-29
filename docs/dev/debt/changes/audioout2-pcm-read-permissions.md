# libSceAudioOut

## add Unknown function info

- [AudioOut2 port PCM](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Port.cpp) (libSceAudioOut) - console behavior for a port buffer that becomes unreadable between setting it and mixing it is unknown. A failed later copy omits the affected port for that grain while other ports continue playing.
