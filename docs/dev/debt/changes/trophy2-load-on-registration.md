# libSceNpTrophy2

## remove [sceNpTrophy2RegisterContext]

## add Functional

- [sceNpTrophy2RegisterContext](../../../core/libs/prx/libSceNpTrophy2/src/Context.cpp) uses the existing per-service-label cache to load trophy and UDS data synchronously when the context is known. It retains the host package reader's handling of missing or malformed packages, and continues ignoring `handle`, `options`, and unknown contexts by returning `SCE_NP_TROPHY2_OK` because console error checks for those arguments are unverified. The BloodRayne 2 startup race motivated the change, but the effect on that race is unverified.
