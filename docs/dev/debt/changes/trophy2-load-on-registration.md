# libSceNpTrophy2

## remove [sceNpTrophy2RegisterContext]

## add Functional

- [sceNpTrophy2RegisterContext](../../../core/libs/prx/libSceNpTrophy2/src/Context.cpp) uses the existing per-service-label cache to load trophy and UDS data synchronously. It retains the host package reader's handling of missing or malformed packages. Nonzero options throw. An unknown context or a handle other than the host's singleton throws because the console error and handle lifetime are unverified. The BloodRayne 2 startup race motivated the change, but the effect on that race is unverified.
