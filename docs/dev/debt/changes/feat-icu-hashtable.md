# libSceIcu

## add Functional

- [icu::Hashtable inline exports](../../../core/libs/prx/libSceIcu/HashtableObject.cpp) have no console ABI or behavior verification. Twenty-six out-of-line copies of ICU 68.2's [hash.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/hash.h) inlines (constructors, destructors, `init`, `initSize`, lookups, removals, iteration, `equals` and the setters) take their NIDs from the ICU 68 mangled names and forward to the module's `uhash_*` exports over ICU 68's `{UHashtable* hash; UHashtable hashObj;}` layout. Keys are guest `UnicodeString`s, hashed and compared as `uhash_hashUnicodeString` does, and the key deleter is `uprv_deleteUObject`, which calls the key's guest deleting destructor. `put` and `puti` still throw. A null object throws where ICU dereferences `this`. Closes when: compared with the console.
