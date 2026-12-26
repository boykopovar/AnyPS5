# libSceIcu

## add Functional

- [UnicodeString normalization checks](../../../core/libs/prx/libSceIcu/FilteredNormalizerChecks.cpp) have no console verification. The six ICU 68.2 methods follow [normlzr.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/normlzr.cpp#L178-L209), [normlzr.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/normlzr.h#L791-L796) and [filterednormalizer2.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/filterednormalizer2.cpp#L211-L307) with bundled ICU 78.1 data, so later Unicode assignments can differ. The reader assumes a 64-byte guest UnicodeString and copies the full text. Unreadable storage and inconsistent lengths throw. Filtered checks require a live host filtered normalizer returned by `unorm2_openFiltered`. Invalid status pointers throw.
