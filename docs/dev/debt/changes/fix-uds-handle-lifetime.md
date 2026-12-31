# libSceNpUniversalDataSystem

## change [sceNpUniversalDataSystemDestroyHandle and sceNpUniversalDataSystemAbortHandle]

- [sceNpUniversalDataSystemAbortHandle](../../../core/libs/prx/libSceNpUniversalDataSystem/src/Handle.cpp) (libSceNpUniversalDataSystem) - returns `SCE_NP_UNIVERSAL_DATA_SYSTEM_OK` without checking the handle; events are posted synchronously, so there is nothing to abort. The console's answer for a destroyed or never created handle is unmeasured. Metal Gear Solid 4 (PPSA18194) calls it.

## add Unknown function info

- [sceNpUniversalDataSystemDestroyHandle](../../../core/libs/prx/libSceNpUniversalDataSystem/src/Handle.cpp) (libSceNpUniversalDataSystem) - returns `0x80553106` for every handle that is not live. On a PS5 (firmware 12.40, payload process) that code is measured only for a second destroy right after the first; for a handle that `sceNpUniversalDataSystemCreateHandle` never returned it is inferred, not measured. All ten titles in my set call it. Handles count up from 1 and are not reused; the console's values are larger (`0x20013`), and whether it reuses them or drops them in `sceNpUniversalDataSystemTerminate` is unmeasured.
