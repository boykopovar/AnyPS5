# libSceIcu

## add Functional

- [Vector objects](../../../core/libs/prx/libSceIcu/VectorObject.cpp) implement ICU 68.2's internal `icu::UVector` (40 bytes) and `icu::UStack` in the guest's layout, with ICU 68.2 virtual tables, which have no RTTI records. Sorting uses the bundled ICU 78.1 `uprv_sortArray`, whose algorithm 68.2 shares, because the library's own export still throws. A null or unreadable object, status, element block or `toArray` result, and a null comparator or assigner that ICU would call, report a guest fault where ICU dereferences them. Unverified on a console. Closes when: compared with the console.
