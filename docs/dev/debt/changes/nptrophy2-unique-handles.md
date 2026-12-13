# libSceNpTrophy2

## change [sceNpTrophy2DestroyHandle and sceNpTrophy2AbortHandle]

- [sceNpTrophy2DestroyHandle and sceNpTrophy2AbortHandle](../../../core/libs/prx/libSceNpTrophy2/src/Handle.cpp) (libSceNpTrophy2) - `sceNpTrophy2CreateHandle` now allocates unique tracked handles starting from 1 and `sceNpTrophy2DestroyHandle` removes destroyed handles from the live set, while `sceNpTrophy2DestroyHandle` still returns `SCE_NP_TROPHY2_OK` for unknown handles and `sceNpTrophy2AbortHandle` ignores the handle and returns `SCE_NP_TROPHY2_OK` without cancelling pending operations. Eight titles in my set call `sceNpTrophy2DestroyHandle`; Steins;Gate Re:Boot (PPSA36591) also calls `sceNpTrophy2AbortHandle`.
