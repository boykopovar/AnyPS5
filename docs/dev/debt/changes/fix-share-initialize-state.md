# libSceShare

## change [sceShareFeaturePermit, sceShareFeatureProhibit, sceShareInitialize, sceShareRegisterContentEventCallback,

- [sceShareFeaturePermit, sceShareFeatureProhibit, sceShareSetCaptureSource, sceShareSetContentParam and sceShareSetScreenshotOverlayImage](../../../core/libs/prx/libSceShare/Export.cpp) return success without interacting with share or capture services. The constant flags passed to `sceShareFeaturePermit` and `sceShareFeatureProhibit` are 1, 2 and 4 (PPSA36591 sets each bit on its own, PPSA03984 only 2) and 0xFFFFFFFF (PPSA25286); PPSA01494, PPSA30839 and PPSA31162 forward a caller's value.

## add Silent stubs

- [sceShareInitialize and sceShareTerminate](../../../core/libs/prx/libSceShare/Export.cpp) keep only whether the library is initialized and reach no share service. The arguments of `sceShareInitialize` are ignored; eight of ten local titles call it, all nine calls with a 0x20000-byte heap and priority 700 and seven with affinity mask 0x1FFF (PPSA30839 and PPSA31162 compute it). `0x8196000d` for a repeated call is measured on a PS5 (firmware 12.40, payload process) with those arguments only. Unmeasured: other arguments and `sceShareInitialize` after `sceShareTerminate`, which returns 0 here.
- [sceShareRegisterContentEventCallback and sceShareUnregisterContentEventCallback](../../../core/libs/prx/libSceShare/Export.cpp) never call the callbacks. On the PS5 one pointer to a 48-byte block starting with two function pointers was registered, and `0x81960002` was measured for the same block again; here blocks are compared by address. Unmeasured: the second declared parameter, a null or different block, calls before `sceShareInitialize` and which argument unregistering takes. Those return 0, as does unregistering an unknown block; the PS5 returned `0x81960002` when called without setting an argument.
