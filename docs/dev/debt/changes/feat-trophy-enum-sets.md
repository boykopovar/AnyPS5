# libSceNpTrophy2

## add Functional

- [Enum statistics](../../../core/libs/prx/libSceNpTrophy2/src/TrophyPackage.cpp) - `dataType` `enum`, `enumSet` and `enumStatusSet` read their names from `enum_definition.json`; the `latest` form stores one enum id and the `collection`/`eachLatest` forms store a 64-bit set of ids (ids 64 and above are refused). `convert` `default` adds the input ids and `reverse` removes them. Property arrays are flattened into string items, a scalar enum reads the raw event string, and a missing array property is skipped. `collection` and `eachLatest` are refused for non-enum data types, and a `reverse` rule clears ids from a collection as well as from an `eachLatest` set. PPSA34056 and PPSA13211 use these forms for activity, mechanic and zone state. The console's stored representation and the result for a missing property are unmeasured. Closes when: measured on a PS5.
