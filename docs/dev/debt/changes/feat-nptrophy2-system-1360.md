# libSceNpTrophy2

## add Silent stubs

- [sceNpTrophy2SystemCheckCallback](../../../core/libs/prx/libSceNpTrophy2/Export.cpp) - returns `SCE_NP_TROPHY2_OK` without dispatching pending title sync or update callbacks until NP trophy IPC events are emulated.

## add Functional

- [sceNpTrophy2System* handle, context, callback, and icon URI exports](../../../core/libs/prx/libSceNpTrophy2/Export.cpp) - Implemented firmware 13.60 handle/context tables, callback registration slots, `trp2://localfile/%s/...` URI builders (mapping `groupId == -1` to `default`), and server-availability gate; `IsServerAvailable` reports `false` without an active NP environment, and callback dispatch remains a no-op until IPC title sync/update events are emulated.
