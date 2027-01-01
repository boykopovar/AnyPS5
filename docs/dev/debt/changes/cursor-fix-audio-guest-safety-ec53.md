# libSceAudioOut

## add Unknown function info

- [sceAudioOut2LoContextQueryMemory, sceAudioOut2LoContextQueryMemoryEx, sceAudioOut2LoContextCreate and sceAudioOut2LoContextCreateEx guest pointers](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Low.cpp) - unreadable non-null context parameters or extension records, and an unwritable non-null context handle, previously crashed the host. Their console results are unmeasured; the host returns its existing `0x80268001` invalid-parameter code as a safety fallback and preserves host `errno`. Valid calls and the create-time `-1` sentinel write are unchanged.
