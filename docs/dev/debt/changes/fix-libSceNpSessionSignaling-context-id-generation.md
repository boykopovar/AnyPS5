# libSceNpSessionSignaling

## add Functional

- [sceNpSessionSignalingInitialize, sceNpSessionSignalingInitializeWithPort, sceNpSessionSignalingCreateContext, sceNpSessionSignalingCreateContext2, sceNpSessionSignalingDestroyContext and sceNpSessionSignalingTerminate](../../../core/libs/prx/libSceNpSessionSignaling/Export.cpp) (libSceNpSessionSignaling) - a context id is never handed out twice: destroying a context advances its slot's id by 10 and the id keeps advancing through the 32-bit range instead of wrapping back to an issued one, a slot whose ids are used up is skipped by CreateContext, which returns `0x80553307` when no slot can issue an id, Terminate advances the id of every context still active, and Initialize keeps the slot ids a previous session issued. The console's id ceiling and whether it hands ids out again after Terminate and Initialize were not measured.
