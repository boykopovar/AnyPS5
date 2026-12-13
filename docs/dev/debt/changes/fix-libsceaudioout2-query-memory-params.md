# libSceAudioOut

## change [sceAudioOut2ContextQueryMemory]

- [sceAudioOut2ContextQueryMemory](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Context.cpp) (libSceAudioOut) - returns 61196 + 2912 * max_ports and 0x80268001 for a null size pointer; max_ports has no range check, a null parameter set keeps 0x80260502, which was not measured, and the context buffer a title passes is not used. Measured on a PS5 (firmware 11.60, payload process; a title process may differ): max_ports 1, 8 and 16 give 64108, 84492 and 107788, queue depth 3 and 8 and grain counts 1024 and 2048 change nothing, a null size gives 0x80268001. Not measured: max_ports 0 and above 16 (large values included), other parameter values, a null parameter set. A parameter set that cannot be read keeps 0x80260502, a host-safety fallback, after the whole record is copied rather than read field by field.
