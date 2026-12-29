# libSceAudioOut

## change [sceAudioOut2PortSetAttributes](

- [sceAudioOut2PortSetAttributes](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Port.cpp) (libSceAudioOut) - Console behaviour for multiple buffer sets (attribute 0) per push and pushes without a new set is unmeasured. Sets queue up to 16 buffers per port and play one per grain. Reusing an address on that port preserves the set-time PCM of older queued entries. Sharing an address across ports preserves their queued copies and the earlier port's repeat (PPSA08587 hands one buffer to three ports in turn). Other buffers are read at push. A port given one buffer once since creation or a null set repeats it for in-place rewrites. Otherwise a missing set plays silence. PPSA12544 uses a ring and PPSA02433 gives each Wwise object port the same buffer every grain except during about 350 ms of loading when that memory is reused.
