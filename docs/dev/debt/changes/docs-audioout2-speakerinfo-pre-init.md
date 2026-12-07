# libSceAudioOut

## change [sceAudioOut2GetSpeakerInfo guest output]

- [sceAudioOut2GetSpeakerInfo guest output](../../../core/libs/prx/libSceAudioOut/src/AudioOut2SpeakerArray.cpp) - on a PS5 (firmware 11.60, payload process, two runs; a title process may differ; the prototype and the 80 byte info layout are assumed), before `sceAudioOut2Initialize` the call with a writable buffer and flags 0, with a writable buffer and flags 2, and with a null output and flags 0 each returned `0x80268006` and left the buffer unchanged, which is consistent with the initialization check coming before the null check, as here; flags 2 returned the same code, and whether flags 2 is valid on the console is unmeasured; nothing is measured after initialization. The console result for an unwritable non-null output is unmeasured. AnyPS5 returns its existing invalid-pointer code as a host-safety fallback after the initialization and flags checks, preserving host `errno`.
