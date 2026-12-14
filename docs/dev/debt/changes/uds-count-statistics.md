# libSceNpTrophy2

## add Functional

- [UDS scalar count aggregation](../../../core/libs/prx/libSceNpTrophy2/src/TitleTrophies.cpp) counts matching extraction rules with no input or a present scalar property input. The [Silksong trace](https://github.com/boykopovar/AnyPS5/pull/14437#issuecomment-6558530414) shows 18 rules previously dropped because they target a count statistic. It does not establish the console accumulation, saturation, absent-input or reset rules, or which trophies depend on those definitions. The host persists per-user and per-service counts and saturates at the declared maximum. A posted trophy unlock runs extraction only when it records a new unlock. The unlock is persisted before its statistic updates, so a storage failure between the two can leave the statistic behind. Collection and eachLatest are unsupported.

## change [Trophy progress statistics]

- [Trophy progress statistics](../../../core/libs/prx/libSceNpTrophy2/src/TrophyPackage.cpp): `max` keeps the largest value from `initialValue` or `minValue`. The nonnegative part of `int32` and the filters follow title packages and are unmeasured on hardware. A condition takes an event name and one property filter, `==` with an unsigned integer or `>` with an integer. Demon's Souls (PPSA01341) filters DsCollection for stats 152–154 with `> -1`, and Horizon Call of the Mountain (PPSA05666) uses `> 0`. The 116 examined titles used no other comparator. String and noninteger numeric properties fail the `>` filter. Borderlands 4 (PPSA01494) uses an `int32` max from `$._trophy_progress` and filters `$._trophy_id`. `latest` and the unsigned types follow KytyPS5. Silksong (PPSA12544) still has four rules for unsupported collection stat 1.
