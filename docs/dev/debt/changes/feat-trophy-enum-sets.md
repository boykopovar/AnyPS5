# libSceNpTrophy2

## add Functional

- [Enum statistics](../../../core/libs/prx/libSceNpTrophy2/src/TrophyPackage.cpp) - Console storage and handling of missing and empty properties remain unmeasured. `enum`, `enumSet` and `enumStatusSet` read names from `enum_definition.json`. IDs must be below 64. `latest` stores a scalar ID or replaces the 64-bit set. An empty array clears a `latest` set. A missing property is skipped. Scalar enums read raw strings. For `collection` and `eachLatest`, `default` adds the posted IDs and `reverse` removes them, so an empty array leaves both unchanged. These aggregations require sets. Scalar enums reject `max` and `count`. Only enum sets accept `reverse`. PPSA34056 and PPSA13211 use enum statistics for activity, mechanic and zone state. Closes when measured on a PS5.
