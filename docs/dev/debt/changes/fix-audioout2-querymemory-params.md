# libSceAudioOut

## change [sceAudioOut2ContextQueryMemory guest output]

- [sceAudioOut2ContextQueryMemory guest pointers](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Context.cpp) - a non-null unwritable memory-size output, an unreadable parameter block and one whose `max_ports` field is not fully readable previously crashed the host. The console's result for these inputs is unmeasured; AnyPS5 returns its existing invalid-argument code as a host-safety fallback, preserves host `errno`, and reads only the four `max_ports` bytes. A null size pointer still returns `0x80268001` first. The successful size is 61196 plus 2912 per port, which gives the console's 64108, 84492 and 107788 bytes for 1, 8 and 16 ports.
