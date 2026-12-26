# libSceNpTrophy2

## add Functional

- [Platinum write recovery](../../../core/libs/prx/libSceNpTrophy2/src/TrophyStore.cpp) - ordinary and platinum unlocks are saved separately. Reposting an earned trophy rechecks its platinum without reissuing the ordinary trophy notification. Recovery requires another eligible unlock attempt; automatic reconciliation of existing records at startup and console persistence behaviour are unverified.
