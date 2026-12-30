# libSceNpTrophy2

## add Functional

- [trophy-store-writers](../../../core/libs/prx/libSceNpTrophy2/src/TrophyStore.cpp) (libSceNpTrophy2) - Record mutations coordinate local writers in one Windows session or on a filesystem supporting directory flock. Cached reads can remain stale until the next mutation or reopen. Separate read and write calls do not form one transaction.
